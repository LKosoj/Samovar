"""Быстрое вращение при занятом меню, с библиотекой GyverEncoder из прошивки."""
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
LIB = ROOT / "libraries/GyverEncoder/src"
source = (ROOT / "Samovar.ino").read_text()
assert "setup_encoder_interrupts();" in source, "Повороты между опросами меню теряются"
assert "tick_encoder_turns();\n  encoder_getvalue();" in source
code = source[source.index("static QueueHandle_t encoderQueue"):source.index("void setup() {")]

arduino = r"""
#pragma once
#include <stdint.h>
using boolean = bool;
enum {INPUT, INPUT_PULLUP, CHANGE, ENC_CLK=0, ENC_DT=1, ENC_SW=2};
inline int pins[] = {1,1,1};
inline unsigned now = 100;
inline unsigned millis() { return now; }
inline int digitalRead(int i) { return pins[i]; }
inline void pinMode(int,int) {}
"""

test = r"""
#include <cassert>
#include <deque>
#include <GyverEncoder.h>
#define IRAM_ATTR
Encoder encoder(ENC_CLK, ENC_DT, ENC_SW, TYPE2);
void (*irq[2])();
void attachInterrupt(int pin, void (*fn)(), int mode) {
  assert(mode == CHANGE);
  irq[pin] = fn;
}
struct StaticQueue_t { std::deque<uint8_t> data; unsigned limit; };
using QueueHandle_t = StaticQueue_t*;
QueueHandle_t xQueueCreateStatic(unsigned n, int size, uint8_t*, QueueHandle_t q) {
  assert(size == 1);
  q->limit = n;
  return q;
}
void xQueueSendFromISR(QueueHandle_t q, uint8_t* value, void*) {
  if (q->data.size() < q->limit) q->data.push_back(*value);
}
bool xQueueReceive(QueueHandle_t q, uint8_t* value, int) {
  if (q->data.empty()) return false;
  *value = q->data.front();
  q->data.pop_front();
  return true;
}
@CODE@
void edge(int pin) {
  pins[pin] ^= 1;
  assert(irq[pin]);
  irq[pin]();
}
int main() {
  setup_encoder_interrupts();
  // За время обновления экрана основной цикл ни разу не вызван.
  for (int i=0; i<10; ++i) { edge(1); edge(0); edge(1); edge(0); }
  for (int i=0; i<6; ++i) { edge(0); edge(1); edge(0); edge(1); }
  pins[ENC_SW] = 0;
  edge(1); edge(0); edge(1); edge(0);
  pins[ENC_SW] = 1;
  for (int i=0; i<10; ++i) { tick_encoder_turns(); assert(encoder.isLeft()); }
  for (int i=0; i<6; ++i) { tick_encoder_turns(); assert(encoder.isRight()); }
  tick_encoder_turns();
  assert(encoder.isLeftH());
  now += 100;
  tick_encoder_turns();
  assert(!encoder.isClick() && !encoder.isLeft() && !encoder.isRight());
  now += 100;
  pins[ENC_SW] = 0;
  tick_encoder_turns();
  now += 100;
  pins[ENC_SW] = 1;
  tick_encoder_turns();
  assert(encoder.isClick());
}
"""
with tempfile.TemporaryDirectory() as tmp:
    path = Path(tmp)
    (path / "Arduino.h").write_text(arduino)
    (path / "test.cpp").write_text(test.replace("@CODE@", code))
    subprocess.run(["g++", "-std=c++17", "-I", tmp, "-I", str(LIB), str(path / "test.cpp"),
                    str(LIB / "GyverEncoder.cpp"), "-o", str(path / "test")], check=True)
    subprocess.run([str(path / "test")], cwd=tmp, check=True)
print("OK encoder turns")
