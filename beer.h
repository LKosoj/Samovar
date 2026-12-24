#pragma once

#include <Arduino.h>
#include <new>
#include "Samovar.h"
#include "samovar_api.h"
#include "runtime_helpers.h"
#include "mode_common.h"
#include "program_io.h"
#include "pumppwm.h"
#if USE_ADAPTIVE_PID
#include "adaptive_pid.h"
#endif

#define TEMP_HISTORY_SIZE 7  // [Пиво B1] Размер децимированной истории температур (точек), было 10 точек по 1 Гц
#define BOILING_HISTORY_INTERVAL_MS 10000UL  // [Пиво B1] Интервал между точками децимированной истории, мс - 7 точек перекрывают ~60 с при минимуме памяти
#define BOILING_DETECT_THRESHOLD 0.08  // Порог по стандартному отклонению окна, °C
#define MIN_BOILING_TEMP 98.0  // Минимальная температура кипения (с учетом погрешности)
#define STABLE_WINDOWS_REQUIRED 2 // [Пиво B1] Кол-во стабильных децимированных проверок подряд (шаг 10 с) для фиксации кипения
#define MAX_RISE_PER_WINDOW 0.12 // [Пиво B1] Макс. рост средней температуры конца окна относительно начала (~60 с), °C - заменяет MAX_TREND_ABS_PER_SEC (посекундный тренд ломался квантованием 1/16 °C)

// [П13] Таймауты-предохранители для строк 'B' и 'C': если физический процесс
// не продвигается (не удаётся зафиксировать кипение / не удаётся остыть до
// цели), варка не должна греть/лить воду бесконечно. Значения ориентировочные,
// подлежат проверке на реальном оборудовании.
#define BEER_BOIL_TIMEOUT_MS (120UL * 60UL * 1000UL)  // макс. время разгона до кипения на строке 'B'
#define BEER_COOL_TIMEOUT_MS (24UL * 60UL * 60UL * 1000UL)  // макс. время остывания на строке 'C' (24 часа)

#ifndef BEER_TEMP_HYSTERESIS
#define BEER_TEMP_HYSTERESIS 0.3f  // Минимальная ширина полосы вокруг уставки для M/P/F; шире - настройкой "Вылет за уставку" датчика строки (см. hold_full_band)
#endif
#ifndef HOLD_CLOCK_STOP_DEFICIT
#define HOLD_CLOCK_STOP_DEFICIT 3.0f  // Недогрев, °C, при котором выдержка (Пиво 'P', Сыр) перестаёт засчитываться совсем
#endif

// [Дефект 2 code review] Момент начала текущего непрерывного простоя ручной
// паузы для расписания мешалки (check_mixer_state()), 0 = простоя нет сейчас.
// Симметрично beerStageIdleSinceMs/beerStageIdleAccumMs, но своим накопителем:
// alarm_c_min/alarm_c_low_min - АБСОЛЮТНЫЕ метки millis(), не относительное
// время, поэтому компенсация - это сдвиг обеих меток при выходе из паузы
// (см. check_mixer_state()), а не вычитание из прошедшего времени.
static unsigned long beerMixerPauseSinceMs = 0;
static bool beerMixerWasHeld = false;
// Реле 1 I2CStepper включила программа (строка с насосом). Выключаем его на паузе только
// в этом случае: иначе реле, включённое оператором вручную, гасло на первой же паузе мешалки
// и больше не включалось (строка «только мешалка» реле 1 не включает).
static bool beerMixerPumpRelayOn = false;
static bool beerScheduledDeviceRunning = false;
static bool beerI2cPumpStarted = false;
static bool beerHoldClockFrozen = false;
static bool beerBoilReconfirm = false;
static float beerStageIdleShare = 0;  // Незасчитываемая доля времени с момента beerStageIdleSinceMs (1 = простой целиком)
static bool beerPairErrorPending = false;

#if USE_ADAPTIVE_PID
static AdaptiveHeaterState adaptiveHeaterState = {};
#ifdef SAMOVAR_USE_POWER
static uint64_t adaptiveHeaterPowerGeneration = 0;
#endif

inline void reset_adaptive_heater_controller() {
  adaptive_heater_reset(adaptiveHeaterState, SamSetup.HeaterHorizon);
#ifdef SAMOVAR_USE_POWER
  adaptiveHeaterPowerGeneration = 0;
#endif
}
#endif

struct BoilingDetector {
    float tempHistory[TEMP_HISTORY_SIZE];
    uint8_t historyIndex = 0;
    uint8_t samplesFilled = 0;
    bool isBoiling = false;
    unsigned long lastUpdateTime = 0;
    unsigned long lastSampleTime = 0;  // [Пиво B1] millis() последней добавленной децимированной точки
    uint8_t stableCount = 0;
};

BoilingDetector boilingDetector;

enum BeerLuaStagePhase : uint8_t {
  BEER_LUA_STAGE_IDLE = 0,
  BEER_LUA_STAGE_ENTER_QUEUED,
  BEER_LUA_STAGE_RUNNING,
  BEER_LUA_STAGE_EXIT_QUEUED,
};

struct BeerLuaStageState {
  BeerLuaStagePhase phase;
  uint32_t ticket;
  uint8_t nextProgram;
};

BeerLuaStageState beerLuaStage = {BEER_LUA_STAGE_IDLE, 0, PROGRAM_END};

#ifdef USE_WATER_PUMP
// [P2 п.1] Гонка насоса охлаждения ('C'/'F') и планового выключения насоса
// по расписанию мешалки (set_mixer_state OFF-ветка, ниже) — новый флаг не
// даёт плановому выключению заглушить активное охлаждение.
static bool beerCoolingPumpActive = false;
#endif

inline bool beer_cooling_pump_demanded() {
#ifdef USE_WATER_PUMP
  return beerCoolingPumpActive;
#else
  return false;
#endif
}

inline ActuatorCommandResult beer_set_cooling_pump(bool active) {
#ifdef USE_WATER_PUMP
  if (set_pump_pwm(active ? 1023 : 0) != ACTUATOR_COMMAND_APPLIED) {
    return ACTUATOR_COMMAND_FAILED;
  }
  beerCoolingPumpActive = active;
#else
  (void)active;
#endif
  return ACTUATOR_COMMAND_APPLIED;
}

inline ActuatorCommandResult beer_set_cooling_outputs(bool active) {
  if (active) {
    if (!valve_status &&
        open_valve(true, false) != ACTUATOR_COMMAND_APPLIED) {
      request_emergency_stop(TR(BEER_ESTOP_COOLING_OPEN, "Аварийное отключение! Не удалось открыть охлаждение"));
      return ACTUATOR_COMMAND_FAILED;
    }
    if (beer_set_cooling_pump(true) == ACTUATOR_COMMAND_APPLIED) {
      return ACTUATOR_COMMAND_APPLIED;
    }
    if (valve_status &&
        open_valve(false, false) != ACTUATOR_COMMAND_APPLIED) {
      request_emergency_stop(TR(BEER_ESTOP_COOLING_SAFE, "Аварийное отключение! Не удалось вернуть охлаждение в безопасное состояние"));
    } else {
      request_emergency_stop(TR(BEER_ESTOP_COOL_PUMP_ON, "Аварийное отключение! Не удалось включить насос охлаждения"));
    }
    return ACTUATOR_COMMAND_FAILED;
  }

  if (beer_set_cooling_pump(false) != ACTUATOR_COMMAND_APPLIED) {
    request_emergency_stop(TR(BEER_ESTOP_COOL_PUMP_OFF, "Аварийное отключение! Не удалось выключить насос охлаждения"));
    return ACTUATOR_COMMAND_FAILED;
  }
  if (!valve_status ||
      open_valve(false, false) == ACTUATOR_COMMAND_APPLIED) {
    return ACTUATOR_COMMAND_APPLIED;
  }
  if (beer_set_cooling_pump(true) != ACTUATOR_COMMAND_APPLIED) {
    request_emergency_stop(TR(BEER_ESTOP_COOLING_RESTORE, "Аварийное отключение! Не удалось вернуть охлаждение в рабочее состояние"));
  } else {
    request_emergency_stop(TR(BEER_ESTOP_COOLING_CLOSE, "Аварийное отключение! Не удалось закрыть охлаждение"));
  }
  return ACTUATOR_COMMAND_FAILED;
}

#ifndef BEER_SKIP_CONFIRM_WINDOW_MS
#define BEER_SKIP_CONFIRM_WINDOW_MS 10000UL  // окно повторного нажатия для подтверждения пропуска горячего охлаждения
#endif
// [P2 п.9] Без static: значение читает logic.h::get_beer_status_text через
// локальную extern-декларацию (logic.h подключается в Samovar.ino раньше beer.h).
uint8_t beerSkipConfirmProgramNum = 0xFF;    // строка, для которой ждём подтверждения (0xFF = нет ожидания)
unsigned long beerSkipConfirmDeadlineMs = 0; // окно подтверждения истекает после этого millis()
// [Ревью 24.08, дефект 2] true, если последний beer_finish() не смог сразу
// отработать из-за ACTUATOR_COMMAND_PENDING (занят лок). run_beer_program()
// при активной строке 'L' сам получает повторный тик по кнопке "далее", а вот
// beer_finish() извне (SAMOVAR_POWER/SAMOVAR_POWER_OFF, кнопка "стоп") зовётся
// ОДИН раз - без этого флага PENDING тут молча терял бы сигнал завершения
// варки насовсем (startval/SamovarStatusInt не меняются, значит beer_proc()/
// beer_stage_tick() продолжат вести варку как ни в чём не бывало). Флаг гасится
// каждым входом в beer_finish() и взводится заново, если снова получили PENDING.
bool beerFinishPending = false;

inline ActuatorCommandResult beer_safe_lua_outputs() {
  setHeaterPosition(false);
  if (beer_set_cooling_outputs(false) != ACTUATOR_COMMAND_APPLIED) {
    return ACTUATOR_COMMAND_FAILED;
  }
  return set_mixer_state(false, false);
}

// [П12] Имя осталось историческим: функция вызывается из единой точки входа
// ручной паузы для всех типов строк (M/P/B/C/F/W), не только для 'F'.
inline bool beer_pause_fermentation_outputs() {
  return beer_safe_lua_outputs() == ACTUATOR_COMMAND_APPLIED;
}

inline void beer_reset_lua_stage() {
  beerLuaStage.phase = BEER_LUA_STAGE_IDLE;
  beerLuaStage.ticket = 0;
  beerLuaStage.nextProgram = PROGRAM_END;
}

void beer_abort_config_error(const String& reason);

static inline void resetBoilingDetector() {
    boilingDetector.historyIndex = 0;
    boilingDetector.samplesFilled = 0;
    boilingDetector.stableCount = 0;
    boilingDetector.isBoiling = false;
    boilingDetector.lastUpdateTime = 0;
    boilingDetector.lastSampleTime = 0;
    for (int i = 0; i < TEMP_HISTORY_SIZE; i++) boilingDetector.tempHistory[i] = 0;
}

// [Решение владельца 25.08] Полный сброс СОСТОЯНИЯ варки: ни приводов, ни локов,
// ни I2C - только поля. Вынесен из хвоста beer_finish() потому, что у того есть
// ранние выходы (job Lua подтверждает остановку лишь на следующем тике, лок занят,
// исполнитель не отключился), после которых хвост не выполнялся вовсе. Эту же
// функцию зовёт reset_process_state() (sensorinit.h), поэтому после сброса процесса
// состояние варки всегда такое же, как после штатного завершения. Без этого ручная
// пауза beerManualPause переживала бы сброс, и следующая варка сразу вставала бы на
// гейте строк M/P/B/C/F/W (beer_stage_tick), а накопители простоя/разгона и детектор
// кипения приходили бы в новую сессию с чужими значениями.
inline void beer_reset_stage_state() {
  beerFinishPending = false;
  beer_reset_lua_stage();
  resetBoilingDetector();
  beerBoilActiveAccumMs = 0;
  beerManualPause = false;
  beerStageIdleAccumMs = 0;
  beerStageIdleSinceMs = 0;
  beerMixerPauseSinceMs = 0;
  beerScheduledDeviceRunning = false;
  beerI2cPumpStarted = false;
  beerHoldClockFrozen = false;
  beerBoilReconfirm = false;
  beerPairErrorPending = false;
  beerSkipConfirmProgramNum = 0xFF;
  // Сброс/смена режима могли застать автонастройку ПИД на середине - без этого
  // объект ~1 КБ (aTune в куче, см. Samovar.h) утекал бы до перезагрузки платы.
  // heaterPID.SetMode(ATuneModeRemember) сюда не добавляем: heaterPID используется
  // только внутри beer.h, и следующий же вызов set_heater_state()/StartAutoTune()
  // сам выставляет ей нужный режим - восстанавливать его здесь среди одних полей
  // (без приводов, локов и I2C) незачем.
  if (aTune != nullptr) {
    delete aTune;
    aTune = nullptr;
  }
  tuning = false;
#if USE_ADAPTIVE_PID
  reset_adaptive_heater_controller();
#endif
}

/**
 * @brief Проверяет, началось ли кипение по децимированной истории температур.
 *        [Пиво B1] Алгоритм: не чаще раза в BOILING_HISTORY_INTERVAL_MS (10 с)
 *        добавляет точку в кольцевой буфер на TEMP_HISTORY_SIZE=7 точек (окно
 *        ~60 с); после заполнения окна считает стандартное отклонение и рост
 *        средней температуры конца окна относительно начала (по крайним
 *        третям точек) - этим посекундный тренд (ломался квантованием датчика
 *        1/16 °C на медленном нагреве) заменён ростом за окно в 60 с. При
 *        малой дисперсии и малом росте фиксирует стабильность, после N
 *        стабильных проверок подряд — кипение. [Пиво 02.09 B] Просадка ниже
 *        MIN_BOILING_TEMP обнуляет накопленную историю (не только счётчик
 *        стабильности), чтобы после возврата фиксация шла по новому окну.
 * @param currentTemp Текущая температура
 * @return true, если кипение началось, иначе false
 */
bool isBoilingStarted(float currentTemp) {
    unsigned long currentTime = millis();

    // Обновляем состояние не чаще раза в секунду.
    if (currentTime - boilingDetector.lastUpdateTime < 1000) {
        return boilingDetector.isBoiling;
    }
    boilingDetector.lastUpdateTime = currentTime;

    if (currentTemp < MIN_BOILING_TEMP) {
        // [Пиво 02.09 B] Просадка ниже порога должна начинать новое окно
        // истории, иначе после возврата температуры детектор досчитывает
        // стабильность по старым точкам ДО просадки и фиксирует "кипит"
        // почти мгновенно вместо нового окна ~60 с.
        boilingDetector.stableCount = 0;
        boilingDetector.samplesFilled = 0;
        boilingDetector.historyIndex = 0;
        return false;
    }

    // Децимация: точка в кольцевой буфер не чаще раза в BOILING_HISTORY_INTERVAL_MS.
    bool sampleAdded = false;
    if (boilingDetector.samplesFilled == 0 ||
        currentTime - boilingDetector.lastSampleTime >= BOILING_HISTORY_INTERVAL_MS) {
        boilingDetector.tempHistory[boilingDetector.historyIndex] = currentTemp;
        boilingDetector.historyIndex = (boilingDetector.historyIndex + 1) % TEMP_HISTORY_SIZE;
        if (boilingDetector.samplesFilled < TEMP_HISTORY_SIZE) boilingDetector.samplesFilled++;
        boilingDetector.lastSampleTime = currentTime;
        sampleAdded = true;
    }

    if (boilingDetector.samplesFilled < TEMP_HISTORY_SIZE || !sampleAdded) {
        return boilingDetector.isBoiling;
    }

    // Средняя температура окна
    float sum = 0.0f;
    for (int i = 0; i < TEMP_HISTORY_SIZE; i++) sum += boilingDetector.tempHistory[i];
    float avg = sum / TEMP_HISTORY_SIZE;

    // Стандартное отклонение
    float varSum = 0.0f;
    for (int i = 0; i < TEMP_HISTORY_SIZE; i++) {
        float d = boilingDetector.tempHistory[i] - avg;
        varSum += d * d;
    }
    float stddev = sqrtf(varSum / TEMP_HISTORY_SIZE);

    // Рост за окно (~60 c): разница средних последней и первой трети точек.
    const uint8_t edgePoints = TEMP_HISTORY_SIZE / 2;
    float oldestSum = 0.0f, newestSum = 0.0f;
    for (uint8_t i = 0; i < edgePoints; i++) {
        uint8_t oldestIdx = (boilingDetector.historyIndex + i) % TEMP_HISTORY_SIZE;
        uint8_t newestIdx = (boilingDetector.historyIndex + TEMP_HISTORY_SIZE - 1 - i) % TEMP_HISTORY_SIZE;
        oldestSum += boilingDetector.tempHistory[oldestIdx];
        newestSum += boilingDetector.tempHistory[newestIdx];
    }
    float rise = (newestSum - oldestSum) / edgePoints;

    bool stableNow = (stddev <= BOILING_DETECT_THRESHOLD) && (fabsf(rise) <= MAX_RISE_PER_WINDOW);
    if (stableNow) {
        if (boilingDetector.stableCount < 255) boilingDetector.stableCount++;
    } else {
        boilingDetector.stableCount = 0;
    }

    if (boilingDetector.stableCount >= STABLE_WINDOWS_REQUIRED) {
        boilingDetector.isBoiling = true;
        return true;
    }

    return boilingDetector.isBoiling;
}

inline bool beer_control_sensor(uint8_t sensorId, const DSSensor*& sensor, const char*& sensorName) {
  switch (sensorId) {
    case 0:
      sensor = &TankSensor;
      sensorName = TR(BEER_SENSOR_TANK, "куба");
      return true;
    case 1:
      sensor = &WaterSensor;
      sensorName = TR(BEER_SENSOR_WATER, "воды");
      return true;
    case 2:
      sensor = &PipeSensor;
      sensorName = TR(BEER_SENSOR_PIPE, "царги");
      return true;
    case 3:
      sensor = &SteamSensor;
      sensorName = TR(BEER_SENSOR_STEAM, "пара");
      return true;
    case 4:
      sensor = &ACPSensor;
      sensorName = TR(BEER_SENSOR_ACP, "ТСА");
      return true;
    default:
      sensor = nullptr;
      sensorName = "";
      return false;
  }
}

/**
 * @brief Проверяет ВСЕ заполненные строки программы затирания при старте: тип
 *        этапа (MPBCFWLA) и корректность номера датчика температуры.
 *        НЕ проверяет физическую доступность датчика (sensor_valid) — это
 *        аппаратная авария, остаётся рантайм-проверкой (process_sensor_failed).
 */
inline bool beer_validate_program(String& errorMessage) {
  if (ProgramLen == 0 || program_type_empty(program[0].WType)) {
    errorMessage = TR(BEER_ERR_ROW_NOT_SET, "Ошибка программы Пиво: строка не задана");
    return false;
  }
  for (uint8_t i = 0; i < ProgramLen && i < PROGRAM_END; i++) {
    if (program_type_empty(program[i].WType)) break;
    if (!program_type_one_of(program[i].WType, beer_program_parse_spec().allowedTypes)) {
      errorMessage = TR(BEER_ERR_BAD_STAGE_TYPE, "Ошибка программы: неверный тип этапа в строке ") + String(i + 1);
      return false;
    }
    const char* semanticError = nullptr;
    if (!program_validate_beer_row_semantics(
            program[i].WType, program[i].Temp, program[i].Time,
            program[i].capacity_num, static_cast<long>(program[i].Speed),
            static_cast<long>(program[i].Param), program[i].Volume,
            program[i].Power, program[i].TempSensor,
            semanticError)) {
      errorMessage = (semanticError ? String(TR(BEER_ERR_PROGRAM_PREFIX, "Ошибка программы: ")) + semanticError
                                     : String(TR(BEER_ERR_PROGRAM, "Ошибка программы"))) +
                     TR(BEER_IN_LINE, " в строке ") + String(i + 1);
      return false;
    }
    const DSSensor* rowSensor = nullptr;
    const char* rowSensorName = "";
    if (!beer_control_sensor(program[i].TempSensor, rowSensor, rowSensorName)) {
      errorMessage = TR(BEER_ERR_BAD_TEMP_SENSOR, "Ошибка программы: неверный датчик температуры в строке ") + String(i + 1);
      return false;
    }
    if (BitIsSet(program[i].capacity_num, 1) && program[i].Param > 0 &&
        !i2c_stepper_pump_present()) {
      errorMessage = TR(BEER_ERR_I2C_PUMP_LINE, "I2C-насос недоступен в строке ") + String(i + 1);
      return false;
    }
#ifndef USE_WATER_PUMP
    if (BitIsSet(program[i].capacity_num, 1) && program[i].Param == 0 &&
        !select_relay_capable_device()) {
      errorMessage = TR(BEER_ERR_I2C_PUMP_RELAY_LINE, "I2C-реле насоса недоступно в строке ") + String(i + 1);
      return false;
    }
#endif
    if (BitIsSet(program[i].capacity_num, 0) && program[i].Speed != 0 &&
        !i2c_stepper_mixer_present()) {
      errorMessage = TR(BEER_ERR_I2C_MIXER_LINE, "I2C-мешалка недоступна в строке ") + String(i + 1);
      return false;
    }
  }
  return true;
}

/**
 * @brief Основной цикл запуска процесса затирания. Инициализация и старт программы.
 */
void beer_proc() {
  if (SamovarStatusInt != SAMOVAR_STATUS_BEER) return;

  if (beerSkipConfirmProgramNum != 0xFF &&
      (int32_t)(millis() - beerSkipConfirmDeadlineMs) >= 0) {
    beerSkipConfirmProgramNum = 0xFF;
    runtime_pair_end(UI_WAIT_BEER_SKIP_COOL_CONFIRM, RUNTIME_PAIR_RESUMED,
                     TR(BEER_SKIP_CONFIRM_EXPIRED, "Время подтверждения истекло"), NOTIFY_MSG);
  }

  // [Ревью 24.08, дефект 2] Если активная строка 'L' держит startval на
  // SAMOVAR_STARTVAL_BEER_START (run_beer_program() не successfully добежал до
  // бампа startval, пока job активен), а beer_finish() перед этим упёрся в
  // PENDING - обычная ветка ниже (условие startval==BEER_START && !PowerOn)
  // не сработает, т.к. PowerOn ещё true. Без этого ретрая тут не было бы вообще
  // ни одного места, которое повторит зависший finish.
  if (beerFinishPending) {
    beer_finish();
    vTaskDelay(10 / portTICK_PERIOD_MS);
    return;
  }

  if (startval == SAMOVAR_STARTVAL_BEER_START && !PowerOn) {
    i2c_stepper_session_begin();
    String programError;
    if (!beer_validate_program(programError)) {
      mode_cancel_process_start(programError);
      return;
    }
    const DSSensor* controlSensor = nullptr;
    const char* controlSensorName = "";
    beer_control_sensor(program[0].TempSensor, controlSensor, controlSensorName);
    if (!sensor_valid(*controlSensor) && process_sensor_failed(TR(BEER_MODE_NAME, "Пиво"), controlSensorName)) return;

    // [PKG-B п.4] Пока не завершён OFF-переход нагрева, set_power(true) молча откажет,
    // а create_data() каждый тик зря перезапишет SPIFFS-лог. Отменяем старт.
    if (power_transition_active()) {
      mode_cancel_process_start(TR(BEER_START_HEAT_OFF_PENDING, "Выключение нагрева ещё не завершено. Старт затирания отменён."));
      return;
    }

    // [P2 п.4] Защёлка безопасности нагрева взведена - старт нагрева всё равно
    // молча провалится (see set_power/heater_safety_latched), но create_data()
    // и сессия уже успеют создаться. Отменяем старт раньше.
    if (heater_safety_latched()) {
      mode_cancel_process_start(TR(BEER_START_SAFETY_LATCH, "Защёлка безопасности нагрева активна. Старт затирания отменён."));
      return;
    }

    // Сброс детектора кипения при запуске процесса
    resetBoilingDetector();
    if (!create_data()) {
      mode_cancel_process_start(TR(BEER_START_LOG_FILE, "Ошибка создания файла лога. Старт затирания отменён."));
      return;
    }
    String sessionDescription;
    if (!copy_start_session_description(sessionDescription, pdMS_TO_TICKS(50))) {
      mode_cancel_process_start(TR(BEER_START_SESSION_BUSY, "Описание сессии занято. Старт затирания отменён."));
      mode_warn_log_close_failed();
      return;
    }
    session_begin(sessionDescription);
    set_power(true);
    if (!PowerOn) {
      mode_cancel_process_start(TR(BEER_START_POWER_ON_FAILED, "Не удалось включить питание нагрева. Старт затирания отменён."));
      mode_warn_log_close_failed();
      return;
    }
    run_beer_program(0);
  }
  vTaskDelay(10 / portTICK_PERIOD_MS);
}

/**
 * @brief Переход к этапу программы с номером num, обработка сообщений и сброс переменных этапа.
 * @param num Номер этапа программы
 */
void run_beer_program(uint8_t num) {
  if (Samovar_Mode != SAMOVAR_BEER_MODE || !PowerOn) return;

  // [P2 п.9] Пропуск охлаждения, пока сусло ещё горячее цели, рискован для
  // следующего этапа. Автопереход сюда не долетает — к его моменту
  // температура уже в цели, поэтому проверка температуры ниже его не задержит.
  // Не завязываемся на begintime: пока он ещё не выставлен (первый такт
  // beer_stage_tick после входа в строку 'C'), ручное "дальше" тоже должно
  // спросить подтверждение, если сусло горячее цели.
  // [Пиво 02.09 A1] При старте (startval == BEER_START) подтверждение не
  // спрашиваем: ТЭН уже включён set_power(true) в beer_proc() без управления,
  // блокировка на первой строке 'C' держала бы его включённым бесконтрольно.
  if (startval > SAMOVAR_STARTVAL_BEER_START && program[ProgramNum].WType == 'C') {
    const DSSensor* confirmSensor = nullptr;
    const char* confirmSensorName = "";
    if (beer_control_sensor(program[ProgramNum].TempSensor, confirmSensor, confirmSensorName) &&
        sensor_valid(*confirmSensor) && confirmSensor->avgTemp > program[ProgramNum].Temp) {
      unsigned long nowMsConfirm = millis();
      if (beerSkipConfirmProgramNum != ProgramNum || (int32_t)(nowMsConfirm - beerSkipConfirmDeadlineMs) >= 0) {
        beerSkipConfirmProgramNum = ProgramNum;
        beerSkipConfirmDeadlineMs = nowMsConfirm + BEER_SKIP_CONFIRM_WINDOW_MS;
        runtime_pair_begin(UI_WAIT_BEER_SKIP_COOL_CONFIRM,
                           TR(BEER_WAIT_SKIP_COOL_CONFIRM, "Ожидание подтверждения пропуска охлаждения"), WARNING_MSG);
        SendMsg(TR(BEER_WORT_NOT_COOLED, "Сусло ещё не остыло до цели. Повторите переход в течение 10 секунд для подтверждения."), WARNING_MSG);
        return;
      }
    }
  }
  uint8_t targetProgram = num;
  bool beerLuaJobAccepted = false;
  if (ProgramLen == 0 || targetProgram >= ProgramLen || targetProgram >= PROGRAM_END) {
    targetProgram = PROGRAM_END;
    SetScriptOff = 1;
  }

  if (program[ProgramNum].WType == 'L' && beerLuaStage.phase != BEER_LUA_STAGE_IDLE) {
    if (beer_safe_lua_outputs() == ACTUATOR_COMMAND_FAILED) {
      beer_abort_config_error(TR(BEER_LUA_MIXER_OFF_BEFORE_NEXT, "Ошибка Lua: не удалось выключить мешалку перед переходом"));
      return;
    }
#ifdef USE_LUA
    if (beerLuaStage.phase != BEER_LUA_STAGE_EXIT_QUEUED) {
      const ActuatorCommandResult stopResult = request_beer_lua_stop(beerLuaStage.ticket);
      // [Дефект 2] PENDING - RUNTIME_STATE занят на короткий миг, не ошибка.
      // Тикет и фаза (RUNNING/ENTER_QUEUED) не трогаются - job продолжает
      // числиться активным с валидным тикетом, следующий тик run_beer_program
      // (по кнопке "далее" или по автопереходу) повторит запрос сам. Пользователя
      // предупреждаем без ALARM_MSG: это не авария, а "нажмите ещё раз через миг" -
      // WARNING_MSG уже используется в этом файле для той же семантики (см. выше
      // подтверждение пропуска охлаждения). Спама нет: PENDING сюда попадает только
      // из явного нажатия "далее"/автоперехода, тик beer_stage_tick() для активной
      // строки 'L' request_beer_lua_stop() повторно не зовёт (см. ветку ниже по
      // phase == RUNNING - там опрашивается только beer_lua_job_result()).
      if (stopResult == ACTUATOR_COMMAND_PENDING) {
        SendMsg(TR(BEER_LUA_STOP_LOCK_BUSY, "Не удалось сразу остановить job Lua - блокировка занята. Повторите переход через секунду."), WARNING_MSG);
        return;
      }
      if (stopResult != ACTUATOR_COMMAND_APPLIED) {
        beer_abort_config_error(TR(BEER_LUA_STOP_REQUEST_FAILED, "Ошибка Lua: не удалось запросить остановку job"));
        return;
      }
      beerLuaStage.phase = BEER_LUA_STAGE_EXIT_QUEUED;
      beerLuaStage.nextProgram = targetProgram;
    }
#else
    beer_abort_config_error(TR(BEER_ERR_L_NEEDS_USE_LUA, "Ошибка программы: тип L требует USE_LUA"));
#endif
    return;
  }

  if (targetProgram == PROGRAM_END) {
    beer_finish();
    return;
  }

  if (beer_set_cooling_outputs(false) != ACTUATOR_COMMAND_APPLIED) return;

  if (program_type_at(ProgramNum) == 'B' && program[targetProgram].WType != 'B') {
    setHeaterPosition(false);
  }

  beerSkipConfirmProgramNum = 0xFF;

  // [Пиво 02.09 A3] Повторный вход на строку 'M' тоже взводит подэтап нагрева,
  // не только старт программы - иначе beer_stage_tick/статус не увидят "нагрев".
  if (startval == SAMOVAR_STARTVAL_BEER_START || program[targetProgram].WType == 'M') startval = SAMOVAR_STARTVAL_BEER_HEATING;
  ProgramNum = targetProgram;
#if USE_ADAPTIVE_PID
  reset_adaptive_heater_controller();
#endif
  begintime = 0;
  beerBoilReconfirm = false;
  msgfl = true;

  // [п.11] Несмежная строка 'B' — это НОВОЕ кипячение на остывшей жидкости:
  // сбрасываем накопленную историю/стабильность детектора. Смежные 'B'->'B'
  // (продолжение одного кипячения ради разных всыпок хмеля) детектор не трогаем.
  if (program[ProgramNum].WType == 'B' &&
      (ProgramNum == 0 || program_type_at(ProgramNum - 1) != 'B')) {
    resetBoilingDetector();
    // [П13] Новое (несмежное) кипячение - таймаут разгона до кипения тоже с нуля.
    beerBoilActiveAccumMs = 0;
  }

  if (program[ProgramNum].WType == 'A') {
    StartAutoTune();
  }

  if (program[ProgramNum].WType == 'L') {
    begintime = millis();
    if (beer_safe_lua_outputs() == ACTUATOR_COMMAND_FAILED) {
      beer_abort_config_error(TR(BEER_LUA_MIXER_OFF_BEFORE_START, "Ошибка Lua: не удалось выключить мешалку перед запуском"));
      return;
    }
#ifdef USE_LUA
    uint32_t ticket = 0;
    if (!request_program_lua_job(targetProgram, ticket)) {
      beer_abort_config_error(TR(BEER_LUA_JOB_NOT_ACCEPTED, "Ошибка Lua: job не принят к запуску"));
      return;
    }
    beerLuaStage.phase = BEER_LUA_STAGE_ENTER_QUEUED;
    beerLuaStage.ticket = ticket;
    beerLuaStage.nextProgram = PROGRAM_END;
    beerLuaJobAccepted = true;
#else
    beer_abort_config_error(TR(BEER_ERR_L_NEEDS_USE_LUA, "Ошибка программы: тип L требует USE_LUA"));
    return;
#endif
  }

  String msg = TR(BEER_MOVE_TO_LINE, "Переход к строке программы №") + String((ProgramNum + 1));
  if (program[ProgramNum].WType == 'M') {
    msg += TR(BEER_MSG_HEAT_MALT, "; Нагрев до температуры засыпи солода: ") + String(program[ProgramNum].Temp) + "°";
  } else if (program[ProgramNum].WType == 'P') {
    msg += TR(BEER_MSG_TEMP_PAUSE, "; Температурная пауза: ") + String(program[ProgramNum].Temp) + TR(BEER_MSG_DEG_TIME, "°, время: ") + String(program[ProgramNum].Time) + TR(BEER_MIN, " мин");
  } else if (program[ProgramNum].WType == 'B') {
    msg += TR(BEER_MSG_BOIL_TIME, "; Кипячение, время: ") + String(program[ProgramNum].Time) + TR(BEER_MIN, " мин");
  } else if (program[ProgramNum].WType == 'C') {
    msg += TR(BEER_MSG_COOL_TO, "; Охлаждение до температуры: ") + String(program[ProgramNum].Temp) + "°";
  } else if (program[ProgramNum].WType == 'F') {
    msg += TR(BEER_MSG_FERMENT_HOLD, "; Ферментация, поддержание температуры: ") + String(program[ProgramNum].Temp) + "°";
  } else if (program[ProgramNum].WType == 'W') {
    msg += TR(BEER_MSG_WAIT_MODE, "; Режим ожидания");
  }

  if (SamSetup.ChangeProgramBuzzer) {
    set_buzzer(true);
    SendMsg(msg, ALARM_MSG);
  } else {
    SendMsg(msg, NOTIFY_MSG);
  }

  //сбрасываем переменные для мешалки и насоса
  alarm_c_low_min = 0;  //мешалка вкл
  alarm_c_min = 0;  //мешалка пауза
  currentstepcnt = 0; //счетчик циклов мешалки
  i2cStepperMixerManualHold = false; //ручной останов мешалки действует до смены строки
  i2cStepperPumpManualHold = false; //ручной останов насоса действует до смены строки
  // [Дефект 2 code review] Метки нового цикла мешалки не переживают переход
  // строки - если тут остался незакрытый простой с предыдущей строки (не
  // должен, т.к. переход возможен только вне паузы), не даём ему сдвинуть
  // свежевыставленные alarm_c_min/alarm_c_low_min.
  beerMixerPauseSinceMs = 0;

  // [P2 п.5+6] Накопитель простоя считается только для текущей строки P/B.
  beerStageIdleAccumMs = 0;
  beerStageIdleSinceMs = 0;
  beerHoldClockFrozen = false;
  runtime_pair_close_mode(SAMOVAR_BEER_MODE, RUNTIME_PAIR_ROW_CHANGE,
                          TR(BEER_NEXT_LINE, "Переход к следующей строке"), NOTIFY_MSG);
  if (beerLuaJobAccepted) {
    runtime_pair_begin(UI_WAIT_LUA_KNOWN, TR(BEER_LUA_JOB_ACCEPTED_MSG, "Lua-задача принята"), NOTIFY_MSG);
  }
}

/**
 * @brief Завершает процесс затирания: выключает насос, нагрев, клапаны, сбрасывает состояния.
 */
void beer_finish() {
  // [Ревью 24.08, дефект 2] Гасим флаг оптимистично на каждый вход - если этот
  // вызов снова упрётся в PENDING ниже, взведём заново. Если полностью пройдёт
  // (в т.ч. когда beerLuaStage.phase уже IDLE и блок ниже не выполняется вовсе),
  // флаг корректно останется снятым.
  beerFinishPending = false;
  if (beerLuaStage.phase != BEER_LUA_STAGE_IDLE) {
    if (beer_safe_lua_outputs() == ACTUATOR_COMMAND_FAILED) {
      SendMsg(TR(BEER_FINISH_ACTUATOR_FAILED, "Ошибка завершения варки: не удалось отключить исполнитель"), ALARM_MSG);
      return;
    }
#ifdef USE_LUA
    if (beerLuaStage.phase != BEER_LUA_STAGE_EXIT_QUEUED) {
      const ActuatorCommandResult stopResult = request_beer_lua_stop(beerLuaStage.ticket);
      // [Дефект 2] PENDING - лок занят на короткий миг, не настоящая ошибка;
      // тикет/фаза не трогаются. В отличие от run_beer_program() у beer_finish()
      // может не быть НИКАКОГО внешнего повторного триггера (SAMOVAR_POWER/
      // SAMOVAR_POWER_OFF и кнопка "стоп" зовут его РОВНО один раз через реестр
      // режимов) - без beerFinishPending сигнал завершения варки терялся бы
      // насовсем: startval/SamovarStatusInt не поменяются, и beer_proc()/
      // beer_stage_tick() продолжат вести варку как ни в чём не бывало. Поэтому
      // здесь не просто "return", а взвод флага - его подхватят beer_proc()/
      // beer_stage_tick() на следующем же тике и повторят вызов сами.
      if (stopResult == ACTUATOR_COMMAND_PENDING) {
        beerFinishPending = true;
        return;
      }
      if (stopResult != ACTUATOR_COMMAND_APPLIED) {
        SendMsg(TR(BEER_LUA_STOP_REQUEST_FAILED, "Ошибка Lua: не удалось запросить остановку job"), ALARM_MSG);
        return;
      }
      beerLuaStage.phase = BEER_LUA_STAGE_EXIT_QUEUED;
      beerLuaStage.nextProgram = PROGRAM_END;
    }
    if (!beer_lua_job_idle(beerLuaStage.ticket)) return;
#else
    SendMsg(TR(BEER_LUA_JOB_WITHOUT_USE_LUA, "Ошибка Lua: job активен без USE_LUA"), ALARM_MSG);
    return;
#endif
  }
  beer_reset_lua_stage();
  if (beer_safe_lua_outputs() == ACTUATOR_COMMAND_FAILED) {
    SendMsg(TR(BEER_FINISH_ACTUATOR_FAILED, "Ошибка завершения варки: не удалось отключить исполнитель"), ALARM_MSG);
    return;
  }
  runtime_pair_close_mode(SAMOVAR_BEER_MODE,
                          beerPairErrorPending ? RUNTIME_PAIR_ERROR : RUNTIME_PAIR_PROCESS_END,
                          beerPairErrorPending ? TR(BEER_BREW_STOPPED_ERROR, "Варка остановлена из-за ошибки") : TR(BEER_BREW_DONE, "Варка завершена"),
                          beerPairErrorPending ? ALARM_MSG : NOTIFY_MSG);
  // Детектор кипения, накопитель таймаута разгона [П13], ручная пауза и накопители
  // простоя строки [P2 п.5+6], метка простоя мешалки и ожидание подтверждения
  // пропуска охлаждения [P2 п.9] не переживают завершение процесса. Все они
  // сбрасываются одной beer_reset_stage_state(), которую зовёт и reset_process_state()
  // (sensorinit.h) - чтобы сброс процесса приводил варку в то же состояние, даже
  // когда сюда не дошли из-за раннего выхода выше.
  beer_reset_stage_state();
  set_heater_state_flag(false);
  // begintime=0 защищает от протухшего значения при новом запуске.
  begintime = 0;
  ProgramNum = 0;
  startval = SAMOVAR_STARTVAL_IDLE;
  stop_process(TR(BEER_MASH_PROGRAM_DONE, "Программа затирания завершена"));
}

/**
 * @brief Штатно останавливает варку из-за ОШИБКИ КОНФИГУРАЦИИ программы,
 *        обнаруженной в рантайме. В отличие от request_emergency_stop НЕ взводит
 *        аварийную защёлку: достаточно поправить программу и запустить заново.
 */
void beer_abort_config_error(const String& reason) {
  beerPairErrorPending = true;
  SendMsg(reason, ALARM_MSG);
  beer_finish();
}

/**
 * @brief Проверяет превышение предельных температур воды/ТСА на строке брожения 'F'
 *        и инициирует аварийный останов. Надзорная функция alarm-пути (mode_alarm_beer),
 *        работает независимо от каденции beer_stage_tick() в loop().
 *        На 'C' не проверяем: охлаждаем кипящее сусло, вода на выходе первые минуты
 *        штатно выше MAX_WATER_TEMP, нагрев там и так выключен, а авария перекрыла бы
 *        воду и оставила сусло горячим.
 */
inline void beer_check_cooling_limits() {
  if (current_program_type() != 'F') return;
  mode_request_overheat_emergency_if_needed();
}

/**
 * @brief Верхний предел температуры сусла в кубе - надзор на ВСЕХ типах строк
 *        (M/P/B/L/A/C/F), в отличие от beer_check_cooling_limits(), которая
 *        покрывает только 'F'. Порог совпадает с уставкой нагрева на
 *        кипячении (см. set_heater_state(BOILING_TEMP + 5, temp) выше).
 */
inline void beer_check_wort_overheat_limit() {
  if (!PowerOn) {
    // Lua мог поднять канал нагрева мимо PowerOn: строка программы тогда не следит ни за
    // датчиками, ни за охлаждением - проверяем здесь. Куб обязателен, вода и ТСА - если назначены.
    if (!lua_heater_channel_raised()) return;
    const char* modeName = Samovar_Mode == SAMOVAR_CHEESE_MODE ? TR(CHEESE_MODE_NAME, "Сыр") : TR(BEER_MODE_NAME, "Пиво");
    if (!sensor_valid(TankSensor) && process_sensor_failed(modeName, TR(BEER_SENSOR_TANK, "куба"))) return;
    if (optional_sensor_failed(WaterSensor) && process_sensor_failed(modeName, TR(BEER_SENSOR_WATER, "воды"))) return;
    if (optional_sensor_failed(ACPSensor) && process_sensor_failed(modeName, TR(BEER_SENSOR_ACP, "ТСА"))) return;
    mode_request_overheat_emergency_if_needed();
  }
  if (sensor_temp_at_least(TankSensor, BOILING_TEMP + 5)) {
    request_emergency_stop(TR(BEER_ESTOP_WORT_OVERTEMP, "Аварийное отключение! Превышена максимальная температура сусла"));
  }
}

/**
 * @brief Полоса полного зачёта выдержки: "Вылет за уставку" датчика строки из
 *        настроек (меняется из веба без перезагрузки), не уже BEER_TEMP_HYSTERESIS
 *        и не шире HOLD_CLOCK_STOP_DEFICIT.
 */
inline float hold_full_band(const DSSensor& sensor) {
  return constrain(sensor.SetTemp, BEER_TEMP_HYSTERESIS, HOLD_CLOCK_STOP_DEFICIT);
}

/**
 * @brief Вес зачёта времени выдержки при недогреве: 1 в пределах fullBand,
 *        дальше линейно падает до 0 к HOLD_CLOCK_STOP_DEFICIT (ферменты/культуры
 *        работают медленнее, но работают - время идёт, только медленнее).
 * @param deficit Недогрев: уставка минус температура, °C (<= 0 при перегреве)
 */
inline float hold_clock_weight(float deficit, float fullBand) {
  if (deficit <= fullBand) return 1.0f;
  if (deficit >= HOLD_CLOCK_STOP_DEFICIT) return 0.0f;
  return (HOLD_CLOCK_STOP_DEFICIT - deficit) / (HOLD_CLOCK_STOP_DEFICIT - fullBand);
}

/**
 * @brief Обновляет накопитель простоя строки P/B/C: время ручной паузы целиком, а
 *        время недогрева на 'P' - в доле 1 - hold_clock_weight(), не должно
 *        засчитываться в выдержку строки (см. проверки в beer_stage_tick()).
 *        Копит на каждом вызове (а не по выходу из простоя) - иначе строка могла
 *        завершиться по времени, пока простой ещё длится.
 */
inline void beer_update_stage_idle(ProgramType currentType, float temp, float tempDelta, unsigned long nowMs) {
  float idleShare = 0;
  if (currentType == 'P' || currentType == 'B' || currentType == 'C' || currentType == 'F') {
    // [П1] begintime > 0: пока строка ещё не стартовала, паузу не копим -
    // иначе накопитель простоя может обогнать реально прошедшее время
    // (см. beer_stage_elapsed_ms ниже).
    if (beerManualPause && begintime > 0) {
      idleShare = 1.0f;
    } else if (currentType == 'B' && beerBoilReconfirm) {
      idleShare = 1.0f;
    } else if (currentType == 'P' && begintime > 0) {
      // [Пиво 02.09 A4] Простой считаем только по недогреву - перегрев сверху
      // таймер выдержки не останавливает.
      idleShare = 1.0f - hold_clock_weight(program[ProgramNum].Temp - temp, tempDelta);
    }
  }
  if (beerStageIdleSinceMs > 0) {
    beerStageIdleAccumMs += (unsigned long)((nowMs - beerStageIdleSinceMs) * beerStageIdleShare);
  }
  beerStageIdleSinceMs = idleShare > 0 ? nowMs : 0;
  beerStageIdleShare = idleShare;
}

/**
 * @brief [П1] Прошедшее активное время текущей строки P/B/C в миллисекундах:
 *        millis() минус момент старта строки минус накопленный простой.
 *        Каждое слагаемое приводится к float ОТДЕЛЬНО, до вычитания (как в
 *        logic.h::get_beer_status_text) - иначе, если накопленный простой
 *        (beerStageIdleAccumMs) больше прошедшего с begintime времени,
 *        беззнаковое вычитание unsigned long заворачивается в ~4.29e9 мс и
 *        любой порог по времени "проходит" мгновенно. Результат не может
 *        быть отрицательным.
 * @param nowMs Текущее значение millis()
 * @return Прошедшее активное время строки, мс (>= 0)
 */
inline float beer_stage_elapsed_ms(unsigned long nowMs) {
  // Беззнаковая разность переживает переворот millis() (~49.7 суток): строка 'F' длится сутками.
  float elapsed = (float)(uint32_t)(nowMs - begintime) - (float)beerStageIdleAccumMs;
  if (elapsed < 0) elapsed = 0;
  return elapsed;
}


/**
 * @brief Проверяет и управляет состоянием процесса затирания, включая нагрев, охлаждение, паузы и кипячение.
 *        Каденция 1 Гц через внутренний гейт по millis(). Раньше жила в
 *        check_alarm_beer(), вызываемой из SysTicker (ядро 0, alarm-путь);
 *        теперь это beer_stage_tick(), вызываемая из loop() (ядро 1) через
 *        dispatch_loop. Надзор за аварийными температурными лимитами вынесен в
 *        beer_check_cooling_limits() и остаётся в alarm-пути (mode_alarm_beer).
 */
void beer_stage_tick() {
  static unsigned long lastBeerTickMs = 0;
  const unsigned long nowMs = millis();
  if (nowMs - lastBeerTickMs < 1000) return;
  lastBeerTickMs = nowMs;

  // [Ревью 24.08, дефект 2] Зависший beer_finish() (PENDING) повторяем ДО гейтов
  // heater_safety_latched()/startval ниже - незавершённый останов по кнопке
  // "стоп" не должен зависеть от того, латчит ли в этот момент защёлка нагрева
  // или на какой строке программы застряли.
  if (beerFinishPending) {
    beer_finish();
    return;
  }

  if (heater_safety_latched()) return;
  if (startval <= SAMOVAR_STARTVAL_BEER_START) return;

  float temp = 0;
  float tempDelta = 0;
  const DSSensor* controlSensor = nullptr;
  const char* controlSensorName = "";
  if (!beer_control_sensor(program[ProgramNum].TempSensor, controlSensor, controlSensorName)) {
    beer_abort_config_error(TR(BEER_ERR_BAD_TEMP_SENSOR, "Ошибка программы: неверный датчик температуры в строке ") + String(ProgramNum + 1));
    return;
  }
  if (!sensor_valid(*controlSensor)) {
    process_sensor_failed(TR(BEER_MODE_NAME, "Пиво"), controlSensorName);
    return;
  }
  temp = controlSensor->avgTemp;
  tempDelta = hold_full_band(*controlSensor);
  ProgramType currentType = current_program_type();
  if (currentType == 'B' && (beerManualPause || (beerStageIdleSinceMs > 0 && beerStageIdleShare == 1.0f)) &&
      begintime > 0 && temp < MIN_BOILING_TEMP && !beerBoilReconfirm) {
    resetBoilingDetector();
    beerBoilReconfirm = true;
  }
  beer_update_stage_idle(currentType, temp, tempDelta, nowMs);
  const bool holdClockFrozen = currentType == 'P' && begintime > 0 &&
      sensor_valid(*controlSensor) &&
      program[ProgramNum].Temp - temp >= HOLD_CLOCK_STOP_DEFICIT;
  if (holdClockFrozen && !beerHoldClockFrozen) {
    runtime_pair_begin(UI_WAIT_BEER_HOLD_CLOCK_FREEZE,
                       TR(BEER_HOLD_PAUSE_BELOW_TARGET, "Пауза выдержки: температура ниже цели"), WARNING_MSG);
  } else if (!holdClockFrozen && beerHoldClockFrozen) {
    runtime_pair_end(UI_WAIT_BEER_HOLD_CLOCK_FREEZE, RUNTIME_PAIR_RESUMED,
                     TR(BEER_HOLD_RESUMED, "Выдержка продолжена"), NOTIFY_MSG);
  }
  beerHoldClockFrozen = holdClockFrozen;

  // [П12] Единая точка входа ручной паузы: гейтит ВСЕ варочные строки
  // (M/P/B/C/F/W) одним вызовом - выключает нагрев/клапан/насос/мешалку и не
  // даёт строке продвинуться дальше, пока пауза активна. Вызывается ПОСЛЕ
  // beer_update_stage_idle() (простой строки продолжает копиться), но ДО
  // разбора по типам строки ниже - локальные проверки beerManualPause в
  // ветках M/P/F/B стали недостижимы и убраны. 'L' (Lua) и 'A' (автотюнинг)
  // сюда намеренно не входят - см. отчёт по П12.
  if (beerManualPause && (currentType == 'M' || currentType == 'P' || currentType == 'B' ||
                           currentType == 'C' || currentType == 'F' || currentType == 'W')) {
    // [Дефект 2 code review] check_mixer_state() тоже не вызывается, пока
    // строка на этом гейте - её метки alarm_c_min/alarm_c_low_min (АБСОЛЮТНОЕ
    // millis(), без накопителя простоя типа beerStageIdleAccumMs) иначе сдвигаются
    // паузой. Запоминаем момент начала простоя один раз на весь непрерывный
    // простой (симметрично beerStageIdleSinceMs) - компенсация применяется при
    // выходе из паузы, см. beerMixerPauseSinceMs и check_mixer_state().
    if (beerMixerPauseSinceMs == 0) beerMixerPauseSinceMs = nowMs;
    if (!beer_pause_fermentation_outputs()) {
      beer_abort_config_error(TR(BEER_MANUAL_PAUSE_ACTUATOR_FAILED, "Ошибка ручной паузы: не удалось выключить исполнитель"));
    }
    return;
  }

  //Обрабатываем программу

  //Проверяем, что клапан воды охлаждения не открыт, когда не нужно
  if (currentType != 'C' && currentType != 'F' && currentType != 'L' &&
      currentType != 'W' && (valve_status || beer_cooling_pump_demanded()) && PowerOn) {
    if (beer_set_cooling_outputs(false) != ACTUATOR_COMMAND_APPLIED) return;
  }

  //Если тип программы неизвестен или пуст - безопасно выключаем нагрев
  if (currentType != 'L' && currentType != 'W' &&
      currentType != 'A' && currentType != 'M' &&
      currentType != 'P' && currentType != 'F' &&
      currentType != 'C' && currentType != 'B') {
    beer_abort_config_error(TR(BEER_ERR_UNKNOWN_STAGE_TYPE, "Ошибка программы: неизвестный тип этапа в строке ") + String(ProgramNum + 1));
    return;
  }

  // Lua-этап принимает управление только после подтверждённого periodic job.
  if (currentType == 'L') {
#ifdef USE_LUA
    if (static_cast<uint32_t>(millis() - begintime) >=
        static_cast<uint32_t>(program[ProgramNum].Time) * 1000UL) {
      beer_abort_config_error(TR(BEER_LUA_TIMEOUT, "Lua не завершила операцию до тайм-аута"));
      return;
    }
    if (beerLuaStage.phase == BEER_LUA_STAGE_EXIT_QUEUED) {
      if (beer_safe_lua_outputs() == ACTUATOR_COMMAND_FAILED) {
        beer_abort_config_error(TR(BEER_LUA_MIXER_OFF_ON_STOP, "Ошибка Lua: не удалось выключить мешалку при остановке job"));
        return;
      }
      if (!beer_lua_job_idle(beerLuaStage.ticket)) return;
      const uint8_t nextProgram = beerLuaStage.nextProgram;
      beer_reset_lua_stage();
      run_beer_program(nextProgram);
      return;
    }
    const LuaBeerJobResult result = beer_lua_job_result(beerLuaStage.ticket);
    // [Дефект 2] LOCK_BUSY - RUNTIME_STATE занят на короткий миг, не провал
    // job'а: опрашиваем результат снова на следующем тике, как QUEUED/RUNNING.
    if (result == LUA_BEER_JOB_LOCK_BUSY || result == LUA_BEER_JOB_QUEUED ||
        result == LUA_BEER_JOB_RUNNING) {
      if (beer_safe_lua_outputs() == ACTUATOR_COMMAND_FAILED) {
        beer_abort_config_error(TR(BEER_LUA_MIXER_OFF_BEFORE_CONFIRM, "Ошибка Lua: не удалось выключить мешалку перед подтверждением job"));
      }
      return;
    }
    if (result == LUA_BEER_JOB_SUCCEEDED) {
      beerLuaStage.phase = BEER_LUA_STAGE_RUNNING;
      runtime_pair_end(UI_WAIT_LUA_KNOWN, RUNTIME_PAIR_RESUMED,
                       TR(BEER_LUA_JOB_CONFIRMED, "Lua-задача подтверждена"), NOTIFY_MSG);
      return;
    }
    beer_abort_config_error(result == LUA_BEER_JOB_FAILED_INIT
        ? TR(BEER_LUA_JOB_NO_START_CONFIRM, "Ошибка Lua: job не подтвердил запуск")
        : TR(BEER_LUA_JOB_FAILED, "Ошибка Lua: job завершился с ошибкой"));
#else
    beer_abort_config_error(TR(BEER_ERR_L_NEEDS_USE_LUA, "Ошибка программы: тип L требует USE_LUA"));
#endif
    return;
  }

  //Если программа - ожидание - ждем, ничего не делаем
  if (currentType == 'W') {
    if (begintime == 0) {
      setHeaterPosition(false);
      if (beer_set_cooling_outputs(false) != ACTUATOR_COMMAND_APPLIED) return;
      begintime = millis();
      runtime_pair_begin(UI_WAIT_BEER_OPERATOR_WAIT,
                         TR(BEER_WAIT_OPERATOR, "Ожидание действия оператора"), NOTIFY_MSG);
    }
    check_mixer_state(); // Управление мешалкой и насосом по параметрам программы
    return;
  }

  //Если режим Автотюнинг
  if (currentType == 'A') {
    if (tuning) {
      set_heater_state(program[ProgramNum].Temp, temp);
    } else if (!queue_samovar_command(SAMOVAR_BEER_NEXT)) {
      // [P2 п.7] Очередь команд временно занята — не аварийный останов всего
      // процесса, а просто повтор на следующем такте (1 Гц).
      SendMsg(TR(BEER_AUTOTUNE_QUEUE_BUSY, "Очередь команд занята: завершение автотюнинга пива будет повторено"), WARNING_MSG);
    }
    return;
  }

  //Если режим Засыпь солода или Пауза
  if (currentType == 'M' || currentType == 'P') {
    // [П12] Ручная пауза обрабатывается единой точкой входа выше по функции.
    set_heater_state(program[ProgramNum].Temp, temp);
  }

  //Если режим Брага
  if (currentType == 'F') {
    // [П12] Ручная пауза обрабатывается единой точкой входа выше по функции.
    // Время строки 'F' (если задано) идёт со входа в строку; Time=0 - держим бесконечно.
    if (begintime == 0 && program[ProgramNum].Time > 0) begintime = millis();
    // Нагрев регулируем до цели, охлаждение включаем выше цели с допуском датчика.
    if (temp < program[ProgramNum].Temp) {
      if ((valve_status || beer_cooling_pump_demanded()) &&
          beer_set_cooling_outputs(false) != ACTUATOR_COMMAND_APPLIED) return;
      //Поддерживаем целевую температуру
      set_heater_state(program[ProgramNum].Temp, temp);
    } else if (temp > program[ProgramNum].Temp + tempDelta) {
      //Отключаем нагреватель
      setHeaterPosition(false);
      // [П14] Мягкий пуск насоса охлаждения (pumppwm.h::set_pump_pwm)
      // рассчитан на вызов КАЖДЫЙ тик, пока охлаждение должно быть активно -
      // раньше beer_set_cooling_outputs(true) звался один раз на входе в
      // этот диапазон температур, из-за чего скважность насоса застревала
      // на стартовом значении.
      if (beer_set_cooling_outputs(true) != ACTUATOR_COMMAND_APPLIED) return;
    } else {
      //Так как находимся в пределах температурной уставки, не нужно ни греть, ни охлаждать
      //Отключаем нагреватель
      setHeaterPosition(false);
      //Закрываем клапан воды, если температура в кубе чуть меньше температурной уставки, чтобы часто не щелкать клапаном
      if ((temp < program[ProgramNum].Temp + tempDelta - 0.1) && valve_status && PowerOn) {
        if (beer_set_cooling_outputs(false) != ACTUATOR_COMMAND_APPLIED) return;
      }
    }
  }

  if (currentType == 'M' && temp >= program[ProgramNum].Temp - tempDelta) {
    //Достигли температуры засыпи солода. Пишем об этом. Продолжаем поддерживать температуру. Переход с этой строки программы на следующую возможен только в ручном режиме
    if (startval == SAMOVAR_STARTVAL_BEER_HEATING) {
      set_buzzer(true);
      SendMsg((TR(BEER_MALT_TEMP_REACHED, "Достигнута температура засыпи солода!")), NOTIFY_MSG);
    }
    startval = SAMOVAR_STARTVAL_BEER_WAIT_MALT;
    runtime_pair_begin(UI_WAIT_BEER_MALT, TR(BEER_WAIT_MALT, "Ожидание засыпи солода"), NOTIFY_MSG);
  }

  if (currentType == 'P' && temp >= program[ProgramNum].Temp - tempDelta) {
    if (begintime == 0) {
      //Засекаем время для отсчета, сколько держать паузу
      begintime = millis();
      SendMsg(TR(BEER_TEMP_PAUSE_REACHED, "Достигнута температурная пауза ") + String(program[ProgramNum].Temp) + TR(BEER_DEG_WAITING, "°. Ждем ") + String(program[ProgramNum].Time) + TR(BEER_MINUTES_DOT, " минут."), NOTIFY_MSG);
    }
  }

  //Если программа - охлаждение - ждем, когда температура в кубе упадет ниже заданной, и управляем водой для охлаждения
  if (currentType == 'C') {
    if (begintime == 0) {
      setHeaterPosition(false);
      if (beer_set_cooling_outputs(true) != ACTUATOR_COMMAND_APPLIED) return;
      begintime = millis();
    } else if (temp > program[ProgramNum].Temp) {
      // [П14] Мягкий пуск насоса охлаждения (pumppwm.h::set_pump_pwm)
      // рассчитан на вызов КАЖДЫЙ тик, пока охлаждение ещё нужно - раньше
      // beer_set_cooling_outputs(true) звался один раз на входе в строку, из-за
      // чего скважность насоса застревала на стартовом значении. Гейт по
      // temp > program[].Temp, чтобы не включать охлаждение повторно на том
      // же тике, где ниже температура уже упала и мы его выключаем.
      if (beer_set_cooling_outputs(true) != ACTUATOR_COMMAND_APPLIED) return;
    }
    if (temp <= program[ProgramNum].Temp) {
      //Если температура упала
      if (beer_set_cooling_outputs(false) != ACTUATOR_COMMAND_APPLIED) return;
      //запускаем следующую программу
      run_beer_program(ProgramNum + 1);
      return;
    } else if (beer_stage_elapsed_ms(millis()) >= BEER_COOL_TIMEOUT_MS) {
      // [П13] Таймаут остывания: датчик куба может врать, охлаждающая вода
      // может быть перекрыта или недостаточна, либо program[].Temp недостижим
      // при текущих условиях. else-ветка от достижения цели (как в 'B') -
      // если температура упала до цели ровно на тике истечения таймаута,
      // это успех, а не авария.
      beer_abort_config_error(TR(BEER_COOL_TIMEOUT_24H, "Не удалось охладить куб до целевой температуры за 24 часа. Проверьте датчик куба, подачу охлаждающей воды и клапан охлаждения."));
      return;
    }
  }

  //Если программа - кипячение
  if (currentType == 'B') {
    //Если предыдущая программа была программой кипячения и кипение уже зафиксировано детектором - просто продолжаем кипятить.
    // [Пиво 02.09 A5] Без подтверждённого кипения - обычное ожидание ниже, а не тихое "продолжаем".
    if (begintime == 0 && ProgramNum > 0 && program_type_at(ProgramNum - 1) == 'B' && boilingDetector.isBoiling) begintime = millis();

    if (begintime == 0 || beerBoilReconfirm) {
      //Определяем начало кипения
      if (isBoilingStarted(temp)) {
        if (beerBoilReconfirm) {
          beerBoilReconfirm = false;
          beer_update_stage_idle(currentType, temp, tempDelta, nowMs);
        } else {
          msgfl = true;
          begintime = millis();
          SendMsg((TR(BEER_BOIL_STARTED, "Начался режим кипячения")), NOTIFY_MSG);
        }
        beerBoilActiveAccumMs = 0;
      } else {
        // [П13] Таймаут разгона до кипения: тик сюда попадает, только если
        // строка не на ручной паузе (см. единую точку входа выше), поэтому
        // накопитель растёт исключительно активное время. Не удалось
        // зафиксировать начало кипения за BEER_BOIL_TIMEOUT_MS - вероятно,
        // датчик куба врёт, объём жидкости мал, не закрыта крышка, либо
        // порог кипения (MIN_BOILING_TEMP) недостижим из-за низкого давления.
        beerBoilActiveAccumMs += 1000;
        if (beerBoilActiveAccumMs >= BEER_BOIL_TIMEOUT_MS) {
          beer_abort_config_error(TR(BEER_BOIL_NOT_DETECTED_120, "Не удалось зафиксировать начало кипения за 120 минут. Проверьте датчик куба, объём жидкости, крышку и достижимость порога кипения (низкое давление)."));
          return;
        }
      }
    }

    //Греем до температуры кипения, исходя из того, что датчик в кубе врет не сильно
    if (begintime == 0 || beerBoilReconfirm) {
      // [П12] Ручная пауза обрабатывается единой точкой входа выше по функции.
      set_heater_state(BOILING_TEMP + 5, temp);
      if (beerBoilReconfirm) {
        check_mixer_state();
        return;
      }
    } else {
      //Иначе поддерживаем температуру
      set_heater_state_flag(true);
#ifdef SAMOVAR_USE_POWER
      //Устанавливаем заданное напряжение
      set_current_power(SamSetup.BVolt);
#else
      // [P2 п.10] Скважность реле по SamSetup.BVolt (0-100%), а не постоянное
      // 100% включение - симметрично SAMOVAR_USE_POWER-ветке выше (set_current_power(SamSetup.BVolt)).
      set_current_power_mode_value(POWER_WORK_MODE);
      set_heater(constrain(SamSetup.BVolt, 0.0f, 100.0f) / 100.0);
#endif
      if (SamSetup.UseST) {
        acceleration_heater = heater_enable_outputs(SAFETY_HEATER_OUTPUT_BOOST);
      } else {
        heater_boost_output_off();
        acceleration_heater = false;
      }
    }

    //Проверяем, что еще нужно держать паузу. За 30 секунд до окончания шлем сообщение
    // [П68] Условие на тип следующей строки снято: flame-out (внесение хмеля
    // на выключение варки, без второй строки 'B' после текущей) - штатный
    // приём, а не ошибка программы. От повторного срабатывания защищает
    // флаг msgfl (взводится при входе в строку, гасится ниже).
    if (begintime > 0 && msgfl && (beer_stage_elapsed_ms(millis()) / 1000 / 60 + 0.5 >= program[ProgramNum].Time)) {
      set_buzzer(true);
      msgfl = false;
      // Метка @H1: журнал сайта отмечает внесение хмеля по ней, а не по тексту (PIN_SPEC.md §6).
      SendMsg(String("@H1|") + TR(BEER_ADD_HOPS, "Засыпьте хмель!"), NOTIFY_MSG);
#ifdef __SAMOVAR_DEBUG
      Serial.println(TR(BEER_ADD_HOPS, "Засыпьте хмель!"));
#endif
      HopStepperStep();
    }
  }

  //Проверяем, что еще нужно держать паузу
  if (begintime > 0 && (currentType == 'B' || currentType == 'P' || currentType == 'F') && (beer_stage_elapsed_ms(millis()) / 60000.0f >= program[ProgramNum].Time)) {
    //Запускаем следующую программу
    run_beer_program(ProgramNum + 1);
    return;
  }
  
  //Обрабатываем мешалку и насос
  check_mixer_state();

  vTaskDelay(10 / portTICK_PERIOD_MS);
}

/**
 * @brief Направление мешалки по номеру фазы: отрицательные обороты меняют
 * направление после каждой паузы, положительные задают прямое вращение.
 * Общая формула для старта нового цикла и для возобновления после ручной паузы.
 */
inline bool beer_mixer_reverse_dir(int stepCount) {
  return stepCount % 2 == 0 && program[ProgramNum].Speed < 0;
}

/**
 * @brief Управляет состоянием мешалки и насоса в зависимости от этапа программы и времени.
 */
void check_mixer_state() {
  if (heater_safety_latched()) return;
  if (!PowerOn || startval == SAMOVAR_STARTVAL_IDLE) return;
  // Оператор вернул привод программе: цикл начинаем заново, чтобы он запустился сразу,
  // а не ждал следующей фазы (при постоянной работе следующей фазы нет вовсе).
  if ((BitIsSet(program[ProgramNum].capacity_num, 0) &&
       program[ProgramNum].Speed != 0 && i2cStepperMixerManualHold) ||
      (BitIsSet(program[ProgramNum].capacity_num, 1) &&
       program[ProgramNum].Param > 0 && i2cStepperPumpManualHold)) {
    beerMixerWasHeld = true;
  } else if (beerMixerWasHeld) {
    beerMixerWasHeld = false;
    alarm_c_low_min = 0;
    alarm_c_min = 0;
    mixer_status = false;
    beerScheduledDeviceRunning = false;
  }
  // [Дефект 2 code review] alarm_c_min/alarm_c_low_min - АБСОЛЮТНЫЕ метки
  // millis(); вызов этой функции целиком пропускается, пока строка на ручной
  // паузе (см. гейт в beer_stage_tick()), поэтому при выходе из паузы обе
  // метки нужно сдвинуть на длительность простоя - иначе расписание мешалки
  // "плывёт": короткая пауза недокручивает фазу цикла, длинная - обе метки
  // оказываются в прошлом, и цикл считается завершённым и тут же
  // перезапускается с нуля, теряя часть выдержки.
  if (beerMixerPauseSinceMs > 0) {
    const unsigned long mixerIdleMs = millis() - beerMixerPauseSinceMs;
    if (alarm_c_low_min > 0) alarm_c_low_min += mixerIdleMs;
    if (alarm_c_min > 0) alarm_c_min += mixerIdleMs;
    beerMixerPauseSinceMs = 0;
    // [Пиво 02.09 A6] Пауза попала на фазу вращения (после сдвига меток фаза ещё
    // впереди) - включаем мешалку заново на остаток фазы, а не ждём следующего цикла.
    if ((int32_t)(alarm_c_low_min - millis()) > 0 && !beerScheduledDeviceRunning) {  // [C-13] overflow-safe
      if (set_mixer_state(true, beer_mixer_reverse_dir(currentstepcnt)) == ACTUATOR_COMMAND_FAILED) return;
    }
  }
  if (program[ProgramNum].capacity_num > 0) {
    //обрабатываем время включения и управляем мешалкой и насосом

    if (alarm_c_min > 0 && (int32_t)(millis() - alarm_c_min) >= 0) {  // [C-13] overflow-safe
      //завершили паузу мешалки
      alarm_c_min = 0;
      alarm_c_low_min = 0;
      if (set_mixer_state(false, false) == ACTUATOR_COMMAND_FAILED) {
        alarm_c_min = millis() + 1000;
        return;
      }
    }

    if ((alarm_c_low_min > 0) && ((int32_t)(millis() - alarm_c_low_min) >= 0)) {  // [C-13] overflow-safe
      //выключаем мешалку, если alarm_c_min > millis()
      alarm_c_low_min = 0;
      if (alarm_c_min > 0)
        if (set_mixer_state(false, false) == ACTUATOR_COMMAND_FAILED) {
          alarm_c_low_min = millis() + 1000;
          return;
        }
    }

#ifdef USE_WATER_PUMP
    if (beerScheduledDeviceRunning && BitIsSet(program[ProgramNum].capacity_num, 1) &&
        pump_started && wp_count <= 10 && pump_requested_duty > 0 &&
        water_pump_speed != pump_requested_duty) {
      set_pump_pwm(pump_requested_duty);
    }
#endif

    // Время 0 и пауза 0 = постоянное вращение: запускаем один раз. Без этой проверки цикл
    // нулевой длины перезапускал мешалку на каждом проходе loop().
    const bool beerMixerContinuous = program[ProgramNum].Volume == 0 && program[ProgramNum].Power == 0;
    // currentstepcnt > 0 = в этой строке уже запускали (на новой строке счётчик сброшен).
    if (alarm_c_low_min == 0 && alarm_c_min == 0 &&
        !(beerMixerContinuous && currentstepcnt > 0 && beerScheduledDeviceRunning)) {
      //включаем мешалку
      alarm_c_low_min = millis() + program[ProgramNum].Volume * 1000;
      if (program[ProgramNum].Power > 0) alarm_c_min = alarm_c_low_min + program[ProgramNum].Power * 1000;
      const int candidateStepCount = currentstepcnt + 1;
      // [Пиво 02.09 A2] Speed>0 - постоянный реверс (см. beer_mixer_reverse_dir).
      if (set_mixer_state(true, beer_mixer_reverse_dir(candidateStepCount)) == ACTUATOR_COMMAND_FAILED) {
        alarm_c_low_min = 0;
        alarm_c_min = 0;
        return;
      }
      currentstepcnt = candidateStepCount;
    }

  } else {
    if (beerScheduledDeviceRunning) {
      //если мешалка или насос работают, их нужно выключить, так как в этой строке программы они не нужны
      set_mixer_state(false, false);
    }
  }
}

/**
 * @brief Включает или выключает мешалку и насос, а также управляет направлением вращения.
 * @param state true — включить, false — выключить
 * @param dir true — реверс, false — прямое вращение
 */
ActuatorCommandResult set_mixer_state(bool state, bool dir) {
  if (state) {
    bool mixerRelayEnabled = false;
    bool mixerStepperStarted = false;
    bool i2cPumpStarted = false;
    //включаем мешалку
    if (BitIsSet(program[ProgramNum].capacity_num, 0)) {
      if (program[ProgramNum].Speed != 0) {
        if (!i2cStepperMixerManualHold && !i2c_stepper_mixer_present()) {
          return ACTUATOR_COMMAND_FAILED;
        }
      }
      digitalWrite(RELE_CHANNEL2, SamSetup.rele2);
      mixerRelayEnabled = true;
      //включаем I2CStepper шаговик только при ненулевых оборотах
      if (program[ProgramNum].Speed != 0 && !i2cStepperMixerManualHold) {
	        int tm = abs(program[ProgramNum].Volume);
	        // Время 0 и пауза 0 = постоянное вращение (Nano крутит, пока не остановят).
	        if (tm == 0 && program[ProgramNum].Power > 0) tm = 10;
        if (!set_stepper_by_time(static_cast<uint16_t>(fabsf(program[ProgramNum].Speed)),
                                 dir, tm)) {
          digitalWrite(RELE_CHANNEL2, !SamSetup.rele2);
          return ACTUATOR_COMMAND_FAILED;
        }
        mixerStepperStarted = true;
      }
    }
    const bool externalPump = program[ProgramNum].Param > 0;
    if (BitIsSet(program[ProgramNum].capacity_num, 1) &&
        (!externalPump || !i2cStepperPumpManualHold)) {
      if (externalPump) {
        if (!start_second_i2c_pump(program[ProgramNum].Param / 1000.0f, 0)) {
          if (mixerStepperStarted) set_stepper_by_time(0, 0, 0);
          if (mixerRelayEnabled) digitalWrite(RELE_CHANNEL2, !SamSetup.rele2);
          return ACTUATOR_COMMAND_FAILED;
        }
        i2cPumpStarted = true;
      }
#ifdef USE_WATER_PUMP
      //включаем SSD реле
      if (set_pump_pwm(1023) != ACTUATOR_COMMAND_APPLIED) {
	        bool rollbackFailed = mixerStepperStarted && !set_stepper_by_time(0, 0, 0);
	        if (i2cPumpStarted && !stop_second_i2c_pump()) rollbackFailed = true;
	        if (mixerRelayEnabled) digitalWrite(RELE_CHANNEL2, !SamSetup.rele2);
	        if (rollbackFailed) {
          request_emergency_stop(TR(BEER_ESTOP_MIXER_RESTORE, "Аварийное отключение! Не удалось вернуть состояние мешалки"));
        }
	        return ACTUATOR_COMMAND_FAILED;
      }
	      //включаем I2CStepper реле 1
	      if (!externalPump && (i2c_stepper_mixer_present() || i2c_stepper_pump_present())) {
	        if (!set_mixer_pump_target(1)) {
          bool rollbackFailed = set_pump_pwm(0) != ACTUATOR_COMMAND_APPLIED;
          if (mixerStepperStarted && !set_stepper_by_time(0, 0, 0)) rollbackFailed = true;
          if (i2cPumpStarted && !stop_second_i2c_pump()) rollbackFailed = true;
          if (mixerRelayEnabled) digitalWrite(RELE_CHANNEL2, !SamSetup.rele2);
	          if (rollbackFailed) {
            request_emergency_stop(TR(BEER_ESTOP_MIXER_RESTORE, "Аварийное отключение! Не удалось вернуть состояние мешалки"));
          }
          return ACTUATOR_COMMAND_FAILED;
        }
        beerMixerPumpRelayOn = true;
	      }
#else
      if (!externalPump && !set_mixer_pump_target(1)) {
        bool rollbackFailed = false;
        if (mixerStepperStarted) {
          rollbackFailed = !set_stepper_by_time(0, 0, 0);
        }
        if (i2cPumpStarted && !stop_second_i2c_pump()) rollbackFailed = true;
        if (mixerRelayEnabled) digitalWrite(RELE_CHANNEL2, !SamSetup.rele2);
        if (rollbackFailed) {
          request_emergency_stop(TR(BEER_ESTOP_MIXER_RESTORE, "Аварийное отключение! Не удалось вернуть состояние мешалки"));
        }
        return ACTUATOR_COMMAND_FAILED;
      }
      if (!externalPump) beerMixerPumpRelayOn = true;
#endif
      beerI2cPumpStarted = i2cPumpStarted;
    }
  } else {
    bool stopFailed = false;
    //выключаем реле 2
    digitalWrite(RELE_CHANNEL2, !SamSetup.rele2);
#ifdef USE_WATER_PUMP
    //выключаем SSD реле, но не глушим активное охлаждение 'C'/'F' плановым
    //выключением насоса по расписанию мешалки [P2 п.1]
    if (!beerCoolingPumpActive &&
        set_pump_pwm(0) != ACTUATOR_COMMAND_APPLIED) stopFailed = true;
#endif
	    //выключаем I2CStepper шаговик
	    if (i2c_stepper_mixer_present() && !i2cStepperMixerManualHold) {
	      if (!set_stepper_by_time(0, 0, 0)) stopFailed = true;
	    }
	    //выключаем I2CStepper реле 1, если его включала программа
	    if (beerMixerPumpRelayOn && (i2c_stepper_mixer_present() || i2c_stepper_pump_present())) {
	      if (!set_mixer_pump_target(0)) stopFailed = true;
	      else beerMixerPumpRelayOn = false;
	    }
      if (beerI2cPumpStarted && !stop_second_i2c_pump()) stopFailed = true;
      else beerI2cPumpStarted = false;
    if (stopFailed) return ACTUATOR_COMMAND_FAILED;
  }
  mixer_status = state && BitIsSet(program[ProgramNum].capacity_num, 0);
  beerScheduledDeviceRunning = state;
  return ACTUATOR_COMMAND_APPLIED;
}

#ifdef SAMOVAR_USE_POWER
inline bool beer_uses_heat_thresholds() {
  const ProgramType row = current_program_type();
  return Samovar_Mode == SAMOVAR_BEER_MODE && (row == 'M' || row == 'P' || row == 'F');
}

inline float beer_heating_limit(bool fullHeat = true) {
  return fullHeat && acceleration_heater ? SamSetup.BVolt : fminf(SamSetup.BVolt, SamSetup.StbVoltage);
}
#endif

/**
 * @brief Управляет состоянием нагревателя по ПИД-регулятору и логике разгона.
 * @param setpoint Целевая температура
 * @param temp Текущая температура
 * @param boostTarget Конечная температура для отсечки разгонного ТЭНа
 */
void set_heater_state(float setpoint, float temp, float boostTarget) {
#if USE_ADAPTIVE_PID
  if (tuning) {
#ifdef SAMOVAR_USE_POWER
    if (acceleration_heater) {
      heater_boost_output_off();
      acceleration_heater = false;
    }
#endif
    heaterPID.SetMode(AUTOMATIC);
    Setpoint = setpoint;
    Input = temp;
    if (aTune && aTune->Runtime()) FinishAutoTune();
    const double dutyCycle = constrain(Output / 100.0, 0.0, 1.0);
#ifdef SAMOVAR_USE_POWER
    set_heater_regulator(dutyCycle);
#else
    set_heater(dutyCycle);
#endif
    return;
  }

  const uint32_t nowMs = millis();
  if (!isfinite(boostTarget)) boostTarget = setpoint;
#ifdef SAMOVAR_USE_POWER
  const bool useThresholds = beer_uses_heat_thresholds();
  const float deficit = setpoint - temp;
  // После охлаждения или перерыва в нагреве строки F снова разрешаем разгон.
  // Окончательное решение по температуре и прогнозу принимает adaptive_heater_step.
  if (useThresholds && deficit > ACCELERATION_HEATER_DELTA &&
      (temp <= adaptiveHeaterState.lastTemp || nowMs - adaptiveHeaterState.lastSampleMs > 5000U)) {
    adaptiveHeaterState.boostAllowed = true;
  }
  adaptiveHeaterState.lastCommandApplied =
      adaptiveHeaterPowerGeneration != 0
          ? current_power_command_status(adaptiveHeaterPowerGeneration) == ACTUATOR_COMMAND_APPLIED
          : current_power_mode_is(POWER_SLEEP_MODE);
#endif
  const AdaptiveHeaterResult adaptiveResult = adaptive_heater_step(
      adaptiveHeaterState, setpoint, boostTarget, temp,
      ACCELERATION_HEATER_DELTA, nowMs);
  if (adaptiveHeaterState.horizonLearned) {
    adaptiveHeaterState.horizonLearned = false;
    persist_heater_horizon(adaptiveHeaterState.predictionHorizonSeconds);
  }
#ifdef SAMOVAR_USE_POWER
  const bool fullHeat = deficit > HEAT_DELTA;
  if (adaptiveResult.boost) {
    if (!acceleration_heater) {
      acceleration_heater = heater_enable_outputs(SAFETY_HEATER_OUTPUT_BOOST);
    }
  } else if (acceleration_heater) {
    heater_boost_output_off();
    acceleration_heater = false;
  }
  uint64_t generation = 0;
  const bool requestFullPower = useThresholds && fullHeat && acceleration_heater &&
      setpoint - adaptiveHeaterState.predictedTemp > HEAT_DELTA;
  const float duty = requestFullPower ? 1.0f : adaptiveResult.duty;
  set_heater_regulator(duty, beer_heating_limit(!useThresholds || fullHeat), &generation);
  if (useThresholds) {
    adaptiveHeaterState.boostActive = acceleration_heater;
    adaptiveHeaterState.lastOutput = duty;
  }
  adaptiveHeaterPowerGeneration = generation;
#else
  if (adaptiveResult.boost) {
    set_heater_state_flag(true);
    const bool modeApplied = set_current_power_mode_value(POWER_WORK_MODE);
    adaptiveHeaterState.lastCommandApplied = modeApplied &&
        heater_enable_outputs(SAFETY_HEATER_OUTPUT_MAIN | SAFETY_HEATER_OUTPUT_BOOST);
    // Разгон без регулятора - полная мощность: замер выбега отсчитывает сброс от неё.
    adaptiveHeaterState.lastOutput = 1.0f;
  } else {
    set_heater(adaptiveResult.duty);
    adaptiveHeaterState.lastCommandApplied = true;
  }
#endif
#else
  (void)boostTarget;
#ifdef SAMOVAR_USE_POWER
  //Если дельта большая и не тюнинг, включаем разгонный тэн, иначе выключаем
  if (setpoint - temp > ACCELERATION_HEATER_DELTA && !tuning) {
    if (!acceleration_heater) {
      acceleration_heater = heater_enable_outputs(SAFETY_HEATER_OUTPUT_BOOST);
    }
  } else {
    if (acceleration_heater) {
      heater_boost_output_off();
      acceleration_heater = false;
	        }
	      }
#endif

  if (setpoint - temp > HEAT_DELTA && !tuning) {
    set_heater_state_flag(true);
#ifdef SAMOVAR_USE_POWER
    vTaskDelay(5 / portTICK_PERIOD_MS);
    set_current_power(beer_heating_limit());
#else
    set_current_power_mode_value(POWER_WORK_MODE);
    heater_enable_outputs(SAFETY_HEATER_OUTPUT_MAIN | SAFETY_HEATER_OUTPUT_BOOST);
#endif
  } else {
    heaterPID.SetMode(AUTOMATIC);
    Setpoint = setpoint;
    Input = temp;

    if (tuning)  // run the auto-tuner
    {
      if (aTune && aTune->Runtime())  // returns 'true' when done
      {
        FinishAutoTune();
      }
    } else  // Execute control algorithm
    {
      heaterPID.Compute();
    }
    double dutyCycle = constrain(Output / 100.0, 0.0, 1.0);
#ifdef SAMOVAR_USE_POWER
    set_heater_regulator(dutyCycle);
#else
    set_heater(dutyCycle);
#endif
  }
#endif
}

#ifdef SAMOVAR_USE_POWER
/**
 * @brief Управляет UART-регулятором по доле мощности PID без медленного on/off ШИМ.
 * @param dutyCycle Доля мощности (0.0 - 1.0)
 * @param maximumTarget Максимальная уставка регулятора для доли 1.0
 * @param generation Номер запроса для последующей проверки выполнения
 * @return Результат постановки или выполнения команды регулятора
 */
inline ActuatorCommandResult set_heater_regulator(
    double dutyCycle, float maximumTarget, uint64_t* generation) {
  dutyCycle = constrain(dutyCycle, 0.0, 1.0);
  if (dutyCycle <= 0.0 || maximumTarget <= 0) {
    // На M/P/F разгон управляется своим порогом, даже когда основной ТЭН уже выключен.
    if (acceleration_heater && beer_uses_heat_thresholds()) {
      set_heater_state_flag(false);
      return set_current_power(0, generation);
    }
    if (generation != nullptr) *generation = 0;
    setHeaterPosition(false);
    return ACTUATOR_COMMAND_APPLIED;
  }

#ifdef SAMOVAR_USE_SEM_AVR
  float regulatorTarget = maximumTarget * dutyCycle;
#else
  // PID задает долю мощности; для регулятора напряжения P ~= V^2 / R.
  float regulatorTarget = maximumTarget * sqrtf((float)dutyCycle);
#endif

  set_heater_state_flag(true);
  const ActuatorCommandResult result = set_current_power(regulatorTarget, generation);
  if (current_power_mode_is(POWER_SLEEP_MODE)) {
    set_heater_state_flag(false);
    return result;
  }
  check_power_error();
  return result;
}
#endif

/**
 * @brief Устанавливает скважность ШИМ для нагревателя.
 * @param dutyCycle Скважность (0.0 - 1.0)
 */
void set_heater(double dutyCycle) {
  static uint32_t oldTime = 0;
  static uint32_t periodTime = 0;

  uint32_t newTime = millis();
  uint32_t offTime = periodInSeconds * 1000 * (dutyCycle);

  if (newTime < oldTime) {
    periodTime += (UINT32_MAX - oldTime + newTime);
  } else {
    periodTime += (newTime - oldTime);
  }
  oldTime = newTime;

  if (periodTime < offTime) {
    if (dutyCycle > 0.0) setHeaterPosition(true);
  } else if (periodTime >= periodInSeconds * 1000) {
    periodTime = 0;
    if (dutyCycle > 0.0) setHeaterPosition(true);
  } else {
    setHeaterPosition(false);
  }
}

// Единственная точка записи heater_state. Актуацией не занимается: реле/регулятором
// управляют вызывающие (setHeaterPosition/set_heater_regulator/прямой set_current_power)
// по разным путям (StbVoltage/BVolt/скважность ПИД).
void set_heater_state_flag(bool state) {
  heater_state = state;
}

/**
 * @brief Включает или выключает нагреватель (реле).
 * @param state true — включить, false — выключить
 */
void setHeaterPosition(bool state) {
  set_heater_state_flag(state);

  if (state) {
#ifdef SAMOVAR_USE_POWER
    //Устанавливаем заданное напряжение
    set_current_power(SamSetup.StbVoltage);

    check_power_error();
#else
    set_current_power_mode_value(POWER_WORK_MODE);
    heater_boost_output_off();
    heater_enable_outputs(SAFETY_HEATER_OUTPUT_MAIN);
    vTaskDelay(50 / portTICK_PERIOD_MS);
#endif
  } else {
    heater_boost_output_off();
    acceleration_heater = false;
#ifdef SAMOVAR_USE_POWER
    if (!current_power_mode_is(POWER_SLEEP_MODE)) {
      set_power_mode(POWER_SLEEP_MODE);
    }
#else
    set_current_power_mode_value(POWER_WORK_MODE);
    portENTER_CRITICAL(&emergencyStopMux);
    heater_main_output_off_locked();
    portEXIT_CRITICAL(&emergencyStopMux);
#endif
  }
}

/**
 * @brief Возвращает строковое описание текущей программы затирания.
 * @return Строка с описанием программы
 */
String get_beer_program() {
  return program_serialize_rows(0, PROGRAM_END, program_append_beer_row);
}

/**
 * @brief Запускает автотюнинг ПИД-регулятора.
 */
void StartAutoTune() {
  // Выделение памяти - первым действием: если её не хватит, ни ATuneModeRemember,
  // ни Output, ни режим PID не должны успеть измениться - программа пива штатно
  // пойдёт дальше (currentType == 'A' && !tuning ведёт к SAMOVAR_BEER_NEXT).
  if (aTune != nullptr) {
    delete aTune;  // повторный старт без FinishAutoTune - не течём памятью
  }
  aTune = new (std::nothrow) PID_ATune(&Input, &Output);
  if (aTune == nullptr) {
    SendMsg(TR(BEER_PID_AUTOTUNE_NO_MEM, "Автонастройка ПИД не запущена: не хватает памяти"), WARNING_MSG);
    return;
  }

  // REmember the mode we were in
  ATuneModeRemember = heaterPID.GetMode();

  Output = 50;

  aTune->SetControlType(1);

  // set up the auto-tune parameters
  aTune->SetNoiseBand(aTuneNoise);
  aTune->SetOutputStep(aTuneStep);
  aTune->SetLookbackSec((int)aTuneLookBack);
  tuning = true;
}

/**
 * @brief Завершает автотюнинг ПИД-регулятора, применяет параметры и сохраняет профиль.
 */
void FinishAutoTune() {
  if (aTune == nullptr) {
    tuning = false;
    return;
  }
  aTune->Cancel();
  tuning = false;

  SetupEEPROM profileCandidate{};
  profileCandidate = SamSetup;
  profileCandidate.Kp = aTune->GetKp();
  profileCandidate.Ki = aTune->GetKi();
  profileCandidate.Kd = aTune->GetKd();

  const PersistResult persistResult = save_profile_nvs(profileCandidate);
  if (persistResult == PERSIST_OK) {
    // [T29] см. configMux в Samovar.ino - без спинлока async_tcp мог бы
    // прочитать SamSetup наполовину скопированной.
    portENTER_CRITICAL(&configMux);
    SamSetup = profileCandidate;
    portEXIT_CRITICAL(&configMux);
    WriteConsoleLog("Kp = " + (String)SamSetup.Kp);
    WriteConsoleLog("Ki = " + (String)SamSetup.Ki);
    WriteConsoleLog("Kd = " + (String)SamSetup.Kd);
  } else {
    String message = TR(BEER_PID_AUTOTUNE_NOT_SAVED, "PID autotune не сохранён: ");
    message += persist_result_code(persistResult);
    SendMsg(message, ALARM_MSG);
  }

  heaterPID.SetTunings(SamSetup.Kp, SamSetup.Ki, SamSetup.Kd);
  heaterPID.SetOutputLimits(0, 100);
  heaterPID.SetSampleTime(1000);
  set_heater_state(0, 50);
  heaterPID.SetMode(ATuneModeRemember);
  delete aTune;
  aTune = nullptr;
}

/**
 * @brief Включает или выключает мешалку (обертка для set_mixer_state).
 * @param On true — включить, false — выключить
 */
ActuatorCommandResult set_mixer(bool On) {
  return set_mixer_state(On, false);
}

/**
 * @brief Совершает шаг шаговым двигателем для засыпи хмеля.
 */
void HopStepperStep() {
  stopService();
  stepper_safe_stop();
  stepper_safe_set_max_speed(200); //скорость движения шагового двигателя
  //stepper.setSpeed(200);    //скорость движения шагового двигателя, должна быть равна предыдущей
  TargetStepps = 360 / 1.8 * 16 / 20;  //16 - множитель на драйвере двигателя. 20 - количество отверстий по целому кругу (если бы они занимали всю окружность)
  stepper_safe_set_current(0);
  stepper_safe_set_target(TargetStepps);
  stepper.enable();
  startService();
}
