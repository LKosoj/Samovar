#!/usr/bin/env python3
"""Среднее при первом захвате Т тела, предупреждения о сбое барометра и об отклонении нагрева.

Тела функций берутся из прошивки, каждая проверка подтверждена мутацией.
"""
import re
import subprocess
import tempfile
from pathlib import Path

from smoke_helpers import I18N_INCLUDE, extract_function_body

ROOT = Path(__file__).resolve().parents[1]
COMMON = I18N_INCLUDE + r'''
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
struct String : std::string {
  using std::string::string;
  String(const std::string& s) : std::string(s) {}
  String(float v, int) : std::string(std::to_string(v)) {}
  explicit String(float v) : std::string(std::to_string(v)) {}
};
enum { ALARM_MSG, WARNING_MSG };
int warnings = 0;
void SendMsg(const std::string&, int type) { if (type == WARNING_MSG) warnings++; }
uint32_t nowMs = 0;  // на ESP32 millis() 32-битный
uint32_t millis() { return nowMs; }
int failures = 0;
void check(bool ok, const char* text) { if (!ok) { std::fprintf(stderr, "FAIL: %s\n", text); failures++; } }
'''

BODY = COMMON + r'''
struct Sensor { float avgTemp = 0, BodyTemp = 0, Start_Pressure = 0; } SteamSensor, PipeSensor, WaterSensor, TankSensor;
volatile uint32_t DSUpdateCounter = 0;
float bme_pressure = 760, body_temp_row_base = 0, body_temp_pipe_row_base = 0;
void reset_impurity_detector() {}
typedef char ProgramType;
ProgramType current_program_type() { return 'B'; }
bool program_type_one_of(char type, const char* list) { return std::strchr(list, type) != nullptr; }
@DECLS@
void second(float steam, float pipe) {
  SteamSensor.avgTemp = steam; PipeSensor.avgTemp = pipe;
  DSUpdateCounter = DSUpdateCounter + 1;
  for (int i = 0; i < 3; i++) body_temp_avg_tick();
}
bool near(float a, float b) { return std::fabs(a - b) < 0.001f; }
int main() {
  SteamSensor.avgTemp = 77; PipeSensor.avgTemp = 76;
  set_body_temp();
  check(near(SteamSensor.BodyTemp, 77) && near(PipeSensor.BodyTemp, 76), "без истории берётся текущее показание");

  for (int i = 0; i < 200; i++) second(70, 71);
  for (int i = 0; i < 60; i++) second(78, 79);
  second(78.5f, 79.5f);  // одиночный всплеск в момент захвата
  SteamSensor.BodyTemp = PipeSensor.BodyTemp = 0;
  body_temp_row_base = 0;
  set_body_temp();
  check(near(SteamSensor.BodyTemp, 78) && near(PipeSensor.BodyTemp, 79), "первый захват обязан брать среднее за последнюю минуту");
  check(near(body_temp_row_base, 78) && near(body_temp_pipe_row_base, 79), "опора автоподъёма равна захваченной Т тела");
  set_body_temp();
  check(near(SteamSensor.BodyTemp, 78.5f) && near(PipeSensor.BodyTemp, 79.5f), "повторная установка обязана брать текущее показание");

  DSUpdateCounter = DSUpdateCounter + 500;  // перерыв в сборе
  for (int i = 0; i < 8; i++) second(80, 81);
  SteamSensor.BodyTemp = 0;
  set_body_temp();
  check(near(SteamSensor.BodyTemp, 80), "после перерыва старые точки не участвуют");
  return failures != 0;
}
'''

DRIFT = COMMON + r'''
#define PWR_SIGN "В"
#define POWER_WORK_MODE "WORK"
struct { bool CheckPower = true; } SamSetup;
bool PowerOn = true, reg_online = true, working = true;
bool current_power_mode_is(const char*) { return working; }
float target_power_volt = 0, current_power_volt = 0;
@DECLS@
int run(int seconds, float target, float actual) {
  warnings = 0;
  target_power_volt = target; current_power_volt = actual;
  for (int i = 0; i < seconds; i++) { nowMs += 1000; tick_power_drift_warning(); }
  return warnings;
}
int main() {
  nowMs = 4294960000UL;  // заодно переполнение millis()
  check(run(300, 100, 91) == 0, "отклонение 9 % не должно предупреждать");
  check(run(55, 100, 88) == 0, "минута ещё не прошла");
  check(run(300, 100, 88) == 1, "устойчивое отклонение предупреждает ровно один раз");
  run(1, 100, 100);
  check(run(300, 100, 112) == 1, "после возврата к уставке новое отклонение сообщается снова");
  run(1, 100, 100);
  int moving = 0;
  for (int i = 0; i < 10; i++) moving += run(40, 100 + i, 88 + i);
  check(moving == 0, "новая уставка обязана начинать отсчёт заново");
  for (int off = 0; off < 4; off++) {
    run(1, 100, 100);
    run(40, 100, 88);
    PowerOn = off != 0; working = off != 1; reg_online = off != 2; SamSetup.CheckPower = off != 3;
    check(run(120, 100, 88) == 0, "без нагрева, связи или контроля предупреждать нельзя");
    PowerOn = working = reg_online = SamSetup.CheckPower = true;
    check(run(40, 100, 88) == 0, "после перерыва отсчёт начинается заново");
  }
  return failures != 0;
}
'''

BARO = COMMON + r'''
#define portTICK_RATE_MS 1
#define pdTRUE 1
typedef int TickType_t;
int xI2CSemaphore = 0;
bool lockFree = true, sensorOk = true;
int xSemaphoreTake(int, TickType_t) { return lockFree; }
void xSemaphoreGive(int) {}
float bme_temp = 0, bme_pressure = 0;
bool bmefound = true, PowerOn = true;
volatile uint8_t bme_err_count = 0;
struct { float temperature = 20, pressure = 100000;
  int beginReading() { return sensorOk; } bool endReading() { return sensorOk; }
  float readTemperature() { return 20; } float readPressure() { return sensorOk ? 100000 : 0; } } bme;
#include "bmp180_pressure_filter.h"
const uint8_t DS_SENSOR_COUNT = 0;
struct S { int ErrCount; }; S* sensorList[1];
struct { const char* errorMessage; } kSensorSetupFields[1];
bool lua_heater_channel_raised() { return false; }
bool sensor_configured(const S&) { return false; }
void BME_getvalue(bool) {@BME@}
void tick_report_sensor_errors() {@REPORT@}
int run(int reads) {
  warnings = 0;
  for (int i = 0; i < reads; i++) { BME_getvalue(false); tick_report_sensor_errors(); tick_report_sensor_errors(); }
  return warnings;
}
int main() {
  check(run(5) == 0 && std::fabs(bme_pressure - 750) < 0.1f, "исправный барометр молчит");
  sensorOk = false;
  check(run(14) == 0, "короткий сбой не предупреждает");
  check(std::fabs(bme_pressure - 750) < 0.1f, "при сбое остаётся последнее правдоподобное давление");
  check(run(400) == 1, "долгий сбой предупреждает ровно один раз");
  sensorOk = true;
  check(run(3) == 0 && bme_err_count == 0, "удачное чтение сбрасывает счётчик");
  lockFree = false;
  check(run(20) == 1, "занятая шина I2C тоже считается сбоем");
  lockFree = true; run(1); lockFree = false;  // новый сбой, о нём ещё не сообщали
  PowerOn = false;
  check(run(50) == 0, "без нагрева предупреждать не о чем");
  PowerOn = true; lockFree = true; run(1);
  bmefound = false;
  check(run(50) == 0, "если барометра нет, предупреждений нет");
  return failures != 0;
}
'''


def execute(source, defines=()):
    with tempfile.TemporaryDirectory(prefix="samovar-measure-") as directory:
        cpp = Path(directory) / "test.cpp"
        binary = Path(directory) / "test"
        cpp.write_text(source, encoding="utf-8")
        built = subprocess.run(["g++", "-std=c++11", "-Wall", "-Wextra", "-Werror", f"-I{ROOT}",
                                *defines, str(cpp), "-o", str(binary)], capture_output=True, text=True)
        assert built.returncode == 0, built.stderr
        return subprocess.run([str(binary)], capture_output=True, text=True, timeout=30)


def verify(source, mutations, defines=()):
    result = execute(source, defines)
    assert result.returncode == 0, result.stderr
    for old, new, expected in mutations:
        assert source.count(old) >= 1, f"нет места для мутации: {old}"
        result = execute(source.replace(old, new), defines)
        assert result.returncode and expected in result.stderr, f"мутация выжила: {old}\n{result.stderr}"


def function(text, signature):
    return f"{signature} {{{extract_function_body(text, signature)}}}\n"


def main():
    detector = (ROOT / "impurity_detector.h").read_text(encoding="utf-8")
    logic = (ROOT / "logic.h").read_text(encoding="utf-8")
    power = (ROOT / "power_regulator.h").read_text(encoding="utf-8")
    sensors = (ROOT / "sensorinit.h").read_text(encoding="utf-8")
    sketch = (ROOT / "Samovar.ino").read_text(encoding="utf-8")

    decls = "\n".join(re.findall(r"^static [^\n(]*\b(?:BODY_TEMP_AVG|body_temp_avg)_\w+[^\n(]*;", detector, re.M)) + "\n"
    for signature in ("inline void body_temp_avg_reset()", "inline void body_temp_avg_tick()",
                      "inline float body_temp_average(const float* points, float current)"):
        decls += function(detector, signature)
    decls += function(logic, "void set_body_temp()")
    verify(BODY.replace("@DECLS@", decls), (
        ("const bool firstCapture = SteamSensor.BodyTemp == 0;", "const bool firstCapture = false;", "среднее за последнюю минуту"),
        ("const bool firstCapture = SteamSensor.BodyTemp == 0;", "const bool firstCapture = true;", "повторная установка"),
        ("if (elapsed > BODY_TEMP_AVG_STEP * 3) body_temp_avg_reset();", "", "после перерыва"),
    ))
    assert "body_temp_avg_tick();" in extract_function_body(logic, "void withdrawal(void)")

    drift = "\n".join(re.findall(r"^static const [^\n]*POWER_DRIFT_\w+[^\n]*;", power, re.M)) + "\n"
    drift += function(power, "void tick_power_drift_warning()")
    verify(DRIFT.replace("@DECLS@", drift), (
        ("0.10f", "0.08f", "отклонение 9 %"),
        ("60000UL", "30000UL", "минута ещё не прошла"),
        ("  reported = true;", "", "ровно один раз"),
        (" || countedTarget != target", " || countedTarget < 0", "новая уставка"),
        ("!reg_online || ", "", "без нагрева, связи"),
    ))
    assert re.search(r"get_current_power\(\);\s+tick_power_drift_warning\(\);", sketch)

    baro = BARO.replace("@BME@", extract_function_body(sensors, "void BME_getvalue(bool fl)"))
    baro = baro.replace("@REPORT@", extract_function_body(sketch, "static void tick_report_sensor_errors()"))
    mutations = (
        ("if (bme_err_count < UINT8_MAX) bme_err_count++;", "", "долгий сбой"),
        ("bme_err_count >= 15", "bme_err_count >= 5", "короткий сбой"),
        ("    barometerReported = true;", "", "ровно один раз"),
        ("!PowerOn || bme_err_count == 0", "bme_err_count == 0", "без нагрева"),
    )
    verify(baro, mutations, ("-DUSE_BME680",))
    for name in ("USE_BMP280", "USE_BME280"):
        verify(baro, mutations + (
            ("if (bmp180_pressure_raw_plausible(rawMmHg))", "if (rawMmHg >= 0)", "последнее правдоподобное"),), (f"-D{name}",))
    print("body temperature average, power drift and barometer warnings passed")


if __name__ == "__main__":
    main()
