#pragma once

// Отформатировано так, чтоб сворачивать блоки для меньшего пользования скроллом
 #include <Arduino.h>
 #include "Samovar.h"
 #include "samovar_api.h"
 #include "runtime_helpers.h"
 #include "mode_common.h"
 #include "program_io.h"
 #include "safety_transition.h"
struct { // Структура для статистики
  float avgSpeed;
  float avgActiveSpeed;
  float totalVolume;
  float activeVolume;
  uint32_t startTime;
  uint32_t lastVolumeUpdate;
  uint32_t activeFeedMs;
} stats;
// === Новые и переименованные параметры по ТЗ ===
#define NBK_COLUMN_INERTIA_DEFAULT 180 // Инерция колонны (Ин), по умолчанию 180 секунд
#define NBK_OVERFLOW_PRESSURE_DEFAULT 40  // Давление захлёба (Дз), по умолчанию 40 мм рт.ст.
#define NBK_TN_DEFAULT 98.5 // Тн — нижний предел температуры барды, по умолчанию 98.5°C
#define NBK_DT_DEFAULT 0.5 // Допустимая просадка Т барды (dT), по умолчанию 0.5°C
#define NBK_DM_DEFAULT 100 // шаг регулирования мощности
#define NBK_DP_DEFAULT 0.5 // шаг регулирования подачи
#define NBK_TP_DEFAULT 81 // предельная Т пара
#define NBK_HIGH_TB_HOLD_TICKS 3 // сколько тиков подряд Тб выше Тн+dT нужно выдержать перед повышением По (задача 2)
#define NBK_TN_AUTOCAL_MAX 102.0f // [Тарировка Тн] верхняя граница уточнения Тн по датчику барды на 1-й итерации O
#define NBK_SPILL_DT_MULT 3 // [Пролив] порог пролива: Тн − 3·dT
// Параметры из Samovar_ini.h
// #define NBK_MULT_PAUSE_OVERFLOW 2 // Количество инерций в качестве паузы после захлёба
// #define USE_NBK_DELTA_PRESSURE // Включение коррекции температуры барды по давлению в бардоотводчике
// #define NBK_PUMP_LIMIT 30 // максимальная производительность насоса браги для Оптимизации, л/ч
// #define NBK_WORK_PRESSURE_RATIO 0.5f // [T1-2026-09-03] доля от давления захлёба
// #define NBK_PRESSURE_MARGIN 5 // [T1-2026-09-03] отступ вниз от давления захлёба при обучении
// #define USE_NBK_END_BY_STEAM_RISE // NBK_END_STEAM_RISE — доп. признак конца браги по росту Тп

uint16_t nbk_column_inertia = NBK_COLUMN_INERTIA_DEFAULT; // Инерция колонны (Ин)
float nbk_overflow_pressure = NBK_OVERFLOW_PRESSURE_DEFAULT; // Давление захлёба (Дз)
// [П7] Счётчик неудачных чтений датчика давления, по образцу DSSensor.ErrCount
// (alarm.h). Растёт в обеих ветках чтения (XGZ/1-Wire, sensorinit.h) при
// неудаче, обнуляется при успехе - см. nbk_pressure_stale() ниже.
int pressure_err_count = 0;
float nbk_M = 0; // М — текущая мощность, Вт
float nbk_M_max = 3200; // Максимальная мощность ТЭН-а в режиме НБК
float nbk_Mo = 0;   // Мо — оптимальная мощность, Вт
float nbk_dM = NBK_DM_DEFAULT; // dM — шаг регулирования мощности
float nbk_P = 0;    // П — текущая подача браги, л/ч
float nbk_Po = 0;   // По — оптимальная подача, л/ч
float nbk_dP = NBK_DP_DEFAULT; // dП — шаг регулирования подачи
float nbk_Tb = 0; // Тб — текущая температура барды
float nbk_Tn = NBK_TN_DEFAULT; // Тн — нижний предел температуры барды
float nbk_Tp = 0; // Тп — температура пара
float nbk_dD = 0; // dД — поправка к Тн по давлению (используется при #define USE_NBK_DELTA_PRESSURE)
float nbk_dT = NBK_DT_DEFAULT; // Допустимая просадка Т барды (dT)
float nbk_Tp_lim = NBK_TP_DEFAULT; // Предел температуры пара на этапе Работа
// === Переменные для этапа оптимизации ===
uint16_t nbk_opt_iter = 0;
uint32_t nbk_opt_next_time = 0;
uint32_t time_speed = 0; // для подсчета литража
bool nbk_opt_in_progress = false;
bool nbk_opt_found = false; // [П5.2/П13] найден ли оптимум хотя бы на одной итерации O
bool nbk_tn_autocal_done = false; // [Тарировка Тн] однократное уточнение nbkSessionConfig.tankTemp на каждый заход в O
// === Переменные для этапа работы ===
uint32_t nbk_work_next_time = 0;
uint32_t nbk_overheat_start_time = 0;
bool nbk_work_in_pause = false;
uint8_t nbk_work_pause_stage = 0;
bool manual_overflow = false; // флаг начавшегося захлёба в работе
uint32_t nbk_manual_overflow_until = 0; // [Ремонт-2026-09-02 П6] защёлка держится минимум MULT*Ин после снижения на Ручной настройке
bool noDZ_message_sent = false; // флаг сообщения об отсутствии ДЗ
bool nbk_overflow_happened = false; // флаг: в текущей паузе после захлёба (stage W) снижение Mo/Po ещё не применялось
bool nbk_pause_overflow_repeat_latched = false; // [T1] подавление повторных SendMsg о захлёбе в паузе W
float nbk_Po_ceiling = 0; // [T2] потолок повышающей коррекции подачи в Работе
uint8_t nbk_high_temp_ticks = 0; // [T2] счётчик тиков подряд с Тб выше Тн+dT
float nbk_pressure_ceiling = 0; // [T1-2026-09-03] рабочий потолок давления, мм (сессия, ОЗУ)
uint8_t nbk_high_pressure_ticks = 0; // [T1-2026-09-03] счётчик тиков/итераций подряд с давлением ≥ потолка
bool nbk_opt_entry_by_pressure = false; // [T1] автовход O→W вызван давлением — run_nbk_program включает причину в единственное сообщение; оба вызова с optimumEntry выставляют флаг явно (ранние return в run_nbk_program его не трогают)
uint32_t nbk_end_steam_start_time = 0; // Тп > 98°C непрерывно 60 секунд до завершения НБК
uint32_t nbk_dry_steam_start_time = 0; // [T3] отсчёт времени перегрева пара на Ручной настройке
uint32_t nbk_pressure_stale_start_time = 0; // [П7] отсчёт устойчивой потери показаний ДД
bool nbk_safe_waiting = false;
bool nbk_safe_wait_feed_stopped = false;
ActuatorCommandResult nbk_safe_wait_result = ACTUATOR_COMMAND_FAILED;
// Источник последней подтверждённой команды только для live UI: 0 неизвестен,
// 1 программа, 4 safety. Он не участвует в алгоритме НБК.
uint8_t nbkUiPowerSource = 0;
uint8_t nbkUiFeedSource = 0;
bool nbkUiPowerApplied = false;
bool nbkUiFeedApplied = false;
#ifdef USE_NBK_END_BY_STEAM_RISE
float nbk_steam_min = 0; // [T4] минимум Тп в Работе (не в паузе) с начала текущей сессии; 0 = ещё не зафиксирован
uint32_t nbk_steam_rise_start = 0; // [T4] millis() начала устойчивого роста Тп >= минимум + NBK_END_STEAM_RISE; 0 = не идёт
#endif

struct NbkSessionConfig {
  bool valid;
  uint16_t columnInertia;
  float deltaT;
  float tankTemp;
  float overflowPressure;
  float deltaPower;
  float deltaFeed;
  float steamTempLimit;
  float mainsVoltage;
  float heaterResistance;
  float maxPower;
};

static NbkSessionConfig nbkSessionConfig = {};
static const char* nbkSessionConfigError = ""; // [П70в] какое поле сорвало старт
static bool nbkHeaterResistanceInputValid = true;
static bool nbkMainsVoltageInputValid = true;
static bool nbkPreserveStartupInputValidity = false;

inline void nbk_preserve_startup_input_validity(
    float heaterResistance, float mainsVoltage) {
  nbkHeaterResistanceInputValid =
      heaterResistance >= CONTROL_HEATER_R_MIN &&
      heaterResistance <= CONTROL_HEATER_R_MAX;
  nbkMainsVoltageInputValid = mainsVoltage > 0 && mainsVoltage < 1000;
  nbkPreserveStartupInputValidity = true;
}

inline void nbk_capture_runtime_input_validity(
    float heaterResistance, float mainsVoltage) {
  if (nbkPreserveStartupInputValidity) {
    nbkPreserveStartupInputValidity = false;
    return;
  }
  nbkHeaterResistanceInputValid =
      heaterResistance >= CONTROL_HEATER_R_MIN &&
      heaterResistance <= CONTROL_HEATER_R_MAX;
  nbkMainsVoltageInputValid = mainsVoltage > 0 && mainsVoltage < 1000;
}

// [Ремонт-2026-09-02 П16] Тот же предел 230 В, что жёстко зашит в клэмпе регулятора
// мощности (power_regulator.h:788,791) - там нет именованной константы, а заводить
// общую ради одного числа НБК не стали (не трогаем чужой файл). Без клэмпа завышенный
// SamSetup.MainsVoltage (опечатка/неверный ввод) завышал бы верхний предел мощности
// НБК (nbkSessionConfig.maxPower) сверх реально возможного по сети.
static constexpr float NBK_MAINS_VOLTAGE_CAP = 230.0f;

inline bool nbk_capture_session_config() {
  const float heaterResistance = SamSetup.HeaterResistant;
  // [П70в] Раньше все 12 полей сворачивались в один configValid - оператор
  // получал общее "некорректные настройки" без указания, что именно поправить.
  // Проверяем по очереди и запоминаем первое сломанное поле; пороги и порядок
  // условий не меняются, только форма записи.
  const char* reason = nullptr;
  if (!(SamSetup.NbkIn > 1)) reason = TR(NBK_CFG_COLUMN_INERTIA, "инерция колонны Ин");
  else if (!(SamSetup.NbkDelta > 0)) reason = TR(NBK_CFG_DELTA_T, "поправка dT");
  else if (!(SamSetup.NbkTn > 0)) reason = TR(NBK_CFG_TANK_TEMP, "температура куба Тн");
  else if (!(SamSetup.NbkOwPress > 1)) reason = TR(NBK_CFG_FLOOD_PRESSURE, "давление захлёба ДД");
  else if (!(SamSetup.NbkDM > 1)) reason = TR(NBK_CFG_POWER_STEP, "шаг мощности dM");
  else if (!(SamSetup.NbkDP > 0)) reason = TR(NBK_CFG_FEED_STEP, "шаг подачи dП");
  else if (!(SamSetup.NbkSteamT > 80 && SamSetup.NbkSteamT <= 97)) reason = TR(NBK_CFG_STEAM_LIMIT, "предел температуры пара Тп");
  else if (!nbkMainsVoltageInputValid) reason = TR(NBK_CFG_MAINS_INPUT_INVALID, "напряжение сети (ввод не распознан)");
  else if (!nbkHeaterResistanceInputValid) reason = TR(NBK_CFG_HEATER_INPUT_INVALID, "сопротивление ТЭНа (ввод не распознан)");
  else if (!(SamSetup.MainsVoltage > 0 && SamSetup.MainsVoltage < 1000)) reason = TR(NBK_CFG_MAINS_RANGE, "напряжение сети вне диапазона");
  else if (!(heaterResistance >= CONTROL_HEATER_R_MIN && heaterResistance <= CONTROL_HEATER_R_MAX)) reason = TR(NBK_CFG_HEATER_RANGE, "сопротивление ТЭНа вне диапазона");
  if (reason != nullptr) {
    nbkSessionConfigError = reason;
    nbkSessionConfig = {};
    return false;
  }
  nbkSessionConfigError = "";
  nbkSessionConfig.columnInertia = SamSetup.NbkIn;
  nbkSessionConfig.deltaT = SamSetup.NbkDelta;
  nbkSessionConfig.tankTemp = SamSetup.NbkTn;
  nbkSessionConfig.overflowPressure = SamSetup.NbkOwPress;
  nbkSessionConfig.deltaPower = SamSetup.NbkDM;
  nbkSessionConfig.deltaFeed = SamSetup.NbkDP;
  nbkSessionConfig.steamTempLimit = SamSetup.NbkSteamT;
  nbkSessionConfig.mainsVoltage = SamSetup.MainsVoltage;
  nbkSessionConfig.heaterResistance = heaterResistance;
  const float cappedMainsVoltage = min(nbkSessionConfig.mainsVoltage, NBK_MAINS_VOLTAGE_CAP);
  nbkSessionConfig.maxPower = cappedMainsVoltage * cappedMainsVoltage / nbkSessionConfig.heaterResistance;
  nbkSessionConfig.valid = true;
  nbkUiPowerApplied = false;
  nbkUiFeedApplied = false;
  nbkUiPowerSource = 0;
  nbkUiFeedSource = 0;
  return true;
}

inline void nbk_clear_session_config() {
  nbkSessionConfig = {};
}

struct NbkTransitionState {
  SafetyTransition transition;
  uint8_t programNum;
  bool powerOffCleanupStarted; // reset_sensor_counter + сообщение о занятом логе — однократно на фазу *_WAIT_POWER_OFF
};

static NbkTransitionState nbkTransition = {{SAFETY_TRANSITION_IDLE, 0}, 0, false};

inline bool nbk_transition_blocks_process() {
  return nbkTransition.transition.phase == NBK_TRANSITION_HEAT_WAIT_POWER ||
         nbkTransition.transition.phase == NBK_TRANSITION_HEAT_WAIT ||
         nbkTransition.transition.phase == NBK_TRANSITION_HEAT_CANCEL_WAIT_POWER_OFF;
}

inline bool nbk_transition_active() {
  return safety_transition_active(nbkTransition.transition);
}

// [P7 F4] Отчётные блоки power_regulator.h (fail_close_regulator_locked → owner reset)
// используют этот предикат вместо nbk_transition_active(), чтобы не глушить свой
// SendMsg на фазах мягкого финиша (FINISH_WAIT/FINISH_WAIT_POWER_OFF) - там
// tick_nbk_transition() ничего не сообщает сам (finish-ветки return-ят молча).
// true - ТОЛЬКО на фазах старта нагрева, где heatStageValid-ветка tick_nbk_transition()
// сама шлёт сообщение о прерывании (“Запуск нагрева НБК прерван...”) - совпадает с
// nbk_transition_blocks_process() по построению (одни и те же фазы).
inline bool nbk_transition_reports_interruption() {
  return nbk_transition_blocks_process();
}

inline bool nbk_finish_transition_active() {
  return nbkTransition.transition.phase == NBK_TRANSITION_FINISH_WAIT ||
         nbkTransition.transition.phase == NBK_TRANSITION_FINISH_WAIT_POWER_OFF;
}

inline void cancel_nbk_transition() {
  safety_transition_cancel(nbkTransition.transition);
  nbkTransition.powerOffCleanupStarted = false;
}

//  === Прототипы функций для этапов ===
void handle_nbk_stage_heatup();
void handle_nbk_stage_manual();
void handle_nbk_stage_optimization();
void handle_nbk_stage_work();
void handle_overflow(const String& msg, bool finish = true, uint32_t pause_ms = 0, bool graceful = false);
inline bool nbk_close_data_log();
inline void nbk_cancel_program_start(const String& message); // [Ремонт-2026-09-02 П7] нужен для nbk_proc() выше её определения

inline void nbk_set_stream_dirty() {
  if (SamSetup.NbkUseStreamServo) set_capacity(1);
}

inline void nbk_set_stream_clean() {
  if (SamSetup.NbkUseStreamServo) set_capacity(0);
}

// [П7] «Несвежие» показания ДД — порог 10 подряд неудач, как у температурных
// датчиков (sensor_reading_valid в alarm.h). pressure_err_count наращивается
// по-разному в зависимости от того, какой датчик давления выбран в
// Samovar_ini.h (sensorinit.h):
// - без USE_PRESSURE_XGZ/_MPX/_1WIRE вовсе — счётчик нигде не трогается,
//   здесь всегда false.
// - USE_PRESSURE_XGZ: use_pressure_sensor==true, только если сенсор отозвался
//   при инициализации; pressure_sensor_get() начинается с `if
//   (!use_pressure_sensor) return;`, так что при неудачной инициализации
//   счётчик не растёт. Если инициализация удалась — растёт при реальных
//   сбоях чтения (I2C/семафор) и сбрасывается в 0 при успехе.
// - USE_PRESSURE_MPX: use_pressure_sensor всегда true, но сама ветка чтения
//   в pressure_sensor_get() не умеет отличать удачное чтение АЦП от
//   неудачного и pressure_err_count вообще не трогает — здесь тоже всегда
//   false, независимо от того, подключён ли физически датчик.
// - USE_PRESSURE_1WIRE: use_pressure_sensor принудительно true при
//   инициализации НЕЗАВИСИМО от того, отвечает ли физический датчик, а
//   чтение в DS_getvalue() (не pressure_sensor_get()!) не имеет ранней
//   проверки use_pressure_sensor и честно наращивает счётчик при каждой
//   неудаче — устойчивый обрыв (в т.ч. если провод вообще не подключён, а
//   макрос всё равно включён) даёт аварийный останов НБК через ~60 с. Судя
//   по всему, это намеренное fail-safe поведение для этой конфигурации.
inline bool nbk_pressure_stale() {
  return pressure_err_count > 10;
}

inline bool nbk_pressure_above_ceiling() { // [T1-2026-09-03] без ДД/при несвежих данных — всегда false, алгоритм не меняется
  return use_pressure_sensor && pressure_value >= 0 && !nbk_pressure_stale() &&
         nbk_pressure_ceiling > 0 && pressure_value >= nbk_pressure_ceiling;
}

inline void nbk_learn_pressure_ceiling() { // [T1-2026-09-03] предзахлёб: опускаем потолок по факту реального захлёба
  if (!use_pressure_sensor || pressure_value < 0 || nbk_pressure_stale()) return;
  const float floorCeiling = nbkSessionConfig.overflowPressure * NBK_WORK_PRESSURE_RATIO / 2.0f;
  float candidate = pressure_value - NBK_PRESSURE_MARGIN;
  if (candidate < floorCeiling) candidate = floorCeiling; // нижняя граница — половина стартового потолка
  if (candidate < nbk_pressure_ceiling) {
    nbk_pressure_ceiling = candidate;
    SendMsg(TR(NBK_CEILING_LOWERED_TO, "Потолок давления снижен до ") + String(nbk_pressure_ceiling, 0) + TR(NBK_MM_FLOODING_AT, " мм (захлёб при ") + String(pressure_value, 0) + TR(NBK_MM_CLOSE, " мм)"), NOTIFY_MSG);
  }
}

const char* nbkOverflowSource = "?";

bool overflow(){
  nbkOverflowSource = "?";
  if (PowerOn) {
   #ifdef USE_HEAD_LEVEL_SENSOR
      if (head_level_sensor_holded()) {
        nbkOverflowSource = TR(NBK_SRC_FLOOD_SENSOR, "ДЗ");
        return true;
      }
   #endif
    // [П7] Без свежих данных ДД нельзя отличить «всё хорошо» от «идёт
    // захлёб» — безопаснее остановить рост мощности/подачи, как при
    // реальном захлёбе.
    if (nbk_pressure_stale()) {
      nbkOverflowSource = TR(NBK_SRC_NO_PRESSURE_DATA, "нет данных ДД");
      return true;
    }
    if (pressure_value >= nbk_overflow_pressure) {
      nbkOverflowSource = TR(NBK_SRC_PRESSURE_SENSOR, "ДД");
      return true;
    }
  }
  return false;
}

// Источник уже определён при опросе: повторный опрос ДЗ сбрасывает его состояние.
inline const char* nbk_overflow_source() {
  return nbkOverflowSource;
}

// [Ремонт-2026-09-02 П12] Доступен ли хоть один детектор захлёба. SamSetup.UseHLS НЕ
// гейтит ДЗ (проверено: overflow()/head_level_sensor_holded() смотрят только на макрос
// USE_HEAD_LEVEL_SENSOR) - поэтому при собранном макросе ДЗ считается доступным. ДД
// доступен, если инициализация нашла датчик (use_pressure_sensor) и есть хоть одно
// показание (pressure_value >= 0; -1 - код "нет данных" из sensorinit.h).
inline bool nbk_overflow_detection_available() {
  bool hasLevelSensor = false;
#ifdef USE_HEAD_LEVEL_SENSOR
  hasLevelSensor = true;
#endif
  return hasLevelSensor || (use_pressure_sensor && pressure_value >= 0);
}

ActuatorCommandResult SetSpeed(float Speed) { // Прокладка для подсчета статистики
  if (!(Speed >= 0.0f)) return ACTUATOR_COMMAND_FAILED;
  I2CStepperDevice* pump = i2c_stepper_selected_pump();
  if (pump && (!pump->present || !i2c_stepper_refresh(*pump))) {
    return ACTUATOR_COMMAND_FAILED;
  }
  const float previousRate = pump
      ? i2c_get_liquid_rate_by_step(pump->status.currentSpeedStepsPerSec)
      : get_liquid_rate_by_step(CurrrentStepperSpeed);
  bool applied = false;
  if (pump) {
    applied = Speed == 0
        ? set_stepper_target(0, 0, 0, true)
        : start_second_i2c_pump(Speed, 0);
  } else if (Speed == 0) {
    stopService();
    stepper_safe_stop_reset();
    CurrrentStepperSpeed = 0;
    StepperMoving = false;
    applied = true;
  } else {
    CurrrentStepperSpeed = uint16_t(get_speed_from_rate(Speed));
    stopService();
    stepper_safe_set_motion(CurrrentStepperSpeed, 0, 2147483640);
    startService();
    applied = true;
  }
  if (!applied) return ACTUATOR_COMMAND_FAILED;
  uint32_t now = millis();
  if (time_speed == 0) {
    time_speed = now;
  }
  ProgramType currentType = current_program_type();
  if (currentType != 'H') { //Иначе в среднюю скорость попадает 1л/ч прогрева
    const uint32_t elapsed = now - time_speed;
    const float volume = previousRate * elapsed / 3600000.0f;
    stats.totalVolume += volume;
    if (previousRate > 0) {
      stats.activeVolume += volume;
      stats.activeFeedMs += elapsed;
    }
  }
  time_speed = now;
  nbk_P = Speed;
  return ACTUATOR_COMMAND_APPLIED;
}

inline ActuatorCommandResult nbk_set_power(float watts, uint64_t* generation = nullptr) {
#ifdef SAMOVAR_USE_POWER
  return set_current_power(fromPower(watts), generation);
#else
  (void)watts;
  if (generation != nullptr) *generation = 0;
  return ACTUATOR_COMMAND_FAILED;
#endif
}

enum NbkActuatorDeadlineTarget : uint8_t {
  NBK_ACTUATOR_NO_DEADLINE = 0,
  NBK_ACTUATOR_OPTIMIZATION_DEADLINE,
  NBK_ACTUATOR_WORK_DEADLINE,
};

struct NbkActuatorCommandState {
  bool active;
  ActuatorCommandResult result;
  uint64_t generation;
  float candidateM;
  float candidateP;
  uint32_t deadline;
  uint32_t nextDelayMs;
  uint16_t iteration;
  NbkActuatorDeadlineTarget deadlineTarget;
  bool commitProgram;
  uint8_t candidateProgramNum;
  bool commitKeepsOptimum; // [П1] true = коммит переводит W в паузу автовхода, не переписывая nbk_Mo/nbk_Po
  bool closeSafeWaitPair;
  bool closeTransitionPair;
};

static NbkActuatorCommandState nbkActuatorCommand = {};
static constexpr uint32_t NBK_ACTUATOR_TIMEOUT_MS = 15000;

inline void nbk_reset_actuator_command() {
  nbkActuatorCommand = {};
}

inline void nbk_enter_safe_wait(const String& reason) {
  const bool closeTransitionPair = nbkActuatorCommand.closeTransitionPair;
  nbk_reset_actuator_command();
  const ActuatorCommandResult feedResult = SetSpeed(0);
  set_power(false, false);
  nbk_safe_wait_feed_stopped =
      feedResult == ACTUATOR_COMMAND_APPLIED;
  nbk_safe_waiting = true;
  if (power_transition_active()) {
    nbk_safe_wait_result = nbk_safe_wait_feed_stopped
        ? ACTUATOR_COMMAND_PENDING
        : ACTUATOR_COMMAND_FAILED;
  } else if (!PowerOn) {
    nbk_M = 0;
    nbkUiPowerSource = 4;
    nbkUiPowerApplied = true;
    if (nbk_safe_wait_feed_stopped) {
      nbkUiFeedSource = 4;
      nbkUiFeedApplied = true;
    }
    nbk_safe_wait_result = nbk_safe_wait_feed_stopped
        ? ACTUATOR_COMMAND_APPLIED
        : ACTUATOR_COMMAND_FAILED;
  } else {
    nbk_safe_wait_result = ACTUATOR_COMMAND_FAILED;
  }
  if (closeTransitionPair) {
    runtime_pair_end(
        UI_WAIT_NBK_TRANSITION,
        RUNTIME_PAIR_ERROR,
        TR(NBK_HEATUP_ACTUATORS_NOT_CONFIRMED, "Разгон НБК не подтвердил команды приводов."),
        ALARM_MSG);
  }
  runtime_pair_begin(
      UI_WAIT_NBK_SAFE,
      TR(NBK_SAFE_WAIT, "Безопасное ожидание НБК."),
      nbk_safe_wait_result == ACTUATOR_COMMAND_APPLIED
          ? WARNING_MSG
          : ALARM_MSG);
  SendMsg(reason, nbk_safe_wait_result == ACTUATOR_COMMAND_APPLIED
      ? WARNING_MSG
      : ALARM_MSG);
}

inline void tick_nbk_safe_wait() {
  if (!nbk_safe_waiting || power_transition_active()) return;
  if (!PowerOn) {
    nbk_M = 0;
    nbkUiPowerSource = 4;
    nbkUiPowerApplied = true;
  }
  nbk_safe_wait_result =
      nbk_safe_wait_feed_stopped && !PowerOn
          ? ACTUATOR_COMMAND_APPLIED
          : ACTUATOR_COMMAND_FAILED;
}

inline bool nbk_schedule_actuator_command(
    float candidateM,
    float candidateP,
    NbkActuatorDeadlineTarget deadlineTarget,
    uint32_t nextDelayMs,
    uint16_t iteration,
    bool commitProgram = false,
    uint8_t candidateProgramNum = 0,
    bool commitKeepsOptimum = false,
    bool closeSafeWaitPair = false,
    bool closeTransitionPair = false) {
  if (nbkActuatorCommand.active ||
      !(candidateM >= 0.0f) ||
      !(candidateP >= 0.0f)) {
    return false;
  }
  nbkActuatorCommand.active = true;
  nbkActuatorCommand.result = ACTUATOR_COMMAND_ACCEPTED;
  nbkActuatorCommand.generation = 0;
  nbkActuatorCommand.candidateM = candidateM;
  nbkActuatorCommand.candidateP = candidateP;
  nbkActuatorCommand.deadline =
      safety_deadline_after(millis(), NBK_ACTUATOR_TIMEOUT_MS);
  nbkActuatorCommand.nextDelayMs = nextDelayMs;
  nbkActuatorCommand.iteration = iteration;
  nbkActuatorCommand.deadlineTarget = deadlineTarget;
  nbkActuatorCommand.commitProgram = commitProgram;
  nbkActuatorCommand.candidateProgramNum = candidateProgramNum;
  nbkActuatorCommand.commitKeepsOptimum = commitKeepsOptimum;
  nbkActuatorCommand.closeSafeWaitPair = closeSafeWaitPair;
  nbkActuatorCommand.closeTransitionPair = closeTransitionPair;
  return true;
}

inline void tick_nbk_actuator_command() {
  if (!nbkActuatorCommand.active) return;
  if (safety_deadline_expired(millis(), nbkActuatorCommand.deadline)) {
    nbk_enter_safe_wait(
        TR(NBK_ACTUATOR_CONFIRM_TIMEOUT, "Таймаут подтверждения приводов НБК. Безопасное ожидание."));
    return;
  }

  if (nbkActuatorCommand.result == ACTUATOR_COMMAND_ACCEPTED) {
    if (!PowerOn) {
      nbk_enter_safe_wait(
          TR(NBK_ACTUATOR_CMD_HEATING_OFF, "Команда приводов НБК отклонена при выключенном нагреве."));
      return;
    }
    if (power_transition_start_pending()) return;
    nbkActuatorCommand.result = nbk_set_power(
        nbkActuatorCommand.candidateM,
        &nbkActuatorCommand.generation);
  } else if (nbkActuatorCommand.result == ACTUATOR_COMMAND_PENDING) {
#ifdef SAMOVAR_USE_POWER
    nbkActuatorCommand.result =
        current_power_command_status(nbkActuatorCommand.generation);
#else
    nbkActuatorCommand.result = ACTUATOR_COMMAND_FAILED;
#endif
  }

  if (nbkActuatorCommand.result == ACTUATOR_COMMAND_PENDING) return;
  if (nbkActuatorCommand.result != ACTUATOR_COMMAND_APPLIED) {
    nbk_enter_safe_wait(
        TR(NBK_REGULATOR_NOT_CONFIRMED, "Регулятор не подтвердил команду НБК. Безопасное ожидание."));
    return;
  }
  if (SetSpeed(nbkActuatorCommand.candidateP) != ACTUATOR_COMMAND_APPLIED) {
    nbk_enter_safe_wait(
        TR(NBK_PUMP_NOT_CONFIRMED, "Насос НБК не подтвердил команду. Нагрев выключен."));
    return;
  }

  nbk_M = nbkActuatorCommand.candidateM;
  nbkUiPowerSource = 1;
  nbkUiFeedSource = 1;
  nbkUiPowerApplied = true;
  nbkUiFeedApplied = true;
  if (nbkActuatorCommand.closeSafeWaitPair) {
    runtime_pair_end(
        UI_WAIT_NBK_SAFE,
        RUNTIME_PAIR_RESUMED,
        TR(NBK_WORK_RESUMED, "Работа НБК возобновлена."),
        NOTIFY_MSG);
  }
  if (nbkActuatorCommand.closeTransitionPair) {
    runtime_pair_end(
        UI_WAIT_NBK_TRANSITION,
        RUNTIME_PAIR_RESUMED,
        TR(NBK_WARMUP_POWER_FEED_SET, "Мощность и подача для прогрева НБК установлены."),
        NOTIFY_MSG);
  }
  if (nbkActuatorCommand.deadlineTarget ==
      NBK_ACTUATOR_OPTIMIZATION_DEADLINE) {
    nbk_opt_iter = nbkActuatorCommand.iteration;
    nbk_opt_next_time = safety_deadline_after(
        millis(), nbkActuatorCommand.nextDelayMs);
  } else if (nbkActuatorCommand.deadlineTarget ==
             NBK_ACTUATOR_WORK_DEADLINE) {
    nbk_work_next_time = safety_deadline_after(
        millis(), nbkActuatorCommand.nextDelayMs);
  }
  if (nbkActuatorCommand.commitProgram) {
    ProgramNum = nbkActuatorCommand.candidateProgramNum;
    if (!nbkActuatorCommand.commitKeepsOptimum) {
      nbk_Mo = nbkActuatorCommand.candidateM;
      nbk_Po = nbkActuatorCommand.candidateP;
    }
    nbk_Po_ceiling = nbk_Po; // [П10] потолок всегда синхронизирован с текущим nbk_Po
    nbk_high_temp_ticks = 0;
    nbk_high_pressure_ticks = 0; // [T1-2026-09-03] после коммита начинаем счёт заново
    nbk_pause_overflow_repeat_latched = false;
    nbk_work_in_pause = nbkActuatorCommand.commitKeepsOptimum;
    if (nbkActuatorCommand.commitKeepsOptimum) nbk_work_pause_stage = 1;
    nbk_overflow_happened = false;
    nbk_safe_waiting = false;
    nbk_safe_wait_feed_stopped = false;
    nbk_safe_wait_result = ACTUATOR_COMMAND_FAILED;
  }
  nbk_reset_actuator_command();
}

float toPower(float value) { // конвертер в мощность ( V | W ) => W
 #ifdef SAMOVAR_USE_SEM_AVR
    return value; // если нечто иное возвращаем неизменным
 #else
      const float R = nbkSessionConfig.heaterResistance;
      return value * value / R; //если от kvic или RVMK пересчитываем в P
 #endif
  }
float fromPower(float value) { // конвертер из мощности: W => ( V | W )
 #ifdef SAMOVAR_USE_SEM_AVR
    return value;
 #else
      return sqrtf(value * nbkSessionConfig.heaterResistance);
 #endif
  }

bool nbk_stage_sensors_valid(ProgramType wtype) {
  if (wtype == 'H' || wtype == 'S') {
    if (!sensor_valid(SteamSensor) && process_sensor_failed(TR(NBK_MODE_NAME, "НБК"), TR(NBK_SENSOR_VAPOR, "пара"))) return false;
  }
  if (wtype == 'O' || wtype == 'W') {
    if (!sensor_valid(SteamSensor) && process_sensor_failed(TR(NBK_MODE_NAME, "НБК"), TR(NBK_SENSOR_VAPOR, "пара"))) return false;
    if (!sensor_valid(TankSensor) && process_sensor_failed(TR(NBK_MODE_NAME, "НБК"), TR(NBK_SENSOR_BOILER, "куба"))) return false;
  }
  return true;
}

// [Ремонт-2026-09-02 П4] Ручные Voltage/pnbk не должны обходить алгоритм НБК на
// Оптимизации и в Работе - исполнители в Samovar.ino (tick_apply_pending_voltage/
// tick_apply_pending_pnbk) проверяют этот предикат перед применением команды и
// отклоняют её, если он true.
inline bool nbk_manual_control_locked() {
  return SamovarStatusInt == SAMOVAR_STATUS_NBK &&
      startval >= SAMOVAR_STARTVAL_NBK_RUNNING &&
      (current_program_type() == 'O' || current_program_type() == 'W');
}

// [Ремонт-2026-09-02 П4] Реальная текущая подача насоса (л/ч), а не последнее
// заданное значение nbk_P - используется там, где нужна фактическая скорость
// шагового насоса (снижение на 1/3 при захлёбе на Ручной настройке и в
// handle_overflow()).
inline float nbk_actual_feed_rate() {
  I2CStepperDevice* pump = i2c_stepper_selected_pump();
  return pump
      ? i2c_get_liquid_rate_by_step(get_stepper_speed())
      : get_liquid_rate_by_step(CurrrentStepperSpeed);
}

void nbk_proc() { //главный цикл НБК
  if (nbk_safe_waiting) {
    tick_nbk_safe_wait();
    // [Ремонт-2026-09-02 П7] Раньше при неподтверждённом останове (результат не APPLIED)
    // повторное нажатие "Включить нагрев" просто возвращалось из цикла и НИЧЕГО не
    // повторяло - обычный tick_nbk_safe_wait() опрашивает состояние, но не переотправляет
    // команды останова. Теперь на каждый такой такт делаем ОДНУ попытку довести останов
    // до конца, а если не получилось - явно отменяем попытку старта вместо тишины.
    if (startval == SAMOVAR_STARTVAL_NBK_START &&
        nbk_safe_wait_result != ACTUATOR_COMMAND_APPLIED &&
        !power_transition_active()) {
      if (!nbk_safe_wait_feed_stopped) {
        nbk_safe_wait_feed_stopped = SetSpeed(0) == ACTUATOR_COMMAND_APPLIED;
      }
      if (PowerOn) set_power(false, false);
      tick_nbk_safe_wait();
      if (nbk_safe_wait_result != ACTUATOR_COMMAND_APPLIED) {
        nbk_cancel_program_start(
            TR(NBK_RESTART_IMPOSSIBLE, "Перезапуск НБК невозможен: ") +
            String(nbk_safe_wait_feed_stopped
                ? TR(NBK_HEATING_NOT_OFF_YET, "нагрев ещё не выключен")
                : TR(NBK_PUMP_STOP_NOT_CONFIRMED, "насос не подтвердил останов")));
        return;
      }
    }
    if (startval != SAMOVAR_STARTVAL_NBK_START ||
        nbk_safe_wait_result != ACTUATOR_COMMAND_APPLIED) {
      return;
    }
    nbk_safe_waiting = false;
    nbk_safe_wait_feed_stopped = false;
    nbk_safe_wait_result = ACTUATOR_COMMAND_FAILED;
  }
  if (nbkActuatorCommand.active) {
    tick_nbk_actuator_command();
    return;
  }
  if (startval == SAMOVAR_STARTVAL_NBK_START) {
    run_nbk_program(0);
    return;
  }
  if (!nbkSessionConfig.valid) {
    nbk_enter_safe_wait(TR(NBK_SESSION_CONFIG_NOT_CAPTURED, "Конфигурация сессии НБК не зафиксирована."));
    return;
  }
  nbk_column_inertia = nbkSessionConfig.columnInertia;
  nbk_dT = nbkSessionConfig.deltaT;
  nbk_Tn = nbkSessionConfig.tankTemp;
  nbk_overflow_pressure = nbkSessionConfig.overflowPressure;
  nbk_dM = nbkSessionConfig.deltaPower;
  nbk_dP = nbkSessionConfig.deltaFeed;
  nbk_Tp_lim = nbkSessionConfig.steamTempLimit;
  nbk_M_max = nbkSessionConfig.maxPower;

  if (nbk_transition_blocks_process()) return;

  if (ProgramNum >= NBK_PROGRAM_MAX || ProgramNum >= ProgramLen || ProgramNum >= PROGRAM_MAX) {
    request_emergency_stop(TR(NBK_PROGRAM_LINE_OUT_OF_RANGE, "Ошибка программы НБК: номер строки вне диапазона"));
    return;
  }

  ProgramType wtype = program[ProgramNum].WType; // Выбор и обработка этапа
  if (program_type_empty(wtype)) {
    request_emergency_stop(TR(NBK_PROGRAM_LINE_NOT_SET, "Ошибка программы НБК: строка не задана"));
    return;
  }
  if (!nbk_stage_sensors_valid(wtype)) return;

  if (wtype == 'H') {
    handle_nbk_stage_heatup();
    return;
  } else if (wtype == 'S') {
    handle_nbk_stage_manual();
    return;
  } else if (wtype == 'O') {
    handle_nbk_stage_optimization();
    return;
  } else if (wtype == 'W') {
    handle_nbk_stage_work();
    return;
  }
  vTaskDelay(10 / portTICK_PERIOD_MS);
}


// === Реализация функций этапов ===
// =================================

// 1) "Разгон" - разгон парогенератора до Тп > 75°C.
void handle_nbk_stage_heatup() {
    nbk_Tp = SteamSensor.avgTemp; // обновляем
  //- разгон парогенератора до Тп > 75°C.
  if (nbk_Tp >= 75) {
    run_nbk_program(ProgramNum + 1);
    return;
  }
  //Если захлёб (пользователь задал слишком большие М и П), М=0, П=0 (обнуляем нагрев и подачу),
  //выводим сообщение "Захлёб колонны! Останов программы".
 if (overflow()){
    handle_overflow(
      TR(NBK_WARMUP_TOO_HIGH_PREFIX, "На прогреве заданы слишком большие ") + String(PWR_MSG) + TR(NBK_AND_OR_FEED_PROGRAM_STOP, " и/или подача! Останов программы."), true, 0, true);
}
  vTaskDelay(200 / portTICK_PERIOD_MS);
}


//2) "Ручная настройка" - определение Ин, Тн, Мо и По вручную (в инструкции)
 //Время не ограничено, переход к следующей строке по кнопке "Следующая программа",
 //при переходе передаём в Оптимизацию текущие М и П.
void handle_nbk_stage_manual() { //Если захлёб, выводим сообщение "Захлёб колонны!", М=1/2, П=1/3 (оставляем от подачи треть, половиним мощность).
  bool hasOverflow = overflow();
  if (hasOverflow && !manual_overflow) {
      nbk_learn_pressure_ceiling(); // [T1-2026-09-03] handle_overflow() здесь не зовётся — обучаем явно
      nbk_set_stream_dirty();
      const float candidateP = nbk_actual_feed_rate() / 3; // [Ремонт-2026-09-02 П4] реальная подача насоса
      // [T14 п.1] Нижняя граница в ваттном домене НБК - симметрично волюм. клэмпу.
      const float candidateM = max(toPower(target_power_volt) / 2, toPower(power_work_mode_threshold()));
      if (!nbk_schedule_actuator_command(
              candidateM,
              candidateP,
              NBK_ACTUATOR_NO_DEADLINE,
              0,
              nbk_opt_iter)) {
        nbk_enter_safe_wait(
            TR(NBK_AFTER_FLOOD_REDUCE_REJECTED, "Снижение приводов НБК после захлёба не принято."));
        return;
      }
      manual_overflow = true;
      // [Ремонт-2026-09-02 П6] Защёлка держится минимум MULT*Ин после снижения -
      // симметрично паузе после захлёба в Оптимизации/Работе, а не снимается мгновенно
      // по первому же сухому такту.
      nbk_manual_overflow_until = safety_deadline_after(
          millis(), uint32_t(NBK_MULT_PAUSE_OVERFLOW) * nbk_column_inertia * 1000);
      SendMsg(TR(NBK_FLOODING_BY, "Захлёб по ") + String(nbk_overflow_source()) + TR(NBK_FEED_THIRD_POWER_HALF, ". Подача 1/3, мощность 1/2."), ALARM_MSG);
      vTaskDelay(200 / portTICK_PERIOD_MS);
      return;
  } else if (manual_overflow && !hasOverflow && safety_deadline_expired(millis(), nbk_manual_overflow_until)) {
    manual_overflow = false;
    nbk_manual_overflow_until = 0;
  }
  vTaskDelay(200 / portTICK_PERIOD_MS);
}


//3) "Оптимизация" - автоматическое определение Мо и По.
void handle_nbk_stage_optimization() {
  if (!nbk_opt_in_progress) { // Ждем 30 сек чтобы пользователь успел пропустить Оптимизацию если захочет,
    //в этом случае передаём полученные от Ручной настройки М и П в Работу как Мо и По
    if ((millis() - begintime) < 30000) {  // [C-13] overflow-safe: ещё в пределах 30 с от begintime
      if (overflow()) { // [T1] опрос захлёба во время ожидания пропуска Оптимизации
        handle_overflow(
          TR(NBK_BEFORE_OPT_SETUP_PREFIX, "Ещё до начала Оптимизации — заданные на Настройке ") + String(PWR_MSG) + TR(NBK_AND_FEED_TOO_HIGH_STOP, " и подача слишком велики. Останов."),
          true, 0);
        return;
      }
      vTaskDelay(200 / portTICK_PERIOD_MS);
      return;
    }

    if (!nbk_overflow_detection_available()) { //даём время пользователю задать вручную параметры в "Работе", если не задал - передадутся те, что были в Настройке
      if (!noDZ_message_sent) {
        SendMsg(TR(NBK_OPT_NO_FLOOD_SENSOR, "Оптимизация невозможна - отсутствует датчик захлёба. Установите вручную нужные параметры в программе этапа Работа и нажмите кнопку Следующая программа. Через 10 минут процесс перейдёт в безопасное ожидание (нагрев и подача выключены)."), ALARM_MSG);
      }
      noDZ_message_sent = true;
      if ((millis() - begintime) < 600000) {  // [C-13] overflow-safe: ещё в пределах 10 мин от begintime
        if (overflow()) { // [T1] опрос захлёба во время ожидания ручного перехода к Работе
          handle_overflow(
            TR(NBK_MANUAL_WORK_WAIT_PREFIX, "При ожидании ручного перехода к Работе — заданные ") + String(PWR_MSG) + TR(NBK_AND_FEED_TOO_HIGH_STOP, " и подача слишком велики. Останов."),
            true, 0);
          return;
        }
        vTaskDelay(200 / portTICK_PERIOD_MS);
        return;
      }
      run_nbk_program(ProgramNum + 1);
      return;
    }

    nbk_opt_in_progress = true; // Пауза на пропуск Оптимизации закончена
    begintime = 0; // Сбрасываем отсчет для корректной обработки разницы окончания оптимизации, по захлёбу или нет

    // второй этап инициализации Оптимизации
    // nbk_Mo/nbk_Po НЕ обнуляются - хранят последние реальные значения
    // (Ручная настройка или прошлая Оптимизация); "оптимум найден на этой
    // Оптимизации" отслеживает отдельный флаг nbk_opt_found.
      nbk_opt_found = false;
      //передаём в Оптимизацию текущие М и П. (те, что сложились после манипуляций пользователя в Настройке)
      float candidateM = toPower(target_power_volt) > 100
          ? toPower(target_power_volt)
          : 0.3 * nbk_M_max;
      float candidateP = nbk_actual_feed_rate();
      if (!(candidateP > 0)) candidateP = 10;
      if (program[ProgramNum].Power > 0) {
        candidateM = toPower(program[ProgramNum].Power);
      }
      if (program[ProgramNum].Speed > 0) {
        candidateP = program[ProgramNum].Speed;
      }
      if (!nbk_schedule_actuator_command(
              candidateM,
              candidateP,
              NBK_ACTUATOR_OPTIMIZATION_DEADLINE,
              uint32_t(nbk_column_inertia *
                  NBK_MULT_PAUSE_OVERFLOW / 3.0f * 1000),
              0)) {
        nbk_enter_safe_wait(
            TR(NBK_OPT_INITIAL_REJECTED, "Начальные параметры Оптимизации НБК не приняты."));
        return;
      }
#ifdef SAMOVAR_USE_POWER
     SendMsg(TR(NBK_OPT_ACCEPTED_FROM, "Оптимизация принята с: ") + String(fromPower(candidateM),0) + String(PWR_SIGN) + ",  " + String(candidateP,1) + TR(NBK_UNIT_LPH_SP, " л/ч "), NOTIFY_MSG);
#endif
  }

  // Собственно цикл оптимизации
  if (nbk_opt_in_progress) {
     if (nbk_opt_iter >= 300) {
       run_nbk_program(ProgramNum + 1);
       return;
     }
     if (overflow()) { // Если захлёб по ДЗ или ДД
        if (!nbk_opt_found) {
          // Если захлёб до того, как оптимум был найден хотя бы на одной
          // итерации (П5.2/П13) - продолжать оптимизацию бессмысленно.
          handle_overflow(TR(NBK_SET_PARAMS_PREFIX, "Заданные параметры ") + String(PWR_MSG) + TR(NBK_AND_SPEED_TOO_HIGH_OPT_STOP, " и Скорость слишком велики — оптимизация невозможна. Останов."), true, 0);
        } else {
          // Если захлёб после того, как оптимум найден - автовход в Работу
          // (П1): паузу MULT*Ин, снижение до Мо/2, По/3 и единственное
          // сообщение целиком делает optimumEntry-ветка run_nbk_program.
          nbk_set_stream_dirty();
          nbk_opt_entry_by_pressure = false; // [T1] причина — захлёб; флаг мог остаться от сорвавшегося автовхода по давлению
          run_nbk_program(ProgramNum + 1, false, true);
        }
        return;
     }

    if (safety_deadline_expired(millis(), nbk_opt_next_time)) {//Если пауза на инерцию вышла
    nbk_Tb = TankSensor.avgTemp;
    // Ядро оптимизации
    // 3.3) если Тб >= Тн то (По=П, Мо=М, новая П = П + dП, переход на 3.1) //увеличили подачу,
    // иначе (новые П = П − dП, М = М + dM, переход на 3.1) // уменьшили подачу, увеличили мощность
    #ifdef USE_NBK_DELTA_PRESSURE
      if (pressure_value != -1) {
          nbk_dD = 0.00001913 * pressure_value * pressure_value + 0.03694 * pressure_value; // Поправка по давлению если включена в Samovar_ini.h
      }
    #endif

    if (!nbk_tn_autocal_done) { // [Тарировка Тн] один раз за сессию — на первой итерации ядра O, до проверки давления и температурного ветвления
      nbk_tn_autocal_done = true;
      const float measuredTn = nbk_Tb - nbk_dD; // минус dD: поправка по давлению не должна учитываться дважды
      if (measuredTn > nbkSessionConfig.tankTemp && measuredTn <= NBK_TN_AUTOCAL_MAX) {
        const float previousTn = nbkSessionConfig.tankTemp;
        nbkSessionConfig.tankTemp = measuredTn; // nbk_proc() каждый тик копирует nbk_Tn из снимка — правим сам снимок
        nbk_Tn = measuredTn;
        String msg; msg.reserve(128);
        msg += TR(NBK_TN_REFINED_BY_SENSOR, "Опорная Тн уточнена по датчику барды: ");
        msg += String(measuredTn, 1);
        msg += TR(NBK_C_IN_SETTINGS, " °C (в настройках ");
        msg += String(previousTn, 1);
        msg += " °C)";
        SendMsg(msg, NOTIFY_MSG);
      }
    }

    if (nbk_opt_found && nbk_pressure_above_ceiling()) { // [T1-2026-09-03] предзахлёб: оптимум уже есть, дальше рисковать нельзя
      nbk_high_pressure_ticks++;
      if (nbk_high_pressure_ticks >= NBK_HIGH_TB_HOLD_TICKS) {
        nbk_high_pressure_ticks = 0; // сработали — в Работе счёт «подряд» начинается заново
        nbk_opt_entry_by_pressure = true; // причина уходит в единственное сообщение optimumEntry-ветки run_nbk_program
        run_nbk_program(ProgramNum + 1, false, true);
        return;
      }
    } else {
      nbk_high_pressure_ticks = 0;
    }

    const float currentM = nbk_M;
    const float currentP = nbk_P;
    float candidateM = currentM;
    float candidateP = currentP;
    nbk_Tp = SteamSensor.avgTemp; // обновляем
    if ((nbk_Tb >= nbk_Tn + nbk_dD) && (nbk_Tp >= nbk_Tp_lim)) { // если по барде и пару всё Ок
      nbk_opt_found = true; // [П5.2] хотя бы одна удачная итерация состоялась
      nbk_Po = currentP;
      nbk_Mo = currentM;
      candidateP += nbk_dP;
      if (candidateP > NBK_PUMP_LIMIT) {
#ifdef SAMOVAR_USE_POWER
        SendMsg(TR(NBK_FEED_LIMIT_REACHED, "Достигнута предельная подача (") + String(NBK_PUMP_LIMIT) + TR(NBK_LPH_RESULT_COLON, " л/ч). Результат: ") + String(fromPower(nbk_Mo),0) + String(PWR_SIGN), WARNING_MSG);
#endif
        run_nbk_program(ProgramNum + 1);
        return;
      }
      String msg; msg.reserve(128);
      msg += TR(NBK_OPT_TB_GE_TN, "Оптимизация: Тб >= Тн (");
      msg += String(nbk_Tn + nbk_dD, 1);
      msg += TR(NBK_INCREASING_FEED_ITER, "), увеличиваем подачу. Итерация ");
      msg += uint16_t(nbk_opt_iter + 1);
      SendMsg(msg, NOTIFY_MSG);
    } else {
      if ((currentM + nbk_dM) > nbk_M_max) {
        if (nbk_opt_found) {
          SendMsg(TR(NBK_POWER_LIMIT_REACHED, "Достигнута предельная мощность. (") + String(currentM ,0) + "+dM>" + String(nbk_M_max,0)  + TR(NBK_W_RESULT_COLON, " Вт.). Результат: ") + String(nbk_Po,1) + TR(NBK_UNIT_LPH_DOT, " л/ч."), WARNING_MSG);
        } else {
          SendMsg(TR(NBK_OPT_NOT_FOUND_TB_TN, "Оптимум не найден: Тб не достигла Тн (") + String(nbk_Tn + nbk_dD, 1) + TR(NBK_NO_ITERATION_CHECK_TB, ") ни на одной итерации. Проверьте датчик Тб."), WARNING_MSG);
        }
        run_nbk_program(ProgramNum + 1);
        return;
      }
      candidateP = max(candidateP - nbk_dP, nbk_dP); // шаг, а не -10%: при 15-20 л/ч 10% = 1.5-2 л/ч, в 3-4 раза больше dП
      candidateM += nbk_dM;
      if (nbk_Tp < nbk_Tp_lim) {
        String msg; msg.reserve(128);
        msg += TR(NBK_OPT_TP_LT_TPMIN, "Оптимизация: Тп < Тп мин(");
        msg += String(nbk_Tp_lim,1);
        msg += TR(NBK_INCREASING, "), увеличиваем ");
        msg += PWR_MSG;
        msg += TR(NBK_ITERATION_SP, ". Итерация ");
        msg += uint16_t(nbk_opt_iter + 1);
        SendMsg(msg, NOTIFY_MSG);
      } else {
        String msg; msg.reserve(128);
        msg += TR(NBK_OPT_TB_LT_TN, "Оптимизация: Тб < Тн(");
        msg += String(nbk_Tn + nbk_dD,1);
        msg += TR(NBK_INCREASING, "), увеличиваем ");
        msg += PWR_MSG;
        msg += TR(NBK_ITERATION_SP, ". Итерация ");
        msg += uint16_t(nbk_opt_iter + 1);
        SendMsg(msg, NOTIFY_MSG);
      }
    }
    const uint16_t nextIteration = uint16_t(nbk_opt_iter + 1);
    if (!nbk_schedule_actuator_command(
            candidateM,
            candidateP,
            NBK_ACTUATOR_OPTIMIZATION_DEADLINE,
            uint32_t(nbk_column_inertia) * 1000,
            nextIteration)) {
      nbk_enter_safe_wait(
          TR(NBK_OPT_CORRECTION_REJECTED, "Коррекция Оптимизации НБК не принята."));
      return;
    }
    if (nextIteration >= 300) {
      if (nbk_opt_found) {
#ifdef SAMOVAR_USE_POWER
        SendMsg(TR(NBK_ITER_LIMIT_RESULT, "Достигнут лимит итераций. Результат: ") + String(fromPower(nbk_Mo),0) + String(PWR_SIGN) + ", " + String(nbk_Po,1) + TR(NBK_UNIT_LPH, " л/ч"), WARNING_MSG);
#endif
      } else {
        SendMsg(TR(NBK_OPT_NOT_FOUND_TB_TN, "Оптимум не найден: Тб не достигла Тн (") + String(nbk_Tn + nbk_dD, 1) + TR(NBK_NO_ITERATION_CHECK_TB, ") ни на одной итерации. Проверьте датчик Тб."), WARNING_MSG);
      }
    }
  }
  }
  vTaskDelay(200 / portTICK_PERIOD_MS);
}


//4) "Работа" - основной режим
void handle_nbk_stage_work() {
 //  4.1) Ждем время Ин - (первая пауза наследована от оптимизации Ин или MULT*Ин если был захлёб)
 //  4.1) если Тб<Тн-dT+dД, то П=П-dП/10, переход на 4.1)
 //  4.2) если захлёб, выводим сообщение "Захлёб колонны!", М=1/2, П=0, ждём время MULT*Ин. После этого Мо=Мо-dM/10. М=Мо, П=По, ждём время 2*MULT/3*Ин, переход на 4.1)
  if (!nbk_work_in_pause ) {// если не на паузе по захлёбу
    // 4.2) если захлёб, выводим сообщение "Захлёб колонны!", М=0, П=0, ждём время MULT*Ин. После этого Мо=Мо-dM/10. М=Мо, П=По, ждём время 2*MULT/3*Ин, переход на 4.1)
    if (overflow()) {
      handle_overflow(TR(NBK_TEMP_REDUCE_FEED_HEATING, "Временное снижение подачи и нагрева."), false, NBK_MULT_PAUSE_OVERFLOW * nbk_column_inertia * 1000); //выводим сообщение "Захлёб колонны!", М=0, П=0, ждём время MULT*Ин.
      return;
    }
    if (safety_deadline_expired(millis(), nbk_work_next_time))  {// если пауза на инерцию вышла
    nbk_Tp = SteamSensor.avgTemp; // обновляем
    nbk_Tb = TankSensor.avgTemp;
    #ifdef USE_NBK_DELTA_PRESSURE
      if (pressure_value != -1) {
        nbk_dD = 0.00001913 * pressure_value * pressure_value + 0.03694 * pressure_value; // Поправка по давлению если включена в Samovar_ini.h
      }
    #endif
    const bool pressureHigh = nbk_pressure_above_ceiling(); // [T1-2026-09-03]
    const float currentM = nbk_M;
    const float currentP = nbk_P;
    float candidateM = currentM;
    float candidateP = currentP;
    // [Ремонт-2026-09-02 П11] Для решения «сообщение/команда только при реальном
    // изменении» - сравниваем nbk_Po ДО и ПОСЛЕ ветвлений ниже.
    const float previousPo = nbk_Po;
    //  4.1) если Тб<Тн-dT+dД, то П=П-dП/10, переход на 4.1)
    // 4.1.1) если Т пара ниже предела, то П=П-dП/10 (нововведение), ограничение спиртуозности выхода на случай вранья датчика Тб.
     // чем выше Т, тем ниже % спирта, нам надо снижать %, значит Т поднимать.
                               // 60% это примерно 81 гр.Ц., 50% - 84,4 гр.Ц., 40% - 87.7 гр.Ц
    if (nbk_Tb < nbk_Tn - NBK_SPILL_DT_MULT * nbk_dT + nbk_dD) { // [Пролив] Тб рухнула намного ниже Тн — снижаем подачу сразу на целый шаг dП, а не на dП/10
      nbk_Po -= nbk_dP;
      if (nbk_Po < 0) nbk_Po = 0;
      candidateP = nbk_Po;
      candidateM = nbk_Mo;
      nbk_high_temp_ticks = 0;
      nbk_high_pressure_ticks = 0; // [Ревью итог 03.09] счётчик «подряд» — любая другая ветка обнуляет
    } else if ((nbk_Tb < nbk_Tn - nbk_dT + nbk_dD) || (nbk_Tp < nbk_Tp_lim)) {
      nbk_Po -= nbk_dP / 10.0;
      if (nbk_Po < 0) nbk_Po = 0; // По — подача не может быть отрицательной (по аналогии с 497-498)
      candidateP = nbk_Po;
      candidateM = nbk_Mo;
      nbk_high_temp_ticks = 0; // счётчики «подряд»: просадка прерывает серию перегрева
      nbk_high_pressure_ticks = 0; // [Ревью итог 03.09] подача уже снижена — давление ниже потолка не «подряд»
    } else if (pressureHigh) { // [T1-2026-09-03] давление ≥ рабочего потолка — мягкое ограничение подачи
      nbk_high_pressure_ticks++;
      if (nbk_high_pressure_ticks >= NBK_HIGH_TB_HOLD_TICKS) {
        nbk_Po -= nbk_dP / 10.0;
        if (nbk_Po < 0) nbk_Po = 0;
        nbk_high_pressure_ticks = 0;
      }
      candidateP = nbk_Po;
      candidateM = nbk_Mo;
      nbk_high_temp_ticks = 0; // [T1-2026-09-03] давление приоритетнее — не даём веткам смешаться
    } else if (nbk_Tb > nbk_Tn + nbk_dT + nbk_dD) { // [T2] Тб держится выше Тн+dT — колонна недогружена, можно повысить подачу
      nbk_high_temp_ticks++;
      if (nbk_high_temp_ticks >= NBK_HIGH_TB_HOLD_TICKS) {
        nbk_Po += nbk_dP / 10.0;
        if (nbk_Po > nbk_Po_ceiling) nbk_Po = nbk_Po_ceiling; // не выше По из Оптимизации/Настройки
        nbk_high_temp_ticks = 0;
      }
      candidateP = nbk_Po;
      candidateM = nbk_Mo;
      nbk_high_pressure_ticks = 0; // [Ревью итог 03.09] симметрично сбросу nbk_high_temp_ticks в ветке давления
    } else {
      nbk_high_temp_ticks = 0;
      nbk_high_pressure_ticks = 0; // [T1-2026-09-03] нейтральная зона — по аналогии с nbk_high_temp_ticks выше
    }
    // [Ремонт-2026-09-02 П11] Сообщения только при реальном изменении По в этом тике
    // (не на каждом такте, пока условие по температуре остаётся истинным).
    if (nbk_Tb < nbk_Tn - NBK_SPILL_DT_MULT * nbk_dT + nbk_dD) {
      if (nbk_Po < previousPo) {
        String msg; msg.reserve(128);
        msg += TR(NBK_WORK_WASH_SPILL, "Работа: пролив браги (Тб ");
        msg += String(nbk_Tb, 1);
        msg += " < ";
        msg += String(nbk_Tn - NBK_SPILL_DT_MULT * nbk_dT + nbk_dD, 1);
        msg += TR(NBK_FEED_REDUCED_BY, "), подача снижена на ");
        msg += String(nbk_dP, 1);
        msg += TR(NBK_TO_COLON, ", до: ");
        msg += String(candidateP, 1);
        msg += TR(NBK_UNIT_LPH, " л/ч");
        SendMsg(msg, WARNING_MSG);
      }
    } else if (nbk_Tb < nbk_Tn - nbk_dT + nbk_dD) {
      if (nbk_Po < previousPo) {
        String msg; msg.reserve(128);
        msg += TR(NBK_WORK_TB_LT_TN_DT, "Работа: Тб < Тн-dT (");
        msg += String(nbk_Tn - nbk_dT + nbk_dD, 1);
        msg += TR(NBK_REDUCING_FEED_BY, "), снижаем подачу на ");
        msg += String(nbk_dP / 10.0, 1);
        msg += TR(NBK_TO_COLON, ", до: ");
        msg += String(candidateP, 1);
        msg += TR(NBK_UNIT_LPH, " л/ч");
        SendMsg(msg, NOTIFY_MSG);
      }
    } else if (nbk_Tp < nbk_Tp_lim) {
      if (nbk_Po < previousPo) {
        String msg; msg.reserve(128);
        msg += TR(NBK_WORK_TP_BELOW_LIMIT, "Работа: Тп ниже предела (");
        msg += String(nbk_Tp_lim, 1);
        msg += TR(NBK_REDUCING_FEED_BY, "), снижаем подачу на ");
        msg += String(nbk_dP / 10.0, 1);
        msg += TR(NBK_TO_COLON, ", до: ");
        msg += String(candidateP, 1);
        msg += TR(NBK_UNIT_LPH, " л/ч");
        SendMsg(msg, NOTIFY_MSG);
      }
    } else if (pressureHigh) { // [T1-2026-09-03]
      if (nbk_Po < previousPo) {
        String msg; msg.reserve(128);
        msg += TR(NBK_WORK_PRESSURE, "Работа: давление ");
        msg += String(pressure_value, 0);
        msg += TR(NBK_GE_CEILING, " ≥ потолка ");
        msg += String(nbk_pressure_ceiling, 0);
        msg += TR(NBK_MM_REDUCING_FEED_BY, " мм, снижаем подачу на ");
        msg += String(nbk_dP / 10.0, 1);
        msg += TR(NBK_TO_COLON, ", до: ");
        msg += String(candidateP, 1);
        msg += TR(NBK_UNIT_LPH, " л/ч");
        SendMsg(msg, NOTIFY_MSG);
      }
    } else if (nbk_Tb > nbk_Tn + nbk_dT + nbk_dD) { // [T2]
      if (nbk_Po > previousPo) {
        String msg; msg.reserve(128);
        msg += TR(NBK_WORK_TB_GT_TN_DT, "Работа: Тб > Тн+dT (");
        msg += String(nbk_Tn + nbk_dT + nbk_dD, 1);
        msg += TR(NBK_INCREASING_FEED_BY, "), увеличиваем подачу на ");
        msg += String(nbk_dP / 10.0, 1);
        msg += TR(NBK_TO_COLON, ", до: ");
        msg += String(candidateP, 1);
        msg += TR(NBK_UNIT_LPH, " л/ч");
        SendMsg(msg, NOTIFY_MSG);
      }
    }
    // [Ремонт-2026-09-02 П11] Команду шлём, только если у алгоритма реально другая
    // цель, чем то, что сейчас применено (а не на каждом такте, пока держится
    // температурное условие) — иначе просто продлеваем таймер паузы на Ин.
    const bool commandNeeded = (candidateP != currentP) || (candidateM != currentM);
    if (commandNeeded) {
      if (!nbk_schedule_actuator_command(
              candidateM,
              candidateP,
              NBK_ACTUATOR_WORK_DEADLINE,
              uint32_t(nbk_column_inertia) * 1000,
              nbk_opt_iter)) {
        nbk_enter_safe_wait(
            TR(NBK_WORK_CORRECTION_REJECTED, "Коррекция Работы НБК не принята."));
      }
    } else {
      nbk_work_next_time = safety_deadline_after(
          millis(), uint32_t(nbk_column_inertia) * 1000);
    }
  }
 }
  // Обработка паузы после захлёба
  if (nbk_work_in_pause) {
    if (overflow()) { // [T1] повторный захлёб во время паузы W — пауза продлевается, мощность снижается вдвое от Мо
      nbk_learn_pressure_ceiling(); // [T1-2026-09-03] вызывается каждый тик повтора — функция сама идемпотентна
      if (!nbk_pause_overflow_repeat_latched) {
        SendMsg(TR(NBK_REPEAT_FLOODING_BY, "Повторный захлёб по ") + String(nbk_overflow_source()) + TR(NBK_DURING_PAUSE_EXTENDED, " во время паузы. Пауза продлена, мощность снижена вдвое."), WARNING_MSG);
        nbk_pause_overflow_repeat_latched = true;
      }
      nbk_work_pause_stage = 1;
      nbk_overflow_happened = true;
      // [T14 п.8] Нижняя граница в ваттном домене НБК - тот же паттерн, что в п.1/п.29.
      if (!nbk_schedule_actuator_command(
              max(nbk_Mo / 2, toPower(power_work_mode_threshold())),
              nbk_P,
              NBK_ACTUATOR_WORK_DEADLINE,
              uint32_t(NBK_MULT_PAUSE_OVERFLOW) *
                  nbk_column_inertia * 1000,
              nbk_opt_iter)) {
        nbk_enter_safe_wait(
            TR(NBK_REPEAT_POWER_REDUCE_REJECTED, "Повторное снижение мощности НБК не принято."));
      }
      return;
    }
    nbk_pause_overflow_repeat_latched = false;
    if (safety_deadline_expired(millis(), nbk_work_next_time)) {
    if (nbk_work_pause_stage == 1) {
      // После MULT*Ин: снижаем только если пауза вызвана захлёбом в самой
      // Работе - при автовходе из Оптимизации (П1) коммит уже снял
      // nbk_overflow_happened (см. commitKeepsOptimum в tick_nbk_actuator_command).
      if (nbk_overflow_happened) {
        nbk_Mo -= nbk_dM / 10.0; // на 1/10 шага убавляем мощность
        nbk_Po -= nbk_dP / 10.0; // на 1/10 шага убавляем подачу;
      }
      nbk_overflow_happened = false; // сброс флага в любом случае
      // [T14 п.8] Нижняя граница - была 0 (та же ловушка SLEEP-схлопывания, что в п.1).
      if (nbk_Mo < toPower(power_work_mode_threshold())) nbk_Mo = toPower(power_work_mode_threshold());
      if (nbk_Po < 0) nbk_Po = 0;
      nbk_Po_ceiling = nbk_Po; // [П10] потолок повышающей коррекции следует за снижением
      if (!nbk_schedule_actuator_command(
              nbk_Mo,
              nbk_Po,
              NBK_ACTUATOR_WORK_DEADLINE,
              uint32_t(2.0f * NBK_MULT_PAUSE_OVERFLOW / 3.0f *
                  nbk_column_inertia * 1000),
              nbk_opt_iter)) {
        nbk_enter_safe_wait(
            TR(NBK_WORK_RESUME_REJECTED, "Возобновление Работы НБК не принято."));
        return;
      }

      String msg; msg.reserve(128);
      msg += TR(NBK_WORK_RESUME_AFTER_FLOOD, "Работа: возобновление после захлёба, скорректированные параметры: ");
      msg += String(fromPower(nbk_Mo),0);
#ifdef SAMOVAR_USE_POWER
      msg += PWR_SIGN;
#endif
      msg += ", ";
      msg += String(nbk_Po,1);
      msg += TR(NBK_UNIT_LPH, " л/ч");
      SendMsg(msg, NOTIFY_MSG);
      nbk_work_pause_stage = 2; // ждём время 2*MULT/3*Ин
    } else if (nbk_work_pause_stage == 2) { // после MULT*Ин: продолжаем работу
      nbk_set_stream_clean();
      nbk_work_in_pause = false;
      nbk_work_pause_stage = 0;
      nbk_work_next_time = safety_deadline_after(millis(), (uint32_t)nbk_column_inertia * 1000); // ждем время Ин
      SendMsg(TR(NBK_WORK_CONTINUE_AFTER_PAUSE, "Работа: продолжаем цикл после паузы."), NOTIFY_MSG);
    }
    }
  }
  vTaskDelay(200 / portTICK_PERIOD_MS);
}
// [П2] Общая часть шести идентичных отказов старта/перехода строки НБК:
// alarm-сообщение + возврат в IDLE (mode_cancel_process_start, как в beer.h) +
// сброс текущей строки программы. Закрытие лога (nbk_close_data_log /
// mode_warn_log_close_failed) вызывающий код добавляет явно ПОСЛЕ этого
// хелпера — у площадок разный хвост (два разных текста WARNING при занятости
// лога, C/F vs E) и не у всех он вообще есть (A/B/D) — сводить это в один bool
// нельзя, не теряя различие сообщений.
inline void nbk_cancel_program_start(const String& message) {
  mode_cancel_process_start(message);
  ProgramNum = 0;
}

// [П9] Возобновление Работы НБК после безопасного ожидания, вызванного сбоем
// подтверждения приводов ПОСРЕДИ Работы (не при первом входе в неё - для этого
// есть отдельная явная ветка WType=='W' в run_nbk_program). Работа - последняя
// строка программы: обычный run_nbk_program(ProgramNum+1) уходит прямиком в
// nbk_finish() и теряет весь накопленный nbk_Mo/nbk_Po. Возобновляем ЖИВЫМИ
// nbk_Mo/nbk_Po (а не program[].Power/Speed), без автозапуска - только по
// повторному нажатию "Следующая программа" и только если причина устранена.
inline void nbk_resume_work_after_safe_wait() {
  if (heater_safety_latched()) {
    SendMsg(TR(NBK_RESUME_IMPOSSIBLE_EMERGENCY, "Возобновление Работы НБК невозможно: авария зафиксирована."), ALARM_MSG);
    return;
  }
  if (!nbkSessionConfig.valid) {
    SendMsg(TR(NBK_RESUME_IMPOSSIBLE_NO_SNAPSHOT, "Возобновление Работы НБК невозможно: нет снимка конфигурации сессии."), ALARM_MSG);
    return;
  }
  if (!nbk_stage_sensors_valid('W')) return; // сообщение об ошибке датчика формирует сама функция
  if (nbkActuatorCommand.active) {
    SendMsg(TR(NBK_RESUME_REJECTED_CMD_BUSY, "Возобновление Работы НБК отклонено: предыдущая команда приводов ещё выполняется."), WARNING_MSG);
    return;
  }
  tick_nbk_safe_wait();
  if (nbk_safe_wait_result == ACTUATOR_COMMAND_PENDING) {
    SendMsg(TR(NBK_WORK_WAITS_HEATING_OFF, "Работа НБК ожидает завершения выключения нагрева."), WARNING_MSG);
    return;
  }
  if (nbk_safe_wait_result != ACTUATOR_COMMAND_APPLIED) {
    SendMsg(TR(NBK_RESUME_UNAVAILABLE_PUMP_STOP, "Возобновление Работы НБК недоступно: останов насоса не был подтверждён."), ALARM_MSG);
    return;
  }
  set_power(true);
  if (!PowerOn) {
    nbk_enter_safe_wait(TR(NBK_HEATING_NOT_ON_RESUME, "Нагрев НБК не включён при попытке возобновления Работы."));
    return;
  }
  nbk_set_stream_clean();
  nbk_safe_waiting = false;
  nbk_safe_wait_feed_stopped = false;
  nbk_safe_wait_result = ACTUATOR_COMMAND_FAILED;
  if (!nbk_schedule_actuator_command(
          nbk_Mo,
          nbk_Po,
          NBK_ACTUATOR_WORK_DEADLINE,
          uint32_t(nbk_column_inertia) * 1000,
          nbk_opt_iter,
          false,
          0,
          false,
          true)) {
    nbk_enter_safe_wait(TR(NBK_RESUME_PARAMS_REJECTED, "Возобновление Работы НБК: параметры не приняты приводами."));
    return;
  }
  // [Дефект 2] nbk_enter_safe_wait() при входе в безопасное
  // ожидание НЕ трогает состояние паузы захлёба (оно просто замораживается как
  // было). Без явного сброса здесь handle_nbk_stage_work() на следующем тике
  // снова войдёт в ветку nbk_work_pause_stage==1 и повторно отправит уже
  // отправленную команду nbk_Mo/nbk_Po. Раз команда выше принята приводами -
  // пауза по захлёбу завершена, возвращаемся в обычный цикл Работы (как при
  // штатном выходе из stage==2): снимаем флаг паузы и обнуляем её стадию и
  // накопленные флаги захлёба, чтобы они не «дожили» из старой паузы.
  nbk_work_in_pause = false;
  nbk_work_pause_stage = 0;
  nbk_overflow_happened = false;
  nbk_pause_overflow_repeat_latched = false;
#ifdef SAMOVAR_USE_POWER
  SendMsg(TR(NBK_WORK_RESUMED_M, "Работа НБК возобновлена: М=") + String(fromPower(nbk_Mo),0) + String(PWR_SIGN) +
          TR(NBK_COMMA_P, ", П=") + String(nbk_Po,1) + TR(NBK_UNIT_LPH, " л/ч"), NOTIFY_MSG);
#endif
}

// Смена программы
void run_nbk_program(uint8_t num, bool workConfirmed, bool optimumEntry) {
 // if (Samovar_Mode != SAMOVAR_NBK_MODE || !PowerOn) return; //dranek: лишняя проверка, ломает запуск
#ifndef SAMOVAR_USE_POWER
  if (num == 0) {
    nbk_reset_actuator_command();
    const ActuatorCommandResult feedResult = SetSpeed(0);
    set_power(false, false);
    cancel_nbk_transition();
    SendMsg(
        TR(NBK_START_REJECTED_NO_REGULATOR, "Запуск НБК отклонён: регулятор мощности недоступен в этой сборке."),
        ALARM_MSG);
    if (feedResult != ACTUATOR_COMMAND_APPLIED) {
      SendMsg(
          TR(NBK_PUMP_STOP_UNCONFIRMED_NO_REGULATOR, "Останов насоса НБК в недоступной конфигурации не подтверждён."),
          ALARM_MSG);
    }
    ProgramNum = 0;
    startval = SAMOVAR_STARTVAL_IDLE;
    SamovarStatusInt = SAMOVAR_STATUS_IDLE;
    if (!PowerOn) nbk_M = 0;
    nbk_safe_waiting = false;
    nbk_safe_wait_feed_stopped =
        feedResult == ACTUATOR_COMMAND_APPLIED;
    nbk_safe_wait_result =
        nbk_safe_wait_feed_stopped && !PowerOn
            ? ACTUATOR_COMMAND_APPLIED
            : ACTUATOR_COMMAND_FAILED;
    nbk_clear_session_config();
    nbk_close_data_log();
    return;
  }
#endif
  if (nbk_finish_transition_active()) return;
  if (nbk_transition_blocks_process() && nbkTransition.programNum == num) return;
  if (nbk_transition_blocks_process()) {
    SendMsg(TR(NBK_LINE_SWITCH_HEATING_STARTING, "Переход строки НБК отклонён: запуск нагрева ещё не завершён"), WARNING_MSG);
    return;
  }
  t_min = 0;
  alarm_c_min = 0;
  msgfl = true;
  if (num == 0) {
    nbk_overheat_start_time = 0;
    nbk_end_steam_start_time = 0;
    nbk_dry_steam_start_time = 0; // [Ревью П1, находка 2] симметрично nbk_overheat_start_time
    nbk_pressure_stale_start_time = 0; // [П7] симметрично
  }
  // [П9] "Следующая программа" во время безопасного ожидания на строке Работы -
  // это просьба возобновить, а не перейти к несуществующей следующей строке.
  if (nbk_safe_waiting && num == uint16_t(ProgramNum) + 1 &&
      ProgramNum < ProgramLen && program[ProgramNum].WType == 'W') {
    nbk_resume_work_after_safe_wait();
    return;
  }
  if (num >= PROGRAM_END || num >= NBK_PROGRAM_MAX) {
    nbk_finish();
    return;
  }
  if (num >= ProgramLen || program_type_empty(program[num].WType)) {
    request_emergency_stop(num == 0 ? TR(NBK_PROGRAM_NOT_SET, "Программа НБК не задана") : TR(NBK_PROGRAM_LINE_NOT_SET, "Ошибка программы НБК: строка не задана"));
    return;
  }
  if (!nbk_stage_sensors_valid(program[num].WType)) return;
  if (program[num].WType == 'W') {
    if (ProgramNum < ProgramLen && program[ProgramNum].WType == 'O' &&
        nbk_opt_found) {
      persist_nbk_optimum(nbk_Mo, nbk_Po);
    }
    const bool resumeSafeWait = nbk_safe_waiting;
    if (!nbkSessionConfig.valid) {
      nbk_enter_safe_wait(
          TR(NBK_GOTO_WORK_NO_SNAPSHOT, "Переход к Работе НБК отклонён: нет снимка конфигурации сессии."));
      return;
    }
    if (optimumEntry) {
      // [П1] Автовход в Работу сразу после найденного в Оптимизации оптимума:
      // не ждёт workConfirmed и не использует program[num].Power/Speed.
      const bool byPressure = nbk_opt_entry_by_pressure; // [T1] причина автовхода — только для текста сообщения
      nbk_opt_entry_by_pressure = false;
      if (nbk_safe_waiting || !PowerOn || !(nbk_Mo > 0) || !(nbk_Po > 0)) {
        nbk_enter_safe_wait(
            TR(NBK_AUTO_WORK_IMPOSSIBLE, "Автовход в Работу НБК невозможен: нагрев выключен или оптимум не найден."));
        return;
      }
      const float candidateM = max(nbk_Mo / 2, toPower(power_work_mode_threshold()));
      const float candidateP = nbk_actual_feed_rate() / 3;
      const uint32_t pauseMs =
          uint32_t(NBK_MULT_PAUSE_OVERFLOW) * nbk_column_inertia * 1000;
      if (!nbk_schedule_actuator_command(
              candidateM,
              candidateP,
              NBK_ACTUATOR_WORK_DEADLINE,
              pauseMs,
              nbk_opt_iter,
              true,
              num,
              true)) {
        nbk_enter_safe_wait(
            TR(NBK_AUTO_WORK_PARAMS_REJECTED, "Параметры автовхода в Работу не приняты приводами НБК."));
        return;
      }
#ifdef SAMOVAR_USE_POWER
      String msg;
      msg.reserve(160);
      msg += TR(NBK_OPT_FINISHED, "Оптимизация завершена");
      if (byPressure) {
        msg += TR(NBK_BY_PRESSURE, " по давлению (");
        msg += String(pressure_value, 0);
        msg += TR(NBK_GE_CEILING, " ≥ потолка ");
        msg += String(nbk_pressure_ceiling, 0);
        msg += TR(NBK_MM_CLOSE, " мм)");
      }
      msg += TR(NBK_COLON_MO, ": Мо=");
      msg += String(fromPower(nbk_Mo), 0);
      msg += PWR_SIGN;
      msg += TR(NBK_COMMA_PO, ", По=");
      msg += String(nbk_Po, 1);
      msg += TR(NBK_LPH_PAUSE, " л/ч. Пауза ");
      msg += String(pauseMs / 1000);
      msg += TR(NBK_S_THEN_WORK, " с, затем Работа.");
      SendMsg(msg, WARNING_MSG);
#else
      (void)byPressure;
#endif
      return;
    }
    if (!workConfirmed) {
      nbk_enter_safe_wait(
          TR(NBK_AUTO_WORK_FORBIDDEN, "Автоматический переход к Работе НБК запрещён. "
          "Задайте Power/Speed строки W и нажмите «Следующая программа»."));
      return;
    }
    if ((program[num].Power <= 0 || program[num].Speed <= 0) &&
        !(nbk_Mo > 0 && nbk_Po > 0)) {
      nbk_enter_safe_wait(
          TR(NBK_LINE_W_NEEDS_NONZERO, "Строка W требует ненулевые Power и Speed, либо сохранённые оптимальные значения."));
      return;
    }
    if (nbk_safe_waiting) {
      tick_nbk_safe_wait();
      if (nbk_safe_wait_result == ACTUATOR_COMMAND_PENDING) {
        SendMsg(
            TR(NBK_WORK_WAITS_HEATING_OFF, "Работа НБК ожидает завершения выключения нагрева."),
            WARNING_MSG);
        return;
      }
      if (nbk_safe_wait_result != ACTUATOR_COMMAND_APPLIED) {
        SendMsg(
            TR(NBK_WORK_UNAVAILABLE_PUMP_STOP, "Работа НБК недоступна: останов насоса не был подтверждён."),
            ALARM_MSG);
        return;
      }
      set_power(true);
      if (!PowerOn) {
        nbk_enter_safe_wait(
            TR(NBK_HEATING_NOT_ON_EXPLICIT_WORK, "Нагрев НБК не включён по явной команде перехода к Работе."));
        return;
      }
      nbk_set_stream_clean();
      nbk_safe_waiting = false;
      nbk_safe_wait_feed_stopped = false;
      nbk_safe_wait_result = ACTUATOR_COMMAND_FAILED;
    }
    if (!PowerOn) {
      SendMsg(
          TR(NBK_HEATING_OFF_WORK_REJECTED, "Нагрев НБК выключен. Переход к Работе отклонён."),
          ALARM_MSG);
      return;
    }
    const float candidateM = program[num].Power > 0
        ? toPower(program[num].Power)
        : nbk_Mo;
    const float candidateP = program[num].Speed > 0
        ? program[num].Speed
        : nbk_Po;
    if (!nbk_schedule_actuator_command(
            candidateM,
            candidateP,
            NBK_ACTUATOR_WORK_DEADLINE,
            uint32_t(nbk_column_inertia) * 1000,
            nbk_opt_iter,
            true,
            num,
            false,
            resumeSafeWait)) {
      nbk_enter_safe_wait(
          TR(NBK_LINE_W_PARAMS_REJECTED, "Параметры строки W не приняты приводами НБК."));
      return;
    }
    SendMsg(
        TR(NBK_EXPLICIT_WORK_ACCEPTED_M, "Явный переход к Работе НБК принят: М=") +
            String(candidateM, 0) + TR(NBK_W_COMMA_P, " Вт, П=") +
            String(candidateP, 1) + TR(NBK_UNIT_LPH, " л/ч"),
        NOTIFY_MSG);
    return;
  }
  // [Ремонт-2026-09-02 П8] "Следующая программа" во время safe wait НЕ на строке Работы
  // (H/S/O) - это штатное завершение сессии оператором, не переход к следующей строке.
  // Ветки W-возобновления и явного входа в W стоят раньше и сюда не попадают - см. их
  // return выше. Стоит ДО проверки power_transition_active(): пока нагрев ещё
  // выключается после входа в safe wait, нажатие не должно уходить в "старт отменён".
  if (nbk_safe_waiting && num > 0) {
    runtime_pair_end(
        UI_WAIT_NBK_SAFE,
        RUNTIME_PAIR_USER_STOP,
        TR(NBK_SAFE_WAIT_STOPPED_BY_OPERATOR, "Безопасное ожидание остановлено оператором."),
        NOTIFY_MSG);
    SendMsg(TR(NBK_SAFE_WAIT_SESSION_ENDED, "Безопасное ожидание НБК: сессия завершена по команде оператора."), NOTIFY_MSG);
    nbk_finish();
    return;
  }
  if (!PowerOn && power_transition_active()) {
    nbk_cancel_program_start(TR(NBK_START_HEATING_OFF_PENDING, "Выключение нагрева ещё не завершено. Старт НБК отменён."));
    return;
  }
  if (num > 0 && !PowerOn) { // [T5] нагрев уже выключен (не переходный процесс) — переход строки НБК запрещён
    nbk_cancel_program_start(TR(NBK_HEATING_OFF_GOTO_LINE, "Нагрев НБК выключен. Переход к строке №") + String(num + 1) + TR(NBK_CANCELLED_DOT, " отменён."));
    return;
  }
  if (num == 0) {
    if (!nbk_capture_session_config()) {
      nbk_cancel_program_start(
          TR(NBK_START_REJECTED_BAD_SETTING, "Запуск НБК отклонён: некорректная настройка - ") + String(nbkSessionConfigError) + ".");
      nbk_close_data_log();
      return;
    }
    nbk_safe_waiting = false;
    nbk_safe_wait_feed_stopped = false;
    nbk_safe_wait_result = ACTUATOR_COMMAND_FAILED;
  }
  ProgramNum = num;
  if (num == 0 && startval == SAMOVAR_STARTVAL_NBK_START) {
    startval = SAMOVAR_STARTVAL_NBK_RUNNING;
  }
 // Сообщение о переходе между этапами
  if (ProgramNum == 0) {
    time_speed = millis();
    stats.startTime = millis();
    stats.avgSpeed = 0;
    stats.avgActiveSpeed = 0;
    stats.totalVolume = 0;
    stats.activeVolume = 0;
    stats.activeFeedMs = 0;
    manual_overflow = false; // [Ремонт-2026-09-02 П6] сброс латча Ручной настройки на новом старте сессии
    nbk_manual_overflow_until = 0;
    nbk_Mo = SamSetup.NbkOptimalPower;
    nbk_Po = SamSetup.NbkOptimalFeed;
    nbk_pressure_ceiling = nbkSessionConfig.overflowPressure * NBK_WORK_PRESSURE_RATIO; // [T1-2026-09-03] инициализация рабочего потолка на новую сессию
    nbk_tn_autocal_done = false; // [Тарировка Тн] новая сессия — новая попытка уточнения
#ifdef USE_NBK_END_BY_STEAM_RISE
    nbk_steam_min = 0; // [T4] минимум Тп сбрасывается только на новом старте сессии
    nbk_steam_rise_start = 0;
#endif
    if (!create_data()) {
      nbk_cancel_program_start(TR(NBK_START_LOG_FILE_ERROR, "Ошибка создания файла лога. Старт НБК отменён."));
      return;
    }
    SendMsg(TR(NBK_PROGRAM_STARTED_WARMUP, "Запуск программы НБК. Прогрев"), NOTIFY_MSG);
    // [Ремонт-2026-09-02 П12] Не блокирует старт - только предупреждает, что защита от
    // захлёба физически не работает (нет ни ДЗ, ни рабочего ДД).
    if (!nbk_overflow_detection_available()) {
      SendMsg(TR(NBK_NO_FLOOD_SENSORS_WARNING, "Внимание: нет ни одного датчика захлёба (ДЗ выключен, ДД не отвечает). Защита от захлёба не работает."), WARNING_MSG);
    }
    String sessionDescription;
    if (!copy_start_session_description(sessionDescription, pdMS_TO_TICKS(50))) {
      nbk_cancel_program_start(TR(NBK_START_SESSION_BUSY, "Описание сессии занято. Старт НБК отменён."));
      mode_warn_log_close_failed();
      return;
    }
    session_begin(sessionDescription);
  } else {
    SendMsg(TR(NBK_GOTO_LINE, "Переход к строке №") + (String)(num + 1) + TR(NBK_TYPE_SP, ". Тип: ") + program_type_to_string(program[num].WType), NOTIFY_MSG);
  }
  // при переходе на Разгон
  if (program[ProgramNum].WType == 'H') {
    begintime = 0;
    set_power(true);   // Speed строки обязателен: при 0 - безопасное ожидание
    if (!PowerOn) {
      nbk_cancel_program_start(TR(NBK_START_HEATING_NOT_ON, "Нагрев НБК не включён. Старт отменён."));
      nbk_close_data_log();
      return;
    }
    nbkTransition.programNum = ProgramNum;
    const bool powerStartPending = power_transition_start_pending();
    safety_transition_begin(
      nbkTransition.transition,
      powerStartPending ? NBK_TRANSITION_HEAT_WAIT_POWER : NBK_TRANSITION_HEAT_WAIT,
      powerStartPending ? 0 : safety_deadline_after(millis(), 2500)
    );
    runtime_pair_begin(
        UI_WAIT_NBK_TRANSITION,
        TR(NBK_HEATUP_TRANSITION_STARTED, "Переход разгона НБК начат."),
        NOTIFY_MSG);
  }
  // при переходе на Настройку
   //2) "Ручная настройка" - определение Ин, Тн, Мо и По вручную (инструкция будет)
   //Время не ограничено, переход к следующей строке по кнопке "Следующая программа",
   //при переходе передаём в Оптимизацию текущие М и П.
  if (program[ProgramNum].WType == 'S') {
    begintime = 0;
    manual_overflow = false; // [Ремонт-2026-09-02 П6] новый вход на Настройку — латч предыдущей сессии не должен доживать
    nbk_manual_overflow_until = 0;
    time_speed = millis(); // [T10] точка отсчёта статистики объёма — прогрев (H) не должен в неё попадать
    // если параметры есть в строке берём их, иначе минимальные
    const float candidateM = program[ProgramNum].Power > 0
        ? toPower(program[ProgramNum].Power)
        : 0;
    const float candidateP = program[ProgramNum].Speed > 0
        ? program[ProgramNum].Speed
        : 0;
    //set_power(true);
    if (candidateM <= 0 || candidateP <= 0) {
      nbk_enter_safe_wait(TR(NBK_MANUAL_NEEDS_NONZERO, "Ручная настройка НБК требует ненулевые мощность и подачу."));
      return;
    }
    if (!nbk_schedule_actuator_command(
            candidateM,
            candidateP,
            NBK_ACTUATOR_NO_DEADLINE,
            0,
            nbk_opt_iter)) {
      nbk_enter_safe_wait(
          TR(NBK_MANUAL_PARAMS_REJECTED, "Параметры Ручной настройки НБК не приняты."));
    }
  }
  // при переходе на Оптимизацию
 if (program[ProgramNum].WType == 'O') {
      nbk_opt_iter = 0; // в начале оптимизации обнуляем счетчик итераций
      nbk_high_pressure_ticks = 0; // [T1-2026-09-03] новый заход на O — счётчик по давлению тоже с нуля
      nbk_opt_found = false; // [П5.2] симметрично nbk_opt_iter
      nbk_tn_autocal_done = false; // [Тарировка Тн] симметрично nbk_opt_found — новый заход в O снова уточняет Тн
#ifdef USE_NBK_END_BY_STEAM_RISE
      nbk_steam_min = 0; // [T4] после повторной Оптимизации рабочая точка Тп другая — опорный минимум прошлой Работы протух
      nbk_steam_rise_start = 0;
#endif
      nbk_opt_in_progress = false; // включили паузу перед оптимизацией
      begintime = millis(); // засекли время для паузы перед оптимизацией
      noDZ_message_sent = false;
 }
}


// === Проверка критических аварий ===
bool check_nbk_critical_alarms() { //вызывается циклично из этого модуля
 /*ТЗ: В строках "Оптимизация", "Работа":
 Тп > 98°C = "Кончилась брага", М=0, П=0, выключить нагрев ИСПРАВИЛ на 98
 В строке "Ручная настройка" это условие не проверяем, т.к. в инструкции будет юстировка датчика Тб по воде*/
  if (SamovarStatusInt != SAMOVAR_STATUS_NBK || !PowerOn || startval < SAMOVAR_STARTVAL_NBK_RUNNING) {
    nbk_overheat_start_time = 0;
    nbk_end_steam_start_time = 0;
    nbk_dry_steam_start_time = 0; // [Ревью П1, находка 2] симметрично nbk_overheat_start_time
    nbk_pressure_stale_start_time = 0; // [П7] симметрично
#ifdef USE_NBK_END_BY_STEAM_RISE
    nbk_steam_rise_start = 0; // [T4] симметрично остальным *_start_time — иначе рестарт после паузы вне режима даст мгновенный ложный стоп
#endif
    return false;
  }
  if (heater_safety_latched()) { //если авария - в НБК не делаем ничего
    return true;
  }

  if (!mode_check_powered_cooling_sensors(TR(NBK_MODE_NAME, "НБК"))) return true;

  if (ProgramNum >= NBK_PROGRAM_MAX || ProgramNum >= ProgramLen || ProgramNum >= PROGRAM_END) {
    request_emergency_stop(TR(NBK_PROGRAM_LINE_OUT_OF_RANGE, "Ошибка программы НБК: номер строки вне диапазона"));
    return true;
  }
  ProgramType currentType = current_program_type();
  if (program_type_empty(currentType)) {
    request_emergency_stop(TR(NBK_PROGRAM_LINE_EMPTY, "Ошибка программы НБК: пустая строка программы"));
    return true;
  }

  if (currentType == 'S' && !nbk_stage_sensors_valid(currentType)) return true;

  if (currentType != 'S') { // если не Ручная настройка
    if (SteamSensor.avgTemp > 98.0) { // если Т пара больше 98
      if (nbk_end_steam_start_time == 0) nbk_end_steam_start_time = millis();
      if (millis() - nbk_end_steam_start_time >= 60000) {
        SendMsg(TR(NBK_STEAM_98_WASH_OUT, "Температура пара выше 98°C в течение 60 секунд. Кончилась брага. Программа НБК завершена."), NOTIFY_MSG);
        if (!queue_samovar_command(SAMOVAR_POWER_OFF)) {
          request_emergency_stop(TR(NBK_EMERGENCY_WASH_OUT, "Аварийное отключение! Не удалось штатно завершить программу НБК (кончилась брага)"));
        }
        return true; //возвращаем аварию
      }
    } else {
      nbk_end_steam_start_time = 0;
    }
    nbk_dry_steam_start_time = 0; // [T3] предел действует только на Ручной настройке
#ifdef USE_NBK_END_BY_STEAM_RISE
    // [T4] Компилируемая опция (по умолчанию выключена — см. USE_NBK_END_BY_STEAM_RISE
    // в Samovar_ini.h): доп. признак конца браги — устойчивый рост Тп относительно
    // минимума, зафиксированного в Работе. Действует ТОЛЬКО на строке W и НЕ в паузе
    // после захлёба; обоснование обеих оговорок — в ветке else ниже.
    if (currentType == 'W' && !nbk_work_in_pause) {
      const float steamTemp = SteamSensor.avgTemp;
      if (nbk_steam_min == 0 || steamTemp < nbk_steam_min) nbk_steam_min = steamTemp;
      if (steamTemp >= nbk_steam_min + NBK_END_STEAM_RISE) {
        if (nbk_steam_rise_start == 0) nbk_steam_rise_start = millis();
        if (millis() - nbk_steam_rise_start > uint32_t(2) * nbk_column_inertia * 1000) {
          String msg; msg.reserve(128);
          msg += TR(NBK_TP_ROSE_BY, "Тп выросла на ");
          msg += String(steamTemp - nbk_steam_min, 1);
          msg += TR(NBK_C_RELATIVE_TO_MIN, " °C относительно минимума ");
          msg += String(nbk_steam_min, 1);
          msg += TR(NBK_C_WASH_ENDING, " °C — брага заканчивается. Программа НБК завершена.");
          SendMsg(msg, NOTIFY_MSG);
          if (!queue_samovar_command(SAMOVAR_POWER_OFF)) {
            request_emergency_stop(TR(NBK_EMERGENCY_TP_RISE, "Аварийное отключение! Не удалось штатно завершить программу НБК (рост Тп пара)"));
          }
          return true; //возвращаем аварию
        }
      } else {
        nbk_steam_rise_start = 0;
      }
    } else {
      // Не строка W либо пауза после захлёба — временный рост Тп из-за снижения
      // подачи/мощности не должен копить время до срабатывания; минимум НЕ трогаем
      // (он взят до захлёба и остаётся опорным после паузы).
      nbk_steam_rise_start = 0;
    }
#endif
  } else if (SteamSensor.avgTemp >= 100.0) { // [T3] верхний предел Тп на Ручной настройке — защита от сухого хода парогенератора
    nbk_end_steam_start_time = 0;
    if (nbk_dry_steam_start_time == 0) nbk_dry_steam_start_time = millis();
    if (millis() - nbk_dry_steam_start_time > 60000) {
      SendMsg(TR(NBK_STEAM_OVER_LIMIT_MANUAL, "Т пара выше предела 60 секунд на Ручной настройке. Возможен сухой ход парогенератора. Программа НБК завершена."), NOTIFY_MSG);
      if (!queue_samovar_command(SAMOVAR_POWER_OFF)) {
        request_emergency_stop(TR(NBK_EMERGENCY_STEAM_OVERHEAT_MANUAL, "Аварийное отключение! Не удалось штатно завершить программу НБК (перегрев пара на Ручной настройке)"));
      }
      return true;
    }
  } else {
    nbk_end_steam_start_time = 0;
    nbk_dry_steam_start_time = 0;
  }
    //ТЗ: Во всех "Разгон", "Ручная настройка", "Оптимизация", "Работа":
    //    Ттса > 60°C или Тводы > 70°C в течении 60 сек подряд = "Недостаточное охлаждение" (штатное)
    if (sensor_temp_at_least(ACPSensor, 60.0f) || WaterSensor.avgTemp > MAX_WATER_TEMP) {
      if (nbk_overheat_start_time == 0) nbk_overheat_start_time = millis();
      if (millis() - nbk_overheat_start_time > 60000) {//ждем 60 сек
        request_emergency_stop(TR(NBK_INSUFFICIENT_COOLING, "Недостаточное охлаждение! Останов."));
        return true;
      }
    } else {
      nbk_overheat_start_time = 0; // сброс счетчика времени, ситуация выправилась
    }

    // [П7] Устойчивая потеря показаний ДД дольше 60 с — отдельный аварийный
    // останов по аналогии с "Недостаточное охлаждение" выше: пока данные
    // несвежие, overflow() уже трактует это как захлёб (с. выше), но отказ
    // датчика сам по себе не должен молча удерживать процесс бесконечно.
    if (nbk_pressure_stale()) {
      if (nbk_pressure_stale_start_time == 0) nbk_pressure_stale_start_time = millis();
      if (millis() - nbk_pressure_stale_start_time > 60000) {//ждем 60 сек
        request_emergency_stop(TR(NBK_PRESSURE_SENSOR_FAILED, "Отказ датчика давления! Нет показаний более 60 секунд. Останов."));
        return true;
      }
    } else {
      nbk_pressure_stale_start_time = 0; // сброс счетчика времени, показания снова свежие
    }

  return false;
}


// === Тоже Проверка критических аварий === в основном по воде
void check_alarm_nbk() {// вызывается из Samovar.ino, надо разобраться что оставить, я уже кой чего поубирал
  // Если нагрев выключен и это не самотестирование и вода включена и Т воды на 20 и более гр. ниже уставки
  if (mode_should_close_cooling(SamSetup.SetWaterTemp - DELTA_T_CLOSE_VALVE, false)) {
    open_valve(false, true); //призыв закрыть воду либо закрытие клапана
    mode_stop_cooling_pump_if_started(); // стоп водяной насос
  }

  if (!PowerOn) { // процесса нет - ниже только его логика (насос, вода, регулятор)
    // Lua мог поднять канал нагрева мимо PowerOn - тогда нужны одни аварийные проверки.
    if (lua_heater_channel_raised()) {
      if (!mode_check_powered_cooling_sensors(TR(NBK_MODE_NAME, "НБК"))) return;
      mode_request_overheat_emergency_if_needed();
      mode_request_water_flow_emergency_if_needed();
    }
    return;
  }

  //сбросим паузу события безопасности
  mode_clear_alarm_pause_if_expired();

#ifdef SAMOVAR_USE_POWER
  // [PKG-B п.3] Единая с прочими режимами проверка регулятора: потеря связи/пробой семистора —
  // в сторону выключения нагрева.
  check_power_error();
#endif

  // Если нагрев включен и вода и температура в бардоотвотчике больше уставки включения воды
  if (mode_should_open_cooling(true, false, true)) {
    open_valve(true, true); // призыв включить воду или открытие клапана
  }

  // регулируем водяной насос
  //Устанавливаем ШИМ для насоса в зависимости от температуры воды
  // Если Т в ТСА больше предела и Т в ТСА больше Т воды (?) - крутим водяной насос усерднее, будто Т воды выше на 3 гр.
  mode_update_water_pump_pid(SamSetup.SetACPTemp);

  //Проверим, что вода подается
  mode_request_water_flow_emergency_if_needed(); //датчик протока сломался уже

  if (mode_water_pre_alarm_due()) {
    mode_warn_water_hot();
    mode_set_alarm_pause_ms(60000);
  }

  vTaskDelay(10 / portTICK_PERIOD_MS);
}


inline bool nbk_close_data_log() {
  if (request_data_log_close()) return true;
  SendMsg(TR(NBK_LOG_BUSY_CLOSE_SKIPPED, "Файл лога занят: закрытие не выполнено"), WARNING_MSG);
  return false;
}

inline void tick_nbk_transition() {
  const SafetyTransitionPhase phase = nbkTransition.transition.phase;
  if (phase == SAFETY_TRANSITION_IDLE) return;

  if (nbk_finish_transition_active()) {
    const bool finishOwnerValid = Samovar_Mode == SAMOVAR_NBK_MODE &&
      SamovarStatusInt == SAMOVAR_STATUS_IDLE && startval == SAMOVAR_STARTVAL_IDLE;
    if (!finishOwnerValid && phase != NBK_TRANSITION_FINISH_WAIT_POWER_OFF) {
      set_power(false, false);
      safety_transition_advance(
        nbkTransition.transition,
        NBK_TRANSITION_FINISH_WAIT_POWER_OFF,
        0
      );
      return;
    }
  }

  if (phase == NBK_TRANSITION_FINISH_WAIT) {
    if (!safety_transition_due(nbkTransition.transition, millis())) return;
    set_power(false);
    safety_transition_advance(
      nbkTransition.transition,
      NBK_TRANSITION_FINISH_WAIT_POWER_OFF,
      0
    );
    return;
  }

  if (phase == NBK_TRANSITION_FINISH_WAIT_POWER_OFF ||
      phase == NBK_TRANSITION_HEAT_CANCEL_WAIT_POWER_OFF) {
    if (power_transition_active()) return;
    if (!nbkTransition.powerOffCleanupStarted) {
      // [PKG-B п.5] Однократно на фазу: сброс счётчика датчиков и (при занятом логе)
      // одно уведомление оператора. Повторные попытки закрытия — тихо, без спама на каждый loop.
      reset_sensor_counter();
      nbkTransition.powerOffCleanupStarted = true;
      if (!nbk_close_data_log()) return;
    } else if (!request_data_log_close()) {
      return;
    }
    cancel_nbk_transition();
    return;
  }

  const bool heatStageValid = !heater_safety_latched() && PowerOn && SamovarStatusInt == SAMOVAR_STATUS_NBK &&
    ProgramNum == nbkTransition.programNum && ProgramNum < ProgramLen &&
    ProgramNum < NBK_PROGRAM_MAX && program[ProgramNum].WType == 'H';
  if (!heatStageValid) {
    // [PKG-B п.1] Запуск нагрева НБК сорвался (авария/снятие питания/смена статуса).
    // Гасим нагрев И полностью сбрасываем состояние процесса, иначе UI показывает
    // «процесс идёт» при выключенном нагреве (зомби-состояние).
    const bool resetOwnerState = SamovarStatusInt == SAMOVAR_STATUS_NBK;
    set_power(false, false);
    runtime_pair_end(
        UI_WAIT_NBK_TRANSITION,
        RUNTIME_PAIR_ERROR,
        TR(NBK_HEATUP_TRANSITION_ABORTED, "Переход разгона НБК прерван."),
        ALARM_MSG);
    SendMsg(TR(NBK_HEATING_START_ABORTED, "Запуск нагрева НБК прерван: условие старта нарушено, процесс остановлен."), ALARM_MSG);
    if (resetOwnerState) {
      ProgramNum = 0;
      startval = SAMOVAR_STARTVAL_IDLE;
      SamovarStatusInt = SAMOVAR_STATUS_IDLE;
    }
    safety_transition_advance(
      nbkTransition.transition,
      NBK_TRANSITION_HEAT_CANCEL_WAIT_POWER_OFF,
      0
    );
    return;
  }

  if (phase == NBK_TRANSITION_HEAT_WAIT_POWER) {
    if (power_transition_start_pending()) return;
    safety_transition_advance(
      nbkTransition.transition,
      NBK_TRANSITION_HEAT_WAIT,
      safety_deadline_after(millis(), 2500)
    );
    return;
  }

  if (!safety_transition_due(nbkTransition.transition, millis())) return;
  const float candidateM = program[ProgramNum].Power > 0
      ? toPower(program[ProgramNum].Power)
      : nbk_M_max;
  const float candidateP = program[ProgramNum].Speed > 0
      ? program[ProgramNum].Speed
      : 0;
  if (candidateP <= 0 ||
      !nbk_schedule_actuator_command(
          candidateM,
          candidateP,
          NBK_ACTUATOR_NO_DEADLINE,
          0,
          nbk_opt_iter,
          false,
          0,
          false,
          false,
          true)) {
    nbk_enter_safe_wait(
        TR(NBK_HEATUP_NEEDS_CONFIRMED_FEED, "Разгон НБК требует подтверждаемую ненулевую подачу."));
    return;
  }
  safety_transition_cancel(nbkTransition.transition);
}

void nbk_finish_common(bool resetWorkState) {
  SendMsg(TR(NBK_RUN_FINISHED, "Работа НБК завершена"), NOTIFY_MSG);
  nbk_set_stream_clean();
  nbk_reset_actuator_command();
  if (SetSpeed(0) != ACTUATOR_COMMAND_APPLIED) {
    SendMsg(
        TR(NBK_PUMP_STOP_UNCONFIRMED_ON_FINISH, "Останов насоса НБК не подтверждён при завершении."),
        ALARM_MSG);
  }
  nbk_overheat_start_time = 0;
  nbk_end_steam_start_time = 0;
  // Вычислить и отправить статистику
  uint32_t totalTime = stats.startTime > 0 ? (millis() - stats.startTime) / 1000 : 0; // в секундах
  if (totalTime > 0) {
    stats.avgSpeed = (stats.totalVolume * 3600.0) / (float)totalTime;
  } else {
    stats.avgSpeed = 0;
  }
  stats.avgActiveSpeed = stats.activeFeedMs > 0
      ? stats.activeVolume * 3600000.0f / stats.activeFeedMs
      : 0;

  if (stats.startTime > 0) {
    // Метка @W1: объём браги в мл журнал сайта читает из неё, а не из текста (PIN_SPEC.md §6).
    // Шесть hex-цифр, а не восемь, - иначе самая длинная сводка не влезает в 200 байт записи
    // msg_q. Предел 0xFFFFFF мл (16 м³) за сессию НБК недостижим.
    const uint32_t washMl = static_cast<uint32_t>(lroundf(stats.totalVolume * 1000.0f));
    String summary = "@W1;v=";
    append_fixed_hex(summary, washMl > 0xFFFFFFUL ? 0xFFFFFFUL : washMl, 6);
    summary += "|";
    summary += TR(NBK_WASH_PROCESSED, "Пропущено браги ") + String(stats.totalVolume, 2) + TR(NBK_UNIT_L_SP, " л ");
    summary += TR(NBK_AVG_SESSION_RATE, "со средней скоростью сессии ") + String(stats.avgSpeed, 2) + TR(NBK_UNIT_LPH_SP, " л/ч ");
    summary += TR(NBK_AND_AVG_FEED_RATE, "и средней скоростью подачи ") + String(stats.avgActiveSpeed, 2) + TR(NBK_UNIT_LPH_SP, " л/ч ");
    summary += TR(NBK_OVER_COLON, "за: ") + String(totalTime / 3600.0, 2) + TR(NBK_UNIT_H_DOT, " ч.");
    SendMsg(summary, NOTIFY_MSG);
  }
  ProgramNum = 0;
  startval = SAMOVAR_STARTVAL_IDLE;
  SamovarStatusInt = SAMOVAR_STATUS_IDLE;
  if (resetWorkState) {
    nbk_M = 0;
    nbk_P = 0;
  }
  stats.startTime = 0;
  stats.avgSpeed = 0;
  stats.avgActiveSpeed = 0;
  stats.totalVolume = 0;
  stats.activeVolume = 0;
  stats.activeFeedMs = 0;
  nbk_safe_waiting = false;
  nbk_safe_wait_feed_stopped = false;
  nbk_safe_wait_result = ACTUATOR_COMMAND_FAILED;
  nbk_clear_session_config();
}

// Окончание программы НБК
inline void nbk_finish() {
  if (nbk_finish_transition_active()) return;
  const bool heatStartupPending = nbk_transition_blocks_process();
  if (heatStartupPending) set_power(false, false);
  runtime_pair_close_mode(
      SAMOVAR_NBK_MODE,
      RUNTIME_PAIR_PROCESS_END,
      TR(NBK_RUN_FINISHED_DOT, "Работа НБК завершена."),
      NOTIFY_MSG);
  cancel_nbk_transition();
  nbk_finish_common(false);
  safety_transition_begin(
    nbkTransition.transition,
    heatStartupPending ? NBK_TRANSITION_FINISH_WAIT_POWER_OFF : NBK_TRANSITION_FINISH_WAIT,
    heatStartupPending ? 0 : safety_deadline_after(millis(), 1000)
  );
}

inline void nbk_emergency_finish() {
  // [PKG-B п.6б] Если переход был в фазе с открытым логом (finish/heat-cancel), запомним
  // это ДО отмены перехода — иначе ранний выход отменит retry закрытия и бросит файл открытым.
  const SafetyTransitionPhase transitionPhase = nbkTransition.transition.phase;
  const bool logClosePending =
    transitionPhase == NBK_TRANSITION_FINISH_WAIT ||
    transitionPhase == NBK_TRANSITION_FINISH_WAIT_POWER_OFF ||
    transitionPhase == NBK_TRANSITION_HEAT_CANCEL_WAIT_POWER_OFF;
  if (PowerOn) set_power(false, false);
  runtime_pair_close_mode(
      SAMOVAR_NBK_MODE,
      RUNTIME_PAIR_ERROR,
      TR(NBK_RUN_ABORTED_EMERGENCY, "Работа НБК прервана аварией."),
      ALARM_MSG);
  cancel_nbk_transition();
  if (stats.startTime == 0 && startval < SAMOVAR_STARTVAL_NBK_RUNNING && !PowerOn) {
    nbk_reset_actuator_command();
    ProgramNum = 0;
    startval = SAMOVAR_STARTVAL_IDLE;
    SamovarStatusInt = SAMOVAR_STATUS_IDLE;
    nbk_M = 0;
    nbk_P = 0;
    if (logClosePending) nbk_close_data_log();
    return;
  }

  nbk_finish_common(true);
  nbk_close_data_log();
}
// === Централизованная обработка захлёба ===
void handle_overflow(const String& msg, bool finish, uint32_t pause_ms, bool graceful) {
  nbk_learn_pressure_ceiling(); // [T1-2026-09-03] единая точка входа для H/S/O/W-захлёбов, идущих через handle_overflow
  nbk_set_stream_dirty();
  const float candidateP = nbk_actual_feed_rate() / 3; // [Ремонт-2026-09-02 П4] реальная подача насоса, не последнее заданное значение
  SendMsg(TR(NBK_FLOODING_BY, "Захлёб по ") + String(nbk_overflow_source()) + ". " + msg, graceful ? NOTIFY_MSG : ALARM_MSG); // [Ревью П1, находка 3] восстановлена дифференциация по датчику
  if (finish) {
    if (SetSpeed(candidateP) != ACTUATOR_COMMAND_APPLIED) {
      SendMsg(
          TR(NBK_FLOOD_FEED_REDUCE_UNCONFIRMED, "Снижение подачи НБК при захлёбе не подтверждено."),
          ALARM_MSG);
    }
    if (graceful) {
      if (!queue_samovar_command(SAMOVAR_POWER_OFF)) {
        request_emergency_stop(TR(NBK_EMERGENCY_FLOODING, "Аварийное отключение! Не удалось штатно завершить программу НБК (захлёб)"));
      }
    } else {
      request_emergency_stop("");
    }
  } else if (pause_ms > 0) { // Для этапа W: пауза и переход к восстановлению
    // [T14 п.8] Первый захлёб в Работе — тот же кламп, что и при повторном захлёбе в паузе (см. выше).
    if (!nbk_schedule_actuator_command(
            max(nbk_Mo / 2, toPower(power_work_mode_threshold())),
            candidateP,
            NBK_ACTUATOR_WORK_DEADLINE,
            pause_ms,
            nbk_opt_iter)) {
      nbk_enter_safe_wait(
          TR(NBK_FLOOD_ACTUATOR_REDUCE_REJECTED, "Снижение приводов НБК при захлёбе не принято."));
      return;
    }
    nbk_work_in_pause = true;
    nbk_work_pause_stage = 1;
    nbk_overflow_happened = true; // захлёб зафиксирован — guard по снижению Mo/Po должен сработать
    nbk_pause_overflow_repeat_latched = false; // [T1] новая пауза W — не подавлять первое сообщение о повторном захлёбе
  }
}

String get_nbk_program() {
  return program_serialize_rows(0, PROGRAM_END, program_append_nbk_row);
}
