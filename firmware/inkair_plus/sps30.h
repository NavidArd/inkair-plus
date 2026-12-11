// Ink Air Plus - Sensirion SPS30 particle sensor, I2C interface. No hardware calls in here: the two bus
// functions and the wait come from the caller, so the same code runs on the device and in the PC test.
//
// Commands and timings are from the Sensirion SPS30 datasheet (I2C, address 0x69, at most 100 kHz):
//   0x0010 start measurement (argument 0x03 = values as big-endian floats)   0x0104 stop measurement
//   0x0202 data-ready flag   0x0300 read measured values (10 floats)          0x5607 start fan cleaning
//   0x1001 sleep, 0x1103 wake up (sensor firmware 2.0 or newer)               0xD100 firmware version
//   0xD206 device status register (sensor firmware 2.2 or newer)              0xD304 reset
// Every two data bytes are followed by a CRC-8 (polynomial 0x31, start value 0xFF).
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <string.h>

struct Sps30Bus {
  bool (*write)(const uint8_t* data, size_t n);   // START, address + W, data, STOP; false = not acknowledged
  bool (*read)(uint8_t* data, size_t n);          // START, address + R, data, STOP
  void (*wait)(uint32_t ms);
};

struct Sps30Values { float pm1 = 0, pm25 = 0, pm4 = 0, pm10 = 0, typical_um = 0; };

class Sps30 {
 public:
  explicit Sps30(const Sps30Bus& bus) : bus_(bus) {}

  static uint8_t crc8(const uint8_t* d, size_t n) {
    uint8_t crc = 0xFF;
    for (size_t i = 0; i < n; ++i) {
      crc ^= d[i];
      for (int b = 0; b < 8; ++b) crc = (crc & 0x80) ? (uint8_t)((crc << 1) ^ 0x31) : (uint8_t)(crc << 1);
    }
    return crc;
  }

  // Wakes the sensor from its sleep mode. A sensor that is not asleep ignores it. The first command only
  // switches the interface on and is not acknowledged, so its result is not looked at.
  void wake() {
    command(0x1103);
    command(0x1103);
    bus_.wait(6);
  }

  // Fan and laser on. Values come once a second from about one second later.
  bool start() {
    const uint8_t arg[2] = {0x03, 0x00};
    if (commandWithArgs(0x0010, arg, 2)) { bus_.wait(20); return true; }
    stop();                                        // refused: probably still measuring after a reset of the ESP32
    bool ok = commandWithArgs(0x0010, arg, 2);
    bus_.wait(20);
    return ok;
  }
  bool stop() { bool ok = command(0x0104); bus_.wait(20); return ok; }
  bool sleep() { bool ok = command(0x1001); bus_.wait(6); return ok; }   // from idle only; older sensors do not know it
  bool startFanCleaning() { bool ok = command(0x5607); bus_.wait(6); return ok; }   // while measuring: 10 s at full speed

  bool dataReady(bool& ready) {
    uint8_t b[3];
    if (!query(0x0202, b, 3) || crc8(b, 2) != b[2]) return false;
    ready = b[1] == 0x01;
    return true;
  }

  // Mass concentrations in ug/m3 and the typical particle size in um.
  bool read(Sps30Values& v) {
    uint8_t b[60];
    if (!query(0x0300, b, 60)) return false;
    float f[10];
    for (int i = 0; i < 10; ++i) {
      const uint8_t* p = b + i * 6;
      if (crc8(p, 2) != p[2] || crc8(p + 3, 2) != p[5]) return false;
      uint32_t u = ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[3] << 8) | (uint32_t)p[4];
      memcpy(&f[i], &u, 4);
    }
    v.pm1 = f[0]; v.pm25 = f[1]; v.pm4 = f[2]; v.pm10 = f[3]; v.typical_um = f[9];
    return true;
  }

  bool version(uint8_t& major, uint8_t& minor) {
    uint8_t b[3];
    if (!query(0xD100, b, 3) || crc8(b, 2) != b[2]) return false;
    major = b[0]; minor = b[1];
    return true;
  }

  // Bit 21: fan speed out of range, bit 5: laser failure, bit 4: fan failure. 0 = healthy.
  bool status(uint32_t& reg) {
    uint8_t b[6];
    if (!query(0xD206, b, 6) || crc8(b, 2) != b[2] || crc8(b + 3, 2) != b[5]) return false;
    reg = ((uint32_t)b[0] << 24) | ((uint32_t)b[1] << 16) | ((uint32_t)b[3] << 8) | (uint32_t)b[4];
    return true;
  }

 private:
  bool command(uint16_t cmd) {
    const uint8_t b[2] = {(uint8_t)(cmd >> 8), (uint8_t)cmd};
    return bus_.write(b, 2);
  }
  bool commandWithArgs(uint16_t cmd, const uint8_t* arg, size_t n) {   // n = 2
    uint8_t b[5] = {(uint8_t)(cmd >> 8), (uint8_t)cmd, arg[0], arg[1], 0};
    b[4] = crc8(arg, n);
    return bus_.write(b, 5);
  }
  bool query(uint16_t cmd, uint8_t* out, size_t n) {
    if (!command(cmd)) return false;
    bus_.wait(3);
    return bus_.read(out, n);
  }
  Sps30Bus bus_;
};
