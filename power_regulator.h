#pragma once

#include <Arduino.h>
#include "driver/uart.h"
#include "hal/uart_ll.h"
#include "Samovar.h"
#include "samovar_api.h"
#include "power_regulator_numeric_input.h"
#include "runtime_helpers.h"
#include "safety_transition.h"

struct PowerTransitionState {
  SafetyTransition transition;
  bool enqueueResetCommand;
  bool pendingPowerValueSet;
  float pendingPowerValue;
  uint64_t pendingPowerGeneration;
  uint64_t pendingPowerRegulatorGeneration;
  uint64_t regulatorGeneration;
};

static PowerTransitionState powerTransition = {
  {SAFETY_TRANSITION_IDLE, 0},
  false,
  false,
  0,
  0,
  0,
  0,
};

static SafetyHeaterBarrierState heaterSafetyState = {false, false, false, 0};
static SafetyRegulatorRequestState regulatorRequestState = {};

// Источник последней принятой уставки. Ответы регулятора его не меняют.
static UiControlSource uiHeaterControlSource = UI_CONTROL_SOURCE_UNKNOWN;

#ifdef SAMOVAR_USE_SEM_AVR
static constexpr uint32_t POWER_REGULATOR_REQUEST_TIMEOUT_MS = 10000;
#else
static constexpr uint32_t POWER_REGULATOR_REQUEST_TIMEOUT_MS = 5000;
#endif
static constexpr TickType_t POWER_UART_TX_READY_TIMEOUT = pdMS_TO_TICKS(50);
static constexpr size_t POWER_UART_COMMAND_MAX = 32;

// Порог перехода WORK↔SLEEP: заданная мощность/напряжение ниже него → SLEEP.
// SEM_AVR оперирует ваттами (100), KVIC/RMVK — вольтами (40).
#ifdef SAMOVAR_USE_SEM_AVR
static constexpr float POWER_WORK_MODE_THRESHOLD = 100.0f;
#else
static constexpr float POWER_WORK_MODE_THRESHOLD = 40.0f;
#endif

// Единая точка правды для порога WORK↔SLEEP - см. forward-декларацию в
// samovar_api.h (нужна раньше по тексту .ino-конкатенации).
inline float power_work_mode_threshold() { return POWER_WORK_MODE_THRESHOLD; }

#ifdef SAMOVAR_USE_POWER
static bool powerWorkerReady = false;
#endif
// Реле 1 (питание регулятора/контактора) сейчас включено. Пишется только вместе с
// digitalWrite(RELE_CHANNEL1) под emergencyStopMux. По нему решается, есть ли смысл
// проверять исход команды регулятору: обесточенный прибор молчит штатно.
static bool heaterMainRelayOn = false;

#if defined(SAMOVAR_USE_POWER) && !defined(SAMOVAR_USE_RMVK)
static uint32_t kvicStartedMs = 0;
static uint32_t kvicLastValidMs = 0;
static uint8_t kvicErrors = 0;
#endif

inline void notify_power_worker() {
#ifdef SAMOVAR_USE_POWER
  if (PowerStatusTask != nullptr) xTaskNotifyGive(PowerStatusTask);
#endif
}

inline bool power_transition_phase_is_off(SafetyTransitionPhase phase) {
  return phase == POWER_TRANSITION_OFF_REGULATOR_WAIT ||
         phase == POWER_TRANSITION_OFF_RESET_WAIT;
}

inline bool power_transition_start_pending_locked() {
  return powerTransition.transition.phase == POWER_TRANSITION_ON_SEM_WAIT ||
         powerTransition.transition.phase == POWER_TRANSITION_ON_REGULATOR_WAIT;
}

inline bool heater_outputs_enable_locked(uint8_t outputs, bool setPowerOn) {
  if (mode_switch_barrier_active) return false;
  if (Samovar_Mode == SAMOVAR_CHEESE_MODE) {
    outputs &= ~SAFETY_HEATER_OUTPUT_BOOST;
    if (outputs == 0) return false;
  }
  if (!safety_heater_enable(heaterSafetyState, setPowerOn)) return false;
  PowerOn = heaterSafetyState.powerOn;
  if (outputs & SAFETY_HEATER_OUTPUT_MAIN) {
    digitalWrite(RELE_CHANNEL1, SamSetup.rele1);
    heaterMainRelayOn = true;
  }
  if (outputs & SAFETY_HEATER_OUTPUT_BOOST) {
    digitalWrite(RELE_CHANNEL4, SamSetup.rele4);
  }
  return true;
}

// Выключает разгонный ТЭН (RELE_CHANNEL4) - только запись в GPIO, без блокировок.
// Не трогает acceleration_heater: за пределами аварийной отсечки состав действий в
// точках вызова разный (где-то флаг сбрасывается сразу, где-то нет), поэтому сброс
// остаётся на месте вызова. Дешёвая и без локов специально: вызывается в т.ч. из
// apply_heater_outputs_off_locked() внутри уже взятой portENTER_CRITICAL(&emergencyStopMux).
inline void heater_boost_output_off() {
#ifdef USE_LUA
  // Учёт "поднято из Lua" снимаем ДО записи: если Lua вклинится между ними, флаг
  // останется лишним (надзор сработает), а не потеряется при включённом реле.
  lua_set_heater_channel_raised(RELE_CHANNEL4, false);
#endif
  digitalWrite(RELE_CHANNEL4, !SamSetup.rele4);
}

inline uint64_t request_regulator_state_locked(
  SafetyRegulatorMode mode,
  bool hasVoltage,
  float voltage,
  bool force
) {
#ifndef SAMOVAR_USE_POWER
  // Релейная конфигурация без UART-регулятора: запросная машинерия не нужна.
  // Постановка запроса привела бы к ложному ALARM «Таймаут команды регулятора»
  // на каждой аварии (воркера, который их применяет, нет).
  (void)mode; (void)hasVoltage; (void)voltage; (void)force;
  return 0;
#else
  if (mode != SAFETY_REGULATOR_MODE_SLEEP &&
      (heaterSafetyState.emergencyLatched || mode_switch_barrier_active || !PowerOn)) return 0;
  // Команда сна в обесточенный регулятор (реле 1 снято: старт контроллера, авария,
  // fail-close) отправляется, но не проверяется - прибор за контактором молчит штатно.
  const bool verify = mode != SAFETY_REGULATOR_MODE_SLEEP || heaterMainRelayOn;
  const uint64_t previous = regulatorRequestState.desiredGeneration;
  const uint64_t generation = safety_regulator_request(
    regulatorRequestState,
    mode,
    hasVoltage,
    voltage,
    heaterSafetyState.generation,
    safety_deadline_after(millis(), POWER_REGULATOR_REQUEST_TIMEOUT_MS),
    force
  );
  if (regulatorRequestState.pending && generation == regulatorRequestState.desiredGeneration) {
    if (generation != previous) regulatorRequestState.desiredVerify = verify;
    else regulatorRequestState.desiredVerify = regulatorRequestState.desiredVerify || verify;
  }
  return generation;
#endif
}

inline int heater_uart_tx_chars(void* context, const char* data, size_t length) {
  const uart_port_t port = *static_cast<const uart_port_t*>(context);
  // Регистровая запись в TX FIFO вместо uart_tx_chars(): последний берёт FreeRTOS
  // tx_mux с portMAX_DELAY — блокирующий вызов недопустим внутри
  // portENTER_CRITICAL(&emergencyStopMux) (прерывания выключены → риск
  // interrupt-watchdog). Место в FIFO гарантировано: heater_uart_enqueue() вызывает
  // uart_wait_tx_done() (опустошение FIFO) ДО входа в секцию, команда
  // ≤ POWER_UART_COMMAND_MAX (32) < SOC_UART_FIFO_LEN (128), единственный писатель —
  // PowerStatusTask. Epoch-барьер (safety_uart_commit_locked) отрабатывает ДО этого.
  uart_ll_write_txfifo(UART_LL_GET_HW(port), reinterpret_cast<const uint8_t*>(data), length);
  return static_cast<int>(length);
}

inline bool heater_uart_enqueue(
  uart_port_t port,
  const char* data,
  size_t length,
  uint64_t powerGeneration,
  bool energizing
) {
  if (length == 0 || length > POWER_UART_COMMAND_MAX) return false;
  if (uart_wait_tx_done(port, POWER_UART_TX_READY_TIMEOUT) != ESP_OK) return false;
  portENTER_CRITICAL(&emergencyStopMux);
  const bool queued = safety_uart_commit_locked(
    heaterSafetyState,
    powerGeneration,
    energizing,
    data,
    length,
    heater_uart_tx_chars,
    &port
  );
  portEXIT_CRITICAL(&emergencyStopMux);
  return queued;
}

inline void set_power_worker_ready(bool ready) {
#ifdef SAMOVAR_USE_POWER
  portENTER_CRITICAL(&emergencyStopMux);
  powerWorkerReady = ready;
  portEXIT_CRITICAL(&emergencyStopMux);
#else
  (void)ready;
#endif
}

inline void heater_main_output_off_locked() {
#ifdef USE_LUA
  // Без сброса авария и проверки датчиков повторялись бы каждую секунду при снятом реле.
  lua_set_heater_channel_raised(RELE_CHANNEL1, false);
#endif
  digitalWrite(RELE_CHANNEL1, !SamSetup.rele1);
  heaterMainRelayOn = false;
}

// Снимает только реле, поднятые из Lua: смена режима и сброс в простое до set_power(false)
// не доходят. Безусловно снимать нельзя - при штатном стопе реле 1 ждёт команды сна
// регулятору. Признаки проверяем по отдельности: lua_heater_channel_raised() в сыре не
// видит реле 4 (слив), а после смены режима оно считалось бы нагревом.
inline void heater_lua_outputs_off() {
#ifdef USE_LUA
  portENTER_CRITICAL(&emergencyStopMux);
  if (luaHeaterChannel1Raised) heater_main_output_off_locked();
  if (luaHeaterChannel4Raised) heater_boost_output_off();
  portEXIT_CRITICAL(&emergencyStopMux);
#endif
}

// keepMainRelay=true - штатное выключение с UART-регулятором (порядок 6.27): реле 1
// остаётся под напряжением, пока регулятору не уйдёт команда сна (иначе регулятор за
// контактором получает её уже обесточенным); снимается в POWER_TRANSITION_OFF_RESET_WAIT.
inline void apply_heater_outputs_off_locked(bool keepMainRelay = false) {
  if (!keepMainRelay) heater_main_output_off_locked();
  heater_boost_output_off();
  PowerOn = false;
  acceleration_heater = false;
  target_power_volt = 0;
  current_power_volt = 0;
#ifdef SAMOVAR_USE_POWER
  current_power_p = 0;
#endif
  powerTransition.pendingPowerValueSet = false;
  powerTransition.pendingPowerGeneration = 0;
  powerTransition.pendingPowerRegulatorGeneration = 0;
  powerTransition.regulatorGeneration = 0;
}

inline void force_heater_output_off_locked(bool requestSleep, bool keepMainRelay) {
  safety_heater_force_off(heaterSafetyState);
  apply_heater_outputs_off_locked(keepMainRelay);
  safety_regulator_invalidate_energizing(regulatorRequestState);
  if (power_transition_start_pending_locked()) safety_transition_cancel(powerTransition.transition);
  if (requestSleep) {
    request_regulator_state_locked(SAFETY_REGULATOR_MODE_SLEEP, false, 0, true);
  }
}

inline bool emergency_trip_heater_outputs_locked() {
  const bool firstRequest = safety_heater_emergency_trip(heaterSafetyState);
  alarm_event = true;
  apply_heater_outputs_off_locked();
  safety_transition_cancel(powerTransition.transition);
  // Реле уже сняты, но регулятор без контактора остаётся под напряжением - команду сна
  // шлём всегда; её исход не проверяется (verify=false, реле 1 снято выше).
  request_regulator_state_locked(SAFETY_REGULATOR_MODE_SLEEP, false, 0, firstRequest);
  return firstRequest;
}

inline bool heater_safety_latched() {
  portENTER_CRITICAL(&emergencyStopMux);
  const bool latched = heaterSafetyState.emergencyLatched;
  portEXIT_CRITICAL(&emergencyStopMux);
  return latched;
}

inline bool heater_power_on() {
  portENTER_CRITICAL(&emergencyStopMux);
  const bool powerOn = heaterSafetyState.powerOn;
  portEXIT_CRITICAL(&emergencyStopMux);
  return powerOn;
}

inline bool heater_enable_outputs(uint8_t outputs) {
  portENTER_CRITICAL(&emergencyStopMux);
  const bool enabled = heater_outputs_enable_locked(outputs, false);
  portEXIT_CRITICAL(&emergencyStopMux);
  return enabled;
}

inline bool power_transition_start_pending() {
  portENTER_CRITICAL(&emergencyStopMux);
  const bool pending = power_transition_start_pending_locked();
  portEXIT_CRITICAL(&emergencyStopMux);
  return pending;
}

inline bool power_transition_active() {
  portENTER_CRITICAL(&emergencyStopMux);
  const bool active = safety_transition_active(powerTransition.transition);
  portEXIT_CRITICAL(&emergencyStopMux);
  return active;
}

inline bool safety_owner_generation_acquire(uint64_t& generation) {
  portENTER_CRITICAL(&emergencyStopMux);
  const bool allowed = !heaterSafetyState.emergencyLatched &&
                       !mode_switch_barrier_active &&
                       !heaterSafetyState.powerOn &&
                       !safety_transition_active(powerTransition.transition) &&
                       safety_heater_owner_acquire(heaterSafetyState, generation);
  if (!allowed) generation = 0;
  portEXIT_CRITICAL(&emergencyStopMux);
  return allowed;
}

inline bool safety_owner_generation_valid(uint64_t generation) {
  portENTER_CRITICAL(&emergencyStopMux);
  const bool allowed = safety_heater_owner_valid(heaterSafetyState, generation) &&
                       !mode_switch_barrier_active &&
                       !safety_transition_active(powerTransition.transition);
  portEXIT_CRITICAL(&emergencyStopMux);
  return allowed;
}

inline void safety_owner_generation_release(uint64_t generation) {
  portENTER_CRITICAL(&emergencyStopMux);
  safety_heater_owner_release(heaterSafetyState, generation);
  portEXIT_CRITICAL(&emergencyStopMux);
}

inline void finish_power_off_transition(bool enqueueResetCommand) {
  if (enqueueResetCommand && mode_switch_in_progress()) return;
  if (enqueueResetCommand && !queue_samovar_reset_command()) {
    SendMsg(TR(PWR_QUEUE_BUSY_RESET_AFTER_OFF, "Очередь команд занята: reset после выключения нагрева не поставлен"), WARNING_MSG);
  }
}

// [P7 п.3b] Статусы-владельцы, чью сессию отказ регулятора нельзя тихо оставлять
// взведённой - иначе она сама переподнимет нагрев без пользователя. DISTILLATION/BK
// защищены "ленивым" стартом (mode_begin_heating_session/mode_run_heating_start,
// одноразовый флаг modeHeatingStartRequested - см. mode_common.h). NBK эту машинерию
// НЕ использует (nbk.h зовёт set_power() напрямую, минуя mode_begin_heating_session) -
// для него защита - сброс SamovarStatusInt в IDLE ниже, в fail_close_regulator_locked.
// startval НБК сохраняем до завершения: иначе reset пропустит останов насоса на строке 0.
// Ректификация и пиво сюда не входят вовсе - у них нет
// статуса-владельца в этом списке.
inline bool lazy_start_owner_status(int16_t status) {
  return status == SAMOVAR_STATUS_DISTILLATION || status == SAMOVAR_STATUS_BK || status == SAMOVAR_STATUS_NBK;
}

// [P7 п.3b] Возвращает true, если сессия владельца ленивого старта была сброшена в IDLE -
// вызывающий обязан после portEXIT_CRITICAL уведомить оператора (авто-рестарт нагрева иначе
// произойдёт молча при следующем тике proc()).
inline bool fail_close_regulator_locked(uint32_t now, bool enqueueResetCommand) {
  force_heater_output_off_locked(true);
  if (enqueueResetCommand) powerTransition.enqueueResetCommand = true;
  safety_transition_advance(
    powerTransition.transition,
    POWER_TRANSITION_OFF_REGULATOR_WAIT,
    now
  );
  const bool ownerReset = lazy_start_owner_status(SamovarStatusInt);
  if (ownerReset) {
    if (SamovarStatusInt != SAMOVAR_STATUS_NBK) startval = SAMOVAR_STARTVAL_IDLE;
    SamovarStatusInt = SAMOVAR_STATUS_IDLE;
  }
  return ownerReset;
}

inline void terminate_sleep_fault_locked(uint32_t now) {
  force_heater_output_off_locked(false);
  safety_transition_advance(
    powerTransition.transition,
    POWER_TRANSITION_OFF_RESET_WAIT,
    safety_deadline_after(now, 200)
  );
}

inline ActuatorCommandResult set_power(bool On, bool enqueueResetCommand) {
  if (On && !mode_available_in_build(Samovar_Mode)) return ACTUATOR_COMMAND_FAILED;
  if (On) {
    bool started = false;
    bool workerReady = true;
    bool blockedEmergency = false;
    bool blockedOffTransition = false;
    bool blockedExclusiveOwner = false;
    bool blockedModeSwitch = false;
    bool blockedOnStartPending = false; // [П70а] идущий ON-переход - раньше эта причина была неотслеживаемой
#ifndef SAMOVAR_USE_POWER
    bool updatePowerMode = false;
#endif
    portENTER_CRITICAL(&emergencyStopMux);
#ifdef SAMOVAR_USE_POWER
    workerReady = powerWorkerReady && PowerStatusTask != nullptr;
#endif
    blockedEmergency = heaterSafetyState.emergencyLatched;
    blockedOffTransition = power_transition_phase_is_off(powerTransition.transition.phase);
    blockedExclusiveOwner = heaterSafetyState.exclusiveOwnerActive;
    blockedModeSwitch = mode_switch_barrier_active;
    // [Дефект 1] Условие входа в ветку включения ниже требует !PowerOn && !pending -
    // если нагрев уже включён (PowerOn==true), а фаза перехода ON_*_WAIT ещё не
    // завершилась, повторный set_power(true) должен быть тихим no-op "уже включено",
    // а не ложным предупреждением про "уже выполняется команда включения".
    blockedOnStartPending = !PowerOn && power_transition_start_pending_locked();
    if (workerReady && !heaterSafetyState.emergencyLatched &&
        !heaterSafetyState.exclusiveOwnerActive && !mode_switch_barrier_active && !PowerOn &&
        !power_transition_start_pending_locked() &&
        !power_transition_phase_is_off(powerTransition.transition.phase)) {
      started = heater_outputs_enable_locked(SAFETY_HEATER_OUTPUT_MAIN, true);
      if (started) {
        uiHeaterControlSource = UI_CONTROL_SOURCE_OPERATION;
        reg_online = false;
        last_reg_online = millis();
#if defined(SAMOVAR_USE_POWER) && !defined(SAMOVAR_USE_RMVK)
        kvicStartedMs = last_reg_online;
        kvicLastValidMs = last_reg_online;
        kvicErrors = 0;
#endif
        powerTransition.pendingPowerValueSet = false;
        powerTransition.pendingPowerGeneration = 0;
        powerTransition.pendingPowerRegulatorGeneration = 0;
        powerTransition.regulatorGeneration = 0;

#ifdef SAMOVAR_USE_SEM_AVR
        safety_transition_begin(
          powerTransition.transition,
          POWER_TRANSITION_ON_SEM_WAIT,
          safety_deadline_after(millis(), 3000)
        );
#elif defined(SAMOVAR_USE_POWER)
        safety_transition_begin(
          powerTransition.transition,
          POWER_TRANSITION_ON_REGULATOR_WAIT,
          safety_deadline_after(millis(), SAMOVAR_USE_POWER_START_TIME)
        );
#else
        heater_outputs_enable_locked(SAFETY_HEATER_OUTPUT_BOOST, false);
        updatePowerMode = true;
#endif
      }
    }
    portEXIT_CRITICAL(&emergencyStopMux);
    if (!started) {
      // Причина отказа — конкретным сообщением (раньше отказ был молчаливым).
      // alreadyOn — идемпотентная ветка, не сообщаем. start_pending [П70а]
      // раньше тоже была неотслеживаемой (PowerOn уже false, а фаза
      // ON_*_WAIT ещё не сброшена тиком перехода — например, гонка с
      // параллельным выключением) - теперь получает своё сообщение.
      if (!workerReady) SendMsg(TR(PWR_HEAT_REJECTED_TASK_NOT_STARTED, "Нагрев отклонён: задача регулятора не запущена"), ALARM_MSG);
      else if (blockedEmergency) SendMsg(TR(PWR_HEAT_BLOCKED_EMERGENCY, "Нагрев заблокирован аварийной защитой, требуется перезагрузка"), ALARM_MSG);
      else if (blockedOffTransition) SendMsg(TR(PWR_HEAT_REJECTED_OFF_IN_PROGRESS, "Нагрев отклонён: выполняется выключение нагрева, повторите позже"), WARNING_MSG);
      else if (blockedExclusiveOwner) SendMsg(TR(PWR_HEAT_REJECTED_EXCLUSIVE_OP, "Нагрев отклонён: активна эксклюзивная операция (самотест/калибровка)"), WARNING_MSG);
      else if (blockedModeSwitch) SendMsg(TR(PWR_HEAT_REJECTED_MODE_SWITCH, "Нагрев отклонён: идёт переключение режима"), WARNING_MSG);
      else if (blockedOnStartPending) SendMsg(TR(PWR_HEAT_REJECTED_START_PENDING, "Нагрев отклонён: команда включения уже выполняется, повторите позже"), WARNING_MSG);
      return ACTUATOR_COMMAND_FAILED;
    }
#ifndef SAMOVAR_USE_POWER
    if (updatePowerMode) set_current_power_mode_value(POWER_SPEED_MODE);
#endif
    set_menu_screen(2);
    power_text_ptr = (char *)"OFF";
    return ACTUATOR_COMMAND_APPLIED;
  }

  bool finishImmediately = false;
  bool finishEnqueueReset = false;
#ifndef SAMOVAR_USE_POWER
  bool updatePowerMode = false;
#endif
  portENTER_CRITICAL(&emergencyStopMux);
#ifdef SAMOVAR_USE_POWER
  // Порядок 6.27: реле 4 сразу, команда сна регулятору через 700 мс при ещё включённом
  // реле 1, реле 1 - через 200 мс после неё (POWER_TRANSITION_OFF_RESET_WAIT).
  bool keepMainRelay = true;
#ifdef USE_LUA
  // В реле 1 писала и Lua: с выключенным PowerOn аварийный надзор принял бы эти ~0,9 с за
  // нагрев из скрипта и взвёл защёлку. Снимаем реле сразу вместе с признаком, как при аварии:
  // сброс одного признака оставил бы включённое реле без надзора.
  keepMainRelay = !luaHeaterChannel1Raised;
#endif
  force_heater_output_off_locked(false, keepMainRelay);
#else
  force_heater_output_off_locked(false);
#endif
  if (power_transition_phase_is_off(powerTransition.transition.phase)) {
    if (enqueueResetCommand) powerTransition.enqueueResetCommand = true;
  } else {
    powerTransition.enqueueResetCommand = enqueueResetCommand;
#ifdef SAMOVAR_USE_POWER
    safety_transition_begin(
      powerTransition.transition,
      POWER_TRANSITION_OFF_REGULATOR_WAIT,
      safety_deadline_after(millis(), 700)
    );
#else
    power_text_ptr = (char *)"ON";
    reg_online = false;
    last_reg_online = 0;
    updatePowerMode = true;
    finishImmediately = true;
    finishEnqueueReset = powerTransition.enqueueResetCommand;
    powerTransition.enqueueResetCommand = false;
#endif
  }
  portEXIT_CRITICAL(&emergencyStopMux);

#ifndef SAMOVAR_USE_POWER
  if (updatePowerMode) set_current_power_mode_value(POWER_SLEEP_MODE);
#endif
  if (finishImmediately) finish_power_off_transition(finishEnqueueReset);
  return ACTUATOR_COMMAND_APPLIED;
}

inline void tick_power_transition() {
  const uint32_t now = millis();
  bool finishOff = false;
  bool finishEnqueueReset = false;
  bool reportApplyFailure = false;
  bool reportSuperseded = false;
  bool reportTimeout = false;
  bool notifyWorker = false;
  bool ownerReset = false;

  portENTER_CRITICAL(&emergencyStopMux);
#ifdef SAMOVAR_USE_POWER
  const uint64_t desiredGeneration = regulatorRequestState.desiredGeneration;
  const SafetyRegulatorMode desiredMode = regulatorRequestState.desiredMode;
  const bool desiredVerify = regulatorRequestState.desiredVerify;
  if (desiredGeneration != 0 &&
      safety_regulator_expire_request(regulatorRequestState, desiredGeneration, now)) {
    reportTimeout = desiredVerify;
    if (heaterSafetyState.powerOn) {
      if (desiredMode == SAFETY_REGULATOR_MODE_SLEEP) {
        terminate_sleep_fault_locked(now);
      } else {
        ownerReset = fail_close_regulator_locked(now, true);
        notifyWorker = true;
      }
    }
  }
#endif
  const SafetyTransitionPhase phase = powerTransition.transition.phase;

  if (phase == POWER_TRANSITION_ON_SEM_WAIT) {
    if (heaterSafetyState.emergencyLatched || !PowerOn) {
      safety_transition_cancel(powerTransition.transition);
    } else if (safety_transition_due(powerTransition.transition, now)) {
#ifdef SAMOVAR_USE_POWER
      safety_transition_advance(
        powerTransition.transition,
        POWER_TRANSITION_ON_REGULATOR_WAIT,
        safety_deadline_after(now, SAMOVAR_USE_POWER_START_TIME)
      );
#else
      heater_outputs_enable_locked(SAFETY_HEATER_OUTPUT_BOOST, false);
      safety_transition_cancel(powerTransition.transition);
#endif
    }
    portEXIT_CRITICAL(&emergencyStopMux);
    if (notifyWorker) notify_power_worker();
    if (reportTimeout) SendMsg(TR(PWR_CMD_TIMEOUT_HEAT_OFF, "Таймаут команды регулятора; нагрев отключён"), ALARM_MSG);
    return;
  }

  if (phase == POWER_TRANSITION_ON_REGULATOR_WAIT) {
    if (heaterSafetyState.emergencyLatched || !PowerOn) {
      safety_transition_cancel(powerTransition.transition);
      powerTransition.regulatorGeneration = 0;
    } else if (powerTransition.regulatorGeneration == 0) {
      if (!safety_transition_due(powerTransition.transition, now)) {
        portEXIT_CRITICAL(&emergencyStopMux);
        if (reportTimeout) SendMsg(TR(PWR_CMD_TIMEOUT_HEAT_OFF, "Таймаут команды регулятора; нагрев отключён"), ALARM_MSG);
        return;
      }
#ifdef SAMOVAR_USE_POWER
      powerTransition.regulatorGeneration = request_regulator_state_locked(
        SAFETY_REGULATOR_MODE_SPEED, false, 0, false
      );
      notifyWorker = powerTransition.regulatorGeneration != 0;
      powerTransition.transition.deadline = regulatorRequestState.desiredDeadline;
#else
      safety_transition_cancel(powerTransition.transition);
#endif
    } else {
#ifdef SAMOVAR_USE_POWER
      const SafetyRegulatorRequestStatus status = safety_regulator_request_status(
        regulatorRequestState, powerTransition.regulatorGeneration
      );
      if (status == SAFETY_REGULATOR_REQUEST_APPLIED) {
        if (powerTransition.pendingPowerValueSet) {
          const float pendingPower = powerTransition.pendingPowerValue;
          const uint64_t pendingGeneration = powerTransition.pendingPowerGeneration;
          powerTransition.pendingPowerValueSet = false;
          const float threshold = POWER_WORK_MODE_THRESHOLD;
          powerTransition.regulatorGeneration = request_regulator_state_locked(
            pendingPower < threshold ? SAFETY_REGULATOR_MODE_SLEEP : SAFETY_REGULATOR_MODE_WORK,
            pendingPower >= threshold,
            pendingPower,
            false
          );
          powerTransition.pendingPowerRegulatorGeneration =
              powerTransition.regulatorGeneration;
          powerTransition.pendingPowerGeneration = pendingGeneration;
          notifyWorker = powerTransition.regulatorGeneration != 0;
          powerTransition.transition.deadline = regulatorRequestState.desiredDeadline;
          if (powerTransition.regulatorGeneration == 0) {
            reportApplyFailure = true;
            ownerReset = fail_close_regulator_locked(now, true);
            notifyWorker = true;
          }
        } else {
          powerTransition.regulatorGeneration = 0;
          safety_transition_cancel(powerTransition.transition);
        }
      } else if (status == SAFETY_REGULATOR_REQUEST_FAILED) {
        reportApplyFailure = true;
        ownerReset = fail_close_regulator_locked(now, true);
        notifyWorker = true;
      } else if (status == SAFETY_REGULATOR_REQUEST_TIMED_OUT) {
        reportTimeout = true;
        ownerReset = fail_close_regulator_locked(now, true);
        notifyWorker = true;
      } else if (status == SAFETY_REGULATOR_REQUEST_SUPERSEDED) {
        reportSuperseded = true;
        ownerReset = fail_close_regulator_locked(now, true);
        notifyWorker = true;
      }
#endif
    }
    portEXIT_CRITICAL(&emergencyStopMux);
    if (notifyWorker) notify_power_worker();
    if (reportApplyFailure) SendMsg(TR(PWR_START_CMD_FAILED, "Команда запуска регулятора завершилась ошибкой"), ALARM_MSG);
    if (reportTimeout) SendMsg(TR(PWR_START_CMD_TIMEOUT_HEAT_OFF, "Таймаут команды запуска регулятора; нагрев отключён"), ALARM_MSG);
    if (reportSuperseded) SendMsg(TR(PWR_START_CMD_SUPERSEDED, "Команда запуска регулятора была явно отменена новой командой"), ALARM_MSG);
    // [P7 п.3b] См. аналогичный блок в ветке POWER_TRANSITION_OFF_REGULATOR_WAIT ниже.
    if (ownerReset && !nbk_transition_reports_interruption()) {
      mode_warn_log_close_failed();
      SendMsg(TR(PWR_SESSION_ABORTED_REGULATOR_FAILURE, "Сессия прервана: отказ регулятора нагрева. Требуется повторный запуск."), ALARM_MSG);
    }
    return;
  }

  if (phase == POWER_TRANSITION_OFF_REGULATOR_WAIT) {
    if (powerTransition.regulatorGeneration == 0) {
      if (!safety_transition_due(powerTransition.transition, now)) {
        portEXIT_CRITICAL(&emergencyStopMux);
        if (reportTimeout) SendMsg(TR(PWR_CMD_TIMEOUT_AT_HEAT_OFF, "Таймаут команды регулятора при выключении нагрева"), ALARM_MSG);
        return;
      }
#ifdef SAMOVAR_USE_POWER
      powerTransition.regulatorGeneration = request_regulator_state_locked(
        SAFETY_REGULATOR_MODE_SLEEP, false, 0, false
      );
      notifyWorker = powerTransition.regulatorGeneration != 0;
      powerTransition.transition.deadline = regulatorRequestState.desiredDeadline;
#else
      safety_transition_advance(
        powerTransition.transition,
        POWER_TRANSITION_OFF_RESET_WAIT,
        safety_deadline_after(now, 200)
      );
#endif
    } else {
#ifdef SAMOVAR_USE_POWER
      const SafetyRegulatorRequestStatus status = safety_regulator_request_status(
        regulatorRequestState, powerTransition.regulatorGeneration
      );
      if (status == SAFETY_REGULATOR_REQUEST_APPLIED ||
          status == SAFETY_REGULATOR_REQUEST_FAILED ||
          status == SAFETY_REGULATOR_REQUEST_TIMED_OUT ||
          status == SAFETY_REGULATOR_REQUEST_SUPERSEDED) {
        const bool verify = regulatorRequestState.desiredVerify;
        reportApplyFailure = verify && status == SAFETY_REGULATOR_REQUEST_FAILED;
        reportTimeout = verify && status == SAFETY_REGULATOR_REQUEST_TIMED_OUT;
        reportSuperseded = verify && status == SAFETY_REGULATOR_REQUEST_SUPERSEDED;
        powerTransition.regulatorGeneration = 0;
        safety_transition_advance(
          powerTransition.transition,
          POWER_TRANSITION_OFF_RESET_WAIT,
          safety_deadline_after(now, 200)
        );
      }
#endif
    }
    portEXIT_CRITICAL(&emergencyStopMux);
    if (notifyWorker) notify_power_worker();
    if (reportApplyFailure) SendMsg(TR(PWR_OFF_CMD_FAILED, "Команда выключения регулятора завершилась ошибкой"), ALARM_MSG);
    if (reportTimeout) SendMsg(TR(PWR_OFF_CMD_TIMEOUT, "Таймаут команды выключения регулятора"), ALARM_MSG);
    if (reportSuperseded) SendMsg(TR(PWR_OFF_CMD_SUPERSEDED, "Команда выключения регулятора была явно отменена новой командой"), ALARM_MSG);
    // [P7 п.3b] Отказ регулятора сбросил сессию владельца ленивого старта (distiller/BK/NBK) -
    // явно сообщаем, иначе она молча переподнимется без пользователя. nbk_transition_reports_
    // interruption() не дублирует сообщение только там, где уже есть собственный NBK-надзор за
    // этим переходом (heat-старт) - на мягком финише NBK своего сообщения нет, поэтому там
    // общий отчёт остаётся включённым (см. [P7 F4] в nbk.h).
    if (ownerReset && !nbk_transition_reports_interruption()) {
      mode_warn_log_close_failed();
      SendMsg(TR(PWR_SESSION_ABORTED_REGULATOR_FAILURE, "Сессия прервана: отказ регулятора нагрева. Требуется повторный запуск."), ALARM_MSG);
    }
    return;
  }

  if (phase == POWER_TRANSITION_OFF_RESET_WAIT && safety_transition_due(powerTransition.transition, now)) {
    heater_main_output_off_locked();
    safety_transition_cancel(powerTransition.transition);
    power_text_ptr = (char *)"ON";
    reg_online = false;
    last_reg_online = 0;
    finishOff = true;
    finishEnqueueReset = powerTransition.enqueueResetCommand;
    powerTransition.enqueueResetCommand = false;
  }
  portEXIT_CRITICAL(&emergencyStopMux);
  if (notifyWorker) notify_power_worker();
  if (reportTimeout) SendMsg(TR(PWR_CMD_TIMEOUT_RELAYS_OFF, "Таймаут команды регулятора при снятых локальных реле"), ALARM_MSG);
  if (finishOff) finish_power_off_transition(finishEnqueueReset);
}

//////////////////////////////////////////////////////////////////////////////////////////////////////////////
// SAMOVAR_USE_POWER
//////////////////////////////////////////////////////////////////////////////////////////////////////////////
#ifdef SAMOVAR_USE_POWER

static constexpr uint32_t POWER_RESPONSE_ERROR_INTERVAL_MS = 5000;

static inline void report_power_response_error(
    const char* responseName,
    NumericParseResult result) {
  if (!SamSetup.CheckPower) return;
  // Раздельный rate-limit по типу ответа: ошибка одного типа (KVIC / +SS? / +VO? /
  // +VS?) не должна глушить репорт другого на POWER_RESPONSE_ERROR_INTERVAL_MS.
  static const char* names[4] = {nullptr, nullptr, nullptr, nullptr};
  static uint32_t lastReport[4] = {0, 0, 0, 0};
  const uint32_t now = millis();
  int slot = -1;
  for (int i = 0; i < 4; i++) {
    if (names[i] != nullptr && strcmp(names[i], responseName) == 0) { slot = i; break; }
  }
  if (slot < 0) {
    for (int i = 0; i < 4; i++) {
      if (names[i] == nullptr) { names[i] = responseName; slot = i; break; }
    }
  }
  if (slot < 0) slot = 0;  // типов ≤ 4; страховка от переполнения таблицы
  if (lastReport[slot] != 0 && now - lastReport[slot] < POWER_RESPONSE_ERROR_INTERVAL_MS) return;
  lastReport[slot] = now;
  String message = "Invalid power response ";
  message += responseName;
  message += ": ";
  message += numeric_parse_error_code(result.error);
  SendMsg(message, WARNING_MSG);
}

static inline void mark_power_regulator_online() {
  reg_online = true;
  last_reg_online = millis();
}

#ifdef __SAMOVAR_DEBUG
  #define POWER_DEBUG_LOG(...) do { __VA_ARGS__; } while (0)
#else
  #define POWER_DEBUG_LOG(...) do {} while (0)
#endif

inline String regulator_mode_text(SafetyRegulatorMode mode) {
  switch (mode) {
    case SAFETY_REGULATOR_MODE_SLEEP: return String(POWER_SLEEP_MODE);
    case SAFETY_REGULATOR_MODE_SPEED: return String(POWER_SPEED_MODE);
    case SAFETY_REGULATOR_MODE_WORK: return String(POWER_WORK_MODE);
  }
  return String();
}

// Вложенность условий та же, что была до разнесения по файлам: SAMOVAR_USE_POWER,
// внутри SAMOVAR_USE_RMVK, и только под ним SAMOVAR_USE_SEM_AVR. Поэтому
// SAMOVAR_USE_SEM_AVR без SAMOVAR_USE_RMVK даёт KVIC, а не SEM - не менять порядок.
#ifdef SAMOVAR_USE_POWER
#ifndef SAMOVAR_USE_RMVK
#include "power_regulator_kvic.h"
#elif defined(SAMOVAR_USE_SEM_AVR)
#include "power_regulator_sem.h"
#else
#include "power_regulator_rmvk.h"
#endif
#endif

// ВНИМАНИЕ: #ifndef __SAMOVAR_DEBUG ниже отключает не печать, а САМУ защитную
// проверку связи с регулятором (см. AGENTS.md/T4) - НЕ сворачивать в POWER_DEBUG_LOG.
void check_power_error() {
#ifndef __SAMOVAR_DEBUG
  if (SamSetup.CheckPower && PowerOn) {
    // 1) Потеря связи с регулятором: отключаем нагрев при длительном отсутствии ответа.
    // [L-10] Аварийный таймаут здесь — 30000 мс.
    // В triggerPowerStatus() reg_online сбрасывается с разными таймаутами намеренно;
    // функция разнесена по бэкендам:
    //   power_regulator_kvic.h: 15000 мс (пакеты идут пассивно, нужен запас);
    //   power_regulator_rmvk.h:  5000 мс (опрос активный, детект быстрее);
    //   power_regulator_sem.h:   5000 мс (опрос активный, детект быстрее).
    // Таймаут здесь (30000 мс) выставлен с запасом поверх обоих значений.
#if defined(SAMOVAR_USE_POWER) && !defined(SAMOVAR_USE_RMVK)
    // Пакеты вне диапазона подтверждают связь, но не продлевают срок годности измерения.
    portENTER_CRITICAL(&emergencyStopMux);
    const bool linkLost = !reg_online;
    const uint32_t lastValidMs = kvicLastValidMs;
    portEXIT_CRITICAL(&emergencyStopMux);
    const bool missingReading = (uint32_t)(millis() - lastValidMs) > 30000UL;
#else
    const bool linkLost = !reg_online;
    const bool missingReading = linkLost && last_reg_online > 0 && (millis() - last_reg_online) > 30000UL;
#endif
    if (missingReading && !current_power_mode_is(POWER_SLEEP_MODE)) {
      power_err_cnt++;
      if (power_err_cnt == 2 && linkLost) {
        SendMsg((TR(PWR_NO_REGULATOR_LINK, "Нет связи с регулятором!")), ALARM_MSG);
      }
      if (power_err_cnt >= 14) {
        if (!linkLost)
          request_emergency_stop(TR(PWR_EMERGENCY_HEATER_CONTROL, "Аварийное отключение! Ошибка управления нагревателем."));
        else
          request_emergency_stop(TR(PWR_EMERGENCY_NO_REGULATOR_LINK, "Аварийное отключение! Нет связи с регулятором нагрева."));
      }
      return;
    }

    // 2) Проверим, что заданное напряжение/мощность не сильно отличается от реального
    // (наличие связи с регулятором, пробой семистора и т.п.)
    if (current_power_mode_is(POWER_WORK_MODE) && current_power_volt >= 0 && target_power_volt > 0 &&
        abs((current_power_volt - target_power_volt) / target_power_volt) > 0.2f) {
      power_err_cnt++;
      //if (power_err_cnt == 2) SendMsg(("Ошибка регулятора!"), ALARM_MSG);
      if (power_err_cnt > 6) set_current_power(target_power_volt, nullptr, UI_CONTROL_SOURCE_UNKNOWN);
      if (power_err_cnt >= 26) {
        request_emergency_stop(TR(PWR_EMERGENCY_HEATER_CONTROL, "Аварийное отключение! Ошибка управления нагревателем."));
      }
      return;
    }
  }
#endif
  power_err_cnt = 0;
}

static const float POWER_DRIFT_RATIO = 0.10f;
static const uint32_t POWER_DRIFT_MS = 60000UL;

// Небольшое, но устойчивое отклонение от уставки (просела сеть, регулятор не держит
// задание): нагрев не трогаем, только предупреждаем один раз на отклонение. Отклонение
// больше 20 % и потерю связи обрабатывает check_power_error(). Новая уставка начинает
// отсчёт заново - регулятору нужно время её отработать.
void tick_power_drift_warning() {
#ifndef __SAMOVAR_DEBUG
  static bool counting = false;
  static bool reported = false;
  static float countedTarget = 0;
  static uint32_t since = 0;

  const float target = target_power_volt;
  const float actual = current_power_volt;
  if (!SamSetup.CheckPower || !PowerOn || !reg_online || !current_power_mode_is(POWER_WORK_MODE) ||
      actual < 0 || target <= 0 || fabsf(actual - target) <= target * POWER_DRIFT_RATIO) {
    counting = false;
    reported = false;
    return;
  }
  if (!counting || countedTarget != target) {
    counting = true;
    countedTarget = target;
    since = millis();
    return;
  }
  if (reported || millis() - since < POWER_DRIFT_MS) return;
  reported = true;
  SendMsg(String(TR(PWR_DRIFT_HEAD, "Нагрев отличается от задания: задано ")) + String(target, 1) +
          TR(PWR_DRIFT_ACTUAL, ", фактически ") + String(actual, 1) + " " + PWR_SIGN, WARNING_MSG);
#endif
}

//получаем текущие параметры работы регулятора напряжения
void get_current_power() {
  if (!PowerOn) {
    current_power_volt = 0;
    target_power_volt = 0;
    set_current_power_mode_value("N");
    current_power_p = 0;
    return;
  }
  if (current_power_mode_is(POWER_SLEEP_MODE)) {
    current_power_volt = 0;
    target_power_volt = 0;
    current_power_p = 0;
    return;
  }
#ifndef SAMOVAR_USE_SEM_AVR
  //Считаем мощность V*V*K/R, K = 0,98~1
  current_power_p = current_power_volt * current_power_volt /
                    trusted_heater_resistance(SamSetup.HeaterResistant);
#else
  current_power_p = target_power_volt;
#endif
}

inline bool regulator_mode_from_string(const String& modeText, SafetyRegulatorMode& mode) {
  if (modeText == POWER_SLEEP_MODE) {
    mode = SAFETY_REGULATOR_MODE_SLEEP;
    return true;
  }
  if (modeText == POWER_SPEED_MODE) {
    mode = SAFETY_REGULATOR_MODE_SPEED;
    return true;
  }
  if (modeText == POWER_WORK_MODE) {
    mode = SAFETY_REGULATOR_MODE_WORK;
    return true;
  }
  return false;
}

inline ActuatorCommandResult set_current_power(float Volt, uint64_t* generation, UiControlSource source) {
  // Отрицательная уставка физически бессмысленна и в вольтах, и в ваттах: трактуем
  // как ноль. Сравнение через !(Volt >= 0) заодно ловит NaN — он тоже уходит в ноль,
  // то есть в SLEEP, а не в непредсказуемое состояние регулятора.
  if (!(Volt >= 0.0f)) Volt = 0.0f;
#ifdef SAMOVAR_USE_SEM_AVR
  // Клампим уставку к границе 230-эквивалента: 230² = 52900.
  const float maxPower =
    (230.0f * 230.0f / trusted_heater_resistance(SamSetup.HeaterResistant));
  if (Volt > maxPower) Volt = maxPower;
#else
  if (Volt > 230.0f) Volt = 230.0f;
#endif
  const float threshold = POWER_WORK_MODE_THRESHOLD;

  portENTER_CRITICAL(&emergencyStopMux);
  if (!PowerOn || heaterSafetyState.emergencyLatched || mode_switch_barrier_active) {
    portEXIT_CRITICAL(&emergencyStopMux);
    if (generation != nullptr) *generation = 0;
    return ACTUATOR_COMMAND_FAILED;
  }
  if (power_transition_start_pending_locked()) {
    if (source != UI_CONTROL_SOURCE_UNKNOWN) uiHeaterControlSource = source;
    target_power_volt = Volt;
    powerTransition.pendingPowerValue = Volt;
    powerTransition.pendingPowerValueSet = true;
    powerTransition.pendingPowerGeneration =
        safety_regulator_next_generation(regulatorRequestState);
    powerTransition.pendingPowerRegulatorGeneration = 0;
    portEXIT_CRITICAL(&emergencyStopMux);
    if (generation != nullptr) {
      *generation = powerTransition.pendingPowerGeneration;
    }
    return ACTUATOR_COMMAND_PENDING;
  }
  const uint64_t requestGeneration = request_regulator_state_locked(
    Volt < threshold ? SAFETY_REGULATOR_MODE_SLEEP : SAFETY_REGULATOR_MODE_WORK,
    Volt >= threshold,
    Volt,
    false
  );
  if (requestGeneration != 0 && source != UI_CONTROL_SOURCE_UNKNOWN) uiHeaterControlSource = source;
  if (Volt < threshold) target_power_volt = 0;
  portEXIT_CRITICAL(&emergencyStopMux);
  if (generation != nullptr) *generation = requestGeneration;
  if (requestGeneration == 0) return ACTUATOR_COMMAND_FAILED;
  notify_power_worker();
  return current_power_command_status(requestGeneration);
}

inline ActuatorCommandResult current_power_command_status(uint64_t generation) {
  if (generation == 0) return ACTUATOR_COMMAND_FAILED;
  portENTER_CRITICAL(&emergencyStopMux);
  if (generation == powerTransition.pendingPowerGeneration) {
    if (powerTransition.pendingPowerValueSet ||
        powerTransition.pendingPowerRegulatorGeneration == 0) {
      portEXIT_CRITICAL(&emergencyStopMux);
      return ACTUATOR_COMMAND_PENDING;
    }
    generation = powerTransition.pendingPowerRegulatorGeneration;
  }
  const SafetyRegulatorRequestStatus status =
      safety_regulator_request_status(regulatorRequestState, generation);
  portEXIT_CRITICAL(&emergencyStopMux);
  if (status == SAFETY_REGULATOR_REQUEST_APPLIED) return ACTUATOR_COMMAND_APPLIED;
  if (status == SAFETY_REGULATOR_REQUEST_PENDING) return ACTUATOR_COMMAND_PENDING;
  return ACTUATOR_COMMAND_FAILED;
}

// [Б7.1] PROGRAM_POWER_ABS_THRESHOLD переехал в program_types.h - он нужен раньше
// (program_io.h, logic.h::validate_rect_program_startable()), чем этот файл
// подключается в logic.h.

// Применяет значение поля Power строки программы к регулятору. Логика перенесена
// без изменений из run_program()/run_dist_program(): 0 не даёт сработать ни одной
// ветке (регулятор не трогается намеренно); |power| > порога и > 0 - абсолютная
// уставка; иначе (кроме нуля) - дельта к текущей target_power_volt.
inline void apply_program_power_row(float power) {
  if (abs(power) > PROGRAM_POWER_ABS_THRESHOLD && power > 0) {
    set_current_power(power, nullptr, UI_CONTROL_SOURCE_PROGRAM);
  } else if (power != 0) {
    set_current_power(target_power_volt + power, nullptr, UI_CONTROL_SOURCE_PROGRAM);
  }
}

inline void set_power_mode(String Mode) {
  SafetyRegulatorMode regulatorMode;
  if (!regulator_mode_from_string(Mode, regulatorMode)) {
    SendMsg(TR(PWR_UNKNOWN_REGULATOR_MODE, "Неизвестный режим регулятора: ") + Mode, ALARM_MSG);
    return;
  }
  portENTER_CRITICAL(&emergencyStopMux);
  // Пока идёт включение нагрева, отложенная команда разгона перебила бы «сон»
  // (первая строка 'C'/'W' пива грела куб на полной мощности). Откладываем «сон»
  // тем же путём, что и set_current_power(): как нулевую уставку после разгона.
  if (regulatorMode == SAFETY_REGULATOR_MODE_SLEEP && PowerOn &&
      power_transition_start_pending_locked()) {
    uiHeaterControlSource = UI_CONTROL_SOURCE_OPERATION;
    target_power_volt = 0;
    powerTransition.pendingPowerValue = 0;
    powerTransition.pendingPowerValueSet = true;
    powerTransition.pendingPowerGeneration =
        safety_regulator_next_generation(regulatorRequestState);
    powerTransition.pendingPowerRegulatorGeneration = 0;
    portEXIT_CRITICAL(&emergencyStopMux);
    return;
  }
  const uint64_t generation = request_regulator_state_locked(
    regulatorMode, false, 0, regulatorMode == SAFETY_REGULATOR_MODE_SLEEP
  );
  if (generation != 0 && PowerOn) uiHeaterControlSource = UI_CONTROL_SOURCE_OPERATION;
  portEXIT_CRITICAL(&emergencyStopMux);
  if (generation != 0) notify_power_worker();
  if (generation == 0) {
    SendMsg(TR(PWR_START_REJECTED_SAFETY_BARRIER, "Команда включения регулятора отклонена safety-barrier"), ALARM_MSG);
  }
}

inline void process_pending_power_request() {
  // [T14 п.29] Повтор отложенной записи кэша режима регулятора (см.
  // arm_pending_power_mode_retry() в runtime_helpers.h): предыдущая попытка
  // проиграла гонку за лок runtime-состояния, само значение не потеряно.
  // Независимо от заявки на смену режима регулятора ниже - снимаем, только
  // если повтор записи удался.
  if (pending_power_mode_retry_armed()) {
    if (set_current_power_mode_value(regulator_mode_text(pending_power_mode_retry_value()))) {
      clear_pending_power_mode_retry();
    }
  }

  SafetyRegulatorRequestSnapshot snapshot = {};
  bool hasRequest = false;
  bool notifyWorker = false;
  bool reportFailure = false;
  bool reportTimeout = false;
  bool ownerReset = false;

  portENTER_CRITICAL(&emergencyStopMux);
  const uint32_t claimTime = millis();
  const SafetyRegulatorMode desiredMode = regulatorRequestState.desiredMode;
  const bool desiredVerify = regulatorRequestState.desiredVerify;
  const SafetyRegulatorWorkerClaim claim = safety_regulator_worker_claim(
    regulatorRequestState,
    claimTime,
    snapshot
  );
  if (claim == SAFETY_REGULATOR_WORKER_TIMED_OUT) {
    reportTimeout = desiredVerify;
    if (heaterSafetyState.powerOn) {
      if (desiredMode == SAFETY_REGULATOR_MODE_SLEEP) {
        terminate_sleep_fault_locked(claimTime);
      } else {
        ownerReset = fail_close_regulator_locked(claimTime, true);
        notifyWorker = true;
      }
    }
  } else hasRequest = claim == SAFETY_REGULATOR_WORKER_CLAIMED;
  if (hasRequest && heaterSafetyState.emergencyLatched &&
      snapshot.mode != SAFETY_REGULATOR_MODE_SLEEP) {
    request_regulator_state_locked(SAFETY_REGULATOR_MODE_SLEEP, false, 0, true);
    safety_regulator_finish_apply(regulatorRequestState, snapshot, false);
    hasRequest = false;
  }
  portEXIT_CRITICAL(&emergencyStopMux);
  if (notifyWorker) notify_power_worker();
  if (reportTimeout) SendMsg(TR(PWR_CMD_TIMEOUT_RELAYS_RELEASED, "Таймаут команды регулятора; локальные реле сняты"), ALARM_MSG);
  // [P7 п.3b] Ранний return (нет заявки после таймаута) - отчёт о сбросе сессии нужен уже здесь.
  if (ownerReset && !nbk_transition_reports_interruption()) {
    mode_warn_log_close_failed();
    SendMsg(TR(PWR_SESSION_ABORTED_REGULATOR_FAILURE, "Сессия прервана: отказ регулятора нагрева. Требуется повторный запуск."), ALARM_MSG);
  }
  if (!hasRequest) return;

  portENTER_CRITICAL(&emergencyStopMux);
  const bool allowedBefore = safety_regulator_snapshot_allowed(snapshot, heaterSafetyState);
  portEXIT_CRITICAL(&emergencyStopMux);
  bool success = allowedBefore;
  if (success) success = apply_regulator_mode_blocking(snapshot.mode, snapshot.powerGeneration);
  if (success && snapshot.hasVoltage) {
    success = apply_regulator_voltage_blocking(snapshot.voltage, snapshot.powerGeneration);
  }

  portENTER_CRITICAL(&emergencyStopMux);
  const bool timedOut = safety_regulator_expire_request(
    regulatorRequestState, snapshot.generation, millis()
  );
  const bool allowedAfter = safety_regulator_snapshot_allowed(snapshot, heaterSafetyState);
  success = success && allowedAfter && !timedOut;
  safety_regulator_finish_apply(regulatorRequestState, snapshot, success);
  const SafetyRegulatorFailureAction failureAction = safety_regulator_failure_action(
    snapshot,
    success,
    heaterSafetyState.emergencyLatched,
    heaterSafetyState.powerOn
  );
  if (failureAction == SAFETY_REGULATOR_FAILURE_TERMINATE_SLEEP) {
    terminate_sleep_fault_locked(millis());
  } else if (failureAction == SAFETY_REGULATOR_FAILURE_FAIL_CLOSE) {
      ownerReset = fail_close_regulator_locked(millis(), true);
      notifyWorker = true;
  }
  // verify=false: команда сна в обесточенный регулятор - молчание не отказ.
  reportTimeout = timedOut && snapshot.verify;
  reportFailure = snapshot.verify && !success && !timedOut && allowedBefore && allowedAfter &&
                  !heaterSafetyState.emergencyLatched;
  portEXIT_CRITICAL(&emergencyStopMux);

  if (notifyWorker) notify_power_worker();
  if (reportTimeout) SendMsg(TR(PWR_BG_APPLY_TIMEOUT, "Таймаут фонового применения команды регулятора"), ALARM_MSG);
  if (reportFailure) SendMsg(TR(PWR_BG_APPLY_FAILED, "Фоновое применение команды регулятора завершилось ошибкой"), ALARM_MSG);
  // [P7 п.3b] См. аналогичный блок выше (после таймаута claim'а воркера).
  if (ownerReset && !nbk_transition_reports_interruption()) {
    mode_warn_log_close_failed();
    SendMsg(TR(PWR_SESSION_ABORTED_REGULATOR_FAILURE, "Сессия прервана: отказ регулятора нагрева. Требуется повторный запуск."), ALARM_MSG);
  }
}

#endif
