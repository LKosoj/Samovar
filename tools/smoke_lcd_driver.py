#!/usr/bin/env python3
"""Проверка LCD-драйвера с подменой I2C и часов."""
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
DRIVER = ROOT / 'libraries/LiquidCrystal_I2C_ESP32'

with tempfile.TemporaryDirectory() as tmp:
    tmp = Path(tmp)
    (tmp / 'Print.h').write_text('''#pragma once
#include <cstddef>
#include <cstdint>
class Print { public: virtual size_t write(uint8_t) = 0;
 size_t print(const char *s) { size_t n = 0; while (*s) n += write(*s++); return n; } };
''')
    (tmp / 'Arduino.h').write_text('''#pragma once
#include <cstdint>
#define B00000100 4
#define B00000010 2
#define B00000001 1
#define pgm_read_byte_near(p) (*(p))
void delay(unsigned long);
void delayMicroseconds(unsigned int);
''')
    (tmp / 'Wire.h').write_text('''#pragma once
#include <cstdint>
#include <vector>
class TwoWire { public:
 int starts = 0, fail = -1, failWrite = -1; uint8_t byte = 0; std::vector<uint8_t> bytes;
 void begin() { starts++; } void begin(uint8_t, uint8_t) { starts++; }
 void beginTransmission(uint8_t) {} size_t write(int b) { byte = b; if (failWrite == 0) { failWrite = -1; return 0; } if (failWrite > 0) failWrite--; return 1; }
 uint8_t endTransmission() { bytes.push_back(byte); if (fail == 0) { fail = -1; return 4; } if (fail > 0) fail--; return 0; }
};
extern TwoWire Wire;
''')
    (tmp / 'test.cpp').write_text(r'''
#include <cassert>
#include <vector>
#include <algorithm>
#include "Arduino.h"
#include "Wire.h"
TwoWire Wire;
std::vector<unsigned long> delays, micros;
void delay(unsigned long n) { delays.push_back(n); }
void delayMicroseconds(unsigned int n) { micros.push_back(n); }
#include "LiquidCrystal_I2C.cpp"
struct Op { int mode, value; };
std::vector<Op> ops() {
  assert(Wire.bytes.size() % 6 == 0);
  std::vector<Op> result;
  for (size_t i = 0; i < Wire.bytes.size(); i += 6)
    result.push_back({Wire.bytes[i] & 1, (Wire.bytes[i] & 0xf0) | (Wire.bytes[i+3] >> 4)});
  return result;
}
void reset() { Wire.bytes.clear(); delays.clear(); micros.clear(); }
void recovered(const std::vector<uint8_t>& init, size_t frameOps) {
  assert(Wire.bytes.size() == init.size() + frameOps * 6);
  assert(std::equal(init.begin(), init.end(), Wire.bytes.begin()));
  std::vector<uint8_t> frameBytes(Wire.bytes.begin() + init.size(), Wire.bytes.end());
  Wire.bytes.swap(frameBytes);
  auto operations = ops();
  assert(operations.size() == frameOps && operations[0].mode == 0 && operations[0].value == 0x80);
}
void frame(LiquidCrystal_I2C &lcd, const char *s, int row = 0) {
  lcd.beginFrame(); lcd.setCursor(0, row); lcd.print(s); lcd.endFrame();
}
int main() {
  LiquidCrystal_I2C lcd(0x27, 20, 4);
  lcd.init();
  assert(lcd.transferOk());
  assert(Wire.starts == 1);
  assert(std::find(delays.begin(), delays.end(), 50) != delays.end());
  assert(std::find(delays.begin(), delays.end(), 1000) != delays.end());
  auto coldBytes = Wire.bytes; auto coldMicros = micros;
  reset(); frame(lcd, "12345");
  auto initial = ops(); assert(initial.size() == 84);
  reset(); frame(lcd, "12345"); assert(Wire.bytes.empty());
  reset(); frame(lcd, "12346"); auto changed = ops();
  assert(changed.size() == 2 && changed[0].value == 0x84 && changed[1].value == '6');
  reset(); frame(lcd, "12"); auto shortened = ops();
  assert(shortened.size() == 4 && shortened[0].value == 0x82);
  for (size_t i=1; i<shortened.size(); i++) assert(shortened[i].value == ' ');
  reset(); lcd.beginFrame(); lcd.setCursor(0, 0); lcd.print("12"); lcd.setCursor(0, 1); lcd.print(">"); lcd.endFrame();
  auto focus = ops(); assert(focus.size() == 2 && focus[0].value == 0xc0 && focus[1].value == '>');
  reset(); lcd.beginFrame(); lcd.setCursor(0, 0); lcd.print("12"); lcd.setCursor(0, 2); lcd.print(">"); lcd.endFrame();
  focus = ops(); assert(focus.size() == 4 && focus[0].value == 0xc0 && focus[1].value == ' ' && focus[2].value == 0x94 && focus[3].value == '>');
  reset(); lcd.beginFrame(); lcd.setCursor(19, 3); lcd.print("ABC"); lcd.setCursor(0, 4); lcd.print("BAD"); lcd.endFrame();
  auto bounded = ops(); for (auto op : bounded) if (op.mode) assert(op.value != 'B' && op.value != 'C' && op.value != 'D');
  lcd.validateGlyphs(); assert(lcd.glyphsValid());
  reset(); lcd.rebegin(); assert(Wire.starts == 1); assert(!lcd.glyphsValid());
  assert(std::find(delays.begin(), delays.end(), 50) == delays.end());
  assert(std::find(delays.begin(), delays.end(), 1000) == delays.end());
  assert(Wire.bytes == coldBytes && micros == coldMicros);
  reset(); frame(lcd, "again"); assert(ops().size() == 84);
  lcd.validateGlyphs(); assert(lcd.glyphsValid());
  reset(); Wire.fail = 7; frame(lcd, "agAin"); assert(Wire.bytes.size() == 8);
  reset(); assert(lcd.prepareFrame()); assert(!lcd.glyphsValid());
  assert(Wire.starts == 1 && Wire.bytes == coldBytes);
  assert(std::find(delays.begin(), delays.end(), 50) == delays.end());
  assert(std::find(delays.begin(), delays.end(), 1000) == delays.end());
  reset(); frame(lcd, "agAin"); assert(ops().size() == 84);
  reset(); frame(lcd, "agAin"); assert(Wire.bytes.empty());
  reset(); lcd.setCursor(0, 0); lcd.print("raw"); assert(ops().size() == 4);
  reset(); frame(lcd, "agAin"); assert(ops().size() == 84);
  reset(); lcd.clear(); reset(); frame(lcd, "agAin"); assert(ops().size() == 84);
  reset(); Wire.fail = 0; frame(lcd, "X"); assert(Wire.bytes.size() == 1);
  reset(); Wire.fail = 1; frame(lcd, "X"); assert(Wire.bytes.size() == 2 && !lcd.transferOk());
  reset(); frame(lcd, "X"); recovered(coldBytes, 84);
  reset(); frame(lcd, "X"); assert(Wire.bytes.empty());
  reset(); Wire.failWrite = 1; frame(lcd, "Y"); assert(Wire.bytes.size() == 2);
  reset(); frame(lcd, "Y"); recovered(coldBytes, 84);
  reset(); Wire.fail = 4; lcd.setCursor(0, 0); assert(Wire.bytes.size() == 5 && !lcd.transferOk());
  lcd.print("raw"); lcd.noBacklight(); assert(Wire.bytes.size() == 5);
  reset(); frame(lcd, "Y"); recovered(coldBytes, 84);
  assert(lcd.transferOk());
  uint8_t glyph[8] = {1,2,3,4,5,6,7,8};
  lcd.validateGlyphs(); assert(lcd.glyphsValid());
  reset(); Wire.fail = 8; lcd.createChar(7, glyph);
  assert(Wire.bytes.size() == 9 && !lcd.transferOk() && !lcd.glyphsValid());
  lcd.createChar(6, glyph); lcd.command(1); assert(Wire.bytes.size() == 9);
  lcd.validateGlyphs(); assert(!lcd.glyphsValid());
  reset(); frame(lcd, "Y"); recovered(coldBytes, 84);
  reset(); frame(lcd, "Y"); assert(Wire.bytes.empty());
  const char glyphProgmem[8] = {1,2,3,4,5,6,7,8};
  lcd.validateGlyphs(); assert(lcd.glyphsValid());
  reset(); Wire.failWrite = 12; lcd.createChar(2, glyphProgmem);
  assert(Wire.bytes.size() == 13 && !lcd.transferOk() && !lcd.glyphsValid());
  lcd.createChar(1, glyphProgmem); assert(Wire.bytes.size() == 13);
  reset(); frame(lcd, "Y"); recovered(coldBytes, 84);
  for (int failure : {0, 7, 125}) {
    reset(); lcd.rebegin();
    reset(); Wire.fail = failure; frame(lcd, "full frame");
    assert(Wire.bytes.size() == static_cast<size_t>(failure + 1));
    reset(); frame(lcd, "full frame"); recovered(coldBytes, 84);
    assert(Wire.starts == 1);
    assert(std::find(delays.begin(), delays.end(), 50) == delays.end());
    assert(std::find(delays.begin(), delays.end(), 1000) == delays.end());
    reset(); frame(lcd, "full frame"); assert(Wire.bytes.empty());
  }
  LiquidCrystal_I2C small(0x27, 16, 2); small.begin(16, 2);
  reset(); frame(small, "hello"); assert(ops().size() == 34);
  reset(); frame(small, "hello"); assert(Wire.bytes.empty());
}
''')
    subprocess.run(['g++', '-std=c++11', '-DARDUINO=100', '-include', str(tmp / 'Arduino.h'),
                    '-I', str(tmp), '-I', str(DRIVER), str(tmp / 'test.cpp'), '-o', str(tmp / 'test')], check=True)
    subprocess.run([str(tmp / 'test')], check=True)
print('LCD driver: OK')
