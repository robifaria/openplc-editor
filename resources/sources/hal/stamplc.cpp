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

// --- RTC RX8130CE (0x32): lectura (%IX1.3, %IW3, %IW4) y puesta en hora (%QW0-%QW1) ---
constexpr uint8_t RX8130_ADDR      = 0x32;
constexpr uint8_t RX8130_REG_SEC   = 0x10;  // 0x10..0x16: seg, min, hora, dia semana, dia, mes, anio (BCD)
constexpr uint8_t RX8130_REG_FLAG  = 0x1D;
constexpr uint8_t RX8130_FLAG_VLF  = 0x02;  // 1 = hora perdida (tension baja); se borra al grabar la hora

bool g_rtc_ok = false;       // %IX1.3
uint16_t g_rtc_hhmm = 0;     // %IW3: hora*100 + minuto
uint16_t g_rtc_wday = 0;     // %IW4: 1 = lunes ... 7 = domingo

uint8_t bcdToBin(uint8_t v) { return static_cast<uint8_t>((v >> 4) * 10 + (v & 0x0F)); }
uint8_t binToBcd(uint8_t v) { return static_cast<uint8_t>(((v / 10) << 4) | (v % 10)); }

void readRtc() {
  uint8_t flag = 0;
  if (!i2cReadReg(RX8130_ADDR, RX8130_REG_FLAG, flag)) {
    g_rtc_ok = false;
    return;
  }

  Wire.beginTransmission(RX8130_ADDR);
  Wire.write(RX8130_REG_SEC);
  if (Wire.endTransmission(false) != 0 || Wire.requestFrom(static_cast<int>(RX8130_ADDR), 7) != 7) {
    g_rtc_ok = false;
    return;
  }
  uint8_t b[7];
  for (int i = 0; i < 7; ++i) b[i] = static_cast<uint8_t>(Wire.read());

  const uint8_t minute = bcdToBin(b[1] & 0x7F);
  const uint8_t hour   = bcdToBin(b[2] & 0x3F);
  const uint8_t wbits  = b[3] & 0x7F;           // un bit por dia: bit 0 = domingo
  const uint8_t day    = bcdToBin(b[4] & 0x3F);
  const uint8_t month  = bcdToBin(b[5] & 0x1F);

  const bool valid = (flag & RX8130_FLAG_VLF) == 0 && hour < 24 && minute < 60 &&
                     month >= 1 && month <= 12 && day >= 1 && day <= 31 && wbits != 0;
  g_rtc_ok = valid;
  if (!valid) return;

  const int wday0 = __builtin_ctz(wbits);       // 0 = domingo ... 6 = sabado
  g_rtc_hhmm = static_cast<uint16_t>(hour * 100 + minute);
  g_rtc_wday = static_cast<uint16_t>(wday0 == 0 ? 7 : wday0);
}

// Dias desde 1970-01-01 -> anio/mes/dia (algoritmo civil_from_days de H. Hinnant)
void civilFromDays(int32_t z, int32_t &y, uint32_t &m, uint32_t &d) {
  z += 719468;
  const int32_t era = (z >= 0 ? z : z - 146096) / 146097;
  const uint32_t doe = static_cast<uint32_t>(z - era * 146097);
  const uint32_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  y = static_cast<int32_t>(yoe) + era * 400;
  const uint32_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
  const uint32_t mp = (5 * doy + 2) / 153;
  d = doy - (153 * mp + 2) / 5 + 1;
  m = mp < 10 ? mp + 3 : mp - 9;
  if (m <= 2) y += 1;
}

// %QW0 (alta) + %QW1 (baja) = segundos desde 2000-01-01 00:00:00 en hora local.
// Al recibir un valor distinto de 0 se graba el RTC y los dos registros vuelven a 0.
void applyRtcSet() {
  if (int_output[0] == nullptr || int_output[1] == nullptr) return;
  const uint32_t value = (static_cast<uint32_t>(*int_output[0]) << 16) | *int_output[1];
  if (value == 0) return;

  const uint32_t days = value / 86400UL;
  const uint32_t rem  = value % 86400UL;
  int32_t year = 0;
  uint32_t month = 0, day = 0;
  civilFromDays(static_cast<int32_t>(days) + 10957, year, month, day);  // 10957 dias de 1970 a 2000
  const uint8_t wday0 = static_cast<uint8_t>((6 + days) % 7);           // 2000-01-01 fue sabado

  if (year >= 2000 && year <= 2099) {
    Wire.beginTransmission(RX8130_ADDR);
    Wire.write(RX8130_REG_SEC);
    Wire.write(binToBcd(static_cast<uint8_t>(rem % 60)));
    Wire.write(binToBcd(static_cast<uint8_t>((rem % 3600) / 60)));
    Wire.write(binToBcd(static_cast<uint8_t>(rem / 3600)));
    Wire.write(static_cast<uint8_t>(1U << wday0));
    Wire.write(binToBcd(static_cast<uint8_t>(day)));
    Wire.write(binToBcd(static_cast<uint8_t>(month)));
    Wire.write(binToBcd(static_cast<uint8_t>(year - 2000)));
    if (Wire.endTransmission(true) == 0) {
      uint8_t flag = 0;
      if (i2cReadReg(RX8130_ADDR, RX8130_REG_FLAG, flag)) {
        i2cWriteReg(RX8130_ADDR, RX8130_REG_FLAG, static_cast<uint8_t>(flag & ~RX8130_FLAG_VLF));
      }
    } else {
      Serial.println("[HAL:StamPLC] Fallo de escritura I2C en el RTC");
    }
  } else {
    Serial.println("[HAL:StamPLC] Hora fuera de rango (2000-2099): no se graba el RTC");
  }

  *int_output[0] = 0;
  *int_output[1] = 0;
  g_sensors_read_once = false;  // releer el RTC en el siguiente ciclo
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
  readRtc();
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
  // --- RTC: %IX1.3 hora valida, %IW3 HHMM, %IW4 dia de la semana (1 = lunes ... 7 = domingo) ---
  if (bool_input[1][3] != nullptr) *bool_input[1][3] = g_rtc_ok ? 1 : 0;
  if (int_input[3] != nullptr) *int_input[3] = g_rtc_hhmm;
  if (int_input[4] != nullptr) *int_input[4] = g_rtc_wday;
}

void updateOutputBuffers() {
  updateRelays();
  updateLed();
  applyRtcSet();
}