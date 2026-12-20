// SPDX-License-Identifier: GPL-3.0-only
#include <stdint.h>
#include <Wire.h>
#include "Arduino.h"
#include "defines.h"

extern "C" {
#include "openplc.h"
}

#ifndef STAMPLC_I2C_SDA
#define STAMPLC_I2C_SDA 13
#endif

#ifndef STAMPLC_I2C_SCL
#define STAMPLC_I2C_SCL 15
#endif

#ifndef STAMPLC_AW9523_ADDR
#define STAMPLC_AW9523_ADDR 0x59
#endif

#ifndef STAMPLC_PI4IOE_ADDR
#define STAMPLC_PI4IOE_ADDR 0x43
#endif

// G3 = RST compartido del AW9523B y del PI4IOE5V6408 (activo en bajo)
#ifndef STAMPLC_IOEXP_RST
#define STAMPLC_IOEXP_RST 3
#endif

// GPIO38 = interruptor de alimentación del LED RGB (Stamp-S3A), activo en alto
#ifndef STAMPLC_RGB_PWR
#define STAMPLC_RGB_PWR 38
#endif

namespace {
// --- AW9523B (entradas optoacopladas y relés) ---
constexpr uint8_t REG_INPUT_P0    = 0x00;
constexpr uint8_t REG_INPUT_P1    = 0x01;
constexpr uint8_t REG_OUTPUT_P0   = 0x02;
constexpr uint8_t REG_CONFIG_P0   = 0x04;
constexpr uint8_t REG_CONFIG_P1   = 0x05;
constexpr uint8_t REG_GCR         = 0x11;
constexpr uint8_t REG_LEDMODE_P0  = 0x12;
constexpr uint8_t REG_LEDMODE_P1  = 0x13;

// P0_0..P0_3 controlan los 4 relés de StamPLC (0 = salida)
constexpr uint8_t RELAY_MASK_P0   = 0x0F;
constexpr uint8_t GCR_P0_PUSHPULL = 0x10;

// --- PI4IOE5V6408 (botones, LED RGB, retroiluminación) ---
constexpr uint8_t PI_REG_IO_DIR   = 0x03;  // 1 = salida
constexpr uint8_t PI_REG_OUTPUT   = 0x05;
constexpr uint8_t PI_REG_HIGH_Z   = 0x07;  // 1 = alta impedancia
constexpr uint8_t PI_REG_PULL_EN  = 0x0B;  // 1 = pull activado
constexpr uint8_t PI_REG_PULL_SEL = 0x0D;  // 1 = pull-up
constexpr uint8_t PI_REG_INPUT    = 0x0F;

// Botones: P2 = A, P1 = B, P0 = C (activos en bajo, sin pull-up externo)
constexpr uint8_t BUTTON_MASK     = 0x07;

// LED RGB: P6 = rojo, P5 = verde, P4 = azul (activos en bajo: 0 = encendido)
constexpr uint8_t LED_R_BIT       = 6;
constexpr uint8_t LED_G_BIT       = 5;
constexpr uint8_t LED_B_BIT       = 4;
constexpr uint8_t LED_MASK        = 0x70;

bool g_aw9523_ok = false;
bool g_pi4ioe_ok = false;
uint8_t g_out_p0_cache = 0x00;
uint8_t g_pi_out_cache = 0x00;  // copia del registro de salida del PI4IOE5V6408

bool i2cWriteReg(uint8_t addr, uint8_t reg, uint8_t val) {
  Wire.beginTransmission(addr);
  Wire.write(reg);
  Wire.write(val);
  return Wire.endTransmission(true) == 0;
}

bool i2cReadReg(uint8_t addr, uint8_t reg, uint8_t &out) {
  Wire.beginTransmission(addr);
  Wire.write(reg);
  if (Wire.endTransmission(false) != 0) return false;
  if (Wire.requestFrom(static_cast<int>(addr), 1) != 1) return false;
  out = static_cast<uint8_t>(Wire.read());
  return true;
}

bool awWriteReg(uint8_t reg, uint8_t val) {
  return i2cWriteReg(STAMPLC_AW9523_ADDR, reg, val);
}

bool awReadReg(uint8_t reg, uint8_t &out) {
  return i2cReadReg(STAMPLC_AW9523_ADDR, reg, out);
}

// Activa bits en un registro del PI4IOE5V6408 sin tocar los demás
bool piSetBits(uint8_t reg, uint8_t mask) {
  uint8_t val = 0;
  if (!i2cReadReg(STAMPLC_PI4IOE_ADDR, reg, val)) return false;
  return i2cWriteReg(STAMPLC_PI4IOE_ADDR, reg, static_cast<uint8_t>(val | mask));
}

// Desactiva bits en un registro del PI4IOE5V6408 sin tocar los demás
bool piClearBits(uint8_t reg, uint8_t mask) {
  uint8_t val = 0;
  if (!i2cReadReg(STAMPLC_PI4IOE_ADDR, reg, val)) return false;
  return i2cWriteReg(STAMPLC_PI4IOE_ADDR, reg, static_cast<uint8_t>(val & ~mask));
}

bool plcOutput(int byte_idx, int bit_idx) {
  return bool_output[byte_idx][bit_idx] != nullptr && *bool_output[byte_idx][bit_idx];
}

void updateRelays() {
  uint8_t next_p0 = 0x00;
  for (int relay = 0; relay < 4; ++relay) {
    if (plcOutput(0, relay)) {
      next_p0 |= static_cast<uint8_t>(1U << relay);
    }
  }

  if (next_p0 == g_out_p0_cache) return;
  if (!g_aw9523_ok) {
    Wire.begin(STAMPLC_I2C_SDA, STAMPLC_I2C_SCL);
    g_aw9523_ok = awWriteReg(REG_CONFIG_P0, static_cast<uint8_t>(~RELAY_MASK_P0));
  }

  if (awWriteReg(REG_OUTPUT_P0, next_p0)) {
    g_out_p0_cache = next_p0;
    g_aw9523_ok = true;
  } else {
    g_aw9523_ok = false;
    Serial.println("[HAL:StamPLC] Fallo de escritura I2C en REG_OUTPUT_P0");
  }
}

void updateLed() {
  if (!g_pi4ioe_ok) return;

  // Partimos de todos los colores apagados (bits a 1) y bajamos los encendidos
  uint8_t next = static_cast<uint8_t>(g_pi_out_cache | LED_MASK);
  if (plcOutput(0, 4)) next &= static_cast<uint8_t>(~(1U << LED_R_BIT));  // %QX0.4 rojo
  if (plcOutput(0, 5)) next &= static_cast<uint8_t>(~(1U << LED_G_BIT));  // %QX0.5 verde
  if (plcOutput(0, 6)) next &= static_cast<uint8_t>(~(1U << LED_B_BIT));  // %QX0.6 azul

  if (next == g_pi_out_cache) return;
  if (i2cWriteReg(STAMPLC_PI4IOE_ADDR, PI_REG_OUTPUT, next)) {
    g_pi_out_cache = next;
  } else {
    g_pi4ioe_ok = false;
    Serial.println("[HAL:StamPLC] Fallo de escritura I2C en LED RGB");
  }
}
// --- Sensores: LM75B (temperatura de la placa) e INA226 (tension/corriente) ---
constexpr uint8_t LM75_ADDR        = 0x48;
constexpr uint8_t LM75_REG_TEMP    = 0x00;  // 11 bits en complemento a dos, 0,125 C
constexpr uint8_t INA226_ADDR      = 0x40;
constexpr uint8_t INA_REG_SHUNT    = 0x01;  // 2,5 uV/LSB -> con shunt de 10 mOhm = 0,25 mA/LSB
constexpr uint8_t INA_REG_BUS      = 0x02;  // 1,25 mV/LSB (SYS_VIN)
constexpr uint32_t SENSOR_PERIOD_MS = 500;  // no hace falta leerlos en cada ciclo

bool g_sensors_read_once = false;
uint32_t g_last_sensor_ms = 0;
int16_t g_temp_dc = 0;   // decimas de grado C
uint16_t g_vin_mv = 0;   // mV
int16_t g_cur_ma = 0;    // mA, salida del conector IO (getIoSocketOutputCurrent en M5StamPLC)

bool i2cReadWord(uint8_t addr, uint8_t reg, uint16_t &out) {
  Wire.beginTransmission(addr);
  Wire.write(reg);
  if (Wire.endTransmission(false) != 0) return false;
  if (Wire.requestFrom(static_cast<int>(addr), 2) != 2) return false;
  const uint8_t msb = static_cast<uint8_t>(Wire.read());
  const uint8_t lsb = static_cast<uint8_t>(Wire.read());
  out = static_cast<uint16_t>((static_cast<uint16_t>(msb) << 8) | lsb);
  return true;
}

void readSensors() {
  const uint32_t now = millis();
  if (g_sensors_read_once && (now - g_last_sensor_ms) < SENSOR_PERIOD_MS) return;
  g_sensors_read_once = true;
  g_last_sensor_ms = now;

  uint16_t raw = 0;
  if (i2cReadWord(LM75_ADDR, LM75_REG_TEMP, raw)) {
    const int16_t t11 = static_cast<int16_t>(raw) >> 5;     // pasos de 0,125 C
    g_temp_dc = static_cast<int16_t>((t11 * 5) / 4);        // -> decimas de grado C
  }
  if (i2cReadWord(INA226_ADDR, INA_REG_BUS, raw)) {
    g_vin_mv = static_cast<uint16_t>((static_cast<uint32_t>(raw) * 125U) / 100U);
  }
  if (i2cReadWord(INA226_ADDR, INA_REG_SHUNT, raw)) {
    g_cur_ma = static_cast<int16_t>(static_cast<int16_t>(raw) / 4);
  }
}
} // namespace

uint8_t pinMask_DIN[1]  = {0};
uint8_t pinMask_AIN[1]  = {0};
uint8_t pinMask_DOUT[4] = {0, 1, 2, 3};
uint8_t pinMask_AOUT[1] = {0};

extern "C" uint8_t set_hardware_pwm(uint8_t, float, float);

void hardwareInit() {
  // Liberar el reset de los expansores I2C antes de hablar con ellos
  pinMode(STAMPLC_IOEXP_RST, OUTPUT);
  digitalWrite(STAMPLC_IOEXP_RST, HIGH);

  // Alimentar el LED RGB
  pinMode(STAMPLC_RGB_PWR, OUTPUT);
  digitalWrite(STAMPLC_RGB_PWR, HIGH);
  delay(10);

  Wire.begin(STAMPLC_I2C_SDA, STAMPLC_I2C_SCL);

  // --- AW9523B ---
  bool ok = true;
  ok &= awWriteReg(REG_LEDMODE_P0, 0xFF);
  ok &= awWriteReg(REG_LEDMODE_P1, 0xFF);
  ok &= awWriteReg(REG_GCR, GCR_P0_PUSHPULL);
  ok &= awWriteReg(REG_CONFIG_P0, static_cast<uint8_t>(~RELAY_MASK_P0));
  ok &= awWriteReg(REG_CONFIG_P1, 0xFF);
  g_out_p0_cache = 0x00;
  ok &= awWriteReg(REG_OUTPUT_P0, g_out_p0_cache);

  g_aw9523_ok = ok;
  if (!g_aw9523_ok) {
    Serial.println("[HAL:StamPLC] Error inicializando AW9523B en 0x59");
  }

  // --- PI4IOE5V6408 ---
  bool pi_ok = true;
  // Botones: entradas con pull-up interno
  pi_ok &= piClearBits(PI_REG_IO_DIR, BUTTON_MASK);
  pi_ok &= piSetBits(PI_REG_PULL_SEL, BUTTON_MASK);
  pi_ok &= piSetBits(PI_REG_PULL_EN, BUTTON_MASK);
  // LED: primero apagado (1), luego quitar alta impedancia y pasar a salida
  pi_ok &= piSetBits(PI_REG_OUTPUT, LED_MASK);
  pi_ok &= piClearBits(PI_REG_HIGH_Z, LED_MASK);
  pi_ok &= piSetBits(PI_REG_IO_DIR, LED_MASK);
  pi_ok &= i2cReadReg(STAMPLC_PI4IOE_ADDR, PI_REG_OUTPUT, g_pi_out_cache);

  g_pi4ioe_ok = pi_ok;
  if (!g_pi4ioe_ok) {
    Serial.println("[HAL:StamPLC] Error inicializando PI4IOE5V6408 en 0x43");
  }
}

uint8_t set_hardware_pwm(uint8_t, float, float) {
  return 0;
}

void updateInputBuffers() {
  // --- Entradas optoacopladas (AW9523B) ---
  if (g_aw9523_ok) {
    uint8_t raw_p0 = 0;
    uint8_t raw_p1 = 0;
    if (!awReadReg(REG_INPUT_P0, raw_p0) || !awReadReg(REG_INPUT_P1, raw_p1)) {
      g_aw9523_ok = false;
      Serial.println("[HAL:StamPLC] Fallo de lectura I2C en entradas");
    } else {
      // IN1..IN4 = P0_4..P0_7 -> %IX0.0..%IX0.3
      // IN5..IN8 = P1_4..P1_7 -> %IX0.4..%IX0.7
      for (int i = 0; i < 4; ++i) {
        if (bool_input[0][i] != nullptr) {
          *bool_input[0][i] = ((raw_p0 >> (4 + i)) & 0x01) ? 1 : 0;
        }
        if (bool_input[0][4 + i] != nullptr) {
          *bool_input[0][4 + i] = ((raw_p1 >> (4 + i)) & 0x01) ? 1 : 0;
        }
      }
    }
  }

  // --- Botones (PI4IOE5V6408), activos en bajo -> 1 = pulsado ---
  if (g_pi4ioe_ok) {
    uint8_t raw = 0;
    if (!i2cReadReg(STAMPLC_PI4IOE_ADDR, PI_REG_INPUT, raw)) {
      g_pi4ioe_ok = false;
      Serial.println("[HAL:StamPLC] Fallo de lectura I2C en botones");
    } else {
      // A = P2 -> %IX1.0, B = P1 -> %IX1.1, C = P0 -> %IX1.2
      const uint8_t bits[3] = {2, 1, 0};
      for (int i = 0; i < 3; ++i) {
        if (bool_input[1][i] != nullptr) {
          *bool_input[1][i] = ((raw >> bits[i]) & 0x01) ? 0 : 1;
        }
      }
    }
  }

  // --- Sensores (cada 500 ms): %IW0 temp (0,1 C), %IW1 VIN (mV), %IW2 corriente de salida del conector IO (mA) ---
  readSensors();
  if (int_input[0] != nullptr) *int_input[0] = static_cast<IEC_UINT>(g_temp_dc);
  if (int_input[1] != nullptr) *int_input[1] = g_vin_mv;
  if (int_input[2] != nullptr) *int_input[2] = static_cast<IEC_UINT>(g_cur_ma);
}

void updateOutputBuffers() {
  updateRelays();
  updateLed();
}