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

// G3 = RST compartido del AW9523B y del PI4IOE5V6408 (activo en bajo)
#ifndef STAMPLC_IOEXP_RST
#define STAMPLC_IOEXP_RST 3
#endif

namespace {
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

bool g_aw9523_ok = false;
uint8_t g_out_p0_cache = 0x00;

bool awWriteReg(uint8_t reg, uint8_t val) {
  Wire.beginTransmission(STAMPLC_AW9523_ADDR);
  Wire.write(reg);
  Wire.write(val);
  return Wire.endTransmission(true) == 0;
}

bool awReadReg(uint8_t reg, uint8_t &out) {
  Wire.beginTransmission(STAMPLC_AW9523_ADDR);
  Wire.write(reg);
  if (Wire.endTransmission(false) != 0) return false;
  if (Wire.requestFrom(static_cast<int>(STAMPLC_AW9523_ADDR), 1) != 1) return false;
  out = static_cast<uint8_t>(Wire.read());
  return true;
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
  delay(10);

  Wire.begin(STAMPLC_I2C_SDA, STAMPLC_I2C_SCL);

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
}

uint8_t set_hardware_pwm(uint8_t, float, float) {
  return 0;
}

void updateInputBuffers() {
  if (!g_aw9523_ok) return;

  uint8_t raw_p0 = 0;
  uint8_t raw_p1 = 0;
  if (!awReadReg(REG_INPUT_P0, raw_p0) || !awReadReg(REG_INPUT_P1, raw_p1)) {
    g_aw9523_ok = false;
    Serial.println("[HAL:StamPLC] Fallo de lectura I2C en entradas");
    return;
  }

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

void updateOutputBuffers() {
  uint8_t next_p0 = 0x00;
  for (int relay = 0; relay < 4; ++relay) {
    if (bool_output[0][relay] != nullptr && *bool_output[0][relay]) {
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