// SPDX-License-Identifier: GPL-3.0-only
#include <stdint.h>
#include <Wire.h>
#include <WiFi.h>
#include <time.h>
#include <esp_sntp.h>
#include <sys/time.h>
#include <OneWire.h>
#include <DallasTemperature.h>
#include <M5GFX.h>
#include <lgfx/v1/panel/Panel_ST7789.hpp>
#include "Arduino.h"
#include "defines.h"

// Options in the StamPLC define list in hals.json, with 0 or 1 (all come at 0):
// "STAMPLC_NO_WEB 1" removes the web page, "STAMPLC_CYCLE_STATS 1" turns the PLC scan
// measure on, etc. Written without a number, as before, an option counts as 1.
#if defined(STAMPLC_NO_TOF) && ((STAMPLC_NO_TOF + 0) || (0 - STAMPLC_NO_TOF - 1 == 1))
#define STAMPLC_OPT_NO_TOF
#endif
#if defined(STAMPLC_NO_ENV3) && ((STAMPLC_NO_ENV3 + 0) || (0 - STAMPLC_NO_ENV3 - 1 == 1))
#define STAMPLC_OPT_NO_ENV3
#endif
#if defined(STAMPLC_NO_OTA) && ((STAMPLC_NO_OTA + 0) || (0 - STAMPLC_NO_OTA - 1 == 1))
#define STAMPLC_OPT_NO_OTA
#endif
#if defined(STAMPLC_NO_WEB) && ((STAMPLC_NO_WEB + 0) || (0 - STAMPLC_NO_WEB - 1 == 1))
#define STAMPLC_OPT_NO_WEB
#endif
#if defined(STAMPLC_NO_DISPLAY) && ((STAMPLC_NO_DISPLAY + 0) || (0 - STAMPLC_NO_DISPLAY - 1 == 1))
#define STAMPLC_OPT_NO_DISPLAY
#endif
#if defined(STAMPLC_CYCLE_STATS) && ((STAMPLC_CYCLE_STATS + 0) || (0 - STAMPLC_CYCLE_STATS - 1 == 1))
#define STAMPLC_OPT_CYCLE_STATS
#endif

// Unit ToF (VL53L0X) on PORT.A: detected by itself at start-up and every few seconds.
// "STAMPLC_NO_TOF 1" in hals.json leaves it out of the firmware.
#if !defined(STAMPLC_OPT_NO_TOF)
#define STAMPLC_TOF
#include <VL53L0X.h>  // Pololu library
#endif

// Unit ENV-III (SHT30 + QMP6988) on PORT.A: temperature, humidity and pressure; detected by itself.
// "STAMPLC_NO_ENV3 1" in hals.json leaves it out of the firmware.
#if !defined(STAMPLC_OPT_NO_ENV3)
#define STAMPLC_ENV3
#endif
#if defined(STAMPLC_TOF) || defined(STAMPLC_ENV3)
#define STAMPLC_PORTA  // there is some sensor to look for on PORT.A
#endif
// W5500 on the StamPLC-Bus. With MBETH_ESP_SPI (hals.json) it is driven by the ESP32 driver
// (ETH, lwIP on core 0), started by the runtime: Ethernet project, or Wi-Fi project with
// automatic Ethernet (MBTCP_WIFI_ETH_AUTO: with a cable at start-up, Ethernet is used). The
// web page, the upload and the time work the same on both networks.
#if defined(MBETH_ESP_SPI) && \
    (defined(MBTCP_ETHERNET) || (defined(MBTCP_WIFI) && defined(MBTCP_WIFI_ETH_AUTO)))
#define STAMPLC_ETH_IDF
#include <SPI.h>
#include <ETH.h>
#include <driver/gpio.h>
#endif
// Without MBETH_ESP_SPI the W5500 has no driver in this HAL
#if !defined(STAMPLC_ETH_IDF) && \
    (defined(MBTCP_ETHERNET) || (defined(MBTCP_WIFI) && defined(MBTCP_WIFI_ETH_AUTO)))
#error "StamPLC: Ethernet needs MBETH_ESP_SPI and its pins in the board's define list (hals.json)"
#endif
#if !defined(MBTCP_ETHERNET) && defined(MBTCP_WIFI) && defined(MBTCP_WIFI_ETH_AUTO)
extern bool mbtcp_on_ethernet;  // modbus_tcp.cpp: the start-up chose Ethernet
#endif

// Network in use: fixed Ethernet, or Ethernet chosen at start-up in automatic mode
inline bool netIsEthernet() {
#if defined(MBTCP_ETHERNET)
  return true;
#elif defined(MBTCP_WIFI) && defined(MBTCP_WIFI_ETH_AUTO)
  return mbtcp_on_ethernet;
#else
  return false;
#endif
}

// The network in use has an IP (to start listening or to ask for the time)
inline bool netUp() {
#if defined(STAMPLC_ETH_IDF)
  if (netIsEthernet()) return ETH.linkUp() && ETH.localIP() != IPAddress(0, 0, 0, 0);
#endif
  return WiFi.status() == WL_CONNECTED;
}

extern "C" {
#include "openplc.h"
}

// OTA: upload the firmware over the network with tools/stamplc/upload_ota.py. Only in STOP.
// Served by its own task on core 0, over Wi-Fi or Ethernet.
// "STAMPLC_NO_OTA 1" in hals.json leaves it out of the firmware.
// Wi-Fi project: the Wi-Fi password. Ethernet-only project: the upload password
// (upload_password in the project network, passed by the editor as MBTCP_UPLOAD_PWD).
#if !defined(STAMPLC_OPT_NO_OTA) && ((defined(MBTCP_WIFI) && defined(MBTCP_PWD)) || \
                                 (defined(MBTCP_ETHERNET) && defined(MBTCP_UPLOAD_PWD)))
#define STAMPLC_OTA
#if defined(MBTCP_WIFI)
#define STAMPLC_OTA_PWD MBTCP_PWD
#else
#define STAMPLC_OTA_PWD MBTCP_UPLOAD_PWD
#endif
#include <Update.h>
#include <esp_random.h>
#include <esp_mac.h>
#endif
// Status web page at http://IP/, over Wi-Fi or over Ethernet with ETH; with OTA, also
// RUN/STOP, time and upload with password. The saved network, the own Wi-Fi and the network
// scan, only with Wi-Fi (STAMPLC_WEB_WIFI). "STAMPLC_NO_WEB 1" removes it.
#if (defined(MBTCP_WIFI) || defined(STAMPLC_ETH_IDF)) && !defined(STAMPLC_OPT_NO_WEB)
#define STAMPLC_WEB
#endif
#if defined(STAMPLC_WEB) && defined(MBTCP_WIFI)
#define STAMPLC_WEB_WIFI
#endif
#if defined(STAMPLC_WEB)
extern "C" uint8_t runtime_request_plc_state(uint8_t desired_state);  // RUN/STOP from the web page
#include <Preferences.h>  // Wi-Fi network saved from the web page (NVS)
#endif
#if defined(STAMPLC_OTA)
volatile int8_t g_ota_pct = -1;      // -1 no upload; 0..100 during the upload
#endif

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

// G3 = RST shared by the AW9523B and the PI4IOE5V6408 (active low)
#ifndef STAMPLC_IOEXP_RST
#define STAMPLC_IOEXP_RST 3
#endif

// GPIO38 = power switch of the RGB LED (Stamp-S3A), active high
#ifndef STAMPLC_RGB_PWR
#define STAMPLC_RGB_PWR 38
#endif

// RTC time zone (POSIX TZ format) and NTP servers. hals.json sets the zone.
#ifndef STAMPLC_TZ
#define STAMPLC_TZ "UTC0"
#endif

#ifndef STAMPLC_NTP_SERVER1
#define STAMPLC_NTP_SERVER1 "pool.ntp.org"
#endif

#ifndef STAMPLC_NTP_SERVER2
#define STAMPLC_NTP_SERVER2 "time.google.com"
#endif

// DS18B20 probe on PORT.C: data G5. By default no pin powers it: it is powered by a
// 3.3 V regulator from the PORT.C 5 V (common ground). With
// STAMPLC_1WIRE_PWR_PIN 4 (hals.json define list) G4 goes to 3.3 V to power it.
#ifndef STAMPLC_1WIRE_PIN
#define STAMPLC_1WIRE_PIN 5
#endif

#ifndef STAMPLC_1WIRE_PWR_PIN
#define STAMPLC_1WIRE_PWR_PIN -1
#endif

// --- Rows of the optional sensors ---
// The editor gives the addresses by position and passes the pin numbers of the rows, in the
// same order, in PINMASK_DIN and PINMASK_AIN (defines.h). The pin number identifies the
// sensor: its row is looked up and its position is the address (row 6 is %IW6; row 14, %IX1.6).
// So, if a row is deleted and the others move up, each value follows its own row.
// The list is read as text so that a row with a blank pin does not break the build.
#define STAMPLC_LIST_TEXT_(...) #__VA_ARGS__
#define STAMPLC_LIST_TEXT(...) STAMPLC_LIST_TEXT_(__VA_ARGS__)

namespace {

// Position (from 0) of the pin in the list, or -1 if it is not there. Computed at build time.
constexpr int stamplcPinRow(const char *list, int pin) {
  int row = 0;
  int value = -1;
  bool number = true;
  for (;; ++list) {
    const char c = *list;
    if (c == ',' || c == '\0') {
      if (number && value == pin) return row;
      if (c == '\0') return -1;
      ++row;
      value = -1;
      number = true;
    } else if (c >= '0' && c <= '9') {
      value = (value < 0 ? 0 : value) * 10 + (c - '0');
    } else if (c != ' ') {
      number = false;
    }
  }
}

constexpr int ROW_DS_OK     = stamplcPinRow(STAMPLC_LIST_TEXT(PINMASK_DIN), 26);
constexpr int ROW_TOF_OK    = stamplcPinRow(STAMPLC_LIST_TEXT(PINMASK_DIN), 27);
constexpr int ROW_ENV_OK    = stamplcPinRow(STAMPLC_LIST_TEXT(PINMASK_DIN), 28);
constexpr int ROW_DS_TEMP   = stamplcPinRow(STAMPLC_LIST_TEXT(PINMASK_AIN), 36);
constexpr int ROW_TOF_MM    = stamplcPinRow(STAMPLC_LIST_TEXT(PINMASK_AIN), 37);
constexpr int ROW_ENV_TEMP  = stamplcPinRow(STAMPLC_LIST_TEXT(PINMASK_AIN), 38);
constexpr int ROW_ENV_HUM   = stamplcPinRow(STAMPLC_LIST_TEXT(PINMASK_AIN), 39);
constexpr int ROW_ENV_PRES  = stamplcPinRow(STAMPLC_LIST_TEXT(PINMASK_AIN), 43);

// The basic rows (inputs, buttons, RTC, NTP, board measures) go by fixed position,
// so they must all be there, before the optional ones. If an optional one sits among
// them (because a basic one was deleted), values would overlap: the build stops.
constexpr int STAMPLC_BASIC_DIN_ROWS = 14;  // pins 0..7 and 20..25 -> %IX0.0 .. %IX1.5
constexpr int STAMPLC_BASIC_AIN_ROWS = 6;   // pins 30..35 -> %IW0 .. %IW5
constexpr bool stamplcRowOk(int row, int basic) { return row < 0 || row >= basic; }
static_assert(stamplcRowOk(ROW_DS_OK, STAMPLC_BASIC_DIN_ROWS) &&
              stamplcRowOk(ROW_TOF_OK, STAMPLC_BASIC_DIN_ROWS) &&
              stamplcRowOk(ROW_ENV_OK, STAMPLC_BASIC_DIN_ROWS),
              "StamPLC pin mapping: basic Digital Input rows are missing (pins 0..7 and 20..25) "
              "or an optional row (26, 27, 28) comes before them");
static_assert(stamplcRowOk(ROW_DS_TEMP, STAMPLC_BASIC_AIN_ROWS) &&
              stamplcRowOk(ROW_TOF_MM, STAMPLC_BASIC_AIN_ROWS) &&
              stamplcRowOk(ROW_ENV_TEMP, STAMPLC_BASIC_AIN_ROWS) &&
              stamplcRowOk(ROW_ENV_HUM, STAMPLC_BASIC_AIN_ROWS) &&
              stamplcRowOk(ROW_ENV_PRES, STAMPLC_BASIC_AIN_ROWS),
              "StamPLC pin mapping: basic Analog Input rows are missing (pins 30..35) "
              "or an optional row (36, 37, 38, 39, 43) comes before them");
// --- AW9523B (optocoupled inputs and relays) ---
constexpr uint8_t REG_INPUT_P0    = 0x00;
constexpr uint8_t REG_INPUT_P1    = 0x01;
constexpr uint8_t REG_OUTPUT_P0   = 0x02;
constexpr uint8_t REG_CONFIG_P0   = 0x04;
constexpr uint8_t REG_CONFIG_P1   = 0x05;
constexpr uint8_t REG_GCR         = 0x11;
constexpr uint8_t REG_LEDMODE_P0  = 0x12;
constexpr uint8_t REG_LEDMODE_P1  = 0x13;

// P0_0..P0_3 drive the 4 relays of the StamPLC (0 = output)
constexpr uint8_t RELAY_MASK_P0   = 0x0F;
constexpr uint8_t GCR_P0_PUSHPULL = 0x10;

// --- PI4IOE5V6408 (buttons, RGB LED, backlight) ---
constexpr uint8_t PI_REG_IO_DIR   = 0x03;  // 1 = output
constexpr uint8_t PI_REG_OUTPUT   = 0x05;
constexpr uint8_t PI_REG_HIGH_Z   = 0x07;  // 1 = high impedance
constexpr uint8_t PI_REG_PULL_EN  = 0x0B;  // 1 = pull enabled
constexpr uint8_t PI_REG_PULL_SEL = 0x0D;  // 1 = pull-up
constexpr uint8_t PI_REG_INPUT    = 0x0F;

// Buttons: P2 = A, P1 = B, P0 = C (active low, no external pull-up)
constexpr uint8_t BUTTON_MASK     = 0x07;

// RGB LED: P6 = red, P5 = green, P4 = blue (active low: 0 = on)
constexpr uint8_t LED_R_BIT       = 6;
constexpr uint8_t LED_G_BIT       = 5;
constexpr uint8_t LED_B_BIT       = 4;
constexpr uint8_t LED_MASK        = 0x70;

bool g_aw9523_ok = false;
bool g_pi4ioe_ok = false;
uint8_t g_out_p0_cache = 0x00;
uint8_t g_pi_out_cache = 0x00;  // copy of the PI4IOE5V6408 output register
constexpr uint8_t LCD_BL_MASK  = 0x80;  // P7: display backlight, active low
volatile bool g_display_off = false;    // %QX0.7 = 1: display off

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

// Sets bits in a PI4IOE5V6408 register without touching the others
bool piSetBits(uint8_t reg, uint8_t mask) {
  uint8_t val = 0;
  if (!i2cReadReg(STAMPLC_PI4IOE_ADDR, reg, val)) return false;
  return i2cWriteReg(STAMPLC_PI4IOE_ADDR, reg, static_cast<uint8_t>(val | mask));
}

// Clears bits in a PI4IOE5V6408 register without touching the others
bool piClearBits(uint8_t reg, uint8_t mask) {
  uint8_t val = 0;
  if (!i2cReadReg(STAMPLC_PI4IOE_ADDR, reg, val)) return false;
  return i2cWriteReg(STAMPLC_PI4IOE_ADDR, reg, static_cast<uint8_t>(val & ~mask));
}

// --- Access to the I/O tables ---
// The editor sizes the tables for the project (MAX_* in defines.h): an address without a
// pin-mapping row may have no slot, and a table may be 0 long. Always use these
// functions, never bool_input[][], int_input[], bool_output[][] or int_output[] directly.
void setInputBit(unsigned byte_idx, unsigned bit_idx, bool value) {
  if (byte_idx >= MAX_DIGITAL_INPUT / 8 || bit_idx >= 8) return;
  IEC_BOOL *slot = bool_input[byte_idx][bit_idx];
  if (slot != nullptr) *slot = value ? 1 : 0;
}

void setInputWord(unsigned idx, IEC_UINT value) {
  if (idx >= MAX_ANALOG_INPUT) return;
  IEC_UINT *slot = int_input[idx];
  if (slot != nullptr) *slot = value;
}

// The same by row (ROW_*); -1 = that row is not in the pin mapping: does nothing
void setInputBitRow(int row, bool value) {
  if (row >= 0) setInputBit(row / 8, row % 8, value);
}

void setInputWordRow(int row, IEC_UINT value) {
  if (row >= 0) setInputWord(row, value);
}

// %QW slot, or nullptr if it does not exist
IEC_UINT *outputWord(unsigned idx) {
  if (idx >= MAX_ANALOG_OUTPUT) return nullptr;
  return int_output[idx];
}

// %QX output; false if it does not exist
bool plcOutput(unsigned byte_idx, unsigned bit_idx) {
  if (byte_idx >= MAX_DIGITAL_OUTPUT / 8 || bit_idx >= 8) return false;
  const IEC_BOOL *slot = bool_output[byte_idx][bit_idx];
  return slot != nullptr && *slot;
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
    Serial.println("[HAL:StamPLC] I2C write failed on REG_OUTPUT_P0");
  }
}

void updateLed() {
  if (!g_pi4ioe_ok) return;

  // Start with all colours off (bits at 1) and clear the ones that are on
  uint8_t next = static_cast<uint8_t>(g_pi_out_cache | LED_MASK);
  if (plcOutput(0, 4)) next &= static_cast<uint8_t>(~(1U << LED_R_BIT));  // %QX0.4 red
  if (plcOutput(0, 5)) next &= static_cast<uint8_t>(~(1U << LED_G_BIT));  // %QX0.5 green
  if (plcOutput(0, 6)) next &= static_cast<uint8_t>(~(1U << LED_B_BIT));  // %QX0.6 blue
  // %QX0.7 = 1 switches the display off (P7 at 1 = backlight off)
  const bool display_off = plcOutput(0, 7);
  g_display_off = display_off;
  if (display_off) {
    next |= LCD_BL_MASK;
  } else {
    next &= static_cast<uint8_t>(~LCD_BL_MASK);
  }

  if (next == g_pi_out_cache) return;
  if (i2cWriteReg(STAMPLC_PI4IOE_ADDR, PI_REG_OUTPUT, next)) {
    g_pi_out_cache = next;
  } else {
    g_pi4ioe_ok = false;
    Serial.println("[HAL:StamPLC] I2C write failed on the RGB LED");
  }
}
// --- Sensors: LM75B (board temperature) and INA226 (voltage/current) ---
constexpr uint8_t LM75_ADDR        = 0x48;
constexpr uint8_t LM75_REG_TEMP    = 0x00;  // 11 bits in two's complement, 0.125 C
constexpr uint8_t INA226_ADDR      = 0x40;
constexpr uint8_t INA_REG_SHUNT    = 0x01;  // 2.5 uV/LSB -> with a 10 mOhm shunt = 0.25 mA/LSB
constexpr uint8_t INA_REG_BUS      = 0x02;  // 1.25 mV/LSB (SYS_VIN)
constexpr uint32_t SENSOR_PERIOD_MS = 500;  // no need to read them every scan

bool g_sensors_read_once = false;
uint32_t g_last_sensor_ms = 0;
int16_t g_temp_dc = 0;   // tenths of a degree C
uint16_t g_vin_mv = 0;   // mV
int16_t g_cur_ma = 0;    // mA, output of the IO connector (getIoSocketOutputCurrent in M5StamPLC)
volatile int16_t g_wifi_rssi = 0;  // dBm of the Wi-Fi signal; 0 = not connected
#if defined(STAMPLC_WEB_WIFI) && defined(STAMPLC_OTA)
volatile bool g_ap_active = false;  // own configuration Wi-Fi on (192.168.4.1)
char g_ap_name[24] = "";            // "StamPLC-XXXX"
#endif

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

// --- RTC RX8130CE (0x32): reading (%IX1.3, %IW3, %IW4) and setting (%QW0-%QW1) ---
constexpr uint8_t RX8130_ADDR      = 0x32;
constexpr uint8_t RX8130_REG_SEC   = 0x10;  // 0x10..0x16: sec, min, hour, weekday, day, month, year (BCD)
constexpr uint8_t RX8130_REG_FLAG  = 0x1D;
constexpr uint8_t RX8130_FLAG_VLF  = 0x02;  // 1 = time lost (low voltage); cleared when the time is written
constexpr uint8_t RX8130_FLAG_VBLF = 0x80;  // 1 = backup battery low (VBAT < 2.4 V), only with VDD
constexpr uint8_t RX8130_REG_CTRL1 = 0x1F;
constexpr uint8_t RX8130_CTRL1_CHGEN = 0x20;  // charging of the backup cell
constexpr uint8_t RX8130_CTRL1_INIEN = 0x10;  // switch-over to the backup cell

bool g_rtc_ok = false;       // %IX1.3
bool g_rtc_bat_low = false;  // %IX1.4: backup battery low (VBLF)
uint16_t g_rtc_hhmm = 0;     // %IW3: hour*100 + minute
uint16_t g_rtc_wday = 0;     // %IW4: 1 = Monday ... 7 = Sunday

uint8_t bcdToBin(uint8_t v) { return static_cast<uint8_t>((v >> 4) * 10 + (v & 0x0F)); }
uint8_t binToBcd(uint8_t v) { return static_cast<uint8_t>(((v / 10) << 4) | (v % 10)); }

// Like the official library (M5Unified, RX8130_Class::begin): INIEN always and CHGEN because
// the StamPLC has a rechargeable backup cell through 1 kOhm. The other bits are left
// alone. VBLF is cleared so the chip evaluates it again at this start-up.
void rtcInit() {
  uint8_t ctrl1 = 0;
  if (!i2cReadReg(RX8130_ADDR, RX8130_REG_CTRL1, ctrl1)) {
    Serial.println("[HAL:StamPLC] RTC RX8130CE does not answer at 0x32");
    return;
  }
  const uint8_t want = static_cast<uint8_t>(ctrl1 | RX8130_CTRL1_INIEN | RX8130_CTRL1_CHGEN);
  if (want != ctrl1) i2cWriteReg(RX8130_ADDR, RX8130_REG_CTRL1, want);

  uint8_t flag = 0;
  if (i2cReadReg(RX8130_ADDR, RX8130_REG_FLAG, flag) && (flag & RX8130_FLAG_VBLF)) {
    // Writing 0 clears the flag; writing 1 in the others has no effect
    i2cWriteReg(RX8130_ADDR, RX8130_REG_FLAG, static_cast<uint8_t>(flag & ~RX8130_FLAG_VBLF));
  }
}

void readRtc() {
  uint8_t flag = 0;
  if (!i2cReadReg(RX8130_ADDR, RX8130_REG_FLAG, flag)) {
    g_rtc_ok = false;
    return;
  }
  g_rtc_bat_low = (flag & RX8130_FLAG_VBLF) != 0;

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
  const uint8_t wbits  = b[3] & 0x7F;           // one bit per day: bit 0 = Sunday
  const uint8_t day    = bcdToBin(b[4] & 0x3F);
  const uint8_t month  = bcdToBin(b[5] & 0x1F);

  const bool valid = (flag & RX8130_FLAG_VLF) == 0 && hour < 24 && minute < 60 &&
                     month >= 1 && month <= 12 && day >= 1 && day <= 31 && wbits != 0;
  g_rtc_ok = valid;
  if (!valid) return;

  const int wday0 = __builtin_ctz(wbits);       // 0 = Sunday ... 6 = Saturday
  g_rtc_hhmm = static_cast<uint16_t>(hour * 100 + minute);
  g_rtc_wday = static_cast<uint16_t>(wday0 == 0 ? 7 : wday0);
}

// Days since 1970-01-01 -> year/month/day (civil_from_days algorithm by H. Hinnant)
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

// Writes local date and time to the RTC and clears VLF. wday0: 0 = Sunday ... 6 = Saturday.
bool rtcWrite(int32_t year, uint32_t month, uint32_t day, uint8_t wday0,
              uint32_t hour, uint32_t minute, uint32_t second) {
  if (year < 2000 || year > 2099) {
    Serial.println("[HAL:StamPLC] Time out of range (2000-2099): RTC not written");
    return false;
  }
  Wire.beginTransmission(RX8130_ADDR);
  Wire.write(RX8130_REG_SEC);
  Wire.write(binToBcd(static_cast<uint8_t>(second)));
  Wire.write(binToBcd(static_cast<uint8_t>(minute)));
  Wire.write(binToBcd(static_cast<uint8_t>(hour)));
  Wire.write(static_cast<uint8_t>(1U << wday0));
  Wire.write(binToBcd(static_cast<uint8_t>(day)));
  Wire.write(binToBcd(static_cast<uint8_t>(month)));
  Wire.write(binToBcd(static_cast<uint8_t>(year - 2000)));
  if (Wire.endTransmission(true) != 0) {
    Serial.println("[HAL:StamPLC] I2C write failed on the RTC");
    return false;
  }
  uint8_t flag = 0;
  if (i2cReadReg(RX8130_ADDR, RX8130_REG_FLAG, flag)) {
    i2cWriteReg(RX8130_ADDR, RX8130_REG_FLAG, static_cast<uint8_t>(flag & ~RX8130_FLAG_VLF));
  }
  return true;
}

// %QW0 (high) + %QW1 (low) = seconds since 2000-01-01 00:00:00 in local time.
// When a value other than 0 arrives the RTC is written and both registers go back to 0.
void applyRtcSet() {
  IEC_UINT *const high = outputWord(0);
  IEC_UINT *const low = outputWord(1);
  if (high == nullptr || low == nullptr) return;
  const uint32_t value = (static_cast<uint32_t>(*high) << 16) | *low;
  if (value == 0) return;

  const uint32_t days = value / 86400UL;
  const uint32_t rem  = value % 86400UL;
  int32_t year = 0;
  uint32_t month = 0, day = 0;
  civilFromDays(static_cast<int32_t>(days) + 10957, year, month, day);  // 10957 days from 1970 to 2000
  const uint8_t wday0 = static_cast<uint8_t>((6 + days) % 7);           // 2000-01-01 was a Saturday

  rtcWrite(year, month, day, wday0, rem / 3600, (rem % 3600) / 60, rem % 60);

  *high = 0;
  *low = 0;
  g_sensors_read_once = false;  // read the RTC again on the next scan
}

// --- Time over NTP, written to the RTC in local time (STAMPLC_TZ) ---
// Servers, in this order and on both networks: the gateway (the router; many serve the
// time and no DNS is needed), STAMPLC_NTP_SERVER1 and STAMPLC_NTP_SERVER2. Asked when
// connecting and then every hour with the ESP32 SNTP client; the notice comes from the
// network task and the I2C write is done here, in the PLC task.
constexpr uint32_t NTP_VALID_MS = 3UL * 3600UL * 1000UL;  // %IX1.5: synchronised less than 3 h ago
volatile bool g_ntp_new = false;
bool g_ntp_started = false;
bool g_ntp_ever = false;
uint32_t g_ntp_last_ms = 0;
bool g_ntp_synced = false;  // %IX1.5
char g_ntp_gw[16] = "";     // gateway as text: SNTP keeps the pointer

void ntpOnSync(struct timeval *) { g_ntp_new = true; }


void ntpUpdate(uint32_t now) {
  if (!g_ntp_started && netUp()) {
    sntp_set_time_sync_notification_cb(ntpOnSync);
#if defined(STAMPLC_ETH_IDF)
    const IPAddress gw = netIsEthernet() ? ETH.gatewayIP() : WiFi.gatewayIP();
#else
    const IPAddress gw = WiFi.gatewayIP();
#endif
    if (gw != IPAddress(0, 0, 0, 0)) {
      strlcpy(g_ntp_gw, gw.toString().c_str(), sizeof(g_ntp_gw));
      configTzTime(STAMPLC_TZ, g_ntp_gw, STAMPLC_NTP_SERVER1, STAMPLC_NTP_SERVER2);
    } else {
      configTzTime(STAMPLC_TZ, STAMPLC_NTP_SERVER1, STAMPLC_NTP_SERVER2);
    }
    g_ntp_started = true;
  }
  if (g_ntp_new) {
    g_ntp_new = false;
    const time_t t = time(nullptr);
    struct tm lt;
    localtime_r(&t, &lt);
    if (rtcWrite(lt.tm_year + 1900, lt.tm_mon + 1, lt.tm_mday, static_cast<uint8_t>(lt.tm_wday),
                 lt.tm_hour, lt.tm_min, lt.tm_sec)) {
      g_ntp_ever = true;
      g_ntp_last_ms = now;
    }
  }
  g_ntp_synced = g_ntp_ever && (now - g_ntp_last_ms) < NTP_VALID_MS;
}

// --- DS18B20 probe (1-Wire) on PORT.C: temperature (0.1 C) and probe OK ---
// Only if the pin mapping has row 26 or 36; otherwise G5 is not touched. G4 is only driven
// if STAMPLC_1WIRE_PWR_PIN asks for it. A task of its own on core 0 finds and reads it: the
// 1-Wire is slow (finding it with the library takes 150 ms of waits if absent; each reading,
// about 10 ms) and must not lengthen the PLC scan, which only copies the last value. The
// conversion is requested and read on the next round (12 bits = 750 ms).
constexpr uint32_t DS_PERIOD_MS = 1000;
constexpr uint32_t DS_RETRY_MS  = 5000;  // no probe: look for it again
OneWire g_ow;
DallasTemperature g_ds(&g_ow);
// When false, the compiler drops the probe code
constexpr bool g_ds_enabled = ROW_DS_OK >= 0 || ROW_DS_TEMP >= 0;
volatile bool g_ds_present = false;
volatile bool g_ds_ok = false;          // %IX1.6
volatile int16_t g_ds_temp_dc = 0;      // %IW6: last good reading
DeviceAddress g_ds_addr;                // the one of the probe found (used only by dsTask)

// Looks for the probe: first a bus reset (1 ms) tells whether something is there; only then the library
static bool dsFind() {
  if (!g_ow.reset()) return false;
  g_ds.begin();
  if (!g_ds.getAddress(g_ds_addr, 0)) return false;
  g_ds.setResolution(g_ds_addr, 12);
  g_ds.setWaitForConversion(false);
  g_ds.requestTemperaturesByAddress(g_ds_addr);
  return true;
}

void dsTask(void *) {
  for (;;) {
    if (!g_ds_present) {
      g_ds_ok = false;
      if (!dsFind()) {
        vTaskDelay(pdMS_TO_TICKS(DS_RETRY_MS));
        continue;
      }
      g_ds_present = true;
      vTaskDelay(pdMS_TO_TICKS(DS_PERIOD_MS));  // first conversion
      continue;
    }
    const float t = g_ds.getTempC(g_ds_addr);  // straight to its address, no search
    if (t == DEVICE_DISCONNECTED_C) {
      g_ds_ok = false;
      g_ds_present = false;  // look for it again within 5 s
      vTaskDelay(pdMS_TO_TICKS(DS_RETRY_MS));
      continue;
    }
    g_ds_temp_dc = static_cast<int16_t>(lroundf(t * 10.0f));
    g_ds_ok = true;
    g_ds.requestTemperaturesByAddress(g_ds_addr);
    vTaskDelay(pdMS_TO_TICKS(DS_PERIOD_MS));
  }
}

void ds18b20Init() {
  if (!g_ds_enabled) return;
#if STAMPLC_1WIRE_PWR_PIN >= 0
  pinMode(STAMPLC_1WIRE_PWR_PIN, OUTPUT);
  digitalWrite(STAMPLC_1WIRE_PWR_PIN, HIGH);
  delay(5);
#endif
  g_ow.begin(STAMPLC_1WIRE_PIN);
  xTaskCreatePinnedToCore(dsTask, "stamplc_ds", 4096, nullptr, 1, nullptr, 0);
}

// --- Display selector: %QW2 (holding register 2) chooses the bottom line ---
// 0 = automatic (rotates through what is connected), 1 = board, 2 = DS18B20, 3 = ToF, 4 = ENV-III.
// In STOP the runtime sets the outputs to 0, so the display goes back to automatic.
enum : uint8_t { PAGE_AUTO = 0, PAGE_BOARD = 1, PAGE_DS = 2, PAGE_TOF = 3, PAGE_ENV = 4 };
constexpr uint32_t PAGE_ROTATE_MS = 4000;
volatile uint8_t g_disp_sel = PAGE_AUTO;

// --- PORT.A: own I2C bus (Wire1, SDA G2 yellow, SCL G1 white), separate from the internal one ---
#if defined(STAMPLC_PORTA)
constexpr int PORTA_SDA = 2;
constexpr int PORTA_SCL = 1;
constexpr uint32_t PORTA_SCAN_MS = 5000;   // look for each missing sensor every 5 s

bool portaProbe(uint8_t addr) {
  Wire1.beginTransmission(addr);
  return Wire1.endTransmission() == 0;
}
#endif

#if defined(STAMPLC_TOF)
constexpr uint8_t TOF_ADDR = 0x29;
constexpr uint32_t TOF_STALE_MS = 1000;    // no new measure in 1 s -> taken as lost
constexpr uint16_t TOF_NO_TARGET = 8190;   // 8190/8191: no object or out of range

VL53L0X g_tof;
volatile bool g_tof_present = false;  // sensor found and started
volatile bool g_tof_ok = false;       // %IX1.7: present and with a valid measure
volatile int16_t g_tof_mm = -1;       // %IW7: distance in mm, -1 without measure

void tofLost() {
  g_tof_present = false;
  g_tof_ok = false;
  g_tof_mm = -1;
}

// When running, the sensor measures by itself (~33 ms per measure) and here only the last result
// is read when it is ready, without waiting.
void tofPoll() {
  static uint32_t last_scan = 0;
  static uint32_t last_data = 0;
  static bool scanned = false;
  static uint8_t errors = 0;
  const uint32_t now = millis();
  if (!g_tof_present) {
    if (scanned && now - last_scan < PORTA_SCAN_MS) return;
    scanned = true;
    last_scan = now;
    if (!portaProbe(TOF_ADDR)) return;
    g_tof.setBus(&Wire1);
    g_tof.setTimeout(100);
    if (g_tof.init()) {
      g_tof.startContinuous();
      g_tof_present = true;
      errors = 0;
      last_data = millis();
    }
    return;
  }
  const uint8_t ready = g_tof.readReg(VL53L0X::RESULT_INTERRUPT_STATUS) & 0x07;
  if (g_tof.last_status != 0) {         // the sensor does not answer
    if (++errors >= 3) tofLost();
  } else if (ready) {
    errors = 0;
    const uint16_t mm = g_tof.readRangeContinuousMillimeters();  // data ready: no wait
    if (g_tof.timeoutOccurred() || g_tof.last_status != 0) {
      if (++errors >= 3) tofLost();
    } else {
      last_data = now;
      const bool valid = mm < TOF_NO_TARGET;
      g_tof_mm = valid ? static_cast<int16_t>(mm) : -1;
      g_tof_ok = valid;
    }
  } else if (now - last_data > TOF_STALE_MS) {
    tofLost();                           // restart it on the next search
  }
}
#endif

#if defined(STAMPLC_ENV3)
// --- Unit ENV-III: SHT30 (temperature and humidity) and QMP6988 (pressure) ---
// No library: M5Stack's waits 250 ms on every reading and pulls in four more. Here the
// measure is requested, the task goes on and it is read on a later round.
constexpr uint8_t SHT30_ADDR = 0x44;
constexpr uint8_t QMP6988_ADDR = 0x70;
constexpr uint8_t QMP6988_CHIP_ID = 0x5C;
constexpr uint32_t ENV_PERIOD_MS = 1000;   // one reading per second
constexpr uint32_t ENV_RETRY_MS = 200;     // after a failure, retry sooner
constexpr uint32_t ENV_MEASURE_MS = 20;    // the SHT30 takes at most about 15 ms
constexpr uint8_t ENV_MAX_ERRORS = 3;      // failures in a row -> taken as disconnected

volatile bool g_env_ok = false;        // %IX2.0: both chips answer, with valid readings
volatile int16_t g_env_temp_dc = 0;    // %IW8: 0.1 C   (the last good reading is kept)
volatile uint16_t g_env_hum_dp = 0;    // %IW9: 0.1 %
volatile uint16_t g_env_pres_dh = 0;   // %IW10: 0.1 hPa, absolute pressure

bool portaWrite(uint8_t addr, uint8_t first, uint8_t second) {
  Wire1.beginTransmission(addr);
  Wire1.write(first);
  Wire1.write(second);
  return Wire1.endTransmission() == 0;
}

bool portaReceive(uint8_t addr, uint8_t *buf, uint8_t len) {
  if (Wire1.requestFrom(addr, len) != len) return false;
  for (uint8_t i = 0; i < len; ++i) buf[i] = static_cast<uint8_t>(Wire1.read());
  return true;
}

bool portaReadRegs(uint8_t addr, uint8_t reg, uint8_t *buf, uint8_t len) {
  Wire1.beginTransmission(addr);
  Wire1.write(reg);
  if (Wire1.endTransmission() != 0) return false;
  return portaReceive(addr, buf, len);
}

// Sensirion CRC-8 (polynomial 0x31, start 0xFF) of the two bytes of a value
bool sht30CrcOk(const uint8_t *data) {
  uint8_t crc = 0xFF;
  for (int i = 0; i < 2; ++i) {
    crc ^= data[i];
    for (int b = 0; b < 8; ++b) {
      crc = static_cast<uint8_t>((crc & 0x80) ? (crc << 1) ^ 0x31 : crc << 1);
    }
  }
  return crc == data[2];
}

bool sht30Read(int16_t &temp_dc, uint16_t &hum_dp) {
  uint8_t raw[6];
  if (!portaReceive(SHT30_ADDR, raw, sizeof(raw))) return false;
  if (!sht30CrcOk(&raw[0]) || !sht30CrcOk(&raw[3])) return false;
  const uint32_t t = (static_cast<uint32_t>(raw[0]) << 8) | raw[1];
  const uint32_t h = (static_cast<uint32_t>(raw[3]) << 8) | raw[4];
  // T = -45 + 175 * t / 65535;  RH = 100 * h / 65535 (rounded to tenths)
  temp_dc = static_cast<int16_t>(static_cast<int32_t>((1750UL * t + 32767UL) / 65535UL) - 450);
  hum_dp = static_cast<uint16_t>((1000UL * h + 32767UL) / 65535UL);
  return true;
}

// QMP6988 compensation, adapted from M5Unit-ENV (https://github.com/m5stack/M5Unit-ENV):
//   MIT License. Copyright (c) 2021 M5Stack; Copyright (c) 2024 M5Stack Technology CO LTD
//   Permission is hereby granted, free of charge, to any person obtaining a copy of this
//   software and associated documentation files (the "Software"), to deal in the Software
//   without restriction, including without limitation the rights to use, copy, modify, merge,
//   publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons
//   to whom the Software is furnished to do so, subject to the following conditions: The above
//   copyright notice and this permission notice shall be included in all copies or substantial
//   portions of the Software. THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,
//   EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
//   FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR
//   COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN
//   ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE
//   SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
struct Qmp6988Cal {
  int64_t a0, a1, a2, b00, bt1, bt2, bp1, b11, bp2, b12, b21, bp3;
};
Qmp6988Cal g_qmp_cal;

int64_t qmpSigned16(const uint8_t *p) {
  return static_cast<int16_t>((static_cast<uint16_t>(p[0]) << 8) | p[1]);
}

// Signed 20-bit integer: two bytes and 4 loose bits
int64_t qmpSigned20(const uint8_t *p, uint8_t low4) {
  const int32_t v = (static_cast<int32_t>(p[0]) << 12) | (static_cast<int32_t>(p[1]) << 4) | low4;
  return (v & 0x80000) ? v - 0x100000 : v;
}

void qmp6988Calibration(const uint8_t *r, Qmp6988Cal &c) {
  c.b00 = qmpSigned20(&r[0], r[24] >> 4);
  c.bt1 = 2982LL * qmpSigned16(&r[2]) + 107370906LL;
  c.bt2 = 329854LL * qmpSigned16(&r[4]) + 108083093LL;
  c.bp1 = 19923LL * qmpSigned16(&r[6]) + 1133836764LL;
  c.b11 = 2406LL * qmpSigned16(&r[8]) + 118215883LL;
  c.bp2 = 3079LL * qmpSigned16(&r[10]) - 181579595LL;
  c.b12 = 6846LL * qmpSigned16(&r[12]) + 85590281LL;
  c.b21 = 13836LL * qmpSigned16(&r[14]) + 79333336LL;
  c.bp3 = 2915LL * qmpSigned16(&r[16]) + 157155561LL;
  c.a0 = qmpSigned20(&r[18], r[24] & 0x0F);
  c.a1 = 3608LL * qmpSigned16(&r[20]) - 1731677965LL;
  c.a2 = 16889LL * qmpSigned16(&r[22]) - 87619360LL;
}

// Pressure in 1/16 Pa from the raw values (2^23 already subtracted)
int32_t qmp6988Pressure16(const Qmp6988Cal &c, int64_t dp, int64_t dt) {
  int64_t w1 = c.a1 * dt;
  int64_t w2 = (c.a2 * dt) >> 14;
  w2 = (w2 * dt) >> 10;
  w2 = ((w1 + w2) / 32767) >> 19;
  const int64_t tx = static_cast<int16_t>((c.a0 + w2) >> 4);  // temperature in 1/256 C

  w1 = c.bt1 * tx + ((c.bp1 * dp) >> 5);
  int64_t w3 = (((c.bt2 * tx) >> 1) * tx) >> 8;
  w3 += (((c.b11 * tx) >> 4) * dp) >> 1;
  w3 += (((c.bp2 * dp) >> 13) * dp) >> 1;
  w1 += w3 >> 14;
  w3 = (((c.b12 * tx * tx) >> 22) * dp) >> 1;
  w3 += (((((c.b21 * tx) >> 6) * dp) >> 23) * dp) >> 1;
  w3 += ((((c.bp3 * dp) >> 12) * dp) >> 23) * dp;
  w1 += w3 >> 15;
  return static_cast<int32_t>(((w1 / 32767) >> 11) + c.b00);
}

bool qmp6988Begin() {
  uint8_t id = 0;
  if (!portaReadRegs(QMP6988_ADDR, 0xD1, &id, 1) || id != QMP6988_CHIP_ID) return false;
  portaWrite(QMP6988_ADDR, 0xE0, 0xE6);     // reset: it may not answer, that is normal
  vTaskDelay(pdMS_TO_TICKS(20));
  uint8_t raw[25];
  if (!portaReadRegs(QMP6988_ADDR, 0xD1, &id, 1) || id != QMP6988_CHIP_ID) return false;
  if (!portaReadRegs(QMP6988_ADDR, 0xA0, raw, sizeof(raw))) return false;
  qmp6988Calibration(raw, g_qmp_cal);
  return portaWrite(QMP6988_ADDR, 0xF1, 0x02) &&  // IIR filter, coefficient 4
         portaWrite(QMP6988_ADDR, 0xF5, 0xA0) &&  // one measure per second
         portaWrite(QMP6988_ADDR, 0xF4, 0x33);    // T x1, P x8, continuous measure
}

bool qmp6988Read(uint16_t &pres_dh) {
  uint8_t ctrl = 0;
  uint8_t raw[6];
  // If it is no longer in continuous measure, it has restarted (short disconnection): start it
  if (!portaReadRegs(QMP6988_ADDR, 0xF4, &ctrl, 1) || (ctrl & 0x03) != 0x03) return false;
  if (!portaReadRegs(QMP6988_ADDR, 0xF7, raw, sizeof(raw))) return false;
  const int32_t p = (static_cast<int32_t>(raw[0]) << 16) | (static_cast<int32_t>(raw[1]) << 8) | raw[2];
  const int32_t t = (static_cast<int32_t>(raw[3]) << 16) | (static_cast<int32_t>(raw[4]) << 8) | raw[5];
  if (p == 0 || t == 0) return false;
  const int32_t p16 = qmp6988Pressure16(g_qmp_cal, p - 8388608, t - 8388608);
  if (p16 < 30000 * 16 || p16 > 110000 * 16) return false;  // outside 300-1100 hPa
  pres_dh = static_cast<uint16_t>((p16 + 80) / 160);         // 1/16 Pa -> 0.1 hPa
  return true;
}

void envPoll() {
  static bool present = false;
  static bool scanned = false;
  static bool measuring = false;
  static uint8_t errors = 0;
  static uint32_t last_ms = 0;               // last search or start of measure
  static uint32_t wait_ms = 0;               // wait until the next measure
  const uint32_t now = millis();

  if (!present) {
    if (scanned && now - last_ms < PORTA_SCAN_MS) return;
    scanned = true;
    last_ms = now;
    // Both chips: 0x44 alone would be another Unit (ENV-II, ENV-IV...)
    if (!portaProbe(SHT30_ADDR) || !qmp6988Begin()) return;
    present = true;
    measuring = false;
    errors = 0;
    last_ms = millis();
    wait_ms = ENV_RETRY_MS;                  // time for the first pressure measure
    return;
  }

  bool failed = false;
  if (!measuring) {
    if (now - last_ms < wait_ms) return;
    last_ms = now;
    wait_ms = ENV_PERIOD_MS;
    measuring = portaWrite(SHT30_ADDR, 0x24, 0x00);  // one measure, high precision, without holding the bus
    failed = !measuring;
  } else {
    if (now - last_ms < ENV_MEASURE_MS) return;
    measuring = false;
    int16_t temp_dc = 0;
    uint16_t hum_dp = 0;
    uint16_t pres_dh = 0;
    if (sht30Read(temp_dc, hum_dp) && qmp6988Read(pres_dh)) {
      g_env_temp_dc = temp_dc;
      g_env_hum_dp = hum_dp;
      g_env_pres_dh = pres_dh;
      g_env_ok = true;
      errors = 0;
    } else {
      failed = true;
    }
  }
  if (!failed) return;
  wait_ms = ENV_RETRY_MS;
  if (++errors >= ENV_MAX_ERRORS) {
    present = false;                         // look for it again within 5 s
    last_ms = now;
    g_env_ok = false;
  }
}
#endif

#if defined(STAMPLC_PORTA)
// Own task on core 0: detecting and starting the sensors (hundreds of ms for the
// ToF) does not touch the PLC scan.
void portaTask(void *) {
  Wire1.begin(PORTA_SDA, PORTA_SCL, 400000);
  for (;;) {
#if defined(STAMPLC_TOF)
    tofPoll();
#endif
#if defined(STAMPLC_ENV3)
    envPoll();
#endif
    vTaskDelay(pdMS_TO_TICKS(10));
  }
}

void portaStartTask() {
  xTaskCreatePinnedToCore(portaTask, "stamplc_porta", 6144, nullptr, 1, nullptr, 0);
}
#endif

void readSensors() {
  const uint32_t now = millis();
  if (g_sensors_read_once && (now - g_last_sensor_ms) < SENSOR_PERIOD_MS) return;
  g_sensors_read_once = true;
  g_last_sensor_ms = now;

  uint16_t raw = 0;
  if (i2cReadWord(LM75_ADDR, LM75_REG_TEMP, raw)) {
    const int16_t t11 = static_cast<int16_t>(raw) >> 5;     // steps of 0.125 C
    g_temp_dc = static_cast<int16_t>((t11 * 5) / 4);        // -> tenths of a degree C
  }
  if (i2cReadWord(INA226_ADDR, INA_REG_BUS, raw)) {
    g_vin_mv = static_cast<uint16_t>((static_cast<uint32_t>(raw) * 125U) / 100U);
  }
  if (i2cReadWord(INA226_ADDR, INA_REG_SHUNT, raw)) {
    g_cur_ma = static_cast<int16_t>(static_cast<int16_t>(raw) / 4);
  }
  g_wifi_rssi = (WiFi.status() == WL_CONNECTED) ? static_cast<int16_t>(WiFi.RSSI()) : 0;
  ntpUpdate(now);
  readRtc();
}

// --- ST7789V2 1.14" 135x240 display (M5GFX): status screen ---
// SPI: SCK G7, MOSI G8, DC G6, CS G12, RST G3 (shared with the expanders).
// The microSD shares the SPI bus (CS G10). Backlight: P7 of the PI4IOE5V6408, active low.
constexpr uint8_t BACKLIGHT_MASK      = 0x80;  // P7
constexpr int     SD_CS_PIN           = 10;
constexpr uint32_t DISPLAY_PERIOD_MS  = 500;
constexpr uint32_t DISPLAY_POLL_MS    = 50;   // check IN/OUT changes

constexpr uint16_t COL_BLACK  = 0x0000;
constexpr uint16_t COL_WHITE  = 0xFFFF;
constexpr uint16_t COL_GREY   = 0x7BEF;
constexpr uint16_t COL_HEADER = 0x10A2;
constexpr uint16_t COL_GREEN  = 0x07E0;
constexpr uint16_t COL_RED    = 0xF800;
constexpr uint16_t COL_ORANGE = 0xFD20;

volatile uint8_t g_in_bits = 0;  // IN1..IN8 (bit 0 = IN1), for the display
volatile uint8_t g_btn_bits = 0;  // buttons A, B, C (bit 0 = A), for the web page

class StamPlcDisplay : public lgfx::LGFX_Device {
  lgfx::Panel_ST7789 _panel;
  lgfx::Bus_SPI _bus;

 public:
  StamPlcDisplay() {
    {
      auto cfg = _bus.config();
      cfg.spi_host   = SPI2_HOST;
      cfg.spi_mode   = 0;
      cfg.freq_write = 40000000;
      cfg.freq_read  = 16000000;
      cfg.spi_3wire  = true;
      cfg.use_lock   = true;
      cfg.pin_sclk   = 7;
      cfg.pin_mosi   = 8;
      cfg.pin_miso   = 9;
      cfg.pin_dc     = 6;
      _bus.config(cfg);
      _panel.setBus(&_bus);
    }
    {
      auto cfg = _panel.config();
      cfg.pin_cs          = 12;
      cfg.pin_rst         = -1;  // G3 is reset by the HAL (shared with the expanders)
      cfg.pin_busy        = -1;
      cfg.panel_width     = 135;
      cfg.panel_height    = 240;
      cfg.offset_x        = 52;
      cfg.offset_y        = 40;
      cfg.offset_rotation = 1;
      cfg.readable        = true;
      cfg.invert          = true;
      cfg.rgb_order       = false;
      cfg.dlen_16bit      = false;
      cfg.bus_shared      = true;
      _panel.config(cfg);
    }
    setPanel(&_panel);
  }
};

StamPlcDisplay g_display;
M5Canvas *g_canvas = nullptr;
bool g_display_ok = false;

void drawStatus(LovyanGFX &g) {
  static const char *const kDays[8] = {"---", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat", "Sun"};
  const int w = g.width();
  char buf[32];

  g.fillScreen(COL_BLACK);
  g.setFont(&lgfx::fonts::Font2);
  g.setTextSize(1);

  // Header: name, RTC time and Wi-Fi state
  g.fillRect(0, 0, w, 20, COL_HEADER);
  g.setTextColor(COL_WHITE, COL_HEADER);
  g.setTextDatum(lgfx::textdatum_t::middle_left);
  g.drawString("StamPLC", 4, 10);

  if (g_rtc_ok) {
    const unsigned wd = g_rtc_wday <= 7 ? g_rtc_wday : 0;
    snprintf(buf, sizeof(buf), "%02u:%02u %s", g_rtc_hhmm / 100, g_rtc_hhmm % 100, kDays[wd]);
  } else {
    snprintf(buf, sizeof(buf), "--:--");
  }
  g.setTextDatum(lgfx::textdatum_t::middle_center);
  g.drawString(buf, w / 2 + 6, 10);

#if defined(STAMPLC_ETH_IDF)
  const bool eth        = netIsEthernet();
  const bool eth_cable  = eth && ETH.linkUp();
  const uint32_t eth_ip = eth ? static_cast<uint32_t>(ETH.localIP()) : 0;
#else
  const bool eth        = false;
  const bool eth_cable  = false;
  const uint32_t eth_ip = 0;
#endif
  const bool connected = eth ? (eth_cable && eth_ip != 0) : WiFi.status() == WL_CONNECTED;
  const bool wifi_off  = eth ? !eth_cable : WiFi.getMode() == WIFI_MODE_NULL;
#if defined(STAMPLC_WEB_WIFI) && defined(STAMPLC_OTA)
  const bool ap        = !eth && g_ap_active;  // own Wi-Fi on
#else
  const bool ap        = false;
#endif
  const char *net_name = eth ? "Eth" : ((ap && !connected) ? "AP" : "Wi-Fi");
  const char *no_net   = eth ? "No cable" : "No network";
  const uint16_t dot   = connected ? COL_GREEN : (wifi_off ? COL_GREY : COL_ORANGE);
  g.setTextDatum(lgfx::textdatum_t::middle_right);
  g.drawString(net_name, w - 18, 10);
  g.fillCircle(w - 9, 10, 5, dot);

  // IP
  g.setTextColor(COL_WHITE, COL_BLACK);
  g.setTextDatum(lgfx::textdatum_t::middle_left);
  if (connected) {
    const IPAddress shown = eth ? IPAddress(eth_ip) : WiFi.localIP();
    g.drawString(shown.toString().c_str(), 4, 31);
  } else if (ap) {  // no network but own Wi-Fi on: its address
    g.drawString(WiFi.softAPIP().toString().c_str(), 4, 31);
  } else {
    g.drawString(wifi_off ? no_net : "Connecting...", 4, 31);
  }

  // PLC state right of the IP: RUN (green), STOP (red) or OTA nn% (orange)
  g.setTextDatum(lgfx::textdatum_t::middle_right);
#if defined(STAMPLC_OTA)
  const int ota_pct = g_ota_pct;
  if (ota_pct >= 0) {
    snprintf(buf, sizeof(buf), "OTA %d%%", ota_pct);
    g.setTextColor(COL_ORANGE, COL_BLACK);
    g.drawString(buf, w - 4, 31);
  } else
#endif
  if (runtime_get_plc_state() == PLC_STATE_RUNNING) {
    g.setTextColor(COL_GREEN, COL_BLACK);
    g.drawString("RUN", w - 4, 31);
  } else {
    g.setTextColor(COL_RED, COL_BLACK);
    g.drawString("STOP", w - 4, 31);
  }
  g.setTextDatum(lgfx::textdatum_t::middle_left);

  // Inputs (green) and relays (red)
  const uint8_t in_bits  = g_in_bits;
  const uint8_t out_bits = g_out_p0_cache;
  g.setTextColor(COL_GREY);
  g.drawString("IN", 4, 58);
  g.drawString("OUT", 4, 86);
  g.setTextDatum(lgfx::textdatum_t::middle_center);
  for (int i = 0; i < 8; ++i) {
    const int cx = 50 + i * 24;
    if ((in_bits >> i) & 0x01) {
      g.fillCircle(cx, 58, 10, COL_GREEN);
      g.setTextColor(COL_BLACK);
    } else {
      g.drawCircle(cx, 58, 10, COL_GREY);
      g.setTextColor(COL_GREY);
    }
    g.drawNumber(i + 1, cx, 58);
  }
  for (int i = 0; i < 4; ++i) {
    const int cx = 50 + i * 24;
    if ((out_bits >> i) & 0x01) {
      g.fillCircle(cx, 86, 10, COL_RED);
      g.setTextColor(COL_WHITE);
    } else {
      g.drawCircle(cx, 86, 10, COL_GREY);
      g.setTextColor(COL_GREY);
    }
    g.drawNumber(i + 1, cx, 86);
  }

  // Bottom line: chosen by %QW2 (0 = automatic, rotates through what is connected)
  const bool ds_on = g_ds_enabled && g_ds_present;
#if defined(STAMPLC_TOF)
  const bool tof_on = g_tof_present;
#else
  const bool tof_on = false;
#endif
#if defined(STAMPLC_ENV3)
  const bool env_on = g_env_ok;
#else
  const bool env_on = false;
#endif
  uint8_t page = g_disp_sel;
  if (page > PAGE_ENV) page = PAGE_AUTO;
  if (page == PAGE_AUTO) {
    static uint8_t auto_page = PAGE_BOARD;
    static uint32_t auto_ms = 0;
    const uint32_t now = millis();
    if (now - auto_ms >= PAGE_ROTATE_MS) {
      auto_ms = now;
      for (int i = 0; i < 4; ++i) {  // next page with something connected
        auto_page = auto_page >= PAGE_ENV ? PAGE_BOARD : auto_page + 1;
        if (auto_page == PAGE_BOARD || (auto_page == PAGE_DS && ds_on) ||
            (auto_page == PAGE_TOF && tof_on) || (auto_page == PAGE_ENV && env_on)) break;
      }
    }
    if ((auto_page == PAGE_DS && !ds_on) || (auto_page == PAGE_TOF && !tof_on) ||
        (auto_page == PAGE_ENV && !env_on)) auto_page = PAGE_BOARD;
    page = auto_page;
  }

  g.setTextColor(COL_WHITE, COL_BLACK);
  g.setTextDatum(lgfx::textdatum_t::middle_left);
  if (page == PAGE_DS) {
    g.drawString("Probe", 4, 118);
    if (!g_ds_enabled) {
      g.drawString("not enabled", 92, 118);
    } else if (!g_ds_ok) {
      g.drawString("no reading", 92, 118);
    } else {
      const int t = g_ds_temp_dc;
      const int ta = t < 0 ? -t : t;
      snprintf(buf, sizeof(buf), "%s%d.%d", t < 0 ? "-" : "", ta / 10, ta % 10);
      const int tw = g.textWidth(buf);
      g.drawString(buf, 92, 118);
      g.drawCircle(92 + tw + 4, 113, 2, COL_WHITE);
      g.drawString("C", 92 + tw + 8, 118);
    }
  } else if (page == PAGE_TOF) {
    g.drawString("Distance", 4, 118);
#if defined(STAMPLC_TOF)
    if (!g_tof_present) {
      g.drawString("not connected", 100, 118);
    } else if (!g_tof_ok) {
      g.drawString("no reading", 100, 118);
    } else {
      snprintf(buf, sizeof(buf), "%d mm", static_cast<int>(g_tof_mm));
      g.drawString(buf, 100, 118);
    }
#else
    g.drawString("not enabled", 100, 118);
#endif
  } else if (page == PAGE_ENV) {
#if defined(STAMPLC_ENV3)
    if (!g_env_ok) {
      g.drawString("Ambient", 4, 118);
      g.drawString("not connected", 100, 118);
    } else {
      // Temperature, humidity and pressure
      const int t = g_env_temp_dc;
      const int ta = t < 0 ? -t : t;
      snprintf(buf, sizeof(buf), "%s%d.%d", t < 0 ? "-" : "", ta / 10, ta % 10);
      const int tw = g.textWidth(buf);
      g.drawString(buf, 4, 118);
      g.drawCircle(4 + tw + 4, 113, 2, COL_WHITE);
      g.drawString("C", 4 + tw + 8, 118);
      const unsigned h = g_env_hum_dp;
      snprintf(buf, sizeof(buf), "%u.%u %%", h / 10, h % 10);
      g.drawString(buf, 84, 118);
      snprintf(buf, sizeof(buf), "%u hPa", (g_env_pres_dh + 5U) / 10U);
      g.drawString(buf, 160, 118);
    }
#else
    g.drawString("Ambient", 4, 118);
    g.drawString("not enabled", 100, 118);
#endif
  } else {
    // Board: temperature, supply voltage, IO connector current
    const int t = g_temp_dc;
    const int ta = t < 0 ? -t : t;
    snprintf(buf, sizeof(buf), "%s%d.%d", t < 0 ? "-" : "", ta / 10, ta % 10);
    const int tw = g.textWidth(buf);
    g.drawString(buf, 4, 118);
    g.drawCircle(4 + tw + 4, 113, 2, COL_WHITE);  // degree sign
    g.drawString("C", 4 + tw + 8, 118);

    snprintf(buf, sizeof(buf), "%u.%u V", g_vin_mv / 1000, (g_vin_mv % 1000) / 100);
    g.drawString(buf, 92, 118);

    snprintf(buf, sizeof(buf), "%d mA", static_cast<int>(g_cur_ma));
    g.drawString(buf, 170, 118);
  }
}


// Waits until the next drawing: DISPLAY_PERIOD_MS, or sooner if an input or a relay changes
// from the values about to be drawn. Reads only two variables.
static void displayWaitChange(uint8_t in0, uint8_t out0) {
  for (uint32_t t = 0; t < DISPLAY_PERIOD_MS; t += DISPLAY_POLL_MS) {
    vTaskDelay(pdMS_TO_TICKS(DISPLAY_POLL_MS));
    if (g_in_bits != in0 || g_out_p0_cache != out0) return;
  }
}

void displayTask(void *) {
  for (;;) {
    if (g_display_off) {  // display off: nothing is drawn
      vTaskDelay(pdMS_TO_TICKS(DISPLAY_PERIOD_MS));
      continue;
    }
    // This task (core 0) draws and sends the image: it redraws as soon as an input or a relay
    // changes without touching the PLC scan. It shares the SPI with the W5500 (the Arduino
    // SPI bus itself shares it out).
    const uint8_t in0 = g_in_bits, out0 = g_out_p0_cache;  // before drawing
    if (g_canvas != nullptr) {
      drawStatus(*g_canvas);
      g_canvas->pushSprite(0, 0);
    } else {
      drawStatus(g_display);
    }
    displayWaitChange(in0, out0);
  }
}


// Called from hardwareInit(), after the G3 reset (which also resets the display).
void displayInit() {
  pinMode(SD_CS_PIN, OUTPUT);
  digitalWrite(SD_CS_PIN, HIGH);  // microSD disabled: it shares the SPI bus

  g_display_ok = g_display.init();
  if (!g_display_ok) {
    Serial.println("[HAL:StamPLC] Display init failed");
    return;
  }
  if (g_display.width() < g_display.height()) g_display.setRotation(1);
  g_display.fillScreen(COL_BLACK);
  Serial.printf("[HAL:StamPLC] Display %dx%d\n", g_display.width(), g_display.height());

  g_canvas = new M5Canvas(&g_display);
  g_canvas->setPsram(false);
  g_canvas->setColorDepth(16);
  if (g_canvas->createSprite(g_display.width(), g_display.height()) == nullptr) {
    delete g_canvas;
    g_canvas = nullptr;  // no memory for the buffer: draw directly (with flicker)
    Serial.println("[HAL:StamPLC] Display without buffer");
  }
}

// Called at the end of hardwareInit(), with the backlight already on.
void displayStartTask() {
  if (!g_display_ok) return;
  // Core 0, low priority: does not interfere with the PLC scan (core 1)
  xTaskCreatePinnedToCore(displayTask, "stamplc_lcd", 6144, nullptr, 1, nullptr, 0);
}

#if defined(STAMPLC_OTA)
// Hooks from the OTA server to the board and the runtime
static void otaRandom(uint8_t *buf, size_t n) { esp_fill_random(buf, n); }
static bool otaPlcStopped() { return runtime_get_plc_state() == PLC_STATE_STOPPED; }
static void otaRestart() { ESP.restart(); }

// --- OTA cryptography: SHA-256, HMAC-SHA256 and PBKDF2 (FIPS 180-4, RFC 2104, RFC 8018).
// Our own and with no dependencies, because the mbedTLS interface changes between core versions.
struct OtaSha256 {
  uint32_t h[8];
  uint8_t buf[64];
  uint64_t len;
  uint8_t used;
};

static inline uint32_t otaRor(uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }

static void otaShaBlock(OtaSha256 &s, const uint8_t *p) {
  static const uint32_t K[64] = {
      0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
      0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
      0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
      0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
      0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
      0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
      0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
      0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
  uint32_t w[64];
  for (int i = 0; i < 16; ++i) {
    w[i] = (uint32_t)p[4 * i] << 24 | (uint32_t)p[4 * i + 1] << 16 | (uint32_t)p[4 * i + 2] << 8 | p[4 * i + 3];
  }
  for (int i = 16; i < 64; ++i) {
    const uint32_t s0 = otaRor(w[i - 15], 7) ^ otaRor(w[i - 15], 18) ^ (w[i - 15] >> 3);
    const uint32_t s1 = otaRor(w[i - 2], 17) ^ otaRor(w[i - 2], 19) ^ (w[i - 2] >> 10);
    w[i] = w[i - 16] + s0 + w[i - 7] + s1;
  }
  uint32_t a = s.h[0], b = s.h[1], c = s.h[2], d = s.h[3], e = s.h[4], f = s.h[5], g = s.h[6], hh = s.h[7];
  for (int i = 0; i < 64; ++i) {
    const uint32_t t1 = hh + (otaRor(e, 6) ^ otaRor(e, 11) ^ otaRor(e, 25)) + ((e & f) ^ (~e & g)) + K[i] + w[i];
    const uint32_t t2 = (otaRor(a, 2) ^ otaRor(a, 13) ^ otaRor(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
    hh = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
  }
  s.h[0] += a; s.h[1] += b; s.h[2] += c; s.h[3] += d;
  s.h[4] += e; s.h[5] += f; s.h[6] += g; s.h[7] += hh;
}

static void otaShaInit(OtaSha256 &s) {
  static const uint32_t H0[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                                 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
  memcpy(s.h, H0, sizeof(H0));
  s.len = 0;
  s.used = 0;
}

static void otaShaAdd(OtaSha256 &s, const uint8_t *p, size_t n) {
  s.len += n;
  while (n) {
    if (s.used == 0 && n >= 64) {  // whole blocks without copying
      otaShaBlock(s, p);
      p += 64; n -= 64;
      continue;
    }
    const size_t take = (64 - s.used) < n ? (64 - s.used) : n;
    memcpy(s.buf + s.used, p, take);
    s.used += take; p += take; n -= take;
    if (s.used == 64) { otaShaBlock(s, s.buf); s.used = 0; }
  }
}

static void otaShaEnd(OtaSha256 &s, uint8_t out[32]) {
  const uint64_t bits = s.len * 8;
  uint8_t pad = 0x80;
  otaShaAdd(s, &pad, 1);
  pad = 0;
  while (s.used != 56) otaShaAdd(s, &pad, 1);
  uint8_t lenb[8];
  for (int i = 0; i < 8; ++i) lenb[i] = (uint8_t)(bits >> (56 - 8 * i));
  otaShaAdd(s, lenb, 8);
  for (int i = 0; i < 8; ++i) {
    out[4 * i] = s.h[i] >> 24; out[4 * i + 1] = s.h[i] >> 16;
    out[4 * i + 2] = s.h[i] >> 8; out[4 * i + 3] = s.h[i];
  }
}

// HMAC-SHA256 with the key already prepared (inner and outer states), to avoid repeating the work
struct OtaHmacKey {
  OtaSha256 in, out;
};

static void otaHmacKey(OtaHmacKey &k, const uint8_t *key, size_t n) {
  uint8_t kb[64] = {0};
  if (n > 64) {
    OtaSha256 s; otaShaInit(s); otaShaAdd(s, key, n); otaShaEnd(s, kb);
  } else {
    memcpy(kb, key, n);
  }
  uint8_t pad[64];
  for (int i = 0; i < 64; ++i) pad[i] = kb[i] ^ 0x36;
  otaShaInit(k.in); otaShaAdd(k.in, pad, 64);
  for (int i = 0; i < 64; ++i) pad[i] = kb[i] ^ 0x5c;
  otaShaInit(k.out); otaShaAdd(k.out, pad, 64);
}

// HMAC of the concatenation of up to three pieces
static void otaHmac(const OtaHmacKey &k, const uint8_t *a, size_t an, const uint8_t *b, size_t bn,
                    const uint8_t *c, size_t cn, uint8_t out[32]) {
  OtaSha256 s = k.in;
  if (an) otaShaAdd(s, a, an);
  if (bn) otaShaAdd(s, b, bn);
  if (cn) otaShaAdd(s, c, cn);
  uint8_t inner[32];
  otaShaEnd(s, inner);
  s = k.out;
  otaShaAdd(s, inner, 32);
  otaShaEnd(s, out);
}

// PBKDF2-HMAC-SHA256 with a 32-byte output (a single block)
static void otaPbkdf2(const char *pwd, const uint8_t *salt, size_t salt_n, uint32_t iters, uint8_t out[32]) {
  OtaHmacKey k;
  otaHmacKey(k, (const uint8_t *)pwd, strlen(pwd));
  const uint8_t one[4] = {0, 0, 0, 1};
  uint8_t u[32];
  otaHmac(k, salt, salt_n, one, 4, nullptr, 0, u);
  memcpy(out, u, 32);
  for (uint32_t i = 1; i < iters; ++i) {
    otaHmac(k, u, 32, nullptr, 0, nullptr, 0, u);
    for (int j = 0; j < 32; ++j) out[j] ^= u[j];
  }
}

// Constant-time comparison
static bool otaEqual(const uint8_t *a, const uint8_t *b, size_t n) {
  uint8_t d = 0;
  for (size_t i = 0; i < n; ++i) d |= a[i] ^ b[i];
  return d == 0;
}

// --- OTA server (own protocol, TCP 3232). The computer opens it towards the PLC, in the same
// direction as Modbus, so it also works on IoT networks that do not let connections out.
//
//  PLC -> PC  hello:  "SOTA" | ver=1 | salt[16] | nonce[32]
//  PC -> PLC  order:  size u32 BE | sha256(firmware)[32] | cnonce[16]
//                     | HMAC(K, "AUTH" | nonce | cnonce | size | sha256)[32]
//  PLC -> PC  status: 1 byte; if 0, also HMAC(K, "DEV" | nonce | cnonce)[32]
//  PC -> PLC  encrypted firmware: byte i XOR stream, stream = HMAC(Ke, n BE32) for n = 0, 1, ...
//             with Ke = HMAC(K, "ENC" | nonce | cnonce)
//  PLC -> PC  final status: 1 byte; if 0 it restarts with the new program
//
//  K = PBKDF2-HMAC-SHA256(Wi-Fi password, salt, 10000). The password never travels, each
//  session uses new nonces (a captured answer is useless for another one) and the signature is
//  bound to the firmware sha256, which the PLC checks at the end before accepting it.
constexpr uint16_t OTA_PORT        = 3232;
constexpr uint32_t OTA_ITERATIONS  = 10000;
constexpr uint32_t OTA_IO_TIMEOUT  = 10000;  // ms without data -> aborted
constexpr uint8_t  OTA_MAX_FAILS   = 3;      // wrong passwords in a row...
constexpr uint32_t OTA_LOCKOUT_MS  = 60000;  // ...and then it stays locked this long

enum : uint8_t {
  OTA_OK = 0, OTA_ERR_AUTH = 1, OTA_ERR_LOCKED = 2, OTA_ERR_RUN = 3, OTA_ERR_SIZE = 4,
  OTA_ERR_TIMEOUT = 5, OTA_ERR_HASH = 6, OTA_ERR_FLASH = 7
};

static uint8_t g_ota_salt[16];
static uint8_t g_ota_key[32];
static volatile bool g_ota_key_ready = false;  // computed by otaKeyTask at start-up
static uint8_t g_ota_fails = 0;

// The key K (PBKDF2, almost a second of work) is computed at start-up in a core 0 task,
// so the first request does not have to wait for all of it
static void otaKeyTask(void *) {
  otaPbkdf2(STAMPLC_OTA_PWD, g_ota_salt, sizeof(g_ota_salt), OTA_ITERATIONS, g_ota_key);
  g_ota_key_ready = true;
  vTaskDelete(nullptr);
}

// Waits for the key at most ms milliseconds (0 = do not wait)
static bool otaKeyWait(uint32_t ms) {
  const uint32_t t0 = millis();
  while (!g_ota_key_ready) {
    if (millis() - t0 >= ms) return false;
    vTaskDelay(pdMS_TO_TICKS(20));
  }
  return true;
}
static uint32_t g_ota_locked_until = 0;

static void otaPutBe32(uint8_t *p, uint32_t v) {
  p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v;
}

// Reads exactly n bytes or fails if OTA_IO_TIMEOUT ms pass without receiving anything
template <class C> static bool otaRead(C &c, uint8_t *buf, size_t n) {
  uint32_t last = millis();
  size_t got = 0;
  while (got < n) {
    const int avail = c.available();
    if (avail > 0) {
      const size_t want = (size_t)avail < (n - got) ? (size_t)avail : (n - got);
      const int r = c.read(buf + got, want);
      if (r > 0) { got += r; last = millis(); continue; }
    }
    if (!c.connected() && c.available() <= 0) return false;
    if (millis() - last > OTA_IO_TIMEOUT) return false;
    delay(2);
  }
  return true;
}

template <class C> static void otaSession(C &c, const char *password) {
  (void)password;  // the key is computed at start-up with the same password
  if (!otaKeyWait(5000)) return;
  OtaHmacKey key;
  otaHmacKey(key, g_ota_key, sizeof(g_ota_key));

  uint8_t hello[53];
  memcpy(hello, "SOTA", 4);
  hello[4] = 1;
  memcpy(hello + 5, g_ota_salt, 16);
  uint8_t *nonce = hello + 21;
  otaRandom(nonce, 32);
  c.write(hello, sizeof(hello));

  uint8_t req[84];  // size(4) | sha(32) | cnonce(16) | tag(32)
  if (!otaRead(c, req, sizeof(req))) return;
  const uint32_t size = (uint32_t)req[0] << 24 | (uint32_t)req[1] << 16 | (uint32_t)req[2] << 8 | req[3];
  const uint8_t *fw_sha = req + 4;
  const uint8_t *cnonce = req + 36;
  const uint8_t *tag = req + 52;
  uint8_t nn[48];  // nonce | cnonce
  memcpy(nn, nonce, 32);
  memcpy(nn + 32, cnonce, 16);

  uint8_t st;
  if (g_ota_locked_until && (int32_t)(millis() - g_ota_locked_until) < 0) {
    st = OTA_ERR_LOCKED;
    c.write(&st, 1);
    return;
  }
  g_ota_locked_until = 0;

  uint8_t expect[32];
  otaHmac(key, (const uint8_t *)"AUTH", 4, nn, 48, req, 36, expect);  // req[0..35] = size | sha
  if (!otaEqual(expect, tag, 32)) {
    if (++g_ota_fails >= OTA_MAX_FAILS) {
      g_ota_fails = 0;
      g_ota_locked_until = millis() + OTA_LOCKOUT_MS;
      if (!g_ota_locked_until) g_ota_locked_until = 1;
    }
    st = OTA_ERR_AUTH;
    c.write(&st, 1);
    return;
  }
  g_ota_fails = 0;

  if (!otaPlcStopped()) { st = OTA_ERR_RUN; c.write(&st, 1); return; }
  if (size == 0 || !Update.begin(size, U_FLASH)) { st = OTA_ERR_SIZE; c.write(&st, 1); return; }

  uint8_t resp[33];
  resp[0] = OTA_OK;
  otaHmac(key, (const uint8_t *)"DEV", 3, nn, 48, nullptr, 0, resp + 1);
  c.write(resp, sizeof(resp));

  uint8_t ke[32];
  otaHmac(key, (const uint8_t *)"ENC", 3, nn, 48, nullptr, 0, ke);
  OtaHmacKey kenc;
  otaHmacKey(kenc, ke, sizeof(ke));

  OtaSha256 sha;
  otaShaInit(sha);
  static uint8_t buf[1024];  // multiple of 32: each stream block falls whole in one piece
  uint8_t stream[32];
  uint32_t done = 0, counter = 0;
  st = OTA_OK;
  g_ota_pct = 0;
  while (done < size) {
    const size_t n = (size - done) < sizeof(buf) ? (size - done) : sizeof(buf);
    if (!otaRead(c, buf, n)) { st = OTA_ERR_TIMEOUT; break; }
    for (size_t i = 0; i < n; i += 32) {
      uint8_t cb[4];
      otaPutBe32(cb, counter++);
      otaHmac(kenc, cb, 4, nullptr, 0, nullptr, 0, stream);
      const size_t m = (n - i) < 32 ? (n - i) : 32;
      for (size_t j = 0; j < m; ++j) buf[i + j] ^= stream[j];
    }
    otaShaAdd(sha, buf, n);
    if (Update.write(buf, n) != n) { st = OTA_ERR_FLASH; break; }
    done += n;
    g_ota_pct = (int8_t)((uint64_t)done * 100 / size);
  }

  if (st == OTA_OK) {
    uint8_t got_sha[32];
    otaShaEnd(sha, got_sha);
    if (!otaEqual(got_sha, fw_sha, 32)) st = OTA_ERR_HASH;
    else if (!Update.end(false)) st = OTA_ERR_FLASH;  // also validates the image
  }
  if (st != OTA_OK) {
    Update.abort();
    g_ota_pct = -1;
  }
  c.write(&st, 1);
  if (st == OTA_OK) {
    delay(300);  // let the last byte reach the computer before the restart
    otaRestart();
  }
}

// Own task on core 0: an upload takes a few seconds and this way the PLC scan
// (core 1) does not stop. The port is only open with the PLC in STOP and the Wi-Fi
// connected; in RUN it is closed.
#if defined(MBTCP_WIFI) || defined(STAMPLC_ETH_IDF)
void otaTask(void *) {
  static WiFiServer server(OTA_PORT);
  bool listening = false;
  for (;;) {
    bool can = netUp() && otaPlcStopped();
    if (can && !listening) {
      server.begin();
      listening = true;
    } else if (!can && listening) {
      server.end();
      listening = false;
    }
    if (listening) {
      WiFiClient client = server.accept();
      if (client) {
        client.setNoDelay(true);
        otaSession(client, STAMPLC_OTA_PWD);
        client.stop();
      }
    }
    vTaskDelay(pdMS_TO_TICKS(20));
  }
}
#endif

void otaStartTask() {
  // Without a password (open network) it is not enabled: anyone could change the program.
  if (strlen(STAMPLC_OTA_PWD) < 8) return;
  // Key salt: unique to each board, from its factory MAC
  uint8_t mac[6] = {0};
  esp_efuse_mac_get_default(mac);
  OtaSha256 s;
  otaShaInit(s);
  otaShaAdd(s, (const uint8_t *)"StamPLC-OTA", 11);
  otaShaAdd(s, mac, sizeof(mac));
  uint8_t h[32];
  otaShaEnd(s, h);
  memcpy(g_ota_salt, h, sizeof(g_ota_salt));
  xTaskCreatePinnedToCore(otaKeyTask, "stamplc_key", 6144, nullptr, 1, nullptr, 0);
#if defined(MBTCP_WIFI) || defined(STAMPLC_ETH_IDF)
  xTaskCreatePinnedToCore(otaTask, "stamplc_ota", 8192, nullptr, 1, nullptr, 0);
#endif
}

#endif

// --- Status web page ---
// http://IP/ shows the board state and refreshes itself with /estado.json. With OTA
// active (there is a Wi-Fi password), also RUN/STOP and set time with password: /reto gives
// a nonce and /mando?c=run|stop|hora[&v=VALUE]&n=NONCE&t=HMAC(K, "WEB" | nonce | order), with
// order = c, or c:v if there is a value, and the same key K as the OTA. Program upload (in STOP):
// /fwinicio?s=SIZE&h=SHA256&n=NONCE&t=HMAC(K, "WEB" | nonce | "fw:SIZE:SHA256") opens the
// session and then POST /firmware carries the program encrypted as in the OTA (stream HMAC(Ke, n BE32)
// with Ke = HMAC(K, "WENC" | nonce)); the signed SHA-256 is checked before accepting it.
// Wi-Fi network (in STOP): /red stores in the NVS a network that replaces the project one; the new
// password travels encrypted. It is tried once at restart and only kept if within 3 minutes a
// request reaches the page through that network; otherwise, or after a power cut, the old one returns.
// Own Wi-Fi "StamPLC-XXXX" (192.168.4.1, password = the board's) to set the network up from
// scratch: with B held 2 s at power-on, or by itself after 5 minutes without any network.
// The password never travels and each nonce is valid once and for 30 s. Minimal HTTP server of
// our own on core 0 (like the OTA), over Wi-Fi or Ethernet. "STAMPLC_NO_WEB 1" removes it.
#if defined(STAMPLC_WEB)
constexpr uint16_t WEB_PORT = 80;
constexpr uint32_t WEB_REQ_TIMEOUT_MS = 1000;

// The page is sent in parts (WEB_PAGE_A, WEB_JS with password, RUN/STOP and upload, and
// WEB_PAGE_B), without copying it whole into memory
#if defined(STAMPLC_WEB)
const char WEB_PAGE_A[] = R"HTML(<!DOCTYPE html>
<html lang="en"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<link rel="icon" href="data:,">
<title>StamPLC</title>
<style>
body{font-family:system-ui,sans-serif;margin:0;background:#111;color:#eee}
header{display:flex;justify-content:space-between;align-items:center;padding:10px 14px;background:#222}
h1{font-size:18px;margin:0}
main{padding:10px 14px;max-width:560px}
section{background:#1b1b1b;border-radius:8px;padding:10px 12px;margin:10px 0}
h2{font-size:14px;color:#aaa;margin:0 0 8px;font-weight:600}
.row{display:flex;flex-wrap:wrap;gap:8px}
.dot{width:34px;height:34px;border-radius:50%;border:2px solid #555;display:flex;align-items:center;justify-content:center;font-size:13px;color:#888}
.in.on{background:#2ee82e;border-color:#2ee82e;color:#000}
.out.on{background:#c62828;border-color:#c62828;color:#fff}
.btn.on{background:#1565c0;border-color:#1565c0;color:#fff}
table{width:100%;border-collapse:collapse}
td{padding:3px 0}
td:last-child{text-align:right}
.st{font-weight:700;padding:2px 8px;border-radius:4px}
.RUN{background:#2e7d32}.STOP{background:#c62828}.OTA{background:#ef6c00}
.off{color:#777}
#err{color:#ef6c00;display:none;padding:0 14px}
input{flex:1;min-width:150px;padding:8px;border-radius:6px;border:1px solid #555;background:#111;color:#eee;font-size:15px}
.HORA{background:#1565c0}
.b{padding:8px 16px;border:0;border-radius:6px;color:#fff;font-weight:700;font-size:15px;cursor:pointer}
#msg,#nmsg{margin:8px 0 0;min-height:1em}
input[type=checkbox]{flex:none;min-width:0;width:auto}
.grid{display:grid;grid-template-columns:1fr 1fr;gap:8px 10px;margin-top:8px}
.grid label{display:flex;flex-direction:column;gap:3px;font-size:13px;color:#aaa}
.grid label.chk{grid-column:1/-1;flex-direction:row;align-items:center;gap:8px;font-size:15px;color:#eee}
input:disabled{opacity:.35}
.grid input:not([type=checkbox]){min-width:0;width:100%;box-sizing:border-box}
a{color:#64b5f6}
nav{display:flex;gap:6px;padding:8px 14px 0;max-width:560px}
nav button{flex:1;padding:9px 4px;border:0;border-radius:8px 8px 0 0;background:#1b1b1b;color:#999;font-size:15px;font-weight:600;cursor:pointer}
nav button.on{background:#262626;color:#fff;box-shadow:inset 0 -3px 0 #1565c0}
.pane{display:none}.pane.on{display:block}
@media(min-width:760px){main,nav{max-width:980px}#p_est.on{columns:2;column-gap:14px}#p_est section{break-inside:avoid;margin:0 0 10px}#p_est{padding-top:10px}#p_ctl,#p_red{max-width:560px}}
@media(max-width:420px){main{padding:4px 8px}nav{padding:6px 8px 0}section{padding:8px 10px;margin:8px 0}.b{padding:8px 12px}.dot{width:30px;height:30px}.row{gap:6px}}
</style></head><body>
<header><h1>StamPLC</h1><span id="st" class="st">...</span></header>
<p id="err">No answer from the board</p>
<nav><button id="t_est" onclick="tab('est')">Status</button><button id="t_ctl" onclick="tab('ctl')">Control</button><button id="t_red" onclick="tab('red')">Wi-Fi network</button></nav>
<main>
<div class="pane" id="p_est">
<section><h2>Inputs</h2><div class="row" id="in"></div></section>
<section><h2>Relays</h2><div class="row" id="out"></div></section>
<section><h2>Buttons</h2><div class="row" id="btn"></div></section>
<section><h2>Board</h2><table>
<tr><td>Temperature</td><td id="temp"></td></tr>
<tr><td>Supply</td><td id="vin"></td></tr>
<tr><td>IO connector current</td><td id="cur"></td></tr>
<tr><td>Time (RTC)</td><td id="hora"></td></tr>
<tr><td>Network</td><td id="net"></td></tr>
<tr><td>Uptime</td><td id="up"></td></tr>
</table></section>
<section><h2>Sensors</h2><table>
<tr><td>DS18B20 probe</td><td id="ds"></td></tr>
<tr><td>Distance (ToF)</td><td id="tof"></td></tr>
<tr><td>Environment (ENV-III)</td><td id="env"></td></tr>
</table></section>
</div>
<div class="pane" id="p_ctl">
<section><h2>Control</h2><div class="row">
<input id="pw" type="password" placeholder="Wi-Fi password" autocomplete="current-password">
<button class="b RUN" onclick="cmd('run')">RUN</button><button class="b STOP" onclick="cmd('stop')">STOP</button>
<button class="b HORA" onclick="cmd('hora')">Set time</button>
</div>
<div class="row" style="margin-top:10px"><label class="b" style="background:#555"><input id="fw" type="file" accept=".bin" style="display:none" onchange="document.getElementById('fwn').textContent=this.files[0]?this.files[0].name:'No file chosen'">Choose file</label>
<span id="fwn" class="off" style="flex:1;align-self:center;overflow:hidden;text-overflow:ellipsis">No file chosen</span>
<button class="b HORA" onclick="fwup()">Upload program</button></div>
<p id="msg" class="off"></p></section>
</div>
<div class="pane" id="p_red">
<section id="wifisec"><h2>Wi-Fi network</h2><table><tr><td>Source</td><td id="netsrc"></td></tr></table>
<div class="grid">
<label>Network (SSID)<input id="nssid"></label>
<label>Wi-Fi password<input id="npw" type="password" placeholder="empty = keep current" autocomplete="new-password"></label>
<label class="chk"><input id="ndhcp" type="checkbox" onchange="dh()"> Automatic IP (DHCP)</label>
<label>IP<input id="nip"></label>
<label>Gateway<input id="ngw"></label>
<label>Subnet mask<input id="nmk"></label>
<label>DNS<input id="ndn"></label>
</div>
<div class="row" style="margin-top:8px"><button class="b HORA" onclick="netsave()">Save network</button>
<button class="b STOP" onclick="netproj()">Back to the project network</button>
<button class="b" style="background:#555" onclick="scan()">Scan networks</button></div>
<p id="nmsg" class="off"></p><div class="row" id="nlist"></div>
<p class="off">With the PLC in STOP. The board password (Control) is still the Wi-Fi password of the project.
Rescue: hold A and C at power-on, until the LED turns red, to go back to the project network.
Hold B at power-on, until the LED turns blue (or after 5 minutes without network), to start the board's own Wi-Fi
StamPLC-XXXX: connect to it with the board password and open http://192.168.4.1/</p></section>
</div>
</main>
<script>
let NETF=0,NORED=false,TAB="est";
try{TAB=localStorage.getItem("stamplc_tab")||"est"}catch(e){}
function tab(t){if(t==="red"&&NORED)t="est";if(!document.getElementById("p_"+t))t="est";TAB=t;
 ["est","ctl","red"].forEach(x=>{document.getElementById("p_"+x).classList.toggle("on",x===t);document.getElementById("t_"+x).classList.toggle("on",x===t)});
 try{localStorage.setItem("stamplc_tab",t)}catch(e){}}
function nored(){if(NORED)return;NORED=true;document.getElementById("t_red").style.display="none";if(TAB==="red")tab("est")}
function dh(){const off=document.getElementById("ndhcp").checked;["nip","ngw","nmk","ndn"].forEach(x=>document.getElementById(x).disabled=off)}
const D=["","Mon","Tue","Wed","Thu","Fri","Sat","Sun"];
function dots(id,cls,n,bits,lab){let h="";for(let i=0;i<n;i++)h+='<div class="dot '+cls+((bits>>i)&1?" on":"")+'">'+(lab?lab[i]:i+1)+'</div>';document.getElementById(id).innerHTML=h}
function dec(v,u){return (v<0?"-":"")+Math.floor(Math.abs(v)/10)+"."+Math.abs(v)%10+" "+u}
function set(id,t){document.getElementById(id).innerHTML=t}
function off(t){return '<span class="off">'+t+'</span>'}
function up(s){const d=Math.floor(s/86400),h=Math.floor(s%86400/3600),m=Math.floor(s%3600/60);return (d?d+" d ":"")+h+" h "+m+" min"}
async function tick(){
 try{
  const r=await fetch("/estado.json",{cache:"no-store"});const j=await r.json();
  document.getElementById("err").style.display="none";
  const st=document.getElementById("st");
  if(j.ota>=0){st.textContent="OTA "+j.ota+"%";st.className="st OTA"}else{st.textContent=j.run?"RUN":"STOP";st.className="st "+(j.run?"RUN":"STOP")}
  dots("in","in",8,j.in);dots("out","out",4,j.out);dots("btn","btn",3,j.btn,["A","B","C"]);
  set("temp",dec(j.temp,"&deg;C"));set("vin",(j.vin/1000).toFixed(2)+" V");set("cur",j.cur+" mA");
  set("hora",j.rtc?String(Math.floor(j.hhmm/100)).padStart(2,"0")+":"+String(j.hhmm%100).padStart(2,"0")+" "+(D[j.wday]||""):off("no time"));
  if(j.eth){nored();if(j.eth===1)document.getElementById("pw").placeholder="Upload password"}
  set("net",j.eth?j.ip+" (Ethernet)":(j.sta===0&&j.ap?"Own Wi-Fi "+j.ap+" \u00b7 ":"")+j.ip+(j.sta===0?"":" ("+j.rssi+" dBm)")+(j.sta&&j.ap?" \u00b7 and own Wi-Fi "+j.ap:""));set("up",up(j.up));
  if(j.ssid!==undefined){set("netsrc",["Project","Saved from the web page","On trial (not confirmed)"][j.red]||"");
   if(!NETF){NETF=1;const g=x=>document.getElementById(x);g("nssid").value=j.ssid;g("ndhcp").checked=!!j.dhcp;g("nip").value=j.ip;g("ngw").value=j.gw;g("nmk").value=j.mk;g("ndn").value=j.dn;dh()}}
  set("ds",!j.ds.on?off("not enabled"):j.ds.ok?dec(j.ds.t,"&deg;C"):off("no reading"));
  set("tof",!j.tof.on?off("not enabled"):j.tof.ok?j.tof.mm+" mm":off("no reading"));
  set("env",!j.env.on?off("not enabled"):j.env.ok?dec(j.env.t,"&deg;C")+" &middot; "+dec(j.env.h,"%")+" &middot; "+Math.round(j.env.p/10)+" hPa":off("not connected"));
 }catch(e){document.getElementById("err").style.display="block"}
}
)HTML";
#endif
const char WEB_JS[] = R"HTML(const KK=[0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2];
function sha(d){const l=d.length,n=((l+72)>>6)<<6,b=new Uint8Array(n);b.set(d);b[l]=128;const v=new DataView(b.buffer);v.setUint32(n-4,l*8);
let h=[0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19];const w=new Uint32Array(64);
for(let o=0;o<n;o+=64){for(let i=0;i<16;i++)w[i]=v.getUint32(o+i*4);
for(let i=16;i<64;i++){const x=w[i-15],y=w[i-2];w[i]=((x>>>7|x<<25)^(x>>>18|x<<14)^(x>>>3))+w[i-7]+((y>>>17|y<<15)^(y>>>19|y<<13)^(y>>>10))+w[i-16]}
let[a,bb,c,dd,e,f,g,hh]=h;
for(let i=0;i<64;i++){const t1=(hh+((e>>>6|e<<26)^(e>>>11|e<<21)^(e>>>25|e<<7))+((e&f)^(~e&g))+KK[i]+w[i])|0,t2=(((a>>>2|a<<30)^(a>>>13|a<<19)^(a>>>22|a<<10))+((a&bb)^(a&c)^(bb&c)))|0;hh=g;g=f;f=e;e=(dd+t1)|0;dd=c;c=bb;bb=a;a=(t1+t2)|0}
h=[h[0]+a|0,h[1]+bb|0,h[2]+c|0,h[3]+dd|0,h[4]+e|0,h[5]+f|0,h[6]+g|0,h[7]+hh|0]}
const r=new Uint8Array(32),rv=new DataView(r.buffer);h.forEach((x,i)=>rv.setUint32(i*4,x>>>0));return r}
function cat(...p){const r=new Uint8Array(p.reduce((s,x)=>s+x.length,0));let o=0;for(const x of p){r.set(x,o);o+=x.length}return r}
function hmac(k,m){if(k.length>64)k=sha(k);const b=new Uint8Array(64);b.set(k);const i=b.map(x=>x^54),o=b.map(x=>x^92);return sha(cat(o,sha(cat(i,m))))}
function pbkdf2(p,s,n){let u=hmac(p,cat(s,new Uint8Array([0,0,0,1])));const r=u.slice();for(let i=1;i<n;i++){u=hmac(p,u);for(let j=0;j<32;j++)r[j]^=u[j]}return r}
const enc=t=>new TextEncoder().encode(t),hx=b=>Array.from(b,x=>x.toString(16).padStart(2,"0")).join(""),uh=t=>new Uint8Array(t.match(/../g).map(x=>parseInt(x,16)));
let KEY=null,KS="";
const ERR={run:"Put the PLC in STOP first",datos:"Invalid network data",ocupado:"An upload is already in progress",tamano:"The file does not fit or is not valid",sesion:"Upload session expired, try again",hash:"The program arrived damaged: nothing was changed",flash:"Write error: nothing was changed",tiempo:"The upload was cut off: nothing was changed",clave:"Wrong password",bloqueado:"Locked for 1 minute after failed attempts",reto:"Challenge expired, press again",orden:"Invalid command",nodisp:"Control not available (no Wi-Fi password)",espera:"The board is preparing its key: try again in a few seconds"};
async function cmd(c){
 const m=document.getElementById("msg");
 if(c==="stop"&&!confirm("Stop the PLC? All outputs turn off."))return;
 try{
  const r=await(await fetch("/reto",{cache:"no-store"})).json();
  if(!r.ctrl){m.textContent=ERR.nodisp;return}
  const pw=document.getElementById("pw").value;
  if(!KEY||KS!==pw+r.sal){
   if(!pw){m.textContent="Type the password";return}
   m.textContent="Computing key...";await new Promise(x=>setTimeout(x,30));
   KEY=pbkdf2(enc(pw),uh(r.sal),10000);KS=pw+r.sal}
  let v="",o=c;
  if(c==="hora"){const d=new Date();v=String(Math.floor((Date.UTC(d.getFullYear(),d.getMonth(),d.getDate(),d.getHours(),d.getMinutes(),d.getSeconds())-946684800000)/1000));o=c+":"+v}
  const t=hmac(KEY,cat(enc("WEB"),uh(r.n),enc(o)));
  const a=await(await fetch("/mando?c="+c+(v?"&v="+v:"")+"&n="+r.n+"&t="+hx(t),{cache:"no-store"})).json();
  if(a.ok){m.textContent=c==="run"?"PLC in RUN":c==="stop"?"PLC in STOP":"Time set: "+new Date().toLocaleTimeString([],{hour:"2-digit",minute:"2-digit"})}else{m.textContent=ERR[a.e]||"Error";if(a.e==="clave")KEY=null}
  if(typeof tick==="function")tick();
 }catch(e){m.textContent="No answer from the board"}
}
function be32(n){return new Uint8Array([n>>>24,n>>>16&255,n>>>8&255,n&255])}
async function key(r,m){
 const pw=document.getElementById("pw").value;
 if(!KEY||KS!==pw+r.sal){
  if(!pw)throw "nopw";
  (m||document.getElementById("msg")).textContent="Computing key...";await new Promise(x=>setTimeout(x,30));
  KEY=pbkdf2(enc(pw),uh(r.sal),10000);KS=pw+r.sal}
 return KEY}
async function fwup(){
 const m=document.getElementById("msg"),f=document.getElementById("fw").files[0];
 if(!f){m.textContent="Choose the .bin file";return}
 if(!confirm("Upload "+f.name+" ("+f.size+" bytes)? The PLC must be in STOP; when done it restarts with the new program."))return;
 try{
  m.textContent="Reading the file...";await new Promise(x=>setTimeout(x,30));
  const fwb=new Uint8Array(await f.arrayBuffer()),h=hx(sha(fwb));
  const r=await(await fetch("/reto",{cache:"no-store"})).json();
  if(!r.ctrl){m.textContent=ERR.nodisp;return}
  const K=await key(r);
  m.textContent="Encrypting...";await new Promise(x=>setTimeout(x,30));
  const ke=hmac(K,cat(enc("WENC"),uh(r.n))),e=new Uint8Array(fwb.length);
  for(let o=0,n=0;o<fwb.length;o+=32,n++){const st=hmac(ke,be32(n));for(let j=0;j<32&&o+j<fwb.length;j++)e[o+j]=fwb[o+j]^st[j]}
  const o="fw:"+fwb.length+":"+h,t=hmac(K,cat(enc("WEB"),uh(r.n),enc(o)));
  const a=await(await fetch("/fwinicio?s="+fwb.length+"&h="+h+"&n="+r.n+"&t="+hx(t),{cache:"no-store"})).json();
  if(!a.ok){m.textContent=ERR[a.e]||"Error";if(a.e==="clave")KEY=null;return}
  await new Promise((ok,ko)=>{const x=new XMLHttpRequest();x.open("POST","/firmware");
   x.setRequestHeader("Content-Type","application/octet-stream");
   x.upload.onprogress=ev=>{if(ev.lengthComputable)m.textContent="Uploading: "+Math.floor(ev.loaded*100/ev.total)+" %"};
   x.onload=()=>{try{const j=JSON.parse(x.responseText);if(j.ok){m.textContent="Program uploaded. The board restarts...";ok()}else{m.textContent=ERR[j.e]||"Error";ko()}}catch(_){m.textContent="Unexpected answer";ko()}};
   x.onerror=()=>{m.textContent="The connection dropped during the upload";ko()};x.send(e)});
 }catch(err){m.textContent=err==="nopw"?"Type the password":"No answer from the board"}
}
)HTML";
#if defined(STAMPLC_WEB)
const char WEB_PAGE_B[] = R"HTML(async function netsave(){
 const m=document.getElementById("nmsg"),g=x=>document.getElementById(x).value.trim();
 const ss=document.getElementById("nssid").value,np=document.getElementById("npw").value,d=document.getElementById("ndhcp").checked?"1":"0";
 const ip=d==="1"?"":g("nip"),gw=d==="1"?"":g("ngw"),mk=d==="1"?"":g("nmk"),dn=d==="1"?"":g("ndn");
 const sb=enc(ss),pb=enc(np),re=/^\d{1,3}(\.\d{1,3}){3}$/;
 if(sb.length<1||sb.length>32){m.textContent="The network name must have 1 to 32 characters";return}
 if(np&&(pb.length<8||pb.length>63)){m.textContent="The Wi-Fi password must have 8 to 63 characters";return}
 if(d==="0"&&![ip,gw,mk,dn].every(x=>re.test(x))){m.textContent="Check IP, gateway, mask and DNS";return}
 if(!confirm("Save the network and restart the board? The PLC must be in STOP. Then open the page at the new address within 3 minutes; otherwise the board goes back to the previous network by itself."))return;
 try{
  const r=await(await fetch("/reto",{cache:"no-store"})).json();
  if(!r.ctrl){m.textContent=ERR.nodisp;return}
  const K=await key(r,m);
  const pe=new Uint8Array(pb.length);
  if(np){const kn=hmac(K,cat(enc("WNET"),uh(r.n)));for(let i=0;i<pb.length;i+=32){const st=hmac(kn,be32(i/32));for(let j=0;j<32&&i+j<pb.length;j++)pe[i+j]=pb[i+j]^st[j]}}
  const sh=hx(sb),ph=np?hx(pe):"",o="red:"+sh+":"+ph+":"+d+":"+ip+":"+gw+":"+mk+":"+dn;
  const t=hmac(K,cat(enc("WEB"),uh(r.n),enc(o)));
  const a=await(await fetch("/red?sh="+sh+"&pe="+ph+"&d="+d+"&ip="+ip+"&gw="+gw+"&mk="+mk+"&dn="+dn+"&n="+r.n+"&t="+hx(t),{cache:"no-store"})).json();
  if(a.ok){m.innerHTML=d==="0"?'Saved. The board restarts: open <a href="http://'+ip+'/">http://'+ip+'/</a> within 3 minutes to confirm it.':"Saved. The board restarts: read its new IP on the display and open the page within 3 minutes."}
  else{m.textContent=ERR[a.e]||"Error";if(a.e==="clave")KEY=null}
 }catch(e){m.textContent=e==="nopw"?"Type the board password (in Control)":"No answer from the board"}
}
async function netproj(){
 const m=document.getElementById("nmsg");
 if(!confirm("Delete the saved network and go back to the project one? The board restarts (PLC in STOP)."))return;
 try{
  const r=await(await fetch("/reto",{cache:"no-store"})).json();
  if(!r.ctrl){m.textContent=ERR.nodisp;return}
  const K=await key(r,m),t=hmac(K,cat(enc("WEB"),uh(r.n),enc("redproy")));
  const a=await(await fetch("/mando?c=redproy&n="+r.n+"&t="+hx(t),{cache:"no-store"})).json();
  if(a.ok)m.textContent="The board restarts with the project network.";else{m.textContent=ERR[a.e]||"Error";if(a.e==="clave")KEY=null}
 }catch(e){m.textContent=e==="nopw"?"Type the board password (in Control)":"No answer from the board"}
}
async function scan(){
 const m=document.getElementById("nmsg");m.textContent="Scanning networks (a few seconds)...";
 try{const l=await(await fetch("/redes",{cache:"no-store"})).json();
  const d=document.getElementById("nlist");d.innerHTML="";
  l.forEach(x=>{const b=document.createElement("button");b.className="b";b.style.background="#333";b.style.fontWeight="400";
   b.textContent=x.s+" ("+x.r+" dBm)";b.onclick=()=>{document.getElementById("nssid").value=x.s;m.textContent="Chosen: "+x.s};d.appendChild(b)});
  m.textContent=l.length?l.length+" networks: tap one to choose it":"No network found"}
 catch(e){m.textContent="No answer from the board"}
}
tab(TAB);(async function loop(){await tick();setTimeout(loop,250)})();
</script></body></html>
)HTML";
#endif

// Body in several consecutive parts (the page shares its JavaScript)
template <class C>
void webSendParts(C &c, const char *status, const char *type, const char *const parts[], size_t count) {
  size_t len = 0;
  for (size_t k = 0; k < count; ++k) len += strlen(parts[k]);
  char head[192];
  const int n = snprintf(head, sizeof(head),
                         "HTTP/1.1 %s\r\nContent-Type: %s\r\nContent-Length: %u\r\n"
                         "Cache-Control: no-store\r\nConnection: close\r\n\r\n",
                         status, type, static_cast<unsigned>(len));
  c.write(reinterpret_cast<const uint8_t *>(head), n);
  for (size_t k = 0; k < count; ++k) {
    const size_t plen = strlen(parts[k]);
    size_t sent = 0;
    while (sent < plen) {  // in pieces: sending over Wi-Fi accepts little at a time
      const size_t chunk = plen - sent > 1024 ? 1024 : plen - sent;
      const size_t w = c.write(reinterpret_cast<const uint8_t *>(parts[k]) + sent, chunk);
      if (w == 0) return;
      sent += w;
    }
  }
}

template <class C>
void webSend(C &c, const char *status, const char *type, const char *body, size_t len) {
  char head[192];
  const int n = snprintf(head, sizeof(head),
                         "HTTP/1.1 %s\r\nContent-Type: %s\r\nContent-Length: %u\r\n"
                         "Cache-Control: no-store\r\nConnection: close\r\n\r\n",
                         status, type, static_cast<unsigned>(len));
  c.write(reinterpret_cast<const uint8_t *>(head), n);
  size_t sent = 0;
  while (sent < len) {  // in pieces: sending over Wi-Fi accepts little at a time
    const size_t chunk = len - sent > 1024 ? 1024 : len - sent;
    const size_t w = c.write(reinterpret_cast<const uint8_t *>(body) + sent, chunk);
    if (w == 0) break;
    sent += w;
  }
}

#if defined(STAMPLC_WEB_WIFI) && defined(STAMPLC_OTA)
// Network saved from the web page (NVS "stamplc_net": "cfg" = confirmed, "new" = to try)
struct NetCfg {
  char ssid[33];
  char pwd[64];
  uint8_t dhcp;
  uint8_t ip[4], gw[4], mask[4], dns[4];
  uint32_t proj;  // fingerprint of the project network when it was saved
};
static uint8_t g_net_mode = 0;     // 0 = project network, 1 = saved, 2 = on trial
static NetCfg g_net_cur;           // the one in use if g_net_mode > 0
static uint32_t g_net_t0 = 0;      // start of the trial
constexpr uint32_t NET_TRY_MS = 180000;  // 3 minutes to confirm a new network
constexpr uint32_t AP_AUTO_MS = 300000;   // 5 minutes without connection: own Wi-Fi
constexpr uint32_t AP_KEEP_MS = 900000;   // with the network connected, the own Wi-Fi lasts 15 min
static bool g_ap_request = false;         // B at power-on
static uint32_t g_ap_t0 = 0;              // when the own Wi-Fi was started
static bool g_sta_lost = false;           // no connection to the network
static uint32_t g_sta_lost_ms = 0;        // since when
#endif

// JSON text in quotes, without control characters
#if defined(STAMPLC_WEB)
static void webJsonStr(char *out, size_t out_n, const char *in) {
  size_t o = 0;
  for (; *in && o + 3 < out_n; ++in) {
    const char ch = *in;
    if (static_cast<unsigned char>(ch) < 0x20) continue;
    if (ch == '"' || ch == '\\') out[o++] = '\\';
    out[o++] = ch;
  }
  out[o] = '\0';
}

void webSendStatus(WiFiClient &c) {
  const int ota =
#if defined(STAMPLC_OTA)
      g_ota_pct;
#else
      -1;
#endif
  const bool run = runtime_get_plc_state() == PLC_STATE_RUNNING;
#if defined(STAMPLC_ETH_IDF)
  const bool eth = netIsEthernet();
  const String eth_ip = eth ? ETH.localIP().toString() : String();
#else
  const bool eth = false;
  const String eth_ip;
#endif
#if defined(MBTCP_WIFI)
  const bool sta = WiFi.status() == WL_CONNECTED;
  bool ap = false;
  const char *ap_name = "";
#if defined(STAMPLC_OTA)
  ap = g_ap_active;
  if (ap) ap_name = g_ap_name;
#endif
  const String ip =
      eth ? eth_ip : ((!sta && ap) ? WiFi.softAPIP().toString() : WiFi.localIP().toString());
#else
  const String ip = eth_ip;
#endif
#if defined(STAMPLC_TOF)
  const int tof_on = g_tof_present ? 1 : 0, tof_ok = g_tof_ok ? 1 : 0, tof_mm = g_tof_mm;
#else
  const int tof_on = 0, tof_ok = 0, tof_mm = -1;
#endif
#if defined(STAMPLC_ENV3)
  const int env_ok = g_env_ok ? 1 : 0, env_t = g_env_temp_dc, env_h = g_env_hum_dp, env_p = g_env_pres_dh;
  const int env_on = 1;
#else
  const int env_on = 0, env_ok = 0, env_t = 0, env_h = 0, env_p = 0;
#endif
#if defined(MBTCP_WIFI)
  static const uint8_t k_proj_ip[] = {MBTCP_IP};
  bool dhcp = sizeof(k_proj_ip) < 4;  // the project without a fixed IP uses DHCP
  int red = 0;
#if defined(STAMPLC_OTA)
  red = g_net_mode;
  if (g_net_mode > 0) dhcp = g_net_cur.dhcp != 0;
#endif
  char ssid[72];
  webJsonStr(ssid, sizeof(ssid), WiFi.SSID().c_str());
  const String gw = WiFi.gatewayIP().toString(), mk = WiFi.subnetMask().toString(),
               dn = WiFi.dnsIP().toString();
#endif
  char b[768];
  int n = snprintf(b, sizeof(b),
      "{\"run\":%d,\"ota\":%d,\"ip\":\"%s\",\"rssi\":%d,\"rtc\":%d,\"hhmm\":%u,\"wday\":%u,"
      "\"in\":%u,\"out\":%u,\"btn\":%u,\"temp\":%d,\"vin\":%u,\"cur\":%d,\"up\":%lu,"
      "\"ds\":{\"on\":%d,\"ok\":%d,\"t\":%d},\"tof\":{\"on\":%d,\"ok\":%d,\"mm\":%d},"
      "\"env\":{\"on\":%d,\"ok\":%d,\"t\":%d,\"h\":%d,\"p\":%d}}",
      run ? 1 : 0, ota, ip.c_str(), static_cast<int>(g_wifi_rssi), g_rtc_ok ? 1 : 0,
      static_cast<unsigned>(g_rtc_hhmm), static_cast<unsigned>(g_rtc_wday),
      static_cast<unsigned>(g_in_bits), static_cast<unsigned>(g_out_p0_cache & 0x0F),
      static_cast<unsigned>(g_btn_bits), static_cast<int>(g_temp_dc), static_cast<unsigned>(g_vin_mv),
      static_cast<int>(g_cur_ma), static_cast<unsigned long>(millis() / 1000UL),
      g_ds_enabled ? 1 : 0, g_ds_ok ? 1 : 0, static_cast<int>(g_ds_temp_dc),
      tof_on, tof_ok, tof_mm, env_on, env_ok, env_t, env_h, env_p);
  if (n > 1 && n < static_cast<int>(sizeof(b))) {  // the network is added before the closing brace
    if (eth) {
      // With Ethernet, only the mark: 1 = Ethernet project (upload password),
      // 2 = Wi-Fi project that started on the cable (Wi-Fi password)
#if defined(MBTCP_WIFI)
      n += snprintf(b + n - 1, sizeof(b) - n + 1, ",\"eth\":2}") - 1;
#else
      n += snprintf(b + n - 1, sizeof(b) - n + 1, ",\"eth\":1}") - 1;
#endif
    }
#if defined(MBTCP_WIFI)
    else {
      n += snprintf(b + n - 1, sizeof(b) - n + 1,
                    ",\"red\":%d,\"ssid\":\"%s\",\"dhcp\":%d,\"gw\":\"%s\",\"mk\":\"%s\",\"dn\":\"%s\","
                    "\"sta\":%d,\"ap\":\"%s\"}",
                    red, ssid, dhcp ? 1 : 0, gw.c_str(), mk.c_str(), dn.c_str(), sta ? 1 : 0, ap_name) - 1;
    }
#endif
  }
  webSend(c, "200 OK", "application/json", b, n > 0 ? static_cast<size_t>(n) : 0);
}

#endif

// "GET /path?query HTTP/1.1" -> path and query (POST: the body is still to be read)
static bool webParseLine(const char *line, char *path, size_t path_n, char *query, size_t query_n,
                         bool &post) {
  const char *p;
  if (strncmp(line, "GET ", 4) == 0) { post = false; p = line + 4; }
  else if (strncmp(line, "POST ", 5) == 0) { post = true; p = line + 5; }
  else return false;
  size_t i = 0;
  while (*p && *p != ' ' && *p != '?' && i < path_n - 1) path[i++] = *p++;
  path[i] = '\0';
  i = 0;
  if (*p == '?') {
    ++p;
    while (*p && *p != ' ' && i < query_n - 1) query[i++] = *p++;
  }
  query[i] = '\0';
  return true;
}

#if defined(STAMPLC_WEB)
// Reads the first line of the request ("GET /path?query HTTP/1.1") and drops the headers.
bool webReadRequest(WiFiClient &c, char *path, size_t path_n, char *query, size_t query_n,
                    bool &post) {
  char line[512];
  size_t len = 0;
  bool first_done = false;
  uint8_t blank = 0;  // \r\n\r\n: end of the headers
  const uint32_t t0 = millis();
  while (c.connected() && millis() - t0 < WEB_REQ_TIMEOUT_MS) {
    if (!c.available()) {
      vTaskDelay(pdMS_TO_TICKS(2));
      continue;
    }
    const char ch = static_cast<char>(c.read());
    if (!first_done) {
      if (ch == '\n') {
        line[len] = '\0';
        first_done = true;
      } else if (ch != '\r' && len < sizeof(line) - 1) {
        line[len++] = ch;
      }
    }
    blank = (ch == '\r' || ch == '\n') ? blank + 1 : 0;
    if (first_done && blank >= 4) break;
  }
  if (!first_done) return false;
  return webParseLine(line, path, path_n, query, query_n, post);
}
#endif

#if defined(STAMPLC_OTA)
// --- RUN/STOP and set time, with password ---
constexpr uint32_t WEB_NONCE_MS = 30000;  // a challenge is valid for 30 s and only once
// Time requested from the web page: seconds since 2000-01-01 00:00:00 in local time; 0 = none.
// The PLC task writes it to the RTC (applyWebRtcSet), as owner of the I2C.
volatile uint32_t g_web_rtc_set = 0;

void applyWebRtcSet() {
  const uint32_t value = g_web_rtc_set;
  if (value == 0) return;
  g_web_rtc_set = 0;
  const uint32_t days = value / 86400UL;
  const uint32_t rem  = value % 86400UL;
  int32_t year = 0;
  uint32_t month = 0, day = 0;
  civilFromDays(static_cast<int32_t>(days) + 10957, year, month, day);  // 10957 days from 1970 to 2000
  const uint8_t wday0 = static_cast<uint8_t>((6 + days) % 7);           // 2000-01-01 was a Saturday
  rtcWrite(year, month, day, wday0, rem / 3600, (rem % 3600) / 60, rem % 60);
  g_sensors_read_once = false;  // read the RTC again on the next scan
}
static uint8_t g_web_nonce[16];
static uint32_t g_web_nonce_ms = 0;
static bool g_web_nonce_ok = false;
// How long the web task waits for the key if it is still being computed; if late, "espera"
constexpr uint32_t WEB_KEY_WAIT_MS = 3000;

static bool webCtrlAvailable() { return strlen(STAMPLC_OTA_PWD) >= 8; }

static void webHex(const uint8_t *b, size_t n, char *out) {
  static const char d[] = "0123456789abcdef";
  for (size_t i = 0; i < n; ++i) {
    out[2 * i] = d[b[i] >> 4];
    out[2 * i + 1] = d[b[i] & 0x0F];
  }
  out[2 * n] = '\0';
}

static int webHexVal(char ch) {
  if (ch >= '0' && ch <= '9') return ch - '0';
  if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
  if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
  return -1;
}

// Exactly 2*n hexadecimal digits
static bool webUnhex(const char *s, uint8_t *out, size_t n) {
  if (strlen(s) != 2 * n) return false;
  for (size_t i = 0; i < n; ++i) {
    const int hi = webHexVal(s[2 * i]), lo = webHexVal(s[2 * i + 1]);
    if (hi < 0 || lo < 0) return false;
    out[i] = static_cast<uint8_t>(hi << 4 | lo);
  }
  return true;
}

// Value of "name=" in the query (not decoded: only letters and digits)
static bool webQueryGet(const char *q, const char *name, char *out, size_t out_n) {
  const size_t nl = strlen(name);
  while (*q) {
    if (strncmp(q, name, nl) == 0 && q[nl] == '=') {
      q += nl + 1;
      size_t i = 0;
      while (*q && *q != '&' && i < out_n - 1) out[i++] = *q++;
      out[i] = '\0';
      return true;
    }
    while (*q && *q != '&') ++q;
    if (*q == '&') ++q;
  }
  return false;
}

template <class C>
static void webSendJsonText(C &c, const char *json) {
  webSend(c, "200 OK", "application/json", json, strlen(json));
}

template <class C>
static void webSendChallenge(C &c) {
  if (!webCtrlAvailable()) {
    webSendJsonText(c, "{\"ctrl\":0}");
    return;
  }
  otaRandom(g_web_nonce, sizeof(g_web_nonce));
  g_web_nonce_ms = millis();
  g_web_nonce_ok = true;
  char sal[33], n[33], b[96];
  webHex(g_ota_salt, sizeof(g_ota_salt), sal);
  webHex(g_web_nonce, sizeof(g_web_nonce), n);
  snprintf(b, sizeof(b), "{\"ctrl\":1,\"sal\":\"%s\",\"n\":\"%s\"}", sal, n);
  webSendJsonText(c, b);
}

template <class C>
static void webSendError(C &c, const char *e) {
  char b[48];
  snprintf(b, sizeof(b), "{\"ok\":0,\"e\":\"%s\"}", e);
  webSendJsonText(c, b);
}

// --- Wi-Fi network saved from the web page ---
#define STAMPLC_STR2(...) #__VA_ARGS__
#define STAMPLC_STR(...) STAMPLC_STR2(__VA_ARGS__)
#if defined(STAMPLC_WEB_WIFI)  // saved network, own Wi-Fi and network scan: Wi-Fi only
#ifndef MBTCP_SSID
#define MBTCP_SSID ""
#endif

// Fingerprint of the project network: if it changes (program with another network), the project wins
static uint32_t netProjHash() {
  const char *parts[] = {MBTCP_SSID, MBTCP_PWD, STAMPLC_STR(MBTCP_IP), STAMPLC_STR(MBTCP_GATEWAY),
                         STAMPLC_STR(MBTCP_SUBNET), STAMPLC_STR(MBTCP_DNS)};
  OtaSha256 s;
  otaShaInit(s);
  for (const char *p : parts) {
    otaShaAdd(s, (const uint8_t *)p, strlen(p));
    otaShaAdd(s, (const uint8_t *)"\n", 1);
  }
  uint8_t h[32];
  otaShaEnd(s, h);
  return (uint32_t)h[0] << 24 | (uint32_t)h[1] << 16 | (uint32_t)h[2] << 8 | h[3];
}

static bool netCfgRead(const char *k, NetCfg &n) {
  Preferences p;
  if (!p.begin("stamplc_net", true)) return false;
  const size_t len = p.getBytes(k, &n, sizeof(n));
  p.end();
  n.ssid[sizeof(n.ssid) - 1] = '\0';
  n.pwd[sizeof(n.pwd) - 1] = '\0';
  return len == sizeof(n) && n.ssid[0] != '\0';
}

static void netCfgWrite(const char *k, const NetCfg &n) {
  Preferences p;
  if (!p.begin("stamplc_net", false)) return;
  p.putBytes(k, &n, sizeof(n));
  p.end();
}

static void netCfgRemove(const char *k) {
  Preferences p;
  if (!p.begin("stamplc_net", false)) return;
  p.remove(k);
  p.end();
}

static void netCfgClearAll() {
  Preferences p;
  if (!p.begin("stamplc_net", false)) return;
  p.clear();
  p.end();
}

// At start-up (from modbus_tcp.cpp): first the network on trial, deleted from the NVS at once
// (so a restart or a power cut during the trial goes back to the old one); else the confirmed one.
static bool netCfgBegin() {
  NetCfg n;
  uint8_t mode = 0;
  if (netCfgRead("new", n)) {
    netCfgRemove("new");
    mode = 2;
  } else if (netCfgRead("cfg", n)) {
    mode = 1;
  } else {
    return false;
  }
  if (n.proj != netProjHash()) {  // the project brings another network: the project wins
    netCfgClearAll();
    Serial.println("[HAL:StamPLC] The project network has changed: the one saved from the web page is dropped");
    return false;
  }
  if (!n.dhcp) WiFi.config(IPAddress(n.ip), IPAddress(n.gw), IPAddress(n.mask), IPAddress(n.dns));
  WiFi.begin(n.ssid, n.pwd);
  g_net_cur = n;
  g_net_mode = mode;
  g_net_t0 = millis();
  Serial.printf("[HAL:StamPLC] Network saved from the web page%s: %s\n", mode == 2 ? " (on trial)" : "", n.ssid);
  return true;
}

// A request arrives through the network on trial: it is confirmed
static void netCfgConfirm() {
  if (g_net_mode != 2) return;
  netCfgWrite("cfg", g_net_cur);
  g_net_mode = 1;
  Serial.println("[HAL:StamPLC] New network confirmed");
}

// Not confirmed within NET_TRY_MS: restart, which starts with the previous network
static void netCfgWatch() {
  if (g_net_mode == 2 && millis() - g_net_t0 > NET_TRY_MS) {
    Serial.println("[HAL:StamPLC] New network not confirmed: back to the previous one");
    delay(100);
    ESP.restart();
  }
}

// Buttons at power-on: 0 = none or another combination, 1 = A and C (rescue), 2 = B only (own
// Wi-Fi). pressed: whether any button is down, whatever the combination.
static uint8_t netBootButtons(bool &pressed) {
  uint8_t raw = 0xFF;
  pressed = false;
  if (!i2cReadReg(STAMPLC_PI4IOE_ADDR, PI_REG_INPUT, raw)) return 0;
  pressed = (raw & BUTTON_MASK) != BUTTON_MASK;
  const bool a = ((raw >> 2) & 0x01) == 0, b = ((raw >> 1) & 0x01) == 0, c = (raw & 0x01) == 0;
  if (a && c && !b) return 1;
  if (b && !a && !c) return 2;
  return 0;
}

// RGB LED during start-up (active low); afterwards the program drives it again
static void netBootLed(uint8_t on_bits) {
  const uint8_t next = static_cast<uint8_t>((g_pi_out_cache | LED_MASK) & ~on_bits);
  if (i2cWriteReg(STAMPLC_PI4IOE_ADDR, PI_REG_OUTPUT, next)) g_pi_out_cache = next;
}

// At power-on, in the first 3 s: A and C held 1 s in a row delete the saved network
// (rescue, red LED); B held 1 s starts the own Wi-Fi (blue LED). The press only has to
// last 1 s at any time in the window, and it is read every 50 ms, so an early
// reading at 0 (pull-ups just enabled) triggers nothing. Without any button in the
// first 500 ms it waits no longer.
static void netCfgRescueCheck() {
  if (!g_pi4ioe_ok) return;
  const uint32_t t0 = millis();
  uint8_t held = 0;
  uint32_t since = t0;
  bool any = false, done = false;
  while (millis() - t0 < 3000) {
    delay(50);
    bool pressed = false;
    const uint8_t now = netBootButtons(pressed);
    if (pressed) any = true;
    if (now != held) {
      held = now;
      since = millis();
    } else if (held != 0 && millis() - since >= 1000) {
      done = true;
      break;
    }
    if (!any && millis() - t0 > 500) return;
  }
  if (!done) return;
  if (held == 1) {
    netCfgClearAll();
    netBootLed(1U << LED_R_BIT);
    Serial.println("[HAL:StamPLC] A + C at power-on: saved network deleted, using the project one");
  } else {
    g_ap_request = true;
    netBootLed(1U << LED_B_BIT);
    Serial.println("[HAL:StamPLC] B at power-on: starting the board's own Wi-Fi");
  }
  delay(1500);  // LED on: the button can be released now
  netBootLed(0);
}

// Own Wi-Fi, while still trying the network (AP + STA)
static void apStart(const char *why) {
  if (g_ap_active) return;
  uint8_t mac[6] = {0};
  WiFi.macAddress(mac);
  snprintf(g_ap_name, sizeof(g_ap_name), "StamPLC-%02X%02X", mac[4], mac[5]);
  WiFi.mode(WIFI_AP_STA);
  if (!WiFi.softAP(g_ap_name, MBTCP_PWD)) {
    Serial.println("[HAL:StamPLC] Could not start the board's own Wi-Fi");
    return;
  }
  g_ap_active = true;
  g_ap_t0 = millis();
  Serial.printf("[HAL:StamPLC] Own Wi-Fi %s (%s): http://%s/\n", g_ap_name, why,
                WiFi.softAPIP().toString().c_str());
}

static void apStop() {
  if (!g_ap_active) return;
  WiFi.softAPdisconnect(false);
  WiFi.mode(WIFI_STA);
  g_ap_active = false;
  Serial.println("[HAL:StamPLC] Own Wi-Fi off (the network is connected)");
}

// In the web task: start by B or after 5 min without network; stop when the network has been
// connected and the own Wi-Fi has lasted 15 minutes
static void apWatch() {
  const bool sta = WiFi.status() == WL_CONNECTED;
  if (sta) {
    g_sta_lost = false;
  } else if (!g_sta_lost) {
    g_sta_lost = true;
    g_sta_lost_ms = millis();
  }
  if (!g_ap_active) {
    if (g_ap_request && millis() > 5000) {  // B at power-on, once the network has started
      g_ap_request = false;
      apStart("button B");
    } else if (g_sta_lost && millis() - g_sta_lost_ms > AP_AUTO_MS) {
      apStart("no network");
    }
  } else if (sta && millis() - g_ap_t0 > AP_KEEP_MS) {
    apStop();
  }
}

// Nearby Wi-Fi networks, to choose on the page (takes a few seconds)
static void webSendScan(WiFiClient &c) {
  const int16_t n = WiFi.scanNetworks();
  char b[1400];
  size_t o = 0;
  o += snprintf(b + o, sizeof(b) - o, "[");
  for (int16_t i = 0; i < n && o < sizeof(b) - 90; ++i) {
    char ssid[72];
    webJsonStr(ssid, sizeof(ssid), WiFi.SSID(i).c_str());
    if (!ssid[0]) continue;
    o += snprintf(b + o, sizeof(b) - o, "%s{\"s\":\"%s\",\"r\":%d}", o > 1 ? "," : "", ssid,
                  static_cast<int>(WiFi.RSSI(i)));
  }
  o += snprintf(b + o, sizeof(b) - o, "]");
  WiFi.scanDelete();
  webSend(c, "200 OK", "application/json", b, o);
}

// "a.b.c.d" -> 4 bytes
static bool webParseIp(const char *s, uint8_t out[4]) {
  for (int i = 0; i < 4; ++i) {
    if (*s < '0' || *s > '9') return false;
    unsigned v = 0;
    int digits = 0;
    while (*s >= '0' && *s <= '9') {
      v = v * 10 + (*s++ - '0');
      if (++digits > 3 || v > 255) return false;
    }
    out[i] = static_cast<uint8_t>(v);
    if (i < 3) {
      if (*s != '.') return false;
      ++s;
    }
  }
  return *s == '\0';
}

// Checks challenge and signature of what was signed (text); sends the error if it fails
static bool webAuth(WiFiClient &c, const uint8_t nonce[16], const uint8_t tag[32], const char *signed_text,
                    OtaHmacKey &key) {
  if (g_ota_locked_until && (int32_t)(millis() - g_ota_locked_until) < 0) {
    webSendError(c, "bloqueado");
    return false;
  }
  g_ota_locked_until = 0;
  const bool fresh = g_web_nonce_ok && millis() - g_web_nonce_ms < WEB_NONCE_MS &&
                     otaEqual(nonce, g_web_nonce, 16);
  g_web_nonce_ok = false;
  if (!fresh) { webSendError(c, "reto"); return false; }
  if (!otaKeyWait(WEB_KEY_WAIT_MS)) { webSendError(c, "espera"); return false; }
  otaHmacKey(key, g_ota_key, sizeof(g_ota_key));
  uint8_t expect[32];
  otaHmac(key, (const uint8_t *)"WEB", 3, nonce, 16, (const uint8_t *)signed_text, strlen(signed_text),
          expect);
  if (!otaEqual(expect, tag, 32)) {
    if (++g_ota_fails >= OTA_MAX_FAILS) {
      g_ota_fails = 0;
      g_ota_locked_until = millis() + OTA_LOCKOUT_MS;
      if (!g_ota_locked_until) g_ota_locked_until = 1;
    }
    webSendError(c, "clave");
    return false;
  }
  g_ota_fails = 0;
  return true;
}

// /red?sh=SSIDHEX&pe=ENCRYPTEDPWD&d=0|1&ip=&gw=&mk=&dn=&n=&t=
// Signed: "red:" sh ":" pe ":" d ":" ip ":" gw ":" mk ":" dn. Empty password = the current one.
static void webNetSave(WiFiClient &c, const char *query) {
  if (!webCtrlAvailable()) { webSendError(c, "nodisp"); return; }
  char sh[72], pe[136], d[4], ip[20], gw[20], mk[20], dn[20], nhex[40], thex[72];
  uint8_t nonce[16], tag[32];
  if (!webQueryGet(query, "sh", sh, sizeof(sh)) || !webQueryGet(query, "pe", pe, sizeof(pe)) ||
      !webQueryGet(query, "d", d, sizeof(d)) || !webQueryGet(query, "ip", ip, sizeof(ip)) ||
      !webQueryGet(query, "gw", gw, sizeof(gw)) || !webQueryGet(query, "mk", mk, sizeof(mk)) ||
      !webQueryGet(query, "dn", dn, sizeof(dn)) || !webQueryGet(query, "n", nhex, sizeof(nhex)) ||
      !webQueryGet(query, "t", thex, sizeof(thex)) || !webUnhex(nhex, nonce, sizeof(nonce)) ||
      !webUnhex(thex, tag, sizeof(tag))) {
    webSendError(c, "orden");
    return;
  }
  NetCfg n;
  memset(&n, 0, sizeof(n));
  const size_t ssid_len = strlen(sh) / 2, pwd_len = strlen(pe) / 2;
  if (strlen(sh) % 2 || ssid_len < 1 || ssid_len > 32 || !webUnhex(sh, (uint8_t *)n.ssid, ssid_len) ||
      strlen(pe) % 2 || pwd_len > 63 || (pwd_len > 0 && pwd_len < 8) ||
      (strcmp(d, "0") != 0 && strcmp(d, "1") != 0)) {
    webSendError(c, "datos");
    return;
  }
  n.dhcp = d[0] == '1';
  if (!n.dhcp && (!webParseIp(ip, n.ip) || !webParseIp(gw, n.gw) || !webParseIp(mk, n.mask) ||
                  !webParseIp(dn, n.dns))) {
    webSendError(c, "datos");
    return;
  }
  uint8_t enc_pwd[64];
  if (pwd_len && !webUnhex(pe, enc_pwd, pwd_len)) { webSendError(c, "datos"); return; }

  char signed_text[320];
  snprintf(signed_text, sizeof(signed_text), "red:%s:%s:%s:%s:%s:%s:%s", sh, pe, d, ip, gw, mk, dn);
  OtaHmacKey key;
  if (!webAuth(c, nonce, tag, signed_text, key)) return;
  if (!otaPlcStopped()) { webSendError(c, "run"); return; }

  if (pwd_len) {  // decrypt: stream HMAC(Kn, i BE32) with Kn = HMAC(K, "WNET" | nonce)
    uint8_t kn[32], stream[32], cb[4];
    otaHmac(key, (const uint8_t *)"WNET", 4, nonce, 16, nullptr, 0, kn);
    OtaHmacKey knk;
    otaHmacKey(knk, kn, sizeof(kn));
    for (size_t i = 0; i < pwd_len; i += 32) {
      otaPutBe32(cb, static_cast<uint32_t>(i / 32));
      otaHmac(knk, cb, 4, nullptr, 0, nullptr, 0, stream);
      for (size_t j = 0; j < 32 && i + j < pwd_len; ++j) n.pwd[i + j] = static_cast<char>(enc_pwd[i + j] ^ stream[j]);
    }
    n.pwd[pwd_len] = '\0';
  } else {  // the current password
    strlcpy(n.pwd, g_net_mode > 0 ? g_net_cur.pwd : MBTCP_PWD, sizeof(n.pwd));
  }
  n.proj = netProjHash();
  netCfgWrite("new", n);
  webSendJsonText(c, "{\"ok\":1}");
  c.flush();
  delay(500);  // let the answer arrive before the restart
  ESP.restart();
}

#endif  // STAMPLC_WEB (network and own Wi-Fi)

template <class C>
static void webCommand(C &c, const char *query) {
  if (!webCtrlAvailable()) { webSendError(c, "nodisp"); return; }
  char cmd[8], val[12] = "", nhex[40], thex[72];
  uint8_t nonce[16], tag[32];
  if (!webQueryGet(query, "c", cmd, sizeof(cmd)) || !webQueryGet(query, "n", nhex, sizeof(nhex)) ||
      !webQueryGet(query, "t", thex, sizeof(thex)) || !webUnhex(nhex, nonce, sizeof(nonce)) ||
      !webUnhex(thex, tag, sizeof(tag))) {
    webSendError(c, "orden");
    return;
  }
  webQueryGet(query, "v", val, sizeof(val));
  enum { CMD_RUN, CMD_STOP, CMD_TIME, CMD_NET_PROJECT } what;
  uint32_t value = 0;
  if (strcmp(cmd, "run") == 0 && val[0] == '\0') what = CMD_RUN;
  else if (strcmp(cmd, "stop") == 0 && val[0] == '\0') what = CMD_STOP;
#if defined(STAMPLC_WEB_WIFI)
  else if (strcmp(cmd, "redproy") == 0 && val[0] == '\0') what = CMD_NET_PROJECT;
#endif
  else if (strcmp(cmd, "hora") == 0) {
    // Seconds since 2000 in local time, digits only and within 2000-2099
    size_t n = strlen(val);
    if (n == 0 || n > 10) { webSendError(c, "orden"); return; }
    for (size_t i = 0; i < n; ++i) {
      if (val[i] < '0' || val[i] > '9') { webSendError(c, "orden"); return; }
    }
    const unsigned long long v = strtoull(val, nullptr, 10);
    if (v == 0 || v >= 3155760000ULL) { webSendError(c, "orden"); return; }  // 100 years
    value = static_cast<uint32_t>(v);
    what = CMD_TIME;
  } else { webSendError(c, "orden"); return; }
  // What is signed: the command, and its value if it has one ("hora:789012345")
  char signed_cmd[24];
  if (val[0]) snprintf(signed_cmd, sizeof(signed_cmd), "%s:%s", cmd, val);
  else snprintf(signed_cmd, sizeof(signed_cmd), "%s", cmd);

  if (g_ota_locked_until && (int32_t)(millis() - g_ota_locked_until) < 0) {
    webSendError(c, "bloqueado");
    return;
  }
  g_ota_locked_until = 0;

  // The challenge is spent when used, whether it works or not
  const bool fresh = g_web_nonce_ok && millis() - g_web_nonce_ms < WEB_NONCE_MS &&
                     otaEqual(nonce, g_web_nonce, sizeof(nonce));
  g_web_nonce_ok = false;
  if (!fresh) { webSendError(c, "reto"); return; }

  if (!otaKeyWait(WEB_KEY_WAIT_MS)) { webSendError(c, "espera"); return; }  // same key as the OTA
  OtaHmacKey key;
  otaHmacKey(key, g_ota_key, sizeof(g_ota_key));
  uint8_t expect[32];
  otaHmac(key, (const uint8_t *)"WEB", 3, nonce, sizeof(nonce), (const uint8_t *)signed_cmd,
          strlen(signed_cmd), expect);
  if (!otaEqual(expect, tag, sizeof(tag))) {
    if (++g_ota_fails >= OTA_MAX_FAILS) {  // failures count together with the OTA ones
      g_ota_fails = 0;
      g_ota_locked_until = millis() + OTA_LOCKOUT_MS;
      if (!g_ota_locked_until) g_ota_locked_until = 1;
    }
    webSendError(c, "clave");
    return;
  }
  g_ota_fails = 0;
#if defined(STAMPLC_WEB_WIFI)
  if (what == CMD_NET_PROJECT) {  // delete the saved network and go back to the project one (in STOP)
    if (!otaPlcStopped()) { webSendError(c, "run"); return; }
    netCfgClearAll();
    webSendJsonText(c, "{\"ok\":1}");
    c.flush();
    delay(500);
    ESP.restart();
    return;
  }
#endif
  if (what == CMD_TIME) g_web_rtc_set = value;
  else runtime_request_plc_state(what == CMD_RUN ? PLC_STATE_RUNNING : PLC_STATE_STOPPED);
  webSendJsonText(c, "{\"ok\":1}");
}

// --- Program upload from the browser (STOP only) ---
constexpr uint32_t WEB_FW_START_MS = 30000;  // after /fwinicio, the POST must start within 30 s
static bool g_fw_active = false;
static uint32_t g_fw_size = 0;
static uint32_t g_fw_started_ms = 0;
static uint8_t g_fw_sha[32];
static OtaHmacKey g_fw_kenc;

// Opens the session: checks the signature and the state and reserves the partition
template <class C>
static void webFwStart(C &c, const char *query) {
  if (!webCtrlAvailable()) { webSendError(c, "nodisp"); return; }
  char shex[12], hhex[72], nhex[40], thex[72];
  uint8_t nonce[16], tag[32];
  if (!webQueryGet(query, "s", shex, sizeof(shex)) || !webQueryGet(query, "h", hhex, sizeof(hhex)) ||
      !webQueryGet(query, "n", nhex, sizeof(nhex)) || !webQueryGet(query, "t", thex, sizeof(thex)) ||
      !webUnhex(nhex, nonce, sizeof(nonce)) || !webUnhex(thex, tag, sizeof(tag)) ||
      !webUnhex(hhex, g_fw_sha, sizeof(g_fw_sha))) {
    webSendError(c, "orden");
    return;
  }
  const size_t sl = strlen(shex);
  if (sl == 0 || sl > 8) { webSendError(c, "orden"); return; }
  for (size_t i = 0; i < sl; ++i) {
    if (shex[i] < '0' || shex[i] > '9') { webSendError(c, "orden"); return; }
  }
  const uint32_t size = static_cast<uint32_t>(strtoul(shex, nullptr, 10));

  if (g_ota_locked_until && (int32_t)(millis() - g_ota_locked_until) < 0) {
    webSendError(c, "bloqueado");
    return;
  }
  g_ota_locked_until = 0;
  const bool fresh = g_web_nonce_ok && millis() - g_web_nonce_ms < WEB_NONCE_MS &&
                     otaEqual(nonce, g_web_nonce, sizeof(nonce));
  g_web_nonce_ok = false;
  if (!fresh) { webSendError(c, "reto"); return; }

  if (!otaKeyWait(WEB_KEY_WAIT_MS)) { webSendError(c, "espera"); return; }
  OtaHmacKey key;
  otaHmacKey(key, g_ota_key, sizeof(g_ota_key));
  char signed_cmd[88];  // "fw:" + size + ":" + sha in hexadecimal, as the page signs it
  char sha_lower[65];
  webHex(g_fw_sha, sizeof(g_fw_sha), sha_lower);
  snprintf(signed_cmd, sizeof(signed_cmd), "fw:%lu:%s", static_cast<unsigned long>(size), sha_lower);
  uint8_t expect[32];
  otaHmac(key, (const uint8_t *)"WEB", 3, nonce, sizeof(nonce), (const uint8_t *)signed_cmd,
          strlen(signed_cmd), expect);
  if (!otaEqual(expect, tag, sizeof(tag))) {
    if (++g_ota_fails >= OTA_MAX_FAILS) {
      g_ota_fails = 0;
      g_ota_locked_until = millis() + OTA_LOCKOUT_MS;
      if (!g_ota_locked_until) g_ota_locked_until = 1;
    }
    webSendError(c, "clave");
    return;
  }
  g_ota_fails = 0;

  if (!otaPlcStopped()) { webSendError(c, "run"); return; }
  if (g_ota_pct >= 0) { webSendError(c, "ocupado"); return; }
  if (g_fw_active) { Update.abort(); g_fw_active = false; }  // previous session not finished
  if (size == 0 || !Update.begin(size, U_FLASH)) { webSendError(c, "tamano"); return; }

  uint8_t ke[32];
  otaHmac(key, (const uint8_t *)"WENC", 4, nonce, sizeof(nonce), nullptr, 0, ke);
  otaHmacKey(g_fw_kenc, ke, sizeof(ke));
  g_fw_size = size;
  g_fw_started_ms = millis();
  g_fw_active = true;
  webSendJsonText(c, "{\"ok\":1}");
}

// An open session without POST expires: the partition is released
static void webFwExpire() {
  if (g_fw_active && millis() - g_fw_started_ms > WEB_FW_START_MS) {
    Update.abort();
    g_fw_active = false;
  }
}

// POST /firmware: the body is the encrypted program, exactly g_fw_size bytes
template <class C>
static void webFwData(C &c) {
  webFwExpire();
  if (!g_fw_active) { webSendError(c, "sesion"); return; }
  g_fw_active = false;
  if (!otaPlcStopped()) { Update.abort(); webSendError(c, "run"); return; }
  OtaSha256 sha;
  otaShaInit(sha);
  static uint8_t buf[1024];  // multiple of 32: each stream block falls whole in one piece
  uint8_t stream[32];
  uint32_t done = 0, counter = 0;
  const char *err = nullptr;
  g_ota_pct = 0;
  while (done < g_fw_size) {
    const size_t n = (g_fw_size - done) < sizeof(buf) ? (g_fw_size - done) : sizeof(buf);
    if (!otaRead(c, buf, n)) { err = "tiempo"; break; }
    for (size_t i = 0; i < n; i += 32) {
      uint8_t cb[4];
      otaPutBe32(cb, counter++);
      otaHmac(g_fw_kenc, cb, 4, nullptr, 0, nullptr, 0, stream);
      const size_t m = (n - i) < 32 ? (n - i) : 32;
      for (size_t j = 0; j < m; ++j) buf[i + j] ^= stream[j];
    }
    otaShaAdd(sha, buf, n);
    if (Update.write(buf, n) != n) { err = "flash"; break; }
    done += n;
    g_ota_pct = (int8_t)((uint64_t)done * 100 / g_fw_size);
  }
  if (!err) {
    uint8_t got[32];
    otaShaEnd(sha, got);
    if (!otaEqual(got, g_fw_sha, 32)) err = "hash";
    else if (!Update.end(false)) err = "flash";  // also validates the image
  }
  if (err) {
    Update.abort();
    g_ota_pct = -1;
    webSendError(c, err);
    return;
  }
  webSendJsonText(c, "{\"ok\":1}");
  c.flush();
  delay(300);  // let the answer reach the browser before the restart
  otaRestart();
}
#endif

#if defined(STAMPLC_WEB)
void webTask(void *) {
  static WiFiServer server(WEB_PORT);
  bool listening = false;
  for (;;) {
#if defined(STAMPLC_WEB_WIFI) && defined(STAMPLC_OTA)
    if (!netIsEthernet()) apWatch();  // on the cable, no own Wi-Fi
#endif
    bool can = netUp();
#if defined(STAMPLC_WEB_WIFI) && defined(STAMPLC_OTA)
    if (g_ap_active) can = true;
#endif
    if (can && !listening) {
      server.begin();
      listening = true;
    } else if (!can && listening) {
      server.end();
      listening = false;
    }
#if defined(STAMPLC_OTA)
    webFwExpire();
#endif
#if defined(STAMPLC_WEB_WIFI) && defined(STAMPLC_OTA)
    netCfgWatch();
#endif
    if (listening) {
      WiFiClient client = server.accept();
      if (client) {
        char path[32], query[448];
        bool post = false;
        if (webReadRequest(client, path, sizeof(path), query, sizeof(query), post)) {
#if defined(STAMPLC_WEB_WIFI) && defined(STAMPLC_OTA)
          // Arrives through the network on trial (not through the own Wi-Fi): it stays
          if (WiFi.status() == WL_CONNECTED && client.localIP() == WiFi.localIP()) netCfgConfirm();
#endif
          if (post) {
#if defined(STAMPLC_OTA)
            if (strcmp(path, "/firmware") == 0) webFwData(client);
            else
#endif
              webSend(client, "404 Not Found", "text/plain", "Not found", 9);
          } else if (strcmp(path, "/") == 0) {
            const char *const parts[] = {WEB_PAGE_A, WEB_JS, WEB_PAGE_B};
            webSendParts(client, "200 OK", "text/html; charset=utf-8", parts, 3);
          } else if (strcmp(path, "/estado.json") == 0) {
            webSendStatus(client);
#if defined(STAMPLC_OTA)
          } else if (strcmp(path, "/reto") == 0) {
            webSendChallenge(client);
          } else if (strcmp(path, "/mando") == 0) {
            webCommand(client, query);
          } else if (strcmp(path, "/fwinicio") == 0) {
            webFwStart(client, query);
#endif
#if defined(STAMPLC_WEB_WIFI) && defined(STAMPLC_OTA)
          } else if (strcmp(path, "/red") == 0) {
            webNetSave(client, query);
          } else if (strcmp(path, "/redes") == 0) {
            webSendScan(client);
#endif
          } else {
            webSend(client, "404 Not Found", "text/plain", "Not found", 9);
          }
        }
        client.flush();
        client.stop();
      }
    }
    vTaskDelay(pdMS_TO_TICKS(20));
  }
}

void webStartTask() {
  xTaskCreatePinnedToCore(webTask, "stamplc_web", 6144, nullptr, 1, nullptr, 0);
}
#endif  // STAMPLC_WEB

#endif
} // namespace

#if defined(STAMPLC_WEB_WIFI) && defined(STAMPLC_OTA)
// modbus_tcp.cpp: starts the Wi-Fi with the network saved from the web page, if there is one
extern "C" bool mbtcp_wifi_begin_override(void) { return netCfgBegin(); }
#endif

uint8_t pinMask_DIN[1]  = {0};
uint8_t pinMask_AIN[1]  = {0};
uint8_t pinMask_DOUT[4] = {0, 1, 2, 3};
uint8_t pinMask_AOUT[1] = {0};

extern "C" uint8_t set_hardware_pwm(uint8_t, float, float);

#if defined(STAMPLC_ETH_IDF)
// Software reset of the W5500 (MR.RST): when the ESP32 restarts the W5500 stays powered
// and keeps its state; this way the driver finds it as just powered on. CS is raised
// first, in case the restart cut a transfer half-way.
static uint8_t w5500Mr(uint8_t ctl, uint8_t val) {
  SPI.beginTransaction(SPISettings(8000000, MSBFIRST, SPI_MODE0));
  digitalWrite(MBETH_ESP_SPI_CS, LOW);
  SPI.transfer(0x00);  // address 0x0000: MR
  SPI.transfer(0x00);
  SPI.transfer(ctl);   // 0x04 write / 0x00 read, common registers
  const uint8_t r = SPI.transfer(val);
  digitalWrite(MBETH_ESP_SPI_CS, HIGH);
  SPI.endTransaction();
  return r;
}

// The GPIO interrupt service is installed through the "ipc" task of the core
// that asks for it, which has very little stack. If ETH (core 1) asks right after a software
// restart, the USB interrupts (core 1, connected since before) can overflow it.
// It is installed here from core 0, and ETH finds it already installed.
static volatile bool g_gpio_isr_done = false;
static void gpioIsrTask(void *) {
  gpio_install_isr_service(0);
  g_gpio_isr_done = true;
  vTaskDelete(nullptr);
}

static void gpioIsrInstallCore0() {
  xTaskCreatePinnedToCore(gpioIsrTask, "stamplc_isr", 3072, nullptr, 5, nullptr, 0);
  const uint32_t t0 = millis();
  while (!g_gpio_isr_done && millis() - t0 < 500) delay(1);
}

static void w5500SoftReset() {
  pinMode(MBETH_ESP_SPI_CS, OUTPUT);
  digitalWrite(MBETH_ESP_SPI_CS, HIGH);
  delayMicroseconds(50);
  SPI.begin(MBETH_ESP_SPI_SCK, MBETH_ESP_SPI_MISO, MBETH_ESP_SPI_MOSI, -1);
  w5500Mr(0x04, 0x80);
  const uint32_t t0 = millis();
  uint8_t mr = 0x80;
  while (((mr = w5500Mr(0x00, 0x00)) & 0x80) && millis() - t0 < 20) delay(1);
}
#endif

void hardwareInit() {
#if ARDUINO_USB_MODE && ARDUINO_USB_CDC_ON_BOOT
  // USB (HWCDC): with the cable in and nobody reading on the PC, each write waits for
  // room up to 20 x 100 ms (core 3.3.10). With 0 the text is dropped instead of
  // waiting, and a Serial.print in the PLC scan can no longer stop it (rule 5).
  Serial.setTxTimeoutMs(0);
#endif

  // Wi-Fi without power saving (modem sleep). With it, the radio dozes between beacons and
  // every request to the board (web page, Modbus, OTA) waits up to about 300 ms. Stored here,
  // before the Wi-Fi starts, and the core applies it every time the station starts.
  // The board is always powered, so the extra consumption does not matter.
  WiFi.setSleep(false);

  // G3 reset: resets the AW9523B, the PI4IOE5V6408 and the display together. The HAL gives it
  // and not the display library, so the expanders do not depend on it. Same
  // timings as that library: 10 ms low and 64 ms wait after releasing it.
  pinMode(STAMPLC_IOEXP_RST, OUTPUT);
  digitalWrite(STAMPLC_IOEXP_RST, LOW);
  delay(10);
  digitalWrite(STAMPLC_IOEXP_RST, HIGH);
  delay(64);

#if !defined(STAMPLC_OPT_NO_DISPLAY)
  displayInit();
#endif
#if defined(STAMPLC_ETH_IDF)
  gpioIsrInstallCore0();
  w5500SoftReset();
#endif


  // RS485 (PWR-485 connector): RX G39, TX G0. The direction (G46) is driven by the firmware
  // with MBSERIAL_TXPIN. Set here because the firmware opens Serial1 without giving pins.
  Serial1.setPins(39, 0);

  // Power the RGB LED
  pinMode(STAMPLC_RGB_PWR, OUTPUT);
  digitalWrite(STAMPLC_RGB_PWR, HIGH);
  delay(10);

  Wire.begin(STAMPLC_I2C_SDA, STAMPLC_I2C_SCL);

  ds18b20Init();
  rtcInit();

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
    Serial.println("[HAL:StamPLC] AW9523B init failed at 0x59");
  }

  // --- PI4IOE5V6408 ---
  bool pi_ok = true;
  // Buttons: inputs with internal pull-up
  pi_ok &= piClearBits(PI_REG_IO_DIR, BUTTON_MASK);
  pi_ok &= piSetBits(PI_REG_PULL_SEL, BUTTON_MASK);
  pi_ok &= piSetBits(PI_REG_PULL_EN, BUTTON_MASK);
  // LED: first off (1), then leave high impedance and switch to output
  pi_ok &= piSetBits(PI_REG_OUTPUT, LED_MASK);
  pi_ok &= piClearBits(PI_REG_HIGH_Z, LED_MASK);
  pi_ok &= piSetBits(PI_REG_IO_DIR, LED_MASK);
  // Display backlight: P7, active low -> on
  pi_ok &= piClearBits(PI_REG_OUTPUT, BACKLIGHT_MASK);
  pi_ok &= piClearBits(PI_REG_HIGH_Z, BACKLIGHT_MASK);
  pi_ok &= piSetBits(PI_REG_IO_DIR, BACKLIGHT_MASK);
  pi_ok &= i2cReadReg(STAMPLC_PI4IOE_ADDR, PI_REG_OUTPUT, g_pi_out_cache);

  g_pi4ioe_ok = pi_ok;
  if (!g_pi4ioe_ok) {
    Serial.println("[HAL:StamPLC] PI4IOE5V6408 init failed at 0x43");
  }
#if defined(STAMPLC_WEB_WIFI) && defined(STAMPLC_OTA)
  netCfgRescueCheck();  // A and C pressed at power-on: the network saved from the web page is deleted
#endif

#if !defined(STAMPLC_OPT_NO_DISPLAY)
  displayStartTask();
#endif
#if defined(STAMPLC_OTA)
  otaStartTask();
#endif
#if defined(STAMPLC_WEB)
  webStartTask();
#endif
#if defined(STAMPLC_PORTA)
  portaStartTask();
#endif
}

uint8_t set_hardware_pwm(uint8_t, float, float) {
  return 0;
}

void updateInputBuffers() {
  // --- Optocoupled inputs (AW9523B) ---
  if (g_aw9523_ok) {
    uint8_t raw_p0 = 0;
    uint8_t raw_p1 = 0;
    if (!awReadReg(REG_INPUT_P0, raw_p0) || !awReadReg(REG_INPUT_P1, raw_p1)) {
      g_aw9523_ok = false;
      Serial.println("[HAL:StamPLC] I2C read failed on the inputs");
    } else {
      // IN1..IN4 = P0_4..P0_7 -> %IX0.0..%IX0.3
      // IN5..IN8 = P1_4..P1_7 -> %IX0.4..%IX0.7
      g_in_bits = static_cast<uint8_t>(((raw_p0 >> 4) & 0x0F) | (raw_p1 & 0xF0));
      for (int i = 0; i < 4; ++i) {
        setInputBit(0, i, (raw_p0 >> (4 + i)) & 0x01);
        setInputBit(0, 4 + i, (raw_p1 >> (4 + i)) & 0x01);
      }
    }
  }

  // --- Buttons (PI4IOE5V6408), active low -> 1 = pressed ---
  if (g_pi4ioe_ok) {
    uint8_t raw = 0;
    if (!i2cReadReg(STAMPLC_PI4IOE_ADDR, PI_REG_INPUT, raw)) {
      g_pi4ioe_ok = false;
      Serial.println("[HAL:StamPLC] I2C read failed on the buttons");
    } else {
      // A = P2 -> %IX1.0, B = P1 -> %IX1.1, C = P0 -> %IX1.2
      const uint8_t bits[3] = {2, 1, 0};
      uint8_t btn = 0;
      for (int i = 0; i < 3; ++i) {
        const bool pressed = ((raw >> bits[i]) & 0x01) == 0;
        setInputBit(1, i, pressed);
        if (pressed) btn |= static_cast<uint8_t>(1U << i);
      }
      g_btn_bits = btn;
    }
  }

  // --- Sensors (every 500 ms): %IW0 temp (0.1 C), %IW1 VIN (mV), %IW2 IO connector output current (mA) ---
  readSensors();
  setInputWord(0, static_cast<IEC_UINT>(g_temp_dc));
  setInputWord(1, g_vin_mv);
  setInputWord(2, static_cast<IEC_UINT>(g_cur_ma));
  // --- RTC: %IX1.3 time valid, %IW3 HHMM, %IW4 weekday (1 = Monday ... 7 = Sunday) ---
  setInputBit(1, 3, g_rtc_ok);
  // %IX1.4: RTC backup battery low
  setInputBit(1, 4, g_rtc_bat_low);
  // %IX1.5: time synchronised by NTP in the last 3 h
  setInputBit(1, 5, g_ntp_synced);
  // --- Optional sensors: each value goes to the address of its row (ROW_*). In brackets,
  // the address with all the rows of STAMPLC.md ---
  // DS18B20 probe: answers (%IX1.6), temperature (0.1 C, signed integer) (%IW6)
  setInputBitRow(ROW_DS_OK, g_ds_ok);
  setInputWordRow(ROW_DS_TEMP, static_cast<IEC_UINT>(g_ds_temp_dc));
#if defined(STAMPLC_TOF)
  // ToF present with a valid measure (%IX1.7); distance in mm, -1 without measure (%IW7)
  setInputBitRow(ROW_TOF_OK, g_tof_ok);
  setInputWordRow(ROW_TOF_MM, static_cast<IEC_UINT>(g_tof_mm));
#endif
#if defined(STAMPLC_ENV3)
  // ENV-III answers (%IX2.0); temperature (0.1 C, signed) (%IW8), humidity (0.1 %) (%IW9),
  // absolute pressure (0.1 hPa) (%IW10)
  setInputBitRow(ROW_ENV_OK, g_env_ok);
  setInputWordRow(ROW_ENV_TEMP, static_cast<IEC_UINT>(g_env_temp_dc));
  setInputWordRow(ROW_ENV_HUM, g_env_hum_dp);
  setInputWordRow(ROW_ENV_PRES, g_env_pres_dh);
#endif
  setInputWord(3, g_rtc_hhmm);
  setInputWord(4, g_rtc_wday);
  // --- Wi-Fi: %IW5 signal in dBm, signed integer (0 = not connected) ---
  setInputWord(5, static_cast<IEC_UINT>(g_wifi_rssi));
}

// PLC scan measure: "STAMPLC_CYCLE_STATS 1" in the hals.json define (comes at 0,
// off). The time between two calls to updateOutputBuffers(); every 5 s, over USB: minimum,
// average, maximum and how many went over STAMPLC_CYCLE_LONG_MS.
#if defined(STAMPLC_OPT_CYCLE_STATS)
#ifndef STAMPLC_CYCLE_LONG_MS
#define STAMPLC_CYCLE_LONG_MS 25
#endif
static void cycleStats() {
  static uint32_t last = 0, t0 = 0, n = 0, mn = UINT32_MAX, mx = 0, longs = 0;
  static uint64_t sum = 0;
  const uint32_t now = micros();
  if (last != 0) {
    const uint32_t d = now - last;
    ++n;
    sum += d;
    if (d < mn) mn = d;
    if (d > mx) mx = d;
    if (d > STAMPLC_CYCLE_LONG_MS * 1000UL) ++longs;
  } else {
    t0 = now;
  }
  last = now;
  if (n > 0 && now - t0 >= 5000000UL) {
    Serial.printf("[SCAN] min %.1f ms  avg %.1f ms  max %.1f ms  long (> %d ms) %lu\n",
                  mn / 1000.0, sum / 1000.0 / n, mx / 1000.0, STAMPLC_CYCLE_LONG_MS,
                  static_cast<unsigned long>(longs));
    t0 = now;
    n = 0;
    sum = 0;
    mn = UINT32_MAX;
    mx = 0;
    longs = 0;
  }
}
#endif

void updateOutputBuffers() {
#if defined(STAMPLC_OPT_CYCLE_STATS)
  cycleStats();
#endif
  updateRelays();
  updateLed();
  const IEC_UINT *const page = outputWord(2);
  g_disp_sel = (page != nullptr && *page <= 255) ? static_cast<uint8_t>(*page) : 0;
  applyRtcSet();
#if defined(STAMPLC_WEB) && defined(STAMPLC_OTA)
  applyWebRtcSet();  // time requested from the web page
#endif
}