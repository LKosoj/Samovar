#!/usr/bin/env python3
"""Поведенческая проверка append_data() (FS.ino): изменения показаний и пропуски.

Файловый лог содержит дату и четыре температуры. Давление и номер программы
не вызывают запись. После успешной записи LogPrevTemp должен соответствовать
всей строке, включая пропуски.

Тело append_data() (FS.ino) вытаскивается через extract_function_body
дословно и подставляется в host-харнесс (образец -
tools/smoke_alarm_tank_overheat_escalation.py). Внешние зависимости
(SPIFFS/File/log_file_lock/format_float/SendMsg/vTaskDelay/...) - заглушки,
как и в образце; сама логика выбора момента записи и порядок колонок CSV -
код, скопированный компилятором из настоящего файла, не переписанный тестом.

Инварианты:
  1) меняется только Pipe -> в CSV-строке все четыре температуры в порядке
     Steam,Pipe,Water,Tank, и LogPrevTemp обновляется ТОЛЬКО у Pipe.
  2) одновременно меняются Water и давление -> обновляется только Water.
  3) изменения давления и программы без изменений температур не пишутся.
"""
import subprocess
import sys
import tempfile
from pathlib import Path

from smoke_helpers import extract_function_body

ROOT = Path(__file__).resolve().parents[1]

FUNCTION_SIGNATURE = "String append_data() {"
# T2 (blynk-log-channel.md): базовые 7 полей вынесены в отдельную функцию (переиспользуется
# build_idle_v34_line() для V34 в простое) - append_data() теперь зовёт её, а не собирает
# строку инлайн, поэтому харнесс обязан взять и её тело настоящим, а не заглушкой.
BASE_FIELDS_SIGNATURE = (
    "static String format_log_base_fields(const float sensorTemp[], float pressure, uint8_t programNum, bool fileLog)"
)

HARNESS_TEMPLATE = r'''
#include <math.h>
#include <cstdint>
#include <cstdio>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

using TickType_t = int;
#define pdMS_TO_TICKS(x) (x)
#define portTICK_PERIOD_MS 1
#define F(x) (x)

class String {
 public:
  String() = default;
  String(const char* text) : value_(text ? text : "") {}
  String(const std::string& text) : value_(text) {}
  String(int v) : value_(std::to_string(v)) {}
  String(unsigned v) : value_(std::to_string(v)) {}
  String(unsigned long v) : value_(std::to_string(v)) {}
  String operator+(const char* text) const { return String(value_ + (text ? text : "")); }
  String operator+(const String& other) const { return String(value_ + other.value_); }
  String& operator+=(const char* text) { value_ += (text ? text : ""); return *this; }
  String& operator+=(const String& other) { value_ += other.value_; return *this; }
  String& operator+=(int v) { value_ += std::to_string(v); return *this; }
  size_t length() const { return value_.size(); }
  const std::string& value() const { return value_; }
  int indexOf(char c) const { auto n = value_.find(c); return n == std::string::npos ? -1 : static_cast<int>(n); }
  bool endsWith(const char* suffix) const { std::string tail(suffix); return value_.size() >= tail.size() && value_.compare(value_.size()-tail.size(), tail.size(), tail)==0; }
  void remove(size_t start) { value_.erase(start); }

 private:
  std::string value_;
};

struct DSSensor {
  float avgTemp = 0.0f;
  float LogPrevTemp = 0.0f;
  bool valid = true;
};
bool sensor_valid(const DSSensor& sensor) { return sensor.valid; }

static const uint8_t DS_LOGGED_SENSOR_COUNT = 4;

static DSSensor SteamSensor;
static DSSensor PipeSensor;
static DSSensor WaterSensor;
static DSSensor TankSensor;

DSSensor* const sensorList[DS_LOGGED_SENSOR_COUNT] = {
    &SteamSensor, &PipeSensor, &WaterSensor, &TankSensor};

static bool data_log_ready = true;
static String Crt = "2026-08-23T00:00:00";
static float bme_pressure = 0.0f;
static uint8_t ProgramNum = 0;
static volatile uint32_t log_write_seq = 0;
static uint32_t used_byte = 0;
static uint32_t total_byte = 100000;

#define WRITE_PROGNUM_IN_LOG

// Заглушка форматирования: реальный format_float (sensorinit.h) не является
// предметом этого теста, важно лишь, что каждое число превращается в СВОЙ
// узнаваемый текст, чтобы проверять порядок колонок CSV.
static String format_float(float v, int d) {
  char buf[32];
  std::snprintf(buf, sizeof(buf), "%.*f", d, v);
  return String(buf);
}

static bool log_file_lock(TickType_t timeout = pdMS_TO_TICKS(50)) { (void)timeout; return true; }
static void log_file_unlock(bool locked) { (void)locked; }

static int runtimeLockBalance = 0;
static int runtimeLockCalls = 0;
static int runtimeUnlockCalls = 0;
static bool runtime_state_lock(TickType_t timeout = pdMS_TO_TICKS(50)) {
  (void)timeout;
  runtimeLockCalls++;
  runtimeLockBalance++;
  return true;
}
static void runtime_state_unlock(bool locked) {
  if (!locked) return;
  runtimeUnlockCalls++;
  runtimeLockBalance--;
}

struct SerialStub {
  void println(const char* text) { (void)text; }
};
static SerialStub Serial;

struct FileStub {
  bool ok = true;
  operator bool() const { return ok; }
  // println(const String&) ядра ESP32 = print(s) (s.length() байт) + println() ("\r\n",
  // 2 байта) - тот же расчёт, что и в новом условии успеха внутри append_data().
  size_t println(const String& text) { return text.length() + 2; }
};
static FileStub fileToAppend;

// Бюджет свободного места - предмет отдельного теста
// (smoke_append_data_space_budget.py); здесь достаточно заглушки, не наблюдающей за
// SPIFFS/локом, чтобы не размывать фокус этого теста (порядок колонок CSV).
static void enforce_data_log_free_space_budget() {}

@BASE_FIELDS_BODY@

String append_data() {
@BODY@
}

static int failures = 0;

static void check(bool condition, const std::string& message) {
  if (!condition) {
    std::cerr << "FAIL: " << message << '\n';
    failures++;
  }
}

static void reset_fixture() {
  SteamSensor.avgTemp = 20.0f;
  PipeSensor.avgTemp = 20.0f;
  WaterSensor.avgTemp = 20.0f;
  TankSensor.avgTemp = 20.0f;
  SteamSensor.LogPrevTemp = 20.0f;
  PipeSensor.LogPrevTemp = 20.0f;
  WaterSensor.LogPrevTemp = 20.0f;
  TankSensor.LogPrevTemp = 20.0f;
  bme_pressure = 750.0f;
  ProgramNum = 3;
  data_log_ready = true;
}

static std::vector<std::string> split_csv(const std::string& csv) {
  std::vector<std::string> fields;
  std::string current;
  for (char ch : csv) {
    if (ch == ',') {
      fields.push_back(current);
      current.clear();
    } else {
      current += ch;
    }
  }
  fields.push_back(current);
  return fields;
}

// Инвариант 1: меняется только Pipe -> все четыре температуры в CSV в
// порядке Steam,Pipe,Water,Tank, LogPrevTemp обновился только у Pipe.
static void test_pipe_only_change_orders_columns_and_updates_only_pipe() {
  reset_fixture();
  PipeSensor.avgTemp = 55.5f;  // изменился, остальные - нет

  String result = append_data();
  std::vector<std::string> fields = split_csv(result.value());

  check(fields.size() == 5, "CSV-строка должна содержать дату и ровно 4 температуры");
  if (fields.size() == 5) {
    check(fields[1] == "20", "Steam должен остаться прежним и стоять в колонке 2");
    check(fields[2] == "55.5", "Pipe должен быть изменённым значением и стоять в колонке 3");
    check(fields[3] == "20", "Water должен остаться прежним и стоять в колонке 4");
    check(fields[4] == "20", "Tank должен остаться прежним и стоять в колонке 5");
  }

  check(PipeSensor.LogPrevTemp == 55.5f, "LogPrevTemp у Pipe должен обновиться до нового значения");
  check(SteamSensor.LogPrevTemp == 20.0f, "LogPrevTemp у Steam не должен измениться");
  check(WaterSensor.LogPrevTemp == 20.0f, "LogPrevTemp у Water не должен измениться");
  check(TankSensor.LogPrevTemp == 20.0f, "LogPrevTemp у Tank не должен измениться");
}

// Инвариант 2: одновременно меняются Water и давление -> побеждает Water
// Давление не входит в файловый лог.
static void test_water_and_pressure_together_water_wins() {
  reset_fixture();
  WaterSensor.avgTemp = 33.25f;  // изменился
  bme_pressure = 760.0f;          // тоже изменилось

  String result = append_data();

  check(WaterSensor.LogPrevTemp == 33.25f, "LogPrevTemp у Water должен обновиться - Water победил");
  check(SteamSensor.LogPrevTemp == 20.0f, "LogPrevTemp у Steam не должен измениться");
  check(PipeSensor.LogPrevTemp == 20.0f, "LogPrevTemp у Pipe не должен измениться");
  check(TankSensor.LogPrevTemp == 20.0f, "LogPrevTemp у Tank не должен измениться");
  (void)result;
}

static void test_non_temperature_changes_do_not_write() {
  reset_fixture();
  bme_pressure = 760.0f;
  ProgramNum = 9;
  check(append_data().length() == 0, "pressure/program changes must not write the local log");
  bme_pressure = 720.0f;
  ProgramNum = 12;
  check(append_data().length() == 0, "second pressure/program changes must not write the local log");
}

static void test_gaps() {
  reset_fixture();
  SteamSensor.avgTemp = 21;
  PipeSensor.valid = false;
  auto mixed = split_csv(append_data().value());
  check(mixed.size() == 5 && mixed[1] == "21" && mixed[2].empty(), "simultaneous reading and gap");
  PipeSensor.valid = true;
  mixed = split_csv(append_data().value());
  check(mixed.size() == 5 && mixed[2] == "20", "lost recovery after simultaneous change of steam and pipe failure");
  reset_fixture();
  SteamSensor.valid = false;
  auto fields = split_csv(append_data().value());
  check(fields.size() == 5 && fields[1].empty() && fields[2] == "20", "invalid steam must leave a gap");
  check(!append_data().length(), "unchanged gap wrote another sample");
  WaterSensor.valid = false;
  fields = split_csv(append_data().value());
  check(fields.size() == 5 && fields[1].empty() && fields[3].empty(), "both gaps must survive");
  SteamSensor.valid = true;
  fields = split_csv(append_data().value());
  check(fields.size() == 5 && fields[1] == "20" && fields[3].empty(), "recovery at same value must be logged");
}

int main() {
  test_pipe_only_change_orders_columns_and_updates_only_pipe();
  test_water_and_pressure_together_water_wins();
  test_non_temperature_changes_do_not_write();
  test_gaps();
  check(runtimeLockCalls > 0 && runtimeLockCalls == runtimeUnlockCalls && runtimeLockBalance == 0,
        "runtime_state_lock/unlock must be balanced across append_data() calls");
  if (failures != 0) return 1;
  std::cout << "append_data field-selection behaviour checks passed\n";
  return 0;
}
'''


def build_harness(fs_ino_path: Path) -> str:
    source = fs_ino_path.read_text(encoding="utf-8")
    body = extract_function_body(source, FUNCTION_SIGNATURE)
    base_fields_body = extract_function_body(source, BASE_FIELDS_SIGNATURE)
    harness = HARNESS_TEMPLATE.replace("@BODY@", body)
    harness = harness.replace(
        "@BASE_FIELDS_BODY@", f"{BASE_FIELDS_SIGNATURE}{{{base_fields_body}}}"
    )
    return harness


def compile_and_run(harness: str, label: str) -> int:
    with tempfile.TemporaryDirectory(prefix="samovar-append-data-field-selection-") as temp_dir:
        temp = Path(temp_dir)
        source = temp / "append_data_field_selection_test.cpp"
        binary = temp / "append_data_field_selection_test"
        source.write_text(harness, encoding="utf-8")
        compile_result = subprocess.run(
            [
                "g++",
                "-std=c++11",
                "-Wall",
                "-Wextra",
                "-Werror",
                str(source),
                "-o",
                str(binary),
            ],
            capture_output=True,
            text=True,
            check=False,
        )
        if compile_result.returncode != 0:
            sys.stderr.write(f"[{label}] compile failed:\n")
            sys.stderr.write(compile_result.stdout)
            sys.stderr.write(compile_result.stderr)
            return compile_result.returncode
        run_result = subprocess.run(
            [str(binary)], capture_output=True, text=True, check=False
        )
        sys.stdout.write(run_result.stdout)
        sys.stderr.write(run_result.stderr)
        return run_result.returncode


def main() -> int:
    try:
        harness = build_harness(ROOT / "FS.ino")
    except ValueError as error:
        print(f"FAIL: {error}", file=sys.stderr)
        return 1

    return compile_and_run(harness, "FS.ino")


if __name__ == "__main__":
    raise SystemExit(main())
