#!/usr/bin/env python3
"""[P8] Static checks for Lua alarm supervision (check_alarm_lua).

Pins:
- lua.h::check_alarm_lua treats water/ACP/tank sensors as OPTIONAL (Lua scripts
  decide which sensors they need) and calls the three mode_common.h helpers.
- mode_registry.h's LUA row wires the alarm slot to SAMOVAR_LUA_ALARM_FN, not nullptr.
- samovar_api.h defines SAMOVAR_LUA_ALARM_FN in both the USE_LUA and non-USE_LUA branches.
- реальные аварийные проверки остальных режимов видят нагрев, поднятый из Lua мимо
  PowerOn, а выключение реле снимает учёт "поднято из Lua" (авария не повторяется).
"""
import re
import subprocess
import sys
import tempfile
from pathlib import Path

from smoke_helpers import I18N_INCLUDE, extract_function_body, split_top_level_commas, require_ordered_tokens, strip_cpp_comments

ROOT = Path(__file__).resolve().parents[1]
errors: list[str] = []


def read_text(name: str) -> str:
    path = ROOT / name
    if not path.exists():
        errors.append(f"{name} not found")
        return ""
    return path.read_text(encoding="utf-8", errors="ignore")


def require_token(name: str, body: str, token: str) -> None:
    if token not in body:
        errors.append(f"{name} missing token: {token}")


def forbid_token(name: str, body: str, token: str) -> None:
    if token in body:
        errors.append(f"{name} contains forbidden token: {token}")


lua = strip_cpp_comments(read_text("lua.h"))
mode_registry = strip_cpp_comments(read_text("mode_registry.h"))
api = strip_cpp_comments(read_text("samovar_api.h"))
mode_common = strip_cpp_comments(read_text("mode_common.h"))

# --- [П3] mode_common.h::mode_request_overheat_emergency_if_needed ------------------------
# Тот же разрыв, что и в check_alarm_lua: без Lua-флага отсечка по перегреву не
# сработает, если Lua греет каналом мимо PowerOn.
if mode_common:
    try:
        overheat_body = extract_function_body(
            mode_common, "inline void mode_request_overheat_emergency_if_needed()"
        )
    except ValueError as exc:
        errors.append(str(exc))
        overheat_body = ""
    if overheat_body:
        require_token(
            "mode_common.h overheat helper",
            overheat_body,
            "&& (PowerOn || lua_heater_channel_raised())",
        )
    require_token(
        "mode_common.h",
        mode_common,
        "#ifndef USE_LUA\ninline bool lua_heater_channel_raised() { return false; }\n#endif",
    )

# --- lua.h::check_alarm_lua body checks -------------------------------------------------
if lua:
    try:
        check_alarm_lua = extract_function_body(lua, "inline void check_alarm_lua()")
    except ValueError as exc:
        errors.append(str(exc))
        check_alarm_lua = ""

    if check_alarm_lua:
        require_ordered_tokens(
            "check_alarm_lua",
            check_alarm_lua,
            [
                "mode_clear_alarm_pause_if_expired();",
                "if (PowerOn || lua_heater_channel_raised())",
                'optional_sensor_failed(WaterSensor) && process_sensor_failed("Lua", TR(LUA_SENSOR_WATER, "воды"))',
                'optional_sensor_failed(ACPSensor) && process_sensor_failed("Lua", TR(LUA_SENSOR_ACP, "ТСА"))',
                'optional_sensor_failed(TankSensor) && process_sensor_failed("Lua", TR(LUA_SENSOR_TANK, "куба"))',
                "mode_request_overheat_emergency_if_needed();",
                "mode_request_water_flow_emergency_if_needed();",
            ],
            errors,
        )
        # ALL three sensors must be optional - Lua scripts decide which sensors they need.
        # A hard sensor_valid(...) requirement on any of them would stall the mode whenever
        # a script that doesn't use that sensor runs on hardware without it wired up.
        forbid_token("check_alarm_lua", check_alarm_lua, "sensor_valid(WaterSensor)")
        forbid_token("check_alarm_lua", check_alarm_lua, "sensor_valid(ACPSensor)")
        forbid_token("check_alarm_lua", check_alarm_lua, "sensor_valid(TankSensor)")
        require_token(
            "check_alarm_lua",
            check_alarm_lua,
            "#ifdef SAMOVAR_USE_POWER",
        )
        require_token("check_alarm_lua", check_alarm_lua, "check_power_error();")

# --- mode_registry.h LUA row --------------------------------------------------------------
# Field positions in a table row are read by NAME (via the real member order of
# struct ModeOps), not by a hardcoded count/index - mode_registry.h grew from 12 to
# 16 fields (tick/stopProcess/buildAvailable/unavailableReason appended) and a
# position-pinned check silently breaks (or worse, silently reads the wrong field)
# every time the struct grows again. This check self-adjusts.
def parse_modeops_field_names(source: str) -> list[str]:
    """Ordered member names of struct ModeOps, as declared in mode_registry.h."""
    match = re.search(r"struct\s+ModeOps\s*\{", source)
    if match is None:
        raise ValueError("mode_registry.h: struct ModeOps not found")
    start = match.end()
    end = source.find("};", start)
    if end < 0:
        raise ValueError("mode_registry.h: struct ModeOps closing '};' not found")
    names = []
    for stmt in source[start:end].split(";"):
        stmt = stmt.strip()
        if not stmt:
            continue
        m = re.search(r"([A-Za-z_][A-Za-z0-9_]*)\s*$", stmt)
        if not m:
            raise ValueError(f"mode_registry.h: struct ModeOps: cannot parse member from {stmt!r}")
        names.append(m.group(1))
    return names


if mode_registry:
    lua_row_token = '{SAMOVAR_LUA_MODE,'
    row_start = mode_registry.find(lua_row_token)
    if row_start < 0:
        errors.append("mode_registry.h: SAMOVAR_LUA_MODE row not found")
    else:
        try:
            field_names = parse_modeops_field_names(mode_registry)
        except ValueError as exc:
            errors.append(str(exc))
            field_names = []
        row_end = mode_registry.find("},", row_start)
        row = mode_registry[row_start:row_end + 1]
        require_token("mode_registry.h LUA row", row, "SAMOVAR_LUA_ALARM_FN")
        fields = split_top_level_commas(row.strip("{}").rstrip(","))
        if field_names and len(fields) != len(field_names):
            errors.append(
                f"mode_registry.h LUA row: expected {len(field_names)} fields (per struct "
                f"ModeOps), found {len(fields)}: {row}"
            )
        elif field_names:
            row_fields = dict(zip(field_names, fields))
            if row_fields["alarm"] != "SAMOVAR_LUA_ALARM_FN":
                errors.append(
                    "mode_registry.h LUA row: alarm field must be SAMOVAR_LUA_ALARM_FN, "
                    f"got {row_fields['alarm']}"
                )
            # finish/status must be left untouched (nullptr).
            if row_fields["finish"] != "nullptr" or row_fields["status"] != "nullptr":
                errors.append(
                    "mode_registry.h LUA row: finish/status fields must remain nullptr "
                    f"(got finish={row_fields['finish']!r}, status={row_fields['status']!r})"
                )
            # buttonPressAction/startBusyName must stay nullptr:
            # режим Lua не обслуживает основную кнопку.
            if row_fields["buttonPressAction"] != "nullptr" or row_fields["startBusyName"] != "nullptr":
                errors.append(
                    "mode_registry.h LUA row: buttonPressAction/startBusyName must remain nullptr "
                    f"(got buttonPressAction={row_fields['buttonPressAction']!r}, "
                    f"startBusyName={row_fields['startBusyName']!r})"
                )

# --- samovar_api.h macro definitions -------------------------------------------------------
if api:
    require_token("samovar_api.h", api, "#define SAMOVAR_LUA_ALARM_FN check_alarm_lua")
    require_token("samovar_api.h", api, "#define SAMOVAR_LUA_ALARM_FN nullptr")
    require_token("samovar_api.h", api, "inline void check_alarm_lua();")
    require_token("samovar_api.h", api, "inline void mode_clear_alarm_pause_if_expired();")
    require_token(
        "samovar_api.h", api, "inline void mode_request_overheat_emergency_if_needed();"
    )
    # mode_request_water_flow_emergency_if_needed already has an unconditional forward
    # declaration elsewhere in this file - it must NOT be duplicated inside the USE_LUA block.
    if api.count("inline void mode_request_water_flow_emergency_if_needed();") != 1:
        errors.append(
            "samovar_api.h: mode_request_water_flow_emergency_if_needed forward declaration "
            "must appear exactly once (must not be duplicated for USE_LUA)"
        )
    # Both #define branches for the macro must exist under proper guards.
    define_lua = api.find("#define SAMOVAR_LUA_ALARM_FN check_alarm_lua")
    define_else = api.find("#define SAMOVAR_LUA_ALARM_FN nullptr")
    guard_ifdef = api.rfind("#ifdef USE_LUA", 0, define_lua) if define_lua >= 0 else -1
    guard_else = api.find("#else", define_lua) if define_lua >= 0 else -1
    if not (
        define_lua >= 0
        and define_else >= 0
        and guard_ifdef >= 0
        and guard_ifdef < define_lua < guard_else < define_else
    ):
        errors.append(
            "samovar_api.h: SAMOVAR_LUA_ALARM_FN must be defined in both the #ifdef USE_LUA "
            "branch (check_alarm_lua) and the #else branch (nullptr)"
        )

# --- [П3] check_alarm_lua поведение: PowerOn=false, но Lua поднял heater-канал ------------
# Плановые сценарии: (a) канал поднят, PowerOn=false, датчик воды упал -> надзор
# срабатывает так же, как при PowerOn=true; (b) канал НЕ поднят, PowerOn=false,
# датчик воды упал -> надзор молчит (это старое, ожидаемое поведение вне Lua-режима).
HARNESS_TEMPLATE = r'''
#include <iostream>
#include <string>

class String : public std::string {
 public:
  using std::string::operator=;
  String() = default;
  String(const char* value) : std::string(value ? value : "") {}
  String(const std::string& value) : std::string(value) {}
};
String operator+(const String& left, const char* right) {
  return String(static_cast<const std::string&>(left) + (right ? right : ""));
}

#define RELE_CHANNEL1 2
#define RELE_CHANNEL4 40

static bool PowerOn = false;

struct SensorMock { bool failed = false; };
static SensorMock WaterSensor;
static SensorMock ACPSensor;
static SensorMock TankSensor;
static bool optional_sensor_failed(const SensorMock& s) { return s.failed; }

static int processSensorFailedCalls = 0;
static const char* lastProcessSensorFailedWhat = "";
static bool process_sensor_failed(const char*, const char* what) {
  processSensorFailedCalls++;
  lastProcessSensorFailedWhat = what;
  return true;
}

static void mode_clear_alarm_pause_if_expired() {}
static void mode_request_overheat_emergency_if_needed() {}
static void mode_request_water_flow_emergency_if_needed() {}

static bool luaHeaterChannel1Raised = false;
static bool luaHeaterChannel4Raised = false;
enum SAMOVAR_MODE { SAMOVAR_LUA_MODE, SAMOVAR_CHEESE_MODE };
SAMOVAR_MODE Samovar_Mode = SAMOVAR_LUA_MODE;

@HEATER_RAISED_BODY@

@SET_HEATER_RAISED_BODY@

@CHECK_ALARM_LUA_BODY@

static int failures = 0;
static void check(bool cond, const char* msg) {
  if (!cond) { std::cerr << "FAIL: " << msg << "\n"; failures++; }
}

int main() {
  // (a) PowerOn=false, Lua поднял RELE_CHANNEL1, датчик воды упал -> надзор
  // обязан сработать (процесс отказа датчика вызван).
  PowerOn = false;
  lua_set_heater_channel_raised(RELE_CHANNEL1, true);
  WaterSensor.failed = true;
  processSensorFailedCalls = 0;
  check_alarm_lua();
  check(processSensorFailedCalls == 1,
        "PowerOn=false + Lua поднял канал + датчик воды упал: надзор обязан сработать");

  // (b) PowerOn=false, канал Lua НЕ поднят, тот же упавший датчик -> надзор
  // молчит (сценарий вне Lua-режима: датчик неопционален только под PowerOn).
  lua_set_heater_channel_raised(RELE_CHANNEL1, false);
  processSensorFailedCalls = 0;
  check_alarm_lua();
  check(processSensorFailedCalls == 0,
        "PowerOn=false + канал не поднят: надзор обязан промолчать (старое поведение)");

  WaterSensor.failed = false;

  if (failures != 0) return 1;
  std::cout << "Lua alarm supervision (PowerOn||lua_heater_channel_raised) behavior passed\n";
  return 0;
}
'''


def run_behavioral_checks() -> list[str]:
    behavior_errors: list[str] = []
    if not lua:
        return behavior_errors
    try:
        heater_raised_body = (
            "inline bool lua_heater_channel_raised() {\n"
            + extract_function_body(lua, "inline bool lua_heater_channel_raised()")
            + "\n}\n"
        )
        set_heater_raised_body = (
            "inline void lua_set_heater_channel_raised(int pin, bool raised) {\n"
            + extract_function_body(
                lua, "inline void lua_set_heater_channel_raised(int pin, bool raised)"
            )
            + "\n}\n"
        )
        check_alarm_lua_body = (
            "static void check_alarm_lua() {\n"
            + extract_function_body(lua, "inline void check_alarm_lua()")
            + "\n}\n"
        )
    except ValueError as exc:
        return [str(exc)]

    harness = (I18N_INCLUDE + "\n" + HARNESS_TEMPLATE).replace("@HEATER_RAISED_BODY@", heater_raised_body)
    harness = harness.replace("@SET_HEATER_RAISED_BODY@", set_heater_raised_body)
    harness = harness.replace("@CHECK_ALARM_LUA_BODY@", check_alarm_lua_body)

    with tempfile.TemporaryDirectory(prefix="samovar-lua-alarm-supervision-") as temp_dir:
        temp = Path(temp_dir)
        source = temp / "check_alarm_lua_test.cpp"
        binary = temp / "check_alarm_lua_test"
        source.write_text(harness, encoding="utf-8")
        compile_result = subprocess.run(
            ["g++", "-std=c++11", "-Wall", "-Wextra", "-Werror", str(source), "-o", str(binary)],
            capture_output=True, text=True, check=False,
        )
        if compile_result.returncode != 0:
            behavior_errors.append(
                "check_alarm_lua behavioral harness failed to compile:\n"
                + compile_result.stdout + compile_result.stderr
            )
            return behavior_errors
        run_result = subprocess.run([str(binary)], capture_output=True, text=True, check=False)
        if run_result.returncode != 0:
            behavior_errors.append(
                "check_alarm_lua behavioral harness failed:\n" + run_result.stdout + run_result.stderr
            )
    return behavior_errors


errors.extend(run_behavioral_checks())


# --- Остальные режимы: нагрев поднят из Lua, PowerOn=false ----------------------------------
# Тела взяты из исходников. Заглушка аварии гасит реле РЕАЛЬНЫМИ функциями
# power_regulator.h, поэтому второй вызов проверки показывает, повторится ли авария.
MODES_HARNESS = r'''
#include <iostream>
#include <string>
#define USE_LUA
#define SAMOVAR_USE_POWER
#define BOILING_TEMP 98.9f
#define RELE_CHANNEL1 2
#define RELE_CHANNEL2 42
#define RELE_CHANNEL3 41
#define RELE_CHANNEL4 40
#define MAX_WATER_TEMP 75
#define MAX_ACP_TEMP 75

typedef std::string String;
enum SamovarCommands { SAMOVAR_POWER_OFF = 3 };
struct Sensor { bool valid; bool configured; float avgTemp; };
static Sensor SteamSensor, WaterSensor, TankSensor, ACPSensor;
struct Setup { bool rele1; bool rele4; bool rele2; bool rele3; };
static Setup SamSetup = {false, true, false, false};
enum SAMOVAR_MODE { SAMOVAR_RECTIFICATION_MODE, SAMOVAR_BEER_MODE, SAMOVAR_CHEESE_MODE };
SAMOVAR_MODE Samovar_Mode = SAMOVAR_RECTIFICATION_MODE;
static bool luaHeaterChannel1Raised = false;
static bool luaHeaterChannel4Raised = false;
static int pinLevel[64];
int lateClears = 0;
bool PowerOn = false;
bool locked = false;
int offAfterPowerOn = 0;    // реле нагрева сняты, когда PowerOn уже false
int unlockedMainOff = 0;    // реле 1 снято без emergencyStopMux
void digitalWrite(int pin, int level) {
  if (pin == RELE_CHANNEL1 && level == !SamSetup.rele1 && !locked) unlockedMainOff++;
  if (((pin == RELE_CHANNEL1 && level == !SamSetup.rele1) ||
       (pin == RELE_CHANNEL4 && level == !SamSetup.rele4)) && !PowerOn) offAfterPowerOn++;
  // Прошивка снимает реле: признак "поднято из Lua" к этому моменту уже обязан быть снят.
  if (pin == RELE_CHANNEL1 && level == !SamSetup.rele1 && luaHeaterChannel1Raised) lateClears++;
  if (pin == RELE_CHANNEL4 && level == !SamSetup.rele4 && luaHeaterChannel4Raised) lateClears++;
  pinLevel[pin] = level;
}
int emergencyStopMux = 0;
#define portENTER_CRITICAL(mux) ((void)(mux), locked = true)
#define portEXIT_CRITICAL(mux) ((void)(mux), locked = false)
char programType = 'M';
char current_program_type() { return programType; }
struct { bool drainOpen; } cheeseRuntime;
bool heaterMainRelayOn = false;
bool assigned = true;
bool flowLost = false;
int emergencyCalls = 0, queueCalls = 0, notifyCalls = 0;

@LUA_FUNCS@
@OFF_FUNCS@

void request_emergency_stop(const String&) {
  emergencyCalls++;
  heater_main_output_off_locked();
  heater_boost_output_off();
}
bool sensor_valid(const Sensor& s) { return s.configured && s.valid; }
bool optional_sensor_failed(const Sensor& s) { return s.configured && !s.valid; }
bool sensor_temp_at_least(const Sensor& s, float t) { return s.configured && s.avgTemp >= t; }
bool process_sensor_failed(const char*, const char*) { request_emergency_stop(""); return true; }
bool stopDuringCheck = false;  // штатный стоп на другом ядре между двумя проверками признака
bool rectification_ds_sensors_assigned() {
  if (stopDuringCheck) {
    lua_set_heater_channel_raised(RELE_CHANNEL1, false);
    PowerOn = false;
  }
  return assigned;
}
void notify_rectification_sensors_unassigned() { notifyCalls++; }
bool queue_samovar_command(SamovarCommands) { queueCalls++; return true; }
void mode_request_water_flow_emergency_if_needed() { if (flowLost) request_emergency_stop(""); }
@COMMON_FUNCS@

void rect_check() { static bool unassignedSensorsHandled = false; @RECT@ }
void nbk_check() { @NBK@ }
void suvid_check() { @SUVID@ }
void dist_check() { @DIST@ }
void bk_check() { @BK@ }
@BEER_FUNCS@

// Штатный стоп: реальные выбор keepMainRelay из set_power(false) и снятие реле.
bool acceleration_heater = false;
float target_power_volt = 0, current_power_volt = 0, current_power_p = 0;
struct {
  bool pendingPowerValueSet;
  int pendingPowerGeneration, pendingPowerRegulatorGeneration, regulatorGeneration;
} powerTransition;
@APPLY_OFF@
void force_heater_output_off_locked(bool, bool keepMainRelay = false) {
  apply_heater_outputs_off_locked(keepMainRelay);
}
void normal_stop() {
@STOP@
}

// Сборка без регулятора: нагрев пива и сыра снимает setHeaterPosition(false).
#undef SAMOVAR_USE_POWER
#define POWER_WORK_MODE 0
#define SAFETY_HEATER_OUTPUT_MAIN 1
#define portTICK_PERIOD_MS 1
void set_heater_state_flag(bool) {}
void set_current_power_mode_value(int) {}
void heater_enable_outputs(int) {}
void vTaskDelay(int) {}
@SET_HEATER@

// Смена режима и сброс в простое: процесса нет, до set_power(false) они не доходят.
enum MessageType { WARNING_MSG };
#define SAMOVAR_STATUS_IDLE 0
#define SAMOVAR_STARTVAL_IDLE 0
bool mixer_status = false, valve_status = false, StepperMoving = false;
int CurrrentStepperSpeed = 0, TargetStepps = 0, I2CStepperSpeed = 0;
int I2CPumpCmdSpeed = 0, I2CPumpTargetSteps = 0, I2CPumpTargetMl = 0;
int SamovarStatusInt = SAMOVAR_STATUS_IDLE, startval = SAMOVAR_STARTVAL_IDLE;
char startval_text_val[16];
char* power_text_ptr = nullptr;
int raiseOnLuaStop = 0;  // реле, которое скрипт поднимает перед самой остановкой Lua
void lua_raise(int pin);
void copyStringSafe(char*, const String&) {}
void reset_focus() {}
void set_menu_screen(int) {}
void stopService() {}
void stepper_safe_stop_reset() {}
void stop_active_process_for_mode() {}
void reset_sensor_counter() {}
void SendMsg(const char*, MessageType) {}
bool cheese_lua_stop_pending() { return false; }
bool request_lua_mode_stop() {
  if (raiseOnLuaStop != 0) lua_raise(raiseOnLuaStop);
  return true;
}
@LUA_OFF@
@STOP_LOCAL@
@SAMOVAR_RESET@

static int failures = 0;
static void check(bool ok, const char* mode, const char* what) {
  if (!ok) { std::cerr << "FAIL: " << mode << ": " << what << "\n"; failures++; }
}
static void reset() {
  Samovar_Mode = SAMOVAR_RECTIFICATION_MODE;
  programType = 'M';
  const Sensor good = {true, true, 20.0f};
  SteamSensor = WaterSensor = TankSensor = ACPSensor = good;
  PowerOn = false; assigned = true; flowLost = false;
  stopDuringCheck = false; raiseOnLuaStop = 0;
  emergencyCalls = queueCalls = notifyCalls = 0;
  lua_set_heater_channel_raised(RELE_CHANNEL1, false);
  lua_set_heater_channel_raised(RELE_CHANNEL4, false);
}
void lua_raise(int pin) {
  const int on = pin == RELE_CHANNEL1 ? SamSetup.rele1 : SamSetup.rele4;
  digitalWrite(pin, on);
  lua_track_heater_channel_write(pin, on);
}
// Одна неисправность: без нагрева молчим, при нагреве из Lua - ровно одна авария,
// оба реле сняты, следующий проход тих.
static void expect_once(void (*run)(), const char* mode, const char* fault) {
  run();
  check(emergencyCalls == 0, mode, "без нагрева авария не нужна");
  const int pins[] = {RELE_CHANNEL1, RELE_CHANNEL4};
  for (int pin : pins) {
    if (pin == RELE_CHANNEL4 && Samovar_Mode == SAMOVAR_CHEESE_MODE) continue;  // в сыре это слив
    emergencyCalls = 0;
    lua_raise(pin);
    run();
    check(emergencyCalls == 1, mode, fault);
    check(pinLevel[RELE_CHANNEL1] == !SamSetup.rele1 && pinLevel[RELE_CHANNEL4] == !SamSetup.rele4,
          mode, "авария обязана снять реле, поднятое из Lua");
    run();
    check(emergencyCalls == 1, mode, "авария повторяется после снятия реле");
  }
}

int main() {
  struct Mode { void (*run)(); const char* name; Sensor* sensor; SAMOVAR_MODE mode; };
  const Mode modes[] = {
    {rect_check, "ректификация", &WaterSensor, SAMOVAR_RECTIFICATION_MODE},
    {rect_check, "ректификация", &SteamSensor, SAMOVAR_RECTIFICATION_MODE},
    {rect_check, "ректификация", &TankSensor, SAMOVAR_RECTIFICATION_MODE},
    {nbk_check, "НБК", &WaterSensor, SAMOVAR_RECTIFICATION_MODE},
    {suvid_check, "сувид", &TankSensor, SAMOVAR_RECTIFICATION_MODE},
    {dist_check, "дистилляция", &WaterSensor, SAMOVAR_RECTIFICATION_MODE},
    {bk_check, "БК", &WaterSensor, SAMOVAR_RECTIFICATION_MODE},
    {mode_alarm_beer, "пиво", &TankSensor, SAMOVAR_BEER_MODE},
    {mode_alarm_beer, "пиво", &WaterSensor, SAMOVAR_BEER_MODE},
    {mode_alarm_beer, "пиво", &ACPSensor, SAMOVAR_BEER_MODE},
    {mode_alarm_cheese, "сыр", &TankSensor, SAMOVAR_CHEESE_MODE},
    {mode_alarm_cheese, "сыр", &WaterSensor, SAMOVAR_CHEESE_MODE},
    {mode_alarm_cheese, "сыр", &ACPSensor, SAMOVAR_CHEESE_MODE}};
  for (const Mode& mode : modes) {
    reset();
    Samovar_Mode = mode.mode;
    lua_raise(RELE_CHANNEL1);
    mode.run();
    check(emergencyCalls == 0, mode.name, "исправные датчики не должны вызывать аварию");
    reset();
    Samovar_Mode = mode.mode;
    mode.sensor->valid = false;
    expect_once(mode.run, mode.name, "отказ датчика при нагреве из Lua не замечен");
  }

  reset();
  WaterSensor.avgTemp = 76.0f;
  expect_once(nbk_check, "НБК", "перегрев воды при нагреве из Lua не замечен");
  reset();
  ACPSensor.avgTemp = 76.0f;
  expect_once(nbk_check, "НБК", "перегрев ТСА при нагреве из Lua не замечен");
  reset();
  flowLost = true;
  expect_once(nbk_check, "НБК", "потеря протока при нагреве из Lua не замечена");

  reset();
  assigned = false;
  expect_once(rect_check, "ректификация", "неназначенные датчики при нагреве из Lua не замечены");
  check(queueCalls == 0 && notifyCalls == 0, "ректификация", "нагрев из Lua штатной командой не остановить");
  // Штатный нагрев с неназначенными датчиками: одно уведомление и POWER_OFF, без аварии.
  reset();
  assigned = false;
  PowerOn = true;
  rect_check();
  rect_check();
  check(emergencyCalls == 0 && queueCalls == 1 && notifyCalls == 1, "ректификация",
        "штатная остановка при неназначенных датчиках изменилась");
  // Стоп на другом ядре успел снять реле и признак после первой проверки: аварии нет.
  reset();
  assigned = false;
  PowerOn = true;
  lua_raise(RELE_CHANNEL1);
  stopDuringCheck = true;
  rect_check();
  check(emergencyCalls == 0, "ректификация", "штатный стоп между двумя проверками признака принят за аварию");

  // Пиво и сыр: общий перегрев, предел сусла, необязательные датчики.
  const Mode brew[] = {{mode_alarm_beer, "пиво", nullptr, SAMOVAR_BEER_MODE},
                       {mode_alarm_cheese, "сыр", nullptr, SAMOVAR_CHEESE_MODE}};
  for (const Mode& mode : brew) {
    Sensor* hot[] = {&WaterSensor, &ACPSensor, &TankSensor};
    const float temps[] = {76.0f, 76.0f, BOILING_TEMP + 6.0f};
    for (int i = 0; i < 3; i++) {
      reset();
      Samovar_Mode = mode.mode;
      hot[i]->avgTemp = temps[i];
      expect_once(mode.run, mode.name, "перегрев при нагреве из Lua не замечен");
    }
    reset();
    Samovar_Mode = mode.mode;
    WaterSensor.configured = ACPSensor.configured = false;
    lua_raise(RELE_CHANNEL1);
    mode.run();
    check(emergencyCalls == 0, mode.name, "неназначенные датчики воды и ТСА не должны вызывать аварию");

    // Программа с PowerOn: датчики и охлаждение ведёт строка, здесь только предел сусла.
    reset();
    Samovar_Mode = mode.mode;
    PowerOn = true;
    TankSensor.valid = WaterSensor.valid = false;
    WaterSensor.avgTemp = 76.0f;
    mode.run();
    check(emergencyCalls == 0, mode.name, "поведение при PowerOn изменилось");
    TankSensor.avgTemp = BOILING_TEMP + 6.0f;
    mode.run();
    check(emergencyCalls == 1, mode.name, "предел сусла при PowerOn не сработал");
    reset();
    Samovar_Mode = mode.mode;
    PowerOn = true;
    programType = mode.mode == SAMOVAR_CHEESE_MODE ? 'C' : 'F';
    WaterSensor.avgTemp = 76.0f;
    mode.run();
    check(emergencyCalls == 1, mode.name, "перегрев воды на строке охлаждения не замечен");
  }

  // Слив сыра на реле 4, открытый прошивкой или скриптом, - не нагрев.
  for (int byLua = 0; byLua < 2; byLua++) {
    reset();
    Samovar_Mode = SAMOVAR_CHEESE_MODE;
    TankSensor.valid = false;
    WaterSensor.avgTemp = 76.0f;
    if (byLua) lua_raise(RELE_CHANNEL4); else cheese_set_drain(true);
    mode_alarm_cheese();
    check(emergencyCalls == 0, "сыр", "открытый слив принят за нагрев");
    check(pinLevel[RELE_CHANNEL4] == SamSetup.rele4, "сыр", "слив закрыт аварийной проверкой");
  }

  // Штатный стоп после записи "вкл" в реле 1 из Lua: реле и признак сняты вместе, аварии нет.
  reset();
  PowerOn = true;
  lua_raise(RELE_CHANNEL1);
  offAfterPowerOn = 0;
  normal_stop();
  check(offAfterPowerOn == 0, "стоп", "PowerOn снят раньше признаков Lua: надзор на другом ядре увидит нагрев из скрипта");
  check(!lua_heater_channel_raised(), "стоп", "признак Lua пережил штатную остановку");
  check(pinLevel[RELE_CHANNEL1] == !SamSetup.rele1, "стоп", "реле 1 осталось включённым без надзора");
  ACPSensor.avgTemp = 76.0f;
  assigned = false;
  nbk_check();
  rect_check();
  check(emergencyCalls == 0, "стоп", "штатная остановка взвела аварийную защёлку");
  // Скрипт поднял реле уже после остановки - это нагрев мимо PowerOn, надзор обязан видеть.
  lua_raise(RELE_CHANNEL1);
  nbk_check();
  check(emergencyCalls == 1, "стоп", "нагрев из Lua после остановки не замечен");
  // Без Lua порядок прежний: реле 1 ждёт команды сна регулятору.
  reset();
  PowerOn = true;
  digitalWrite(RELE_CHANNEL1, SamSetup.rele1);
  normal_stop();
  check(pinLevel[RELE_CHANNEL1] == SamSetup.rele1, "стоп", "без Lua реле 1 снято раньше команды сна");

  // Сборка без регулятора: выключение нагрева снимает реле, признак и учёт реле 1.
  reset();
  lua_raise(RELE_CHANNEL1);
  heaterMainRelayOn = true;
  unlockedMainOff = 0;
  setHeaterPosition(false);
  check(unlockedMainOff == 0, "без регулятора", "реле 1 снято без блокировки: запись из Lua может вклиниться");
  check(pinLevel[RELE_CHANNEL1] == !SamSetup.rele1 && !lua_heater_channel_raised() && !heaterMainRelayOn,
        "без регулятора", "после выключения нагрева остался признак включённого реле 1");
  check(!locked, "без регулятора", "блокировка не отпущена");

  // Простой: смена режима и сброс снимают реле, поднятые из Lua, и не взводят защёлку.
  struct Idle { void (*run)(); const char* name; };
  const Idle idles[] = {{stop_local_mode_actuators, "смена режима"}, {samovar_reset, "сброс"}};
  const SAMOVAR_MODE idleModes[] = {SAMOVAR_RECTIFICATION_MODE, SAMOVAR_CHEESE_MODE};
  const int heaterPins[] = {RELE_CHANNEL1, RELE_CHANNEL4};
  for (const Idle& idle : idles) {
    for (SAMOVAR_MODE mode : idleModes) {
      for (int pin : heaterPins) {
        reset();
        Samovar_Mode = mode;
        lua_raise(pin);
        unlockedMainOff = 0;
        idle.run();
        check(pinLevel[pin] == !(pin == RELE_CHANNEL1 ? SamSetup.rele1 : SamSetup.rele4),
              idle.name, "реле, поднятое из Lua, осталось включённым");
        check(unlockedMainOff == 0 && !locked, idle.name, "реле снимается не под emergencyStopMux");
        Samovar_Mode = SAMOVAR_RECTIFICATION_MODE;
        assigned = false;
        ACPSensor.avgTemp = 76.0f;
        rect_check();
        nbk_check();
        check(emergencyCalls == 0, idle.name, "оставшийся признак Lua взвёл аварийную защёлку");
      }
    }
    // Без признака Lua реле 1 ждёт команды сна регулятору после штатного стопа.
    reset();
    digitalWrite(RELE_CHANNEL1, SamSetup.rele1);
    idle.run();
    check(pinLevel[RELE_CHANNEL1] == SamSetup.rele1, idle.name, "без признака Lua снято реле 1");
  }
  for (int pin : heaterPins) {
    reset();
    raiseOnLuaStop = pin;
    samovar_reset();
    check(!lua_heater_channel_raised(), "сброс", "реле, поднятое перед остановкой Lua, осталось включённым");
  }

  check(lateClears == 0, "порядок", "признак Lua обязан сниматься до записи реле");

  if (failures != 0) return 1;
  std::cout << "Lua heater supervision in other modes passed\n";
  return 0;
}
'''


def run_modes_checks() -> list[str]:
    def function(source: str, signature: str) -> str:
        return signature + " {" + extract_function_body(source, signature) + "}\n"

    def sensor_line(name: str, signature: str) -> str:
        body = extract_function_body(read_text(name), signature)
        lines = [line for line in body.splitlines() if "mode_check_powered_cooling_sensors(" in line]
        if len(lines) != 1:
            raise ValueError(f"{name}: ожидалась одна проверка датчиков охлаждения, найдено {len(lines)}")
        return lines[0] + "\n"

    def between(body: str, start: str, end: str) -> str:
        return body[body.index(start):body.index(end)]

    power = read_text("power_regulator.h")
    try:
        rect = extract_function_body(read_text("alarm.h"), "void check_alarm()")
        nbk = extract_function_body(read_text("nbk.h"), "void check_alarm_nbk()")
        suvid = extract_function_body(read_text("suvid.h"), "inline void check_alarm_suvid()")
        beer = read_text("beer.h")
        cheese = read_text("cheese.h")
        stop = extract_function_body(power, "inline ActuatorCommandResult set_power(bool On, bool enqueueResetCommand)")
        stop_call = stop.index("force_heater_output_off_locked(")
        parts = {
            "@STOP@": stop[stop.rindex("#ifdef SAMOVAR_USE_POWER", 0, stop_call):
                           stop.index("if (power_transition_phase_is_off(", stop_call)],
            "@APPLY_OFF@": function(
                power, "inline void apply_heater_outputs_off_locked(bool keepMainRelay = false)"
            ),
            "@LUA_OFF@": function(power, "inline void heater_lua_outputs_off()"),
            "@STOP_LOCAL@": function(read_text("mode_switch.h"), "static void stop_local_mode_actuators()"),
            "@SAMOVAR_RESET@": function(read_text("Menu.ino"), "void samovar_reset()"),
            "@SET_HEATER@": function(beer, "void setHeaterPosition(bool state)"),
            "@BEER_FUNCS@": function(beer, "inline void beer_check_cooling_limits()")
            + function(beer, "inline void beer_check_wort_overheat_limit()")
            + function(cheese, "inline void cheese_check_cooling_limits()")
            + function(cheese, "inline void cheese_set_drain(bool open)")
            + function(mode_registry, "inline void mode_alarm_beer()")
            + function(mode_registry, "inline void mode_alarm_cheese()"),
            "@LUA_FUNCS@": function(lua, "inline bool lua_heater_channel_raised()")
            + function(lua, "inline void lua_set_heater_channel_raised(int pin, bool raised)")
            + function(lua, "inline void lua_track_heater_channel_write(int pin, int level)"),
            "@OFF_FUNCS@": function(power, "inline void heater_boost_output_off()")
            + function(power, "inline void heater_main_output_off_locked()"),
            "@COMMON_FUNCS@": function(
                mode_common, "inline bool mode_check_powered_cooling_sensors(const char* modeName)"
            )
            + function(mode_common, "inline void mode_request_overheat_emergency_if_needed()"),
            "@RECT@": between(rect, "if (!PowerOn", "#ifdef SAMOVAR_USE_POWER"),
            "@NBK@": between(nbk, "if (!PowerOn)", "mode_clear_alarm_pause_if_expired();"),
            "@SUVID@": between(suvid, "if (PowerOn", "#ifdef SAMOVAR_USE_POWER"),
            "@DIST@": sensor_line("distiller.h", "void check_alarm_distiller()"),
            "@BK@": sensor_line("BK.h", "void check_alarm_bk()"),
        }
    except ValueError as exc:
        return [str(exc)]
    harness = I18N_INCLUDE + "\n" + MODES_HARNESS
    for token, text in parts.items():
        harness = harness.replace(token, text)
    with tempfile.TemporaryDirectory(prefix="samovar-lua-modes-") as temp_dir:
        source = Path(temp_dir) / "modes_test.cpp"
        binary = Path(temp_dir) / "modes_test"
        source.write_text(harness, encoding="utf-8")
        result = subprocess.run(
            ["g++", "-std=c++11", "-Wall", "-Wextra", "-Werror", str(source), "-o", str(binary)],
            capture_output=True, text=True, check=False,
        )
        if result.returncode != 0:
            return ["modes harness failed to compile:\n" + result.stdout + result.stderr]
        result = subprocess.run([str(binary)], capture_output=True, text=True, check=False)
        if result.returncode != 0:
            return ["modes harness failed:\n" + result.stdout + result.stderr]
    return []


errors.extend(run_modes_checks())

if errors:
    for err in errors:
        print(f"FAIL: {err}")
    sys.exit(1)

print("Lua alarm supervision smoke check passed")
sys.exit(0)
