#!/usr/bin/env python3
"""Поведенческая проверка П2 п.4: guard от "шторма" старта beer_proc().

Раньше при взведённой защёлке безопасности нагрева (heater_safety_latched())
beer_proc() всё равно доходил до resetBoilingDetector()/create_data() (и до
открытия сессии Blynk) каждый тик, хотя set_power(true)
ниже по коду всё равно молча откажет - t.е. процесс не мог стартовать, но лог
и сессия пересоздавались бы впустую на каждый вызов. Отдельно: если
set_power(true) не поднял PowerOn, раньше старт тихо обрывался без сообщения
пользователю. Тест вытаскивает РЕАЛЬНОЕ тело beer_proc() из beer.h через
extract_function_body и проверяет поведение (счётчики вызовов), а не факт
наличия строк в исходнике.
"""
import subprocess
import sys
import tempfile
from pathlib import Path

from smoke_helpers import extract_function_body

ROOT = Path(__file__).resolve().parents[1]

BEER_PROC_SIGNATURE = "void beer_proc()"

HARNESS_TEMPLATE = r'''
#include <cstdint>
#include <iostream>
#include "@ROOT@/i18n.h"
#include <string>

class String {
 public:
  String() = default;
  String(const char* text) : value_(text ? text : "") {}
  String(const std::string& text) : value_(text) {}
  const std::string& value() const { return value_; }

 private:
  std::string value_;
};

enum MESSAGE_TYPE { ALARM_MSG = 0, WARNING_MSG = 1, NOTIFY_MSG = 2 };
enum SAMOVAR_STATUS { SAMOVAR_STATUS_IDLE = 0, SAMOVAR_STATUS_BEER = 1 };

using ProgramType = char;
constexpr uint8_t PROGRAM_MAX = 8;
constexpr int16_t SAMOVAR_STARTVAL_IDLE = 0;
constexpr int16_t SAMOVAR_STARTVAL_BEER_START = 2000;

struct WProgram {
  ProgramType WType = 0;
  uint8_t TempSensor = 0;
};

static WProgram program[PROGRAM_MAX];
static volatile SAMOVAR_STATUS SamovarStatusInt = SAMOVAR_STATUS_BEER;
static volatile int16_t startval = SAMOVAR_STARTVAL_BEER_START;
static volatile bool PowerOn = false;

void SendMsg(const String&, MESSAGE_TYPE) {}
static uint8_t beerSkipConfirmProgramNum = 0xFF;
static unsigned long beerSkipConfirmDeadlineMs = 0;
static uint32_t nowMs = 0;
static uint32_t millis() { return nowMs; }
enum { UI_WAIT_BEER_SKIP_COOL_CONFIRM, RUNTIME_PAIR_RESUMED };
static int endedConfirm = 0;
void runtime_pair_end(int, int, const char* text, MESSAGE_TYPE) { if (text && *text) ++endedConfirm; }

static int cancelProcessStartCalls = 0;
static std::string lastCancelMessage;
void mode_cancel_process_start(const String& message) {
  cancelProcessStartCalls++;
  lastCancelMessage = message.value();
  SamovarStatusInt = SAMOVAR_STATUS_IDLE;
  startval = SAMOVAR_STARTVAL_IDLE;
}

static int warnLogCloseFailedCalls = 0;
void mode_warn_log_close_failed() { warnLogCloseFailedCalls++; }

static bool validateProgramResult = true;
static int i2cSessionBeginCalls = 0;
void i2c_stepper_session_begin() { i2cSessionBeginCalls++; }
bool beer_validate_program(String&) { return validateProgramResult; }

struct DSSensor {
  float avgTemp = 20;
};
static DSSensor TankSensor;
static bool sensorValidResult = true;
bool sensor_valid(const DSSensor&) { return sensorValidResult; }
void beer_control_sensor(uint8_t, const DSSensor*& sensor, const char*& name) {
  sensor = &TankSensor;
  name = "куба";
}

static bool sensorFailedResult = false;
bool process_sensor_failed(const String&, const char*) { return sensorFailedResult; }

static bool powerTransitionActiveResult = false;
bool power_transition_active() { return powerTransitionActiveResult; }

static bool heaterSafetyLatchedResult = false;
bool heater_safety_latched() { return heaterSafetyLatchedResult; }

static int resetBoilingDetectorCalls = 0;
void resetBoilingDetector() { resetBoilingDetectorCalls++; }

static bool createDataResult = true;
static int createDataCalls = 0;
bool create_data() { createDataCalls++; return createDataResult; }

static bool setPowerSucceeds = true;
static int setPowerCalls = 0;
void set_power(bool state) {
  setPowerCalls++;
  if (state) PowerOn = setPowerSucceeds;
  else PowerOn = false;
}

static int runBeerProgramCalls = 0;
void run_beer_program(uint8_t) { runBeerProgramCalls++; }

// [Ревью 24.08, дефект 2] beer_proc() теперь ретраит зависший beer_finish()
// (PENDING на request_beer_lua_stop()) - см. смежный тест
// smoke_beer_lua_stage.py на само beer_finish(). Здесь достаточно фейка: он
// считает вызовы и, как настоящий beer_finish(), гасит флаг, если "смог".
static bool beerFinishPending = false;
static int beerFinishCalls = 0;
void beer_finish() {
  beerFinishCalls++;
  beerFinishPending = false;
}

#define portTICK_PERIOD_MS 1
void vTaskDelay(int) {}

// T2/T3 (blynk-log-channel.md): захват sessionDescription/session_begin() выполняется
// безусловно между create_data() и set_power(true). Успех по умолчанию
// (true), чтобы не менять уже проверяемые здесь счётчики вызовов ниже по коду.
#define pdMS_TO_TICKS(ms) (ms)
static bool copyStartSessionDescriptionResult = true;
static int copyStartSessionDescriptionCalls = 0;
bool copy_start_session_description(String& description, int) {
  copyStartSessionDescriptionCalls++;
  description = String("desc");
  return copyStartSessionDescriptionResult;
}
static int sessionBeginCalls = 0;
void session_begin(const String&) { sessionBeginCalls++; }

@BEER_PROC_BODY@

static int failures = 0;

static void check(bool condition, const char* message) {
  if (!condition) {
    std::cerr << "FAIL: " << message << '\n';
    failures++;
  }
}

static void reset_fixture() {
  SamovarStatusInt = SAMOVAR_STATUS_BEER;
  startval = SAMOVAR_STARTVAL_BEER_START;
  PowerOn = false;
  cancelProcessStartCalls = 0;
  lastCancelMessage.clear();
  warnLogCloseFailedCalls = 0;
  validateProgramResult = true;
  sensorValidResult = true;
  sensorFailedResult = false;
  powerTransitionActiveResult = false;
  heaterSafetyLatchedResult = false;
  resetBoilingDetectorCalls = 0;
  createDataResult = true;
  createDataCalls = 0;
  setPowerSucceeds = true;
  setPowerCalls = 0;
  runBeerProgramCalls = 0;
  beerFinishPending = false;
  beerFinishCalls = 0;
  beerSkipConfirmProgramNum = 0xFF; beerSkipConfirmDeadlineMs = 0; nowMs = 0; endedConfirm = 0;
}

// [P2 п.4] Защёлка безопасности нагрева взведена: старт должен быть отменён
// ДО resetBoilingDetector()/create_data() - иначе лог пересоздаётся впустую
// на каждый тик, пока set_power(true) ниже по коду всё равно молча откажет.
static void test_safety_latch_blocks_start_before_reset_and_create_data() {
  reset_fixture();
  heaterSafetyLatchedResult = true;

  beer_proc();

  check(cancelProcessStartCalls == 1, "РЕГРЕСС: взведённая защёлка безопасности не отменила старт затирания");
  check(lastCancelMessage.find("защёлк") != std::string::npos ||
        lastCancelMessage.find("Защёлк") != std::string::npos,
        "сообщение об отмене старта должно упоминать защёлку безопасности");
  check(resetBoilingDetectorCalls == 0, "РЕГРЕСС: взведённая защёлка не должна была доходить до resetBoilingDetector()");
  check(createDataCalls == 0, "РЕГРЕСС: взведённая защёлка не должна была доходить до create_data()");
  check(setPowerCalls == 0, "РЕГРЕСС: взведённая защёлка не должна была доходить до set_power()");
  check(runBeerProgramCalls == 0, "РЕГРЕСС: взведённая защёлка не должна была запускать run_beer_program()");
}

// [P2 п.4] set_power(true) не поднял PowerOn (например, safety-транзиция
// перехватила включение) - старт должен быть явно отменён с сообщением, а не
// тихо оборван без объяснения пользователю.
static void test_power_on_failure_cancels_start_with_message() {
  reset_fixture();
  setPowerSucceeds = false;

  beer_proc();

  check(setPowerCalls == 1, "set_power(true) должен был быть вызван");
  check(PowerOn == false, "PowerOn не должен был подняться в этом сценарии");
  check(cancelProcessStartCalls == 1, "РЕГРЕСС: неудачное включение питания не отменило старт затирания с сообщением");
  check(lastCancelMessage.find("питание") != std::string::npos,
        "сообщение об отмене старта должно упоминать невозможность включить питание");
  check(warnLogCloseFailedCalls == 1, "РЕГРЕСС: при отмене старта из-за питания лог не был закрыт (mode_warn_log_close_failed)");
  check(runBeerProgramCalls == 0, "РЕГРЕСС: run_beer_program() не должен был запускаться при не поднявшемся PowerOn");
}

// Контрольный случай: защёлка снята, питание включается успешно - процесс
// должен нормально стартовать, без отмены и без лишних предупреждений.
static void test_no_latch_and_power_success_starts_program() {
  reset_fixture();

  beer_proc();

  check(cancelProcessStartCalls == 0, "РЕГРЕСС: штатный старт не должен был отменяться");
  check(resetBoilingDetectorCalls == 1, "штатный старт должен был сбросить детектор кипения");
  check(createDataCalls == 1, "штатный старт должен был создать файл лога");
  check(setPowerCalls == 1, "штатный старт должен был включить питание");
  check(warnLogCloseFailedCalls == 0, "штатный старт не должен был предупреждать о закрытии лога");
  check(runBeerProgramCalls == 1, "РЕГРЕСС: штатный старт должен был запустить run_beer_program(0)");
}

// [Ревью 24.08, дефект 2] beerFinishPending взведён (зависший beer_finish()
// из-за занятого лока на request_beer_lua_stop()) - beer_proc() обязан
// сначала повторить finish и НЕ трогать обычную последовательность старта
// (иначе, если startval застрял на BEER_START при активной строке 'L' и
// PowerOn ещё true, сигнал завершения варки был бы потерян насовсем).
static void test_finish_pending_retries_before_normal_start() {
  reset_fixture();
  beerFinishPending = true;

  beer_proc();

  check(beerFinishCalls == 1, "РЕГРЕСС: beer_proc() не повторил зависший beer_finish()");
  check(beerFinishPending == false, "beer_finish() должен был снять флаг после успешного повтора");
  check(cancelProcessStartCalls == 0, "РЕГРЕСС: повтор finish не должен доходить до обычной ветки старта");
  check(resetBoilingDetectorCalls == 0, "РЕГРЕСС: повтор finish не должен доходить до resetBoilingDetector()");
  check(createDataCalls == 0, "РЕГРЕСС: повтор finish не должен доходить до create_data()");
  check(setPowerCalls == 0, "РЕГРЕСС: повтор finish не должен доходить до set_power()");
  check(runBeerProgramCalls == 0, "РЕГРЕСС: повтор finish не должен запускать run_beer_program()");
}

int main() {
  for (uint32_t deadline : {10000U, 25000U}) {
    reset_fixture(); startval = 42; PowerOn = true;
    beerSkipConfirmProgramNum = 1; beerSkipConfirmDeadlineMs = deadline;
    nowMs = deadline - 1; beer_proc();
    check(beerSkipConfirmProgramNum == 1 && endedConfirm == 0, "до срока подтверждение должно сохраняться");
    nowMs = deadline; beer_proc();
    check(beerSkipConfirmProgramNum == 0xFF && endedConfirm == 1, "по истечении срока ожидание и событие должны завершиться");
  }
  test_safety_latch_blocks_start_before_reset_and_create_data();
  test_power_on_failure_cancels_start_with_message();
  test_no_latch_and_power_success_starts_program();
  test_finish_pending_retries_before_normal_start();
  if (failures != 0) return 1;
  std::cout << "beer.h beer_proc storm guard behaviour checks passed\n";
  return 0;
}
'''


def build_harness(beer_header_path: Path) -> str:
    beer_source = beer_header_path.read_text(encoding="utf-8")
    beer_proc_body = extract_function_body(beer_source, BEER_PROC_SIGNATURE)
    beer_proc_fn = "void beer_proc() {" + beer_proc_body + "}"
    return HARNESS_TEMPLATE.replace("@ROOT@", ROOT.as_posix()).replace("@BEER_PROC_BODY@", beer_proc_fn)


def compile_and_run(harness: str, label: str) -> int:
    with tempfile.TemporaryDirectory(prefix="samovar-beer-proc-storm-guard-") as temp_dir:
        temp = Path(temp_dir)
        source = temp / "beer_proc_storm_guard_test.cpp"
        binary = temp / "beer_proc_storm_guard_test"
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
        harness = build_harness(ROOT / "beer.h")
    except ValueError as error:
        print(f"FAIL: {error}", file=sys.stderr)
        return 1

    if compile_and_run(harness, "beer.h") != 0:
        return 1
    old = "(int32_t)(millis() - beerSkipConfirmDeadlineMs) >= 0"
    mutant = harness.replace(old, "(int32_t)(millis() - beerSkipConfirmDeadlineMs) > 0", 1)
    if mutant == harness or compile_and_run(mutant, "expiry mutation") == 0:
        print("FAIL: expiry mutation survived", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
