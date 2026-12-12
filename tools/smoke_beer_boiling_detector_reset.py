#!/usr/bin/env python3
"""Поведенческая проверка сброса детектора кипения в beer.h::run_beer_program().

[п.11] Несмежная строка 'B' — это новое кипячение на остывшей жидкости, и
накопленная история/стабильность детектора должна сбрасываться. Смежные
'B'->'B' (продолжение одного кипячения ради разных всыпок хмеля) детектор
трогать НЕ должны — иначе засыпка нового хмеля посреди уже идущего кипячения
заново гоняла бы историю через полное окно стабилизации.

Тест вытаскивает РЕАЛЬНОЕ тело run_beer_program() из beer.h через
extract_function_body — без переписывания логики перехода. Чтобы проверять
настоящее поведение, а не факт вызова, вместе с ним вытаскиваются также
реальные тела resetBoilingDetector() (beer.h) и program_type_at()
(runtime_helpers.h): assert-ы читают итоговое состояние структуры
BoilingDetector (isBoiling/stableCount), а не мок-счётчик вызовов.
"""
import subprocess
import sys
import tempfile
from pathlib import Path

from smoke_helpers import extract_function_body

ROOT = Path(__file__).resolve().parents[1]

RUN_BEER_PROGRAM_SIGNATURE = "void run_beer_program(uint8_t num)"
COOLING_PUMP_SIGNATURE = "inline ActuatorCommandResult beer_set_cooling_pump(bool active)"
COOLING_OUTPUTS_SIGNATURE = "inline ActuatorCommandResult beer_set_cooling_outputs(bool active)"
RESET_BOILING_DETECTOR_SIGNATURE = "static inline void resetBoilingDetector()"
PROGRAM_TYPE_AT_SIGNATURE = "inline ProgramType program_type_at(uint8_t index)"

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
  String(int v) : value_(std::to_string(v)) {}
  String(unsigned int v) : value_(std::to_string(v)) {}
  String(float v) : value_(std::to_string(v)) {}
  String(double v) : value_(std::to_string(v)) {}
  String operator+(const char* text) const { return String(value_ + (text ? text : "")); }
  String operator+(const String& other) const { return String(value_ + other.value_); }
  String& operator+=(const String& other) { value_ += other.value_; return *this; }
  String& operator+=(const char* text) { value_ += (text ? text : ""); return *this; }
  const std::string& value() const { return value_; }

 private:
  std::string value_;
};

static String operator+(const char* lhs, const String& rhs) {
  return String(std::string(lhs ? lhs : "") + rhs.value());
}

enum MESSAGE_TYPE { ALARM_MSG = 0, WARNING_MSG = 1, NOTIFY_MSG = 2 };
enum SAMOVAR_MODE { SAMOVAR_RECTIFICATION_MODE = 0, SAMOVAR_BEER_MODE };
enum UiWaitReason { UI_WAIT_BEER_SKIP_COOL_CONFIRM = 14, UI_WAIT_LUA_KNOWN = 23 };
enum RuntimePairOutcome { RUNTIME_PAIR_ROW_CHANGE = 1, RUNTIME_PAIR_PROCESS_END = 3, RUNTIME_PAIR_ERROR = 4 };
static void runtime_pair_begin(UiWaitReason, const char*, MESSAGE_TYPE) {}
static void runtime_pair_close_mode(SAMOVAR_MODE, RuntimePairOutcome, const char*, MESSAGE_TYPE) {}

using ProgramType = char;
constexpr ProgramType PROGRAM_TYPE_NONE = '\0';
constexpr uint8_t PROGRAM_MAX = 8;
constexpr uint8_t PROGRAM_END = PROGRAM_MAX;
constexpr int16_t SAMOVAR_STARTVAL_BEER_START = 2000;
constexpr int16_t SAMOVAR_STARTVAL_BEER_HEATING = 2001;
constexpr int16_t SAMOVAR_STARTVAL_BEER_WAIT_MALT = 2002;

struct WProgram {
  ProgramType WType = PROGRAM_TYPE_NONE;
  uint16_t Volume = 0;
  float Speed = 0;
  uint8_t capacity_num = 0;
  float Temp = 0;
  float Power = 0;
  uint8_t TempSensor = 0;
  float Time = 0;
};

struct SetupEEPROM {
  bool ChangeProgramBuzzer = false;
};

#define TEMP_HISTORY_SIZE 7

struct BoilingDetector {
    float tempHistory[TEMP_HISTORY_SIZE];
    uint8_t historyIndex = 0;
    uint8_t samplesFilled = 0;
    bool isBoiling = false;
    unsigned long lastUpdateTime = 0;
    unsigned long lastSampleTime = 0;
    uint8_t stableCount = 0;
};

static BoilingDetector boilingDetector;
static WProgram program[PROGRAM_MAX];
static SetupEEPROM SamSetup;

static volatile SAMOVAR_MODE Samovar_Mode = SAMOVAR_BEER_MODE;
static volatile bool PowerOn = true;
static volatile int16_t startval = 2001;
static volatile uint8_t ProgramNum = 0;
static volatile uint8_t ProgramLen = 0;
static volatile bool SetScriptOff = false;
static volatile bool loop_lua_fl = false;
static bool msgfl = false;
static unsigned long begintime = 0;
static int currentstepcnt = 0;
static bool i2cStepperMixerManualHold = false;
static bool i2cStepperPumpManualHold = false;
static unsigned long alarm_c_min = 0;
static unsigned long alarm_c_low_min = 0;

enum ActuatorCommandResult {
  ACTUATOR_COMMAND_ACCEPTED = 0,
  ACTUATOR_COMMAND_PENDING,
  ACTUATOR_COMMAND_APPLIED,
  ACTUATOR_COMMAND_FAILED,
};

#define USE_WATER_PUMP
static bool valve_status = false;
static int openValveCalls = 0;
ActuatorCommandResult open_valve(bool val, bool /*msg*/) {
  valve_status = val;
  openValveCalls++;
  return ACTUATOR_COMMAND_APPLIED;
}
static bool pump_started = false;
static float lastPumpPwm = -1;
static int pumpPwmCalls = 0;
ActuatorCommandResult set_pump_pwm(float duty) {
  lastPumpPwm = duty;
  pumpPwmCalls++;
  pump_started = duty > 0;
  return ACTUATOR_COMMAND_APPLIED;
}
static bool beerCoolingPumpActive = false;
void request_emergency_stop(const char*) {}
enum BeerLuaStagePhase { BEER_LUA_STAGE_IDLE = 0 };
struct BeerLuaStageState {
  BeerLuaStagePhase phase;
  uint32_t ticket;
  uint8_t nextProgram;
};
static BeerLuaStageState beerLuaStage = {BEER_LUA_STAGE_IDLE, 0, PROGRAM_END};
static ActuatorCommandResult beer_safe_lua_outputs() {
  return ACTUATOR_COMMAND_APPLIED;
}
static int beerAbortCalls = 0;
void beer_abort_config_error(const String&) { beerAbortCalls++; }

static unsigned long fakeMillis = 1000;
unsigned long millis() { return fakeMillis; }

// [P2 п.9] Минимальный стаб датчика: только то, что реально читает
// run_beer_program() из подтверждения пропуска охлаждения.
struct DSSensor {
  float avgTemp = 0;
  bool alarm = false;
};
static DSSensor TankSensor;
static bool sensor_valid(const DSSensor&) { return true; }
static bool beer_control_sensor(uint8_t, const DSSensor*& sensor, const char*& name) {
  sensor = &TankSensor;
  name = "куба";
  return true;
}

#ifndef BEER_SKIP_CONFIRM_WINDOW_MS
#define BEER_SKIP_CONFIRM_WINDOW_MS 10000UL
#endif
static uint8_t beerSkipConfirmProgramNum = 0xFF;
static unsigned long beerSkipConfirmDeadlineMs = 0;

static unsigned long beerStageIdleAccumMs = 0;
static unsigned long beerStageIdleSinceMs = 0;
static bool beerBoilReconfirm = false;
static unsigned long beerBoilActiveAccumMs = 0;  // [П13] см. beer.h - таймаут разгона до кипения
static unsigned long beerMixerPauseSinceMs = 0;  // [Дефект 2 code review] см. beer.h
static bool beerHoldClockFrozen = false;

static int startAutoTuneCalls = 0;
void StartAutoTune() { startAutoTuneCalls++; }

static int beerFinishCalls = 0;
void beer_finish() { beerFinishCalls++; }

static int sendMsgCalls = 0;
void SendMsg(const String&, MESSAGE_TYPE) { sendMsgCalls++; }

static int setBuzzerCalls = 0;
void set_buzzer(bool) { setBuzzerCalls++; }

static bool heaterOutput = true;
void setHeaterPosition(bool state) { heaterOutput = state; }

static ProgramType program_type_at(uint8_t index) {
@PROGRAM_TYPE_AT_BODY@
}

static void resetBoilingDetector() {
@RESET_BOILING_DETECTOR_BODY@
}

inline ActuatorCommandResult beer_set_cooling_pump(bool active) {
@COOLING_PUMP_BODY@
}

inline ActuatorCommandResult beer_set_cooling_outputs(bool active) {
@COOLING_OUTPUTS_BODY@
}

@RUN_BEER_PROGRAM_BODY@

static int failures = 0;

static void check(bool condition, const char* message) {
  if (!condition) {
    std::cerr << "FAIL: " << message << '\n';
    failures++;
  }
}

static void reset_fixture() {
  for (uint8_t i = 0; i < PROGRAM_MAX; i++) program[i] = WProgram{};
  ProgramLen = 0;
  ProgramNum = 0;
  startval = 2001;
  Samovar_Mode = SAMOVAR_BEER_MODE;
  PowerOn = true;
  SetScriptOff = false;
  loop_lua_fl = false;
  msgfl = false;
  begintime = 123;  // ненулевое, чтобы видеть, что run_beer_program сбросил его в 0
  currentstepcnt = 7;
  alarm_c_min = 55;
  alarm_c_low_min = 66;
  startAutoTuneCalls = 0;
  beerFinishCalls = 0;
  sendMsgCalls = 0;
  setBuzzerCalls = 0;
  valve_status = true;
  openValveCalls = 0;
  pump_started = true;
  lastPumpPwm = -1;
  pumpPwmCalls = 0;
  beerCoolingPumpActive = true;
  beerLuaStage = {BEER_LUA_STAGE_IDLE, 0, PROGRAM_END};
  beerAbortCalls = 0;
  fakeMillis = 1000;
  TankSensor.avgTemp = 0;
  beerSkipConfirmProgramNum = 0xFF;
  beerSkipConfirmDeadlineMs = 0;
  beerStageIdleAccumMs = 0;
  beerStageIdleSinceMs = 0;
  beerBoilActiveAccumMs = 0;
  beerMixerPauseSinceMs = 0;
}

// Состояние "после кипения": детектор уже накопил полную стабильную серию.
static void set_boiling_detector_post_boil_state() {
  boilingDetector.isBoiling = true;
  boilingDetector.stableCount = 255;
  boilingDetector.samplesFilled = TEMP_HISTORY_SIZE;
  boilingDetector.historyIndex = 3;
  boilingDetector.lastUpdateTime = 999999;
  for (int i = 0; i < TEMP_HISTORY_SIZE; i++) boilingDetector.tempHistory[i] = 99.0f;
}

// Переход C -> B (несмежная 'B'): предыдущая строка кипячением не была,
// значит это НОВОЕ кипячение на остывшей жидкости - детектор обязан сброситься.
static void test_transition_from_cooling_resets_detector() {
  reset_fixture();
  set_boiling_detector_post_boil_state();
  program[0].WType = 'C';
  program[1].WType = 'B';
  ProgramLen = 2;

  run_beer_program(1);

  check(ProgramNum == 1, "run_beer_program должен был перейти на строку 1");
  check(begintime == 0, "run_beer_program должен был сбросить begintime для новой строки");
  check(beerFinishCalls == 0, "переход на существующую строку не должен завершать программу");
  check(sendMsgCalls == 1, "run_beer_program должен был отправить уведомление о переходе");
  check(boilingDetector.isBoiling == false,
        "РЕГРЕСС: переход C->B (несмежное кипячение) не сбросил isBoiling");
  check(boilingDetector.stableCount == 0,
        "РЕГРЕСС: переход C->B (несмежное кипячение) не сбросил stableCount");
}

// Переход B -> B (смежная 'B'): продолжение уже идущего кипячения ради новой
// всыпки хмеля - накопленную стабильность детектора трогать нельзя.
static void test_adjacent_boiling_transition_keeps_detector() {
  reset_fixture();
  set_boiling_detector_post_boil_state();
  program[0].WType = 'B';
  program[1].WType = 'B';
  ProgramLen = 2;

  run_beer_program(1);

  check(ProgramNum == 1, "run_beer_program должен был перейти на строку 1");
  check(begintime == 0, "run_beer_program должен был сбросить begintime для новой строки");
  check(beerFinishCalls == 0, "переход на существующую строку не должен завершать программу");
  check(sendMsgCalls == 1, "run_beer_program должен был отправить уведомление о переходе");
  check(boilingDetector.isBoiling == true,
        "РЕГРЕСС: смежный переход B->B не должен был сбрасывать isBoiling");
  check(boilingDetector.stableCount == 255,
        "РЕГРЕСС: смежный переход B->B не должен был сбрасывать stableCount");
}

// Контрольный кейс: переход на строку, не являющуюся 'B' (например 'P'),
// вообще не должен трогать детектор - защита от мутации, сбрасывающей
// детектор на любом переходе строки.
static void test_non_boiling_transition_keeps_detector() {
  reset_fixture();
  set_boiling_detector_post_boil_state();
  program[0].WType = 'C';
  program[1].WType = 'P';
  ProgramLen = 2;

  run_beer_program(1);

  check(ProgramNum == 1, "run_beer_program должен был перейти на строку 1");
  check(begintime == 0, "run_beer_program должен был сбросить begintime для новой строки");
  check(beerFinishCalls == 0, "переход на существующую строку не должен завершать программу");
  check(sendMsgCalls == 1, "run_beer_program должен был отправить уведомление о переходе");
  check(boilingDetector.isBoiling == true,
        "РЕГРЕСС: переход на строку без кипячения не должен был сбрасывать isBoiling");
  check(boilingDetector.stableCount == 255,
        "РЕГРЕСС: переход на строку без кипячения не должен был сбрасывать stableCount");
}

// [P2 п.3] Ручной пропуск строки (например, из активного 'C'/'F') не должен
// оставлять клапан/насос охлаждения включёнными на новой строке программы -
// run_beer_program обязан сбросить эти актуаторы сам, не дожидаясь, пока это
// сделает прежняя строка по своей температурной логике.
static void test_manual_skip_from_active_cooling_resets_actuators() {
  reset_fixture();
  program[0].WType = 'C';
  program[1].WType = 'P';
  ProgramLen = 2;

  run_beer_program(1);

  check(ProgramNum == 1, "run_beer_program должен был перейти на строку 1");
  check(valve_status == false,
        "РЕГРЕСС: ручной пропуск строки из активного охлаждения не закрыл клапан");
  check(lastPumpPwm == 0,
        "РЕГРЕСС: ручной пропуск строки из активного охлаждения не обнулил скважность насоса");
  check(pump_started == false,
        "РЕГРЕСС: ручной пропуск строки из активного охлаждения не сбросил pump_started");
  check(beerCoolingPumpActive == false,
        "РЕГРЕСС: ручной пропуск строки из активного охлаждения не сбросил beerCoolingPumpActive");
}

// [P2 п.9] Сусло ещё горячее цели (avgTemp > Temp) - первый вызов должен
// только запросить подтверждение (не переходить и не сбрасывать begintime),
// а повторный в течение окна BEER_SKIP_CONFIRM_WINDOW_MS - выполнить переход.
static void test_manual_skip_from_hot_cooling_requires_confirmation() {
  reset_fixture();
  program[0].WType = 'C';
  program[0].Temp = 10;
  program[1].WType = 'P';
  ProgramLen = 2;
  begintime = 1;
  TankSensor.avgTemp = 20;

  run_beer_program(1);
  check(ProgramNum == 0,
        "РЕГРЕСС: первое нажатие на горячем сусле не должно переходить на следующую строку без подтверждения");
  check(begintime == 1,
        "РЕГРЕСС: первое нажатие на горячем сусле не должно сбрасывать begintime текущей строки");
  check(sendMsgCalls == 1, "первое нажатие должно было отправить предупреждение о подтверждении");
  check(beerSkipConfirmProgramNum == 0, "должен запомнить строку, ожидающую подтверждения");

  fakeMillis += 2000;  // в пределах 10-секундного окна подтверждения
  run_beer_program(1);
  check(ProgramNum == 1, "повторное нажатие в течение окна подтверждения должно перевести на строку 1");
  check(sendMsgCalls == 2, "переход должен был также отправить обычное уведомление о смене строки");
  check(beerSkipConfirmProgramNum == 0xFF, "после подтверждённого перехода ожидание должно быть снято");
}

// [P2 п.9] Автопереход из beer_stage_tick вызывает run_beer_program уже когда
// avgTemp <= Temp (цель достигнута) - подтверждение в этом случае не нужно и
// не должно требоваться.
static void test_auto_transition_from_cooled_target_skips_confirmation() {
  reset_fixture();
  program[0].WType = 'C';
  program[0].Temp = 10;
  program[1].WType = 'P';
  ProgramLen = 2;
  begintime = 1;
  TankSensor.avgTemp = 5;

  run_beer_program(1);
  check(ProgramNum == 1,
        "РЕГРЕСС: авто-переход при уже достигнутой цели охлаждения не должен требовать подтверждения");
  check(sendMsgCalls == 1, "авто-переход должен сразу отправить обычное уведомление о смене строки");
  check(beerSkipConfirmProgramNum == 0xFF, "авто-переход не должен оставлять ожидание подтверждения");
}

// [P2 п.9 находка] Guard подтверждения не должен зависеть от begintime: пока
// он ещё не выставлен (строка 'C' только началась, первый такт
// beer_stage_tick ещё не прошёл), ручное "дальше" на горячем сусле всё равно
// обязано запросить подтверждение - иначе окно в <1с пропускает проверку.
static void test_manual_skip_hot_before_begintime_set_requires_confirmation() {
  reset_fixture();
  program[0].WType = 'C';
  program[0].Temp = 10;
  program[1].WType = 'P';
  ProgramLen = 2;
  begintime = 0;  // строка 'C' только началась - первый такт tick ещё не прошёл
  TankSensor.avgTemp = 20;  // горячее цели

  run_beer_program(1);
  check(ProgramNum == 0,
        "РЕГРЕСС: до выставления begintime горячее сусло пропустило подтверждение при ручном \"дальше\"");
  check(begintime == 0, "блокирующее нажатие не должно менять begintime текущей строки");
  check(sendMsgCalls == 1, "первое нажатие должно было отправить предупреждение о подтверждении");
  check(beerSkipConfirmProgramNum == 0, "должен запомнить строку, ожидающую подтверждения");
}

// Контрольный случай: сусло уже остыло до цели, begintime тоже ещё не
// выставлен - переход должен пройти сразу, без подтверждения.
static void test_manual_skip_cold_before_begintime_set_skips_confirmation() {
  reset_fixture();
  program[0].WType = 'C';
  program[0].Temp = 10;
  program[1].WType = 'P';
  ProgramLen = 2;
  begintime = 0;
  TankSensor.avgTemp = 5;  // уже холоднее цели

  run_beer_program(1);
  check(ProgramNum == 1,
        "РЕГРЕСС: переход при уже остывшем сусле не должен требовать подтверждения даже при begintime==0");
  check(sendMsgCalls == 1, "переход должен был отправить обычное уведомление о смене строки");
  check(beerSkipConfirmProgramNum == 0xFF, "переход без подтверждения не должен оставлять ожидание");
}

// [Пиво 02.09 A1] Старт программы (startval == BEER_START) с первой строкой 'C' на
// горячем сусле не должен требовать подтверждения пропуска охлаждения - иначе ТЭН,
// уже включённый set_power(true) в beer_proc(), остаётся без управления навсегда.
static void test_start_with_hot_c_row_skips_confirmation() {
  reset_fixture();
  startval = SAMOVAR_STARTVAL_BEER_START;
  program[0].WType = 'C';
  program[0].Temp = 10;
  ProgramLen = 1;
  TankSensor.avgTemp = 20;  // горячее цели

  run_beer_program(0);

  check(ProgramNum == 0, "старт с горячей 'C' должен был выполнить переход на строку 0");
  check(beerSkipConfirmProgramNum == 0xFF,
        "РЕГРЕСС: старт программы потребовал подтверждения пропуска охлаждения");
  check(sendMsgCalls == 1,
        "старт должен был отправить только обычное уведомление о смене строки, не предупреждение о подтверждении");
}

// [Пиво 02.09 A3] Повторный вход на строку 'M' (не только старт программы) обязан
// взводить подэтап нагрева - иначе beer_stage_tick/статус не увидят "нагрев" на
// второй засыпи солода в той же программе.
static void test_repeat_m_row_sets_heating_substage() {
  reset_fixture();
  program[0].WType = 'M';
  program[1].WType = 'P';
  program[2].WType = 'M';
  ProgramLen = 3;
  ProgramNum = 1;
  startval = SAMOVAR_STARTVAL_BEER_WAIT_MALT;

  run_beer_program(2);

  check(ProgramNum == 2, "run_beer_program должен был перейти на строку 2");
  check(startval == SAMOVAR_STARTVAL_BEER_HEATING,
        "РЕГРЕСС: повторный вход на строку 'M' не взвёл подэтап нагрева");
}

// Контроль: переход на строку не типа 'M' из того же startval подэтап нагрева не взводит.
static void test_transition_to_non_m_row_keeps_startval() {
  reset_fixture();
  program[0].WType = 'M';
  program[1].WType = 'P';
  ProgramLen = 2;
  ProgramNum = 0;
  startval = SAMOVAR_STARTVAL_BEER_WAIT_MALT;

  run_beer_program(1);

  check(ProgramNum == 1, "run_beer_program должен был перейти на строку 1");
  check(startval == SAMOVAR_STARTVAL_BEER_WAIT_MALT,
        "РЕГРЕСС: переход на строку без типа 'M' изменил startval");
}

int main() {
  test_transition_from_cooling_resets_detector();
  test_adjacent_boiling_transition_keeps_detector();
  test_non_boiling_transition_keeps_detector();
  test_manual_skip_from_active_cooling_resets_actuators();
  test_manual_skip_from_hot_cooling_requires_confirmation();
  test_auto_transition_from_cooled_target_skips_confirmation();
  test_manual_skip_hot_before_begintime_set_requires_confirmation();
  test_manual_skip_cold_before_begintime_set_skips_confirmation();
  test_start_with_hot_c_row_skips_confirmation();
  test_repeat_m_row_sets_heating_substage();
  test_transition_to_non_m_row_keeps_startval();
  if (failures != 0) return 1;
  std::cout << "beer.h boiling detector reset behaviour checks passed\n";
  return 0;
}
'''


def build_harness(beer_header_path: Path, runtime_helpers_path: Path) -> str:
    beer_source = beer_header_path.read_text(encoding="utf-8")
    runtime_source = runtime_helpers_path.read_text(encoding="utf-8")

    run_beer_program_body = extract_function_body(beer_source, RUN_BEER_PROGRAM_SIGNATURE)
    cooling_pump_body = extract_function_body(beer_source, COOLING_PUMP_SIGNATURE)
    cooling_outputs_body = extract_function_body(beer_source, COOLING_OUTPUTS_SIGNATURE)
    reset_boiling_detector_body = extract_function_body(beer_source, RESET_BOILING_DETECTOR_SIGNATURE)
    program_type_at_body = extract_function_body(runtime_source, PROGRAM_TYPE_AT_SIGNATURE)

    run_beer_program_fn = "void run_beer_program(uint8_t num) {" + run_beer_program_body + "}"

    harness = HARNESS_TEMPLATE.replace("@ROOT@", ROOT.as_posix()).replace("@RUN_BEER_PROGRAM_BODY@", run_beer_program_fn)
    harness = harness.replace("@RESET_BOILING_DETECTOR_BODY@", reset_boiling_detector_body)
    harness = harness.replace("@COOLING_PUMP_BODY@", cooling_pump_body)
    harness = harness.replace("@COOLING_OUTPUTS_BODY@", cooling_outputs_body)
    harness = harness.replace("@PROGRAM_TYPE_AT_BODY@", program_type_at_body)
    return harness


def compile_and_run(harness: str, label: str) -> int:
    with tempfile.TemporaryDirectory(prefix="samovar-beer-boiling-reset-") as temp_dir:
        temp = Path(temp_dir)
        source = temp / "beer_boiling_detector_reset_test.cpp"
        binary = temp / "beer_boiling_detector_reset_test"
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
        harness = build_harness(ROOT / "beer.h", ROOT / "runtime_helpers.h")
    except ValueError as error:
        print(f"FAIL: {error}", file=sys.stderr)
        return 1

    return compile_and_run(harness, "beer.h")


if __name__ == "__main__":
    raise SystemExit(main())
