#!/usr/bin/env python3
"""Проверка выдержек защиты регулятора через настоящее тело check_power_error()."""
import subprocess
import tempfile
from pathlib import Path

from smoke_helpers import I18N_INCLUDE, extract_function_body

ROOT = Path(__file__).resolve().parents[1]

HARNESS = r'''
#include <cmath>
#include <cstdint>
#include <iostream>
#include <string>
#define SAMOVAR_USE_POWER
#define portENTER_CRITICAL(mux) ((void)0)
#define portEXIT_CRITICAL(mux) ((void)0)
using String = std::string;
uint32_t kvicLastValidMs = 1;
using std::abs;
constexpr int ALARM_MSG = 0;
constexpr const char* POWER_SLEEP_MODE = "SLEEP";
constexpr const char* POWER_WORK_MODE = "WORK";
struct { bool CheckPower = true; } SamSetup;
bool PowerOn = true;
bool reg_online = true;
uint32_t last_reg_online = 1;
uint32_t nowMs = 1;
uint32_t millis() { return nowMs; }
String mode = POWER_WORK_MODE;
bool current_power_mode_is(const char* value) { return mode == value; }
float current_power_volt = 0;
float target_power_volt = 0;
float requestedVoltage = 0;
int power_err_cnt = 0;
int stops = 0;
String reason;
enum { UI_CONTROL_SOURCE_UNKNOWN };
void set_current_power(float value, void*, int) { requestedVoltage = value; }
int warnings = 0;
void SendMsg(const String&, int) { warnings++; }
void request_emergency_stop(const String& value) {
  stops++;
  reason = value;
  PowerOn = false;
}
void check_power_error() {
@BODY@
}
int failures = 0;
void check(bool condition, const char* message) {
  if (!condition) { std::cerr << "FAIL: " << message << '\n'; failures++; }
}
void reset(float target, float actual) {
  PowerOn = true;
  SamSetup.CheckPower = true;
  reg_online = true;
  mode = POWER_WORK_MODE;
  target_power_volt = target;
  current_power_volt = actual;
  power_err_cnt = 0;
  stops = 0;
  warnings = 0;
  requestedVoltage = 0;
  reason.clear();
}
int main() {
  for (float target : {100.0f, 200.0f}) {
    reset(target, 0);
    for (int attempt = 1; attempt <= 25; ++attempt) {
      check_power_error();
      if (attempt == 6) check(requestedVoltage == 0, "преждевременный повтор команды");
      if (attempt == 7) check(requestedVoltage == target, "пропущен повтор команды");
    }
    check(stops == 0, "нулевой выход не должен обходить штатную выдержку ошибки");
    check(requestedVoltage == target, "повтор команды должен использовать текущую уставку");
    check_power_error();
    check(stops == 1 && !PowerOn,
          "нулевой выход при ненулевой уставке обязан вызвать аварийное отключение");
    check(reason == "Аварийное отключение! Ошибка управления нагревателем.",
          "нулевой выход должен сообщать об ошибке управления нагревателем");

    reset(target, target * 0.9f);
    for (int attempt = 0; attempt < 30; attempt++) check_power_error();
    check(stops == 0 && power_err_cnt == 0, "допустимое отклонение не должно давать аварию");
  }
  for (uint32_t start : {1000U, UINT32_MAX - 20000U}) {
    reset(210, 210);
    kvicLastValidMs = last_reg_online = start;
    reg_online = false;
    for (int second = 1; second <= 43; ++second) {
      nowMs = start + second * 1000U;
      check_power_error();
      check(warnings == (second < 32 ? 0 : 1), "изменился срок предупреждения о потере связи");
    }
    check(stops == 0 && power_err_cnt == 13, "преждевременное отключение при потере связи");
    nowMs = start + 44000U;
    check_power_error();
    check(stops == 1 && !PowerOn, "нет отключения на 14-й проверке без связи");
  }
  reset(210, 210);
  kvicLastValidMs = 1000;
  for (int second = 1; second <= 44; ++second) {
    last_reg_online = nowMs = 1000 + second * 1000U;
    check_power_error();
    check(stops == (second == 44), "неверная выдержка при непрерывных ответах вне диапазона");
  }
  check(warnings == 0 && reason == "Аварийное отключение! Ошибка управления нагревателем.",
        "при приходящих ответах нельзя сообщать об обрыве связи");
  reset(210, 210);
  kvicLastValidMs = nowMs;
  for (int second = 1; second <= 44; ++second) {
    last_reg_online = nowMs += 1000;
    if (second == 44) kvicLastValidMs = nowMs;
    check_power_error();
  }
  check(stops == 0 && power_err_cnt == 0, "исправное измерение должно сбрасывать отсчёт");
  for (int disabled = 0; disabled < 5; disabled++) {
    reset(150, 0);
    if (disabled == 0) target_power_volt = 0;
    if (disabled == 1) mode = POWER_SLEEP_MODE;
    if (disabled == 2) PowerOn = false;
    if (disabled == 3) SamSetup.CheckPower = false;
    if (disabled == 4) current_power_volt = -1;
    for (int attempt = 0; attempt < 30; attempt++) check_power_error();
    check(stops == 0 && power_err_cnt == 0, "отключённый нагрев или контроль не должны давать аварию");
  }
  if (failures) return 1;
  std::cout << "power regulator zero output checks passed\n";
}
'''


def build_harness() -> str:
    body = extract_function_body(
        (ROOT / "power_regulator.h").read_text(encoding="utf-8"),
        "void check_power_error()")
    return I18N_INCLUDE + "\n" + HARNESS.replace("@BODY@", body)


def main() -> int:
    with tempfile.TemporaryDirectory(prefix="samovar-power-zero-") as directory:
        source = Path(directory) / "test.cpp"
        binary = Path(directory) / "test"
        source.write_text(build_harness(), encoding="utf-8")
        subprocess.run(["g++", "-std=c++11", "-Wall", "-Wextra", "-Werror",
                        str(source), "-o", str(binary)], check=True)
        return subprocess.run([str(binary)], check=False).returncode


if __name__ == "__main__":
    raise SystemExit(main())
