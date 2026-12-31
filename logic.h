#pragma once

#include <Arduino.h>
#include "Samovar.h"
#include "samovar_api.h"
#include "runtime_helpers.h"
#include "mode_common.h"
#include "program_io.h"

#ifdef SAMOVAR_USE_BLYNK
//#define BLYNK_PRINT Serial

#include <BlynkSimpleEsp32.h>
#endif
//**************************************************************************************************************
// Логика работы ректификационной колонны
//**************************************************************************************************************

//Получить подстроку через разделитель
String getValue(const String& data, char separator, int index) {
  int found = 0;
  int strIndex[] = { 0, -1 };
  int maxIndex = data.length() - 1;

  for (int i = 0; i <= maxIndex && found <= index; i++) {
    if (data.charAt(i) == separator || i == maxIndex) {
      ++found;
      strIndex[0] = strIndex[1] + 1;
      strIndex[1] = (i == maxIndex) ? i + 1 : i;
    }
  }
  return found > index ? data.substring(strIndex[0], strIndex[1]) : "";
}

// Получить объем отбора
float get_liquid_volume_by_step(float StepCount) {
  return (SamSetup.StepperStepMl > 0) ? (float)StepCount / SamSetup.StepperStepMl : 0;
}

// Получить скорость отбора
float get_liquid_rate_by_step(int StepperSpeed) {
  return round(get_liquid_volume_by_step(StepperSpeed) * 3.6 * 1000) / 1000.00;
}

// Получить скорость из расхода
float get_speed_from_rate(float volume_per_hour) {
  ActualVolumePerHour = volume_per_hour;
  float v = round(SamSetup.StepperStepMl * volume_per_hour * 1000 / 3.6) / 1000.00;
  if (v < 1) return 1;      // Минимальная скорость 1
  // [П6] Верхний зажим по образцу i2c_stepper_steps_from_rate (I2CStepper.h) - иначе
  // результат кастуется в uint16_t на вызывающей стороне и переполняется по кругу:
  // оператор задаёт скорость выше физического предела насоса, а мотор молча едет
  // с произвольной заниженной скоростью вместо ошибки/предупреждения.
  if (v > 65535) return 65535;
  return v;
}

#include "impurity_detector.h"

#include "alarm.h"

// [П3-6] Момент постановки статуса "программа завершена, работа на себя" (0 - неактивно).
volatile unsigned long program_done_hold_since = 0;
bool rectProgramCommandFailed = false;
static bool rectSecondPumpRunning = false;
static bool rectSecondPumpHeadsRow = false;
static bool rectSecondPumpHeadsFilling = false;
static bool rectSecondPumpPaused = false;
static uint32_t rectSecondPumpPausedVolume = 0;
static uint32_t rectSecondPumpTargetSteps = 0;

inline bool rect_second_i2c_pump_enabled() {
  I2CStepperDevice* pump = i2c_stepper_selected_pump();
  return SamSetup.UseSecondI2CPump && pump && pump->present;
}

inline void rect_fail_second_i2c_pump(const String& action) {
  rectProgramCommandFailed = true;
  request_emergency_stop(TR(LOGIC_I2C_PUMP_CMD_HEAD, "I2C-насос над ЦП: команда «") + action +
                         TR(LOGIC_I2C_PUMP_CMD_TAIL, "» не подтверждена после 10 отправок."));
}

inline bool rect_stop_second_i2c_pump_if_running() {
  if (!rectSecondPumpRunning) return true;
  if (!stop_second_i2c_pump()) return false;
  rectSecondPumpRunning = false;
  return true;
}

inline bool rect_apply_second_pump_for_row(const WProgram& row) {
  i2cStepperPumpRateOverride = 0.0f;  // скорость и направление оператора действуют до смены строки
  i2cStepperPumpDirOverride = 0;
  if (!rect_second_i2c_pump_enabled()) {
    if (!rect_stop_second_i2c_pump_if_running()) return false;
    rectSecondPumpHeadsRow = false;
    rectSecondPumpHeadsFilling = false;
    rectSecondPumpPaused = false;
    rectSecondPumpPausedVolume = 0;
    rectSecondPumpTargetSteps = 0;
    return true;
  }
  rectSecondPumpHeadsRow = false;
  rectSecondPumpHeadsFilling = false;
  rectSecondPumpPaused = false;
  rectSecondPumpPausedVolume = 0;
  rectSecondPumpTargetSteps = 0;
  if (row.WType == 'H') {
    rectSecondPumpHeadsRow = true;
    rectSecondPumpHeadsFilling = row.Volume > 0;
    I2CStepperDevice* pump = i2c_stepper_selected_pump();
    if (!pump || !pump->present || pump->config.stepsPerMl == 0) return false;
    rectSecondPumpTargetSteps = uint32_t(row.Volume) * pump->config.stepsPerMl;
    rectSecondPumpRunning = start_second_i2c_pump(row.Speed, row.Volume);
    return rectSecondPumpRunning;
  }
  if (program_type_one_of(row.WType, "BC")) {
    if (!(SamSetup.SecondI2CPumpRate > 0)) return false;
    rectSecondPumpRunning = start_second_i2c_pump(
        SamSetup.SecondI2CPumpRate, 0);
    return rectSecondPumpRunning;
  }
  return rect_stop_second_i2c_pump_if_running();
}

inline bool rect_pause_second_i2c_pump() {
  if (!rectSecondPumpRunning) return true;
  if (rectSecondPumpHeadsFilling) {
    I2CStepperDevice* pump = i2c_stepper_selected_pump();
    if (!pump || !pump->present || !i2c_stepper_refresh(*pump, true)) return false;
    rectSecondPumpPausedVolume = pump->status.remainingSteps;
  }
  if (!stop_second_i2c_pump()) return false;
  rectSecondPumpRunning = false;
  rectSecondPumpPaused = true;
  return true;
}

inline bool rect_resume_second_i2c_pump() {
  if (!rectSecondPumpPaused || !rect_second_i2c_pump_enabled()) return true;
  if (rectSecondPumpHeadsFilling && rectSecondPumpPausedVolume == 0) {
    rectSecondPumpPaused = false;
    return true;
  }
  const float rate = rectSecondPumpHeadsRow
      ? program[ProgramNum].Speed
      : SamSetup.SecondI2CPumpRate;
  rectSecondPumpRunning = rectSecondPumpHeadsFilling
      ? start_second_i2c_pump_steps(rate, rectSecondPumpPausedVolume)
      : start_second_i2c_pump(rate, 0);
  if (rectSecondPumpRunning) rectSecondPumpPaused = false;
  return rectSecondPumpRunning;
}

// Новая скорость I2C-насоса на головах: её показываем оператору, по ней же считаем время строки.
inline void rect_note_heads_pump_rate(float rate) {
  ActualVolumePerHour = rate;
  CurrrentStepperSpeed = (uint16_t)i2c_stepper_steps_from_rate(rate);
  program[ProgramNum].Time = program[ProgramNum].Volume / rate / 1000;
}

inline uint32_t rect_current_withdrawal_steps() {
  if (!rectSecondPumpHeadsRow || rectSecondPumpTargetSteps == 0) {
    return stepper_safe_get_current();
  }
  // Остановленный насос обнуляет свои счётчики, остаток на паузе помним сами.
  uint32_t remaining = rectSecondPumpPausedVolume;
  if (!rectSecondPumpPaused) {
    I2CStepperDevice* pump = i2c_stepper_selected_pump();
    if (!pump || !pump->present) return 0;
    remaining = pump->status.remainingSteps;
  }
  return remaining < rectSecondPumpTargetSteps
      ? rectSecondPumpTargetSteps - remaining
      : 0;
}

// Скорость, о которой сообщает I2C-насос голов (шагов/с).
inline uint32_t rect_heads_pump_speed() {
  I2CStepperDevice* pump = i2c_stepper_selected_pump();
  return pump && pump->present ? pump->status.currentSpeedStepsPerSec : 0;
}

// Получить объем жидкости, отобранной на текущей строке. Головы со вторым насосом
// качает I2C-насос, встроенный шаговик на этой строке стоит.
int get_liquid_volume() {
  if (rectSecondPumpHeadsRow && rectSecondPumpTargetSteps != 0) {
    return int(i2c_get_liquid_volume_by_step(rect_current_withdrawal_steps()));
  }
  return get_liquid_volume_by_step(stepper_safe_get_current());
}

inline bool rect_row_transition_requested(
    const WProgram& row,
    uint32_t targetSteps,
    uint32_t currentSteps,
    int16_t currentStartval,
    float steamTemp,
    float steamStartTemp) {
  // [Б3] Ветка currentStartval == SAMOVAR_STARTVAL_RECT_DONE недостижима: withdrawal()
  // делает ранний return при startval == SAMOVAR_STARTVAL_RECT_DONE, раньше чем
  // управление доходит до вызова этой функции.
  if (targetSteps != 0 && targetSteps <= currentSteps &&
      currentStartval == SAMOVAR_STARTVAL_RECT_RUNNING) {
    return true;
  }
  if (row.Temp == 0) return false;
  const float threshold =
      row.Temp > 0 && row.Temp < 20 ? row.Temp + steamStartTemp : row.Temp;
  return steamTemp > threshold;
}

// Функция для управления отбором
void withdrawal(void) {
  if (!PowerOn || alarm_event) return;
  if (startval == SAMOVAR_STARTVAL_RECT_DONE) {
    // [П3-6] Проверяем startval (core1, синхронно), не SamovarStatusInt=20 —
    // тот выставляется асинхронно из tick_status_fsm() на core0 с задержкой до ~1с.
    if (PROGRAM_DONE_AUTO_POWEROFF_MIN > 0 && program_done_hold_since > 0) {
      unsigned long poweroffDeadline = program_done_hold_since + (unsigned long)PROGRAM_DONE_AUTO_POWEROFF_MIN * 60000UL;
      if ((int32_t)(millis() - poweroffDeadline) >= 0) {
        run_program(PROGRAM_END);
      }
    }
    return;
  }
  if (!(SamovarStatusInt == SAMOVAR_STATUS_RECT_WITHDRAWAL || SamovarStatusInt == SAMOVAR_STATUS_RECT_AUTOPAUSE || SamovarStatusInt == SAMOVAR_STATUS_PAUSED)) return;

#ifdef USE_LUA
  if (program_type_at(ProgramNum) == 'L') {
    uint8_t nextProgram = PROGRAM_END;
    const LuaSequenceStageResult result = lua_sequence_stage_tick(
        millis(), static_cast<uint16_t>(program[ProgramNum].Time), nextProgram);
    if (result == LUA_SEQUENCE_STAGE_ADVANCE) {
      runtime_pair_end(UI_WAIT_LUA_KNOWN, RUNTIME_PAIR_ROW_CHANGE,
                       TR(LOGIC_LUA_OP_DONE, "Lua-операция завершена"), NOTIFY_MSG);
      run_program(nextProgram);
    }
    else if (result == LUA_SEQUENCE_STAGE_TIMEOUT) {
      runtime_pair_end(UI_WAIT_LUA_KNOWN, RUNTIME_PAIR_ERROR,
                       TR(LOGIC_LUA_OP_NOT_DONE, "Lua-операция не завершена"), ALARM_MSG);
      SendMsg(TR(LOGIC_LUA_TIMEOUT, "Lua не завершила операцию до тайм-аута"), ALARM_MSG);
      run_program(PROGRAM_END);
    } else if (result == LUA_SEQUENCE_STAGE_FAILED) {
      runtime_pair_end(UI_WAIT_LUA_KNOWN, RUNTIME_PAIR_ERROR,
                       TR(LOGIC_LUA_OP_FAILED, "Lua-операция завершилась с ошибкой"), ALARM_MSG);
      SendMsg(TR(LOGIC_LUA_ERROR, "Lua завершилась с ошибкой"), ALARM_MSG);
      run_program(PROGRAM_END);
    }
    return;
  }
#endif

  const uint8_t currentProgram = ProgramNum;
  const WProgram currentRow =
      currentProgram < ProgramLen ? program[currentProgram] : WProgram{};
  const ProgramType currentType = program_type_at(currentProgram);
  const float currentSteamTemp = SteamSensor.avgTemp;
  const float currentSteamStartTemp = SteamSensor.StartProgTemp;
  const uint32_t currentTargetSteps = TargetStepps;
  const uint32_t currentCompletedSteps = rect_current_withdrawal_steps();
  const int16_t currentStartval = startval;
  const bool detectorWaitWasActive = program_Wait;
  const bool pauseWasActive = PauseOn;

  body_temp_avg_tick();

  // ОБРАБОТКА ДЕТЕКТОРА ПРИМЕСЕЙ
  process_impurity_detector();
  if ((!detectorWaitWasActive && program_Wait) ||
      (!pauseWasActive && PauseOn)) return;

  //Определяем, что необходимо сменить режим работы
  //По завершению паузы
  if (program_Pause) {
    // [C-13] overflow-safe: беззнаковая разность корректна при переполнении millis()
    if ((int32_t)(millis() - t_min) >= 0) {
      t_min = 0;
      menu_samovar_start();
    }
    return;
  }

  ProgramWaitType currentWaitType = PROGRAM_WAIT_NONE;
  if (program_Wait && !copy_program_wait_type(currentWaitType)) {
    SendMsg(TR(LOGIC_AUTOPAUSE_BUSY_SKIP, "Тип автоматической паузы занят. Проверка отбора пропущена."), WARNING_MSG);
    return;
  }

  // [Ф3] Отложенный захват Т тела (см. run_program: строка B/C с ненулевой мощностью).
  // Пока Т тела == 0, паузы по датчикам не ставятся (условие sensor.BodyTemp > 0).
  if (program_type_one_of(currentType, "BC") && SteamSensor.BodyTemp == 0 && body_temp_capture_deadline > 0 &&
      (is_steam_stable() || (int32_t)(millis() - body_temp_capture_deadline) >= 0)) {
    body_temp_capture_deadline = 0;
    set_body_temp();
  }

  //По достижению шаговика цели
  CurrrentStepps = currentCompletedSteps;

  if (!program_Wait && !PauseOn && rect_row_transition_requested(
        currentRow,
        currentTargetSteps,
        currentCompletedSteps,
        currentStartval,
        currentSteamTemp,
        currentSteamStartTemp)) {
    menu_samovar_start();
    return;
  }

  bool hasTwoNextPrograms = currentProgram + 2 < ProgramLen;

  // Общая логика паузы отбора по датчику температуры (пар/царга): 1:1 перенесена из
  // прежних раздельных блоков «по пару» и «по царге», отличавшихся только сенсором,
  // типом паузы и текстом сообщений. Возвращает false там, где исходный код делал
  // return из withdrawal() (тип паузы занят), иначе true.
  auto handlePauseBySensor = [&](DSSensor& sensor, ProgramWaitType waitType, const char* sensorLabel) -> bool {
    float c_temp = sensor.BodyTemp;  // датчик уже приведён к шкале с учетом настройки коррекции давления
    //Возвращаем колонну в стабильное состояние, если работает программа отбора тела и температура вышла за пределы или корректируем пределы
    // [Ф1] Вылет за уставку (SetTemp) <= 0 - контроль по этому датчику выключен: с нулём
    // условие "текущая >= тело + 0" истинно сразу после захвата Т тела (заводской дефолт
    // profile_setup_fields.h), и строка либо виснет в паузе, либо переставляет Т тела
    // на каждом проходе loop().
    if (program_type_one_of(currentType, "BC") && sensor.SetTemp > 0 && (sensor.avgTemp >= c_temp + sensor.SetTemp) && sensor.BodyTemp > 0) {
#ifdef USE_BODY_TEMP_AUTOSET
      // [Ф4] Автоподъём Т тела ограничен BODY_TEMP_AUTOSET_MAX_RISE от первого захвата в
      // строке (body_temp_autoset_allowed) - иначе медленный рост примесей за длинную
      // первую строку тела целиком впитывается в порог всех следующих строк.
      const bool autosetAllowed = body_temp_autoset_allowed();
      //Если строка программы - предзахлеб и после есть еще две строки с отбором тела, то корректируем Т тела
      if (autosetAllowed && hasTwoNextPrograms && currentType == 'C' &&
          program_type_one_of(program_type_at(currentProgram + 1), "BCP") &&
          program_type_one_of(program_type_at(currentProgram + 2), "BC")) {
        set_body_temp();
      }
      //Если это первая строка с телом после голов (в т.ч. через строки паузы P) - корректируем Т тела
      else if (autosetAllowed && is_first_body_program_after_heads(currentProgram, currentType)) {
        set_body_temp();
      } else
#endif
        //ставим отбор на паузу, если еще не стоит, и задаем время ожидания
        if (!PauseOn && !program_Wait) {
          if (!set_program_wait_type(waitType, pdMS_TO_TICKS(500))) {
            SendMsg(String(TR(LOGIC_PAUSE_SET_FAIL_HEAD, "Не удалось установить паузу по ")) + sensorLabel + TR(LOGIC_PAUSE_TYPE_BUSY_TAIL, ": тип паузы занят."), WARNING_MSG);
            return false;
          }
          program_Wait = true;
          // Сбрасываем детектор при постановке на паузу - после снятия с паузы сохраненная скорость станет новой базовой
          reset_impurity_detector();
          pause_withdrawal(true);
          if (PauseOn) runtime_pair_begin(
              waitType == PROGRAM_WAIT_STEAM ? UI_WAIT_RECT_STEAM : UI_WAIT_RECT_PIPE,
              TR(LOGIC_AUTOPAUSE_TAIL, "Автоматическая пауза отбора"), WARNING_MSG);
          t_min = millis() + sensor.Delay * 1000;
          set_buzzer(true);
          SendMsg(String(TR(LOGIC_PAUSE_BY, "Пауза по ")) + sensorLabel, WARNING_MSG);
          RowStopPauseCount++;
          apply_row_stop_pause_policy();
        }
      // если время вышло, еще раз пытаемся дождаться
      // [C-13] overflow-safe
      if ((int32_t)(millis() - t_min) >= 0 && sensor.avgTemp >= c_temp + sensor.SetTemp) {
        t_min = millis() + sensor.Delay * 1000;
      }
    // [L-1/M-31] Ветка возобновления паузы: снимаем ТОЛЬКО паузу этого типа ожидания.
    // Без этой проверки ветка срабатывала бы при любом program_Wait_Type (включая паузу
    // другого сенсора и "(Детектор)"), снимала чужую паузу, а соответствующая ветка тут
    // же ставила её снова → осцилляция каждые Delay сек (спам, зуммер, пуски насоса).
    // [C-13] overflow-safe: t_min > 0 — сентинель "таймер установлен"; (int32_t)(millis()-t_min) >= 0 — истёк
    // [Ф1] SetTemp <= 0 (контроль выключили во время паузы) - пауза этого типа снимается по таймеру.
    } else if (program_type_one_of(currentType, "BC") && (sensor.SetTemp <= 0 || sensor.avgTemp < c_temp + sensor.SetTemp - PAUSE_RESUME_HYSTERESIS_DELTA) && t_min > 0 && (int32_t)(millis() - t_min) >= 0 && program_Wait && currentWaitType == waitType) {
      //продолжаем отбор
      SendMsg((TR(LOGIC_RESUME_AFTER_AUTOPAUSE, "Продолжаем отбор после автоматической паузы")), NOTIFY_MSG);
      t_min = 0;
      program_Wait = false;
      pause_withdrawal(false);
      if (!PauseOn) runtime_pair_end(
          waitType == PROGRAM_WAIT_STEAM ? UI_WAIT_RECT_STEAM : UI_WAIT_RECT_PIPE,
          RUNTIME_PAIR_RESUMED, TR(LOGIC_TAKEOFF_RESUMED, "Отбор возобновлён"), NOTIFY_MSG);
      // После возобновления с паузы устанавливаем сохраненную скорость как базовую для детектора
      // [П3-1] Базой становится CurrentBaseSpeedRate (через set_pump_speed с updateBase=true),
      // program[].Speed больше не перезаписываем - строка программы не портится.
      if (SamSetup.useautospeed && currentProgram < PROGRAM_MAX && CurrrentStepperSpeed > 0) {
        impurityDetector.correctionFactor = 1.0f;
        impurityDetector.lastCorrectionTime = millis();
        set_pump_speed(CurrrentStepperSpeed, true, true, uiWithdrawalControlSource);
      }
    }
    return true;
  };

  if (!handlePauseBySensor(SteamSensor, PROGRAM_WAIT_STEAM, TR(LOGIC_LABEL_T_STEAM, "Т пара"))) return;
  if (!handlePauseBySensor(PipeSensor, PROGRAM_WAIT_PIPE, TR(LOGIC_LABEL_T_PIPE, "Т царги"))) return;

  // Пауза детектора: после истечения таймера И устоявшегося тренда возобновляем отбор
  // [L-1/M-31] Эта ветка уже проверяла program_Wait_Type == "(Детектор)" — это корректно.
  // [C-13] overflow-safe: t_min > 0 — сентинель; (int32_t)(millis()-t_min) >= 0 — истёк
  // [П3-4] detector_trend_settled() — тренд, обновлявшийся все время паузы (см. process_impurity_detector),
  // должен опуститься ниже порога восстановления, иначе резюме отбора вернёт колонну сразу в критику.
  if (program_Wait && currentWaitType == PROGRAM_WAIT_DETECTOR && t_min > 0 && (int32_t)(millis() - t_min) >= 0 && detector_trend_settled()) {
    SendMsg((TR(LOGIC_DETECTOR_RESUME, "Детектор: Продолжаем отбор после паузы")), NOTIFY_MSG);
    t_min = 0;
    program_Wait = false;
    pause_withdrawal(false);
    if (!PauseOn) runtime_pair_end(UI_WAIT_RECT_DETECTOR, RUNTIME_PAIR_RESUMED,
                                   TR(LOGIC_TAKEOFF_RESUMED, "Отбор возобновлён"), NOTIFY_MSG);
    detector_on_auto_resume();
  }
  vTaskDelay(10 / portTICK_PERIOD_MS);
}

// Калибровка насоса
PumpCalibrationResult pump_calibrate(int stpspeed) {
  if (startval != SAMOVAR_STARTVAL_IDLE && startval != SAMOVAR_STARTVAL_CALIBRATION) {
    return PUMP_CALIBRATION_INVALID_STATE;
  }

  if (stpspeed == 0) {
    startval = SAMOVAR_STARTVAL_IDLE;
    //Сохраняем полученное значение калибровки
    int32_t currentSteps = stepper_safe_get_current();
    uint32_t stepsPerMl = (currentSteps > 0) ? (uint32_t)round((float)currentSteps / 100) : 0;
    stopService();
    stepper_safe_stop();
    if (stepsPerMl == 0 || stepsPerMl > UINT16_MAX) {
      SendMsg(TR(LOGIC_PUMP_CAL_BAD_STEPS, "Ошибка калибровки помпы: неверное количество шагов"), ALARM_MSG);
      return PUMP_CALIBRATION_INVALID_RESULT;
    }
    SetupEEPROM profileCandidate{};
    profileCandidate = SamSetup;
    profileCandidate.StepperStepMl = (uint16_t)stepsPerMl;
    const PersistResult persistResult = save_profile_nvs(profileCandidate);
    if (persistResult == PERSIST_OK) {
      // [T29] см. configMux в Samovar.ino - без спинлока async_tcp мог бы
      // прочитать SamSetup наполовину скопированной.
      portENTER_CRITICAL(&configMux);
      SamSetup = profileCandidate;
      portEXIT_CRITICAL(&configMux);
    } else {
      String message = TR(LOGIC_PUMP_CAL_NOT_SAVED_HEAD, "Калибровка помпы не сохранена: ");
      message += persist_result_code(persistResult);
      message += TR(LOGIC_PUMP_CAL_NOT_SAVED_TAIL, ". Результат потерян, повторите калибровку.");
      SendMsg(message, ALARM_MSG);
      return PUMP_CALIBRATION_PROFILE_PERSIST_FAILED;
    }
  } else {
    CurrrentStepperSpeed = stpspeed;
    startval = SAMOVAR_STARTVAL_CALIBRATION;
    //крутим двигатель, пока не остановят
    if (!stepper_safe_get_state()) stepper_safe_set_current(0);
    stepper_safe_set_max_speed(stpspeed);
    stepper_safe_set_target(999999999);
    startService();
  }
  return PUMP_CALIBRATION_OK;
}

// Пауза отбора
void pause_withdrawal(bool Pause) {
  if (Samovar_Mode != SAMOVAR_RECTIFICATION_MODE) return;
  if (!stepper_safe_get_state() && !PauseOn && !rectSecondPumpRunning) return;
  // Возобновление отбора запрещено после аварии и при выключенном нагреве. Гейт стоит
  // до присваивания PauseOn, иначе флаг паузы и SamovarStatusInt разъезжаются: снаружи
  // (кнопка «Питание», Lua) питание может быть снято без аварии и без сброса статуса.
  if (!Pause && (!PowerOn || alarm_event)) return;
  PauseOn = Pause;
  if (Pause) {
    // Головы со вторым насосом: цель и пройденные шаги принадлежат I2C-насосу,
    // встроенный шаговик стоит, и его нули затёрли бы цель строки.
    if (!rectSecondPumpHeadsRow) {
      TargetStepps = stepper_safe_get_target();
      CurrrentStepps = stepper_safe_get_current();
    }
    if (CurrrentStepperSpeed < 1) CurrrentStepperSpeed = (uint16_t)max(1, (int)abs((int)stepper_safe_get_speed()));
    stopService();
    stepper_safe_stop();
    if (!rect_pause_second_i2c_pump()) {
      rect_fail_second_i2c_pump(TR(LOGIC_ACTION_PAUSE, "пауза"));
    }
  } else {
    if (!rect_resume_second_i2c_pump()) {
      rect_fail_second_i2c_pump(TR(LOGIC_ACTION_RESUME, "продолжение"));
      return;
    }
    runtime_pair_end(UI_WAIT_MANUAL_RECT, RUNTIME_PAIR_RESUMED,
                     TR(LOGIC_TAKEOFF_RESUMED, "Отбор возобновлён"), NOTIFY_MSG);
    rectManualPauseActive = false;
    // Цель I2C-насоса, переданная встроенному шаговику, погнала бы его на головах.
    if (rectSecondPumpHeadsRow) return;
    stepper_safe_set_max_speed(CurrrentStepperSpeed);
    stepper_safe_set_current(CurrrentStepps);
    stepper_safe_set_target(TargetStepps);
    startService();
  }
}

// [P2 п.6][Ревью] Общая точка входа в ручную паузу: консолидирует шаги, ранее
// продублированные в Samovar.ino (case SAMOVAR_PAUSE) - паузу отбора (pause_withdrawal,
// no-op вне ректификации) и ветку ручной паузы пива (гейтит нагрев в beer.h через
// beerManualPause). Используется также из Blynk V13 и Menu.ino menu_pause(), симметрично
// resume_from_pause(), чтобы три точки входа не расходились логикой.
void enter_manual_pause() {
  pause_withdrawal(true);
  if (Samovar_Mode == SAMOVAR_RECTIFICATION_MODE && PauseOn &&
      !program_Wait && !program_Pause) {
    rectManualPauseActive = true;
    runtime_pair_begin(UI_WAIT_MANUAL_RECT, TR(LOGIC_MANUAL_PAUSE_TAKEOFF, "Ручная пауза отбора"), NOTIFY_MSG);
  }
  if (Samovar_Mode == SAMOVAR_BEER_MODE && startval > SAMOVAR_STARTVAL_BEER_START) {
    if (!beerManualPause) {
      beerManualPause = true;
      runtime_pair_begin(UI_WAIT_MANUAL_BEER, TR(LOGIC_MANUAL_PAUSE_MASH, "Ручная пауза затирания"), NOTIFY_MSG);
      const char type = current_program_type();
      if (type == 'A' || type == 'L') {
        SendMsg(TR(LOGIC_MASH_PAUSE_NEXT_STEP, "Пауза будет применена на ближайшем шаге затирания."), NOTIFY_MSG);
      } else {
        SendMsg(TR(LOGIC_MASH_PAUSED, "Затирание поставлено на паузу."), NOTIFY_MSG);
      }
    }
  }
}

// [P7 п.4][P2 п.6] Общая точка возобновления после паузы: консолидирует шаги, ранее
// продублированные в Samovar.ino (case SAMOVAR_CONTINUE) - снятие паузы отбора, сброс
// таймера/типа ожидания, уведомление детектора примесей о ручном возобновлении и снятие
// ручной паузы пива (симметрично её установке в enter_manual_pause()). Используется также
// из Blynk V13 и Menu.ino menu_pause(), чтобы три точки входа не расходились логикой.
void resume_from_pause() {
  ProgramWaitType previousWait = PROGRAM_WAIT_NONE;
  const bool hadAutoWait = program_Wait;
  if (hadAutoWait && !copy_program_wait_type(previousWait)) {
    SendMsg(TR(LOGIC_AUTOPAUSE_RESET_FAIL, "Не удалось сбросить тип автоматической паузы."), WARNING_MSG);
    return;
  }
  pause_withdrawal(false);
  if (hadAutoWait && !PauseOn) {
    if (previousWait == PROGRAM_WAIT_STEAM || previousWait == PROGRAM_WAIT_PIPE || previousWait == PROGRAM_WAIT_DETECTOR) {
      runtime_pair_end(previousWait == PROGRAM_WAIT_STEAM ? UI_WAIT_RECT_STEAM :
                       previousWait == PROGRAM_WAIT_PIPE ? UI_WAIT_RECT_PIPE : UI_WAIT_RECT_DETECTOR,
                       RUNTIME_PAIR_RESUMED, TR(LOGIC_TAKEOFF_RESUMED, "Отбор возобновлён"), NOTIFY_MSG);
    }
  }
  t_min = 0;
  program_Wait = false;
  if (!set_program_wait_type(PROGRAM_WAIT_NONE, pdMS_TO_TICKS(500))) {
    SendMsg(TR(LOGIC_AUTOPAUSE_RESET_FAIL, "Не удалось сбросить тип автоматической паузы."), WARNING_MSG);
  }
  detector_on_manual_resume();
  if (Samovar_Mode == SAMOVAR_BEER_MODE && beerManualPause) {
    beerManualPause = false;
    runtime_pair_end(UI_WAIT_MANUAL_BEER, RUNTIME_PAIR_RESUMED,
                     TR(LOGIC_MASH_RESUMED_TAIL, "Затирание продолжено"), NOTIFY_MSG);
    SendMsg(TR(LOGIC_MASH_RESUMED_MSG, "Затирание продолжено."), NOTIFY_MSG);
  }
}

// Установить скорость насоса
void set_pump_speed(float pumpspeed, bool continue_process, bool updateBase,
                    UiControlSource source) {
  if (pumpspeed < 1) return;
  if (!(SamovarStatusInt == SAMOVAR_STATUS_RECT_WITHDRAWAL || SamovarStatusInt == SAMOVAR_STATUS_RECT_AUTOPAUSE || SamovarStatusInt == SAMOVAR_STATUS_PAUSED)) return;

  // Головы со вторым насосом: отбор ведёт I2C-насос, встроенный шаговик стоит. Детектор
  // на головах только наблюдает, поэтому сюда приходит лишь команда оператора.
  if (rectSecondPumpHeadsRow) {
    const float rate = get_liquid_rate_by_step(pumpspeed);
    const float i2cSpeed = i2c_stepper_steps_from_rate(rate);
    if (i2cSpeed < 1.0f || i2cSpeed > I2CSTEPPER_V3_MAX_SPEED_STEPS_PER_SEC) {
      SendMsg(TR(LOGIC_I2C_PUMP_SPEED_RANGE, "I2C-насос: скорость вне его пределов, оставлена прежняя."), WARNING_MSG);
      return;
    }
    if (!i2c_stepper_override_pump_rate(rate, i2cStepperPumpDirOverride)) {
      rect_fail_second_i2c_pump(TR(LOGIC_ACTION_SPEED, "скорость"));
      return;
    }
    rect_note_heads_pump_rate(rate);
    if (updateBase) CurrentBaseSpeedRate = rate;
    ui_note_withdrawal_control_source(source);
    return;
  }

  bool cp = continue_process;
  if (!stepper_safe_get_state()) cp = false;

  CurrrentStepperSpeed = pumpspeed;
  ActualVolumePerHour = get_liquid_rate_by_step(CurrrentStepperSpeed);
  // [П3-1] Внешнее/пользовательское изменение скорости обновляет базу детектора.
  // Корректирующие вызовы самого детектора передают updateBase=false.
  if (updateBase && ActualVolumePerHour > 0) CurrentBaseSpeedRate = ActualVolumePerHour;

  stopService();
  stepper_safe_set_max_speed(CurrrentStepperSpeed);
  stepper_safe_set_target(stepper_safe_get_target());
  //Пересчитываем время отбора этой строки программы на текущую скорость
  if (ActualVolumePerHour == 0) program[ProgramNum].Time = 65535;
  else
    program[ProgramNum].Time = program[ProgramNum].Volume / ActualVolumePerHour / 1000;
  if (cp)
    startService();
  ui_note_withdrawal_control_source(source);
}

// Получить температуру с выбранного датчика для режима пива
float getBeerCurrentTemp() {
  if (SamovarStatusInt != SAMOVAR_STATUS_BEER) return 0.0;
  
  switch (program[ProgramNum].TempSensor) {
    case 0:
      return TankSensor.avgTemp;
    case 1:
      return WaterSensor.avgTemp;
    case 2:
      return PipeSensor.avgTemp;
    case 3:
      return SteamSensor.avgTemp;
    case 4:
      return ACPSensor.avgTemp;
    default:
      return TankSensor.avgTemp;
  }
}

String get_distiller_status_text() {
  String local;
  if (ProgramNum < ProgramLen) {
    local = TR(LOGIC_PRG_NUM, "Прг №") + String(ProgramNum + 1) + TR(LOGIC_DIST_MODE_SEP, "; Режим дистилляции");
  } else {
    local = TR(LOGIC_DIST_PROGRAMS_DONE, "Программы выполнены, отбор до T куба ") + String(SamSetup.DistTemp, 1) + TR(LOGIC_DIST_MODE_DEG, "°; Режим дистилляции");
  }
  if (PowerOn) {
    if (dist_row_prediction_available()) {
      local += TR(LOGIC_DIST_ROW_LEFT, "; Строка: осталось ") + String(get_dist_remaining_time(), 1) +
          TR(LOGIC_OF_APPROX, " из ~") + String(get_dist_row_predicted_total_time(), 1) + TR(LOGIC_UNIT_MIN, " мин");
    } else {
      local += TR(LOGIC_DIST_ROW_FORECAST_WAIT, "; Прогноз строки: ожидание данных");
    }
    if (dist_process_prediction_available()) {
      local += TR(LOGIC_DIST_PROCESS_LEFT, "; До завершения осталось: ") +
          String(get_dist_process_remaining_time(), 1) + TR(LOGIC_UNIT_MIN, " мин");
      local += TR(LOGIC_DIST_TOTAL, "; Всего:") +
          String(get_dist_predicted_total_time(), 1) + TR(LOGIC_UNIT_MIN, " мин");
    } else {
      local += TR(LOGIC_DIST_PROCESS_FORECAST_WAIT, "; Прогноз процесса: ожидание кипения/данных");
    }
  }
  return local;
}

String get_bk_status_text() {
  return F(TR(LOGIC_BK_MODE, "Режим бражной колонны"));
}

String get_nbk_status_text() {
  String local;
  if (startval == SAMOVAR_STARTVAL_NBK_RUNNING) {
    local = TR(LOGIC_PRG_NUM, "Прг №") + String(ProgramNum + 1) + "; ";
    ProgramType nbkProgramType = current_program_type();
    if (nbkProgramType == 'H') {
      local = local + TR(LOGIC_NBK_STAGE_H, "Прогрев");
    } else if (nbkProgramType == 'S') {
      local = local + TR(LOGIC_NBK_STAGE_S, "Настройка");
    } else if (nbkProgramType == 'O') {
      local = local + TR(LOGIC_NBK_STAGE_O, "Оптимизация");
    } else if (nbkProgramType == 'W') {
      local = local + TR(LOGIC_NBK_STAGE_W, "Работа");
    }
  }
  return local;
}

String get_beer_status_text() {
#ifdef SAM_BEER_PRG
  String local = TR(LOGIC_PRG_NUM, "Прг №") + String(ProgramNum + 1) + "; ";
#else
  String local = "";
#endif
  // [P2 п.6] Индикатор ручной паузы затирания.
  if (beerManualPause) local += TR(LOGIC_BEER_ON_PAUSE, "На паузе; ");
  // [P2 п.9] Индикатор ожидания подтверждения пропуска охлаждения на горячем сусле.
  // extern: beer.h (где определена переменная) подключается позже logic.h в Samovar.ino.
  extern uint8_t beerSkipConfirmProgramNum;
  extern unsigned long beerSkipConfirmDeadlineMs;
  if (beerSkipConfirmProgramNum == ProgramNum &&
      (int32_t)(millis() - beerSkipConfirmDeadlineMs) < 0) local += TR(LOGIC_BEER_WAIT_SKIP_COOL, "Ожидание подтверждения пропуска охлаждения; ");
  ProgramType currentType = current_program_type();
  if (startval == SAMOVAR_STARTVAL_BEER_HEATING && currentType == 'M') {
    float currentTemp = getBeerCurrentTemp();
    local = local + TR(LOGIC_BEER_HEAT_TO_MALT, "Разогрев до температуры засыпи солода");
    if (currentTemp < program[ProgramNum].Temp - 0.5) {
      local += TR(LOGIC_CUR_T, "; Текущая Т: ") + String(currentTemp) + "°";
    }
  } else if (startval == SAMOVAR_STARTVAL_BEER_WAIT_MALT && currentType == 'M') {
    local = local + TR(LOGIC_BEER_WAIT_MALT, "Ожидание засыпи солода");
  } else if (currentType == 'P') {
    if (begintime == 0) {
      float currentTemp = getBeerCurrentTemp();
      local = local + TR(LOGIC_BEER_PAUSE, "Пауза ") + String(program[ProgramNum].Temp) + TR(LOGIC_BEER_DEG_HEATING, "°; Разогрев");
      if (currentTemp < program[ProgramNum].Temp - 0.5) {
        local += TR(LOGIC_CUR_T, "; Текущая Т: ") + String(currentTemp) + "°";
      }
    } else {
      local = local + TR(LOGIC_BEER_PAUSE, "Пауза ") + String(program[ProgramNum].Temp) + "°";
    }
  } else if (currentType == 'C') {
    float currentTemp = getBeerCurrentTemp();
    local = local + TR(LOGIC_BEER_COOL_TO, "Охлаждение до ") + String(program[ProgramNum].Temp);
    if (currentTemp > program[ProgramNum].Temp + 0.5) {
      local += TR(LOGIC_CUR_T, "; Текущая Т: ") + String(currentTemp) + "°";
    }
  } else if (currentType == 'W') {
    local = local + TR(LOGIC_BEER_WAIT_PRESS_NEXT, "Ожидание. Нажмите 'Следующая программа'; ");
  } else if (currentType == 'A') {
    // [Пиво 02.09 A7] Питание выключится только если строка последняя - иначе программа продолжится дальше.
    const bool isLastProgramLine = (ProgramNum + 1 >= ProgramLen) || program_type_empty(program_type_at(ProgramNum + 1));
    local = local + TR(LOGIC_BEER_AUTOCAL, "Автокалибровка. После завершения ") +
            (isLastProgramLine ? TR(LOGIC_BEER_AUTOCAL_POWER_OFF, "питание будет выключено") : TR(LOGIC_BEER_AUTOCAL_NEXT_LINE, "переход к следующей строке"));
  } else if (currentType == 'B') {
    if (begintime == 0) {
      local = local + TR(LOGIC_BEER_BOIL_HEATING, "Кипячение - нагрев");
    } else {
      local = local + TR(LOGIC_BEER_BOIL, "Кипячение ") + String(program[ProgramNum].Time) + TR(LOGIC_UNIT_MIN, " мин");
    }
  } else if (currentType == 'F') {
    if (PowerOn) {
      float currentTemp = getBeerCurrentTemp();
      local = local + TR(LOGIC_BEER_FERM_HOLD, "Ферментация; Поддерж. Т=") + String(program[ProgramNum].Temp) + "°";
      local += TR(LOGIC_CUR_SHORT, "; Тек: ") + String(currentTemp) + "°";
      if (heater_state) {
        local += TR(LOGIC_PAREN_HEATING, " (Нагрев)");
      } else {
        local += TR(LOGIC_PAREN_THERMOSTAT, " (Термостатирование)");
      }
    } else {
      local = local + TR(LOGIC_BEER_FERM_STOPPED, "Ферментация (остановлена)");
    }
  } else if (currentType == 'L') {
    local = local + TR(LOGIC_RUNNING_LUA_SCRIPT, "Выполнение Lua скрипта");
  }

  if (PowerOn && program_type_one_of(currentType, "PBF") && begintime > 0) {
    // [P2 п.5+6] Прогресс считается по времени "в работе": простой (ручная
    // пауза и/или выход за гистерезис на 'P') не засчитывается в выдержку строки.
    float elapsedMs = (float)(millis() - begintime) - (float)beerStageIdleAccumMs;
    if (elapsedMs < 0) elapsedMs = 0;
    float progress = (elapsedMs / (program[ProgramNum].Time * 60 * 1000)) * 100;
    if (progress > 100) progress = 100;
    if (progress < 0) progress = 0;
    local += TR(LOGIC_PROGRESS, "; Прогресс: ") + String(progress, 1) + "%";
  }
  return local;
}

// Остановка любого процесса с общим набором действий
void stop_process(String reason) {
  SamovarStatusInt = SAMOVAR_STATUS_IDLE;
  set_power(false);
  reset_sensor_counter();
  SendMsg(reason, NOTIFY_MSG);
}

// Решает переходы FSM статуса: применяет ровно одно из шести присваиваний
// SamovarStatusInt за тик (если условие подошло). Текст статуса не строит - см.
// format_status_fsm_text(), которая содержит дословно те же условия и вызывается
// раньше (из tick_status_fsm()), поэтому видит состояние ДО перехода - точно так
// же, как раньше, когда текст и переход собирались в одной ветке.
// stepperState/nbkTransitionActive читаются РОВНО ОДИН РАЗ за тик в tick_status_fsm()
// и передаются сюда тем же значением, что и в format_status_fsm_text() - иначе между
// двумя отдельными вызовами stepper_safe_get_state()/nbk_transition_active() состояние
// (двигателем управляет прерывание) могло бы разойтись между текстом и переходом.
void decide_status_fsm(bool stepperState, bool nbkTransitionActive) {
  if (!PowerOn && SamovarStatusInt == SAMOVAR_STATUS_IDLE) {
    // "Выключено" - переход не требуется.
  } else if (PowerOn && startval == SAMOVAR_STARTVAL_RECT_RUNNING && !PauseOn && !program_Wait) {
    SamovarStatusInt = SAMOVAR_STATUS_RECT_WITHDRAWAL;
  } else if (PowerOn && startval == SAMOVAR_STARTVAL_RECT_RUNNING && program_Wait) {
    SamovarStatusInt = SAMOVAR_STATUS_RECT_AUTOPAUSE;
  } else if (PowerOn && startval == SAMOVAR_STARTVAL_RECT_DONE) {
    SamovarStatusInt = SAMOVAR_STATUS_RECT_PROGRAM_DONE;
  } else if (PowerOn && startval == SAMOVAR_STARTVAL_CALIBRATION) {
    SamovarStatusInt = SAMOVAR_STATUS_RECT_CALIBRATION;
  } else if (PauseOn) {
    SamovarStatusInt = SAMOVAR_STATUS_PAUSED;
  } else if (PowerOn && Samovar_Mode == SAMOVAR_SUVID_MODE) {
    // Сувид живёт со статусом 0 - переход не требуется (см. smoke_suvid_mode_fixes.py).
  } else if (PowerOn && startval == SAMOVAR_STARTVAL_IDLE && !stepperState) {
    // [PKG-B п.2] При активном nbk-переходе (в т.ч. мягком финише FINISH_WAIT: нагрев ещё
    // включён, startval=0) НЕ захватываем статус 50 — иначе finishOwnerValid (требует
    // SamovarStatusInt==0) ложнеет и мягкий финиш срывается в аварийное отключение нагрева.
    // nbk_transition_active() истинна только в режиме НБК, ректификацию это не затрагивает.
    if (SamovarStatusInt != SAMOVAR_STATUS_RECT_STABILIZING && SamovarStatusInt != SAMOVAR_STATUS_RECT_STABLE && !nbkTransitionActive && Samovar_Mode != SAMOVAR_LUA_MODE) {
      SamovarStatusInt = SAMOVAR_STATUS_RECT_ACCEL;
    }
    // LUA-заглушка / "Разгон завершен" / "Стабилизация завершена" - только текст,
    // переход не требуется.
  }
  // else: catch-all (mode_status_by_status) - переход не требуется.
}

// Формирует текст статуса FSM по текущим runtime-переменным. Условия здесь -
// дословная копия ветвления decide_status_fsm(), но без побочных эффектов на
// SamovarStatusInt. Вызывается из tick_status_fsm() ДО decide_status_fsm() -
// поэтому видит SamovarStatusInt ещё СТАРЫМ (как раньше, когда текст и переход
// собирались в одной ветке: строка текста читалась до присваивания состояния).
// stepperState/nbkTransitionActive - см. комментарий у decide_status_fsm(): то же самое
// значение за тик, прочитанное один раз в tick_status_fsm().
String format_status_fsm_text(bool stepperState, bool nbkTransitionActive) {
  // Строим статус в локальную переменную; под замком (в tick_status_fsm) — только
  // финальное присваивание кэша.
  String local;
  // Если питание выключено и нет активного режима - показываем "Выключено"
  if (!PowerOn && SamovarStatusInt == SAMOVAR_STATUS_IDLE) {
    local = F(TR(LOGIC_STATUS_OFF, "Выключено"));
  } else if (PowerOn && startval == SAMOVAR_STARTVAL_RECT_RUNNING && !PauseOn && !program_Wait) {
    local = TR(LOGIC_PRG_NUM, "Прг №") + String(ProgramNum + 1);
  } else if (PowerOn && startval == SAMOVAR_STARTVAL_RECT_RUNNING && program_Wait) {
    int s = 0;
    // [C-13] overflow-safe: t_min ещё в будущем если (int32_t)(t_min - millis()) > 10.
    //        millis() читаем один раз в локаль, иначе второй вызов мог бы дать
    //        отрицательный остаток между двумя замерами.
    int32_t rem = (int32_t)(t_min - millis());
    if (rem > 10) {
      s = rem / 1000;
    }
    String waitTypeText;
    if (!copy_program_wait_type_text(waitTypeText)) {
      waitTypeText = F(TR(LOGIC_PAREN_ERROR, "(ошибка)"));
      SendMsg(TR(LOGIC_AUTOPAUSE_READ_FAIL, "Не удалось прочитать тип автоматической паузы."), WARNING_MSG);
    }
    local = TR(LOGIC_PRG_NUM, "Прг №") + String(ProgramNum + 1) + TR(LOGIC_PAUSE_SP, " пауза ") + waitTypeText + TR(LOGIC_RESUME_IN, ". Продолжение через ") + (String)s + TR(LOGIC_UNIT_SEC, " сек.");
  } else if (PowerOn && startval == SAMOVAR_STARTVAL_RECT_DONE) {
    local = F(TR(LOGIC_PROGRAM_DONE_STATUS, "Выполнение программы завершено"));
  } else if (PowerOn && startval == SAMOVAR_STARTVAL_CALIBRATION) {
    local = F(TR(LOGIC_STATUS_CALIBRATION, "Калибровка"));
  } else if (PauseOn) {
    local = F(TR(LOGIC_STATUS_PAUSE, "Пауза"));
  } else if (PowerOn && Samovar_Mode == SAMOVAR_SUVID_MODE) {
    // Сувид — термостат без колонны и шаговика: ветка «Разгон колонны» ниже к нему неприменима.
    local = TR(LOGIC_SUVID_HOLD, "Сувид; Поддерж. Т=") + String(suvid_target_temp()) + TR(LOGIC_DEG_CUR, "°; Тек: ") + String(TankSensor.avgTemp) + "°";
    if (heater_state) {
      local += TR(LOGIC_PAREN_HEATING, " (Нагрев)");
    } else {
      local += TR(LOGIC_PAREN_THERMOSTAT, " (Термостатирование)");
    }
    int32_t suvidRemainSec = suvid_hold_remaining_sec();
    if (suvidRemainSec >= 0) local += TR(LOGIC_SUVID_HOLD_TIME, "; Выдержка: ") + format_uptime((unsigned long)suvidRemainSec);
  } else if (PowerOn && startval == SAMOVAR_STARTVAL_IDLE && !stepperState) {
    // [PKG-B п.2] При активном nbk-переходе (в т.ч. мягком финише FINISH_WAIT: нагрев ещё
    // включён, startval=0) НЕ захватываем статус 50 — иначе finishOwnerValid (требует
    // SamovarStatusInt==0) ложнеет и мягкий финиш срывается в аварийное отключение нагрева.
    // nbk_transition_active() истинна только в режиме НБК, ректификацию это не затрагивает.
    if (SamovarStatusInt != SAMOVAR_STATUS_RECT_STABILIZING && SamovarStatusInt != SAMOVAR_STATUS_RECT_STABLE && !nbkTransitionActive && Samovar_Mode != SAMOVAR_LUA_MODE) {
      local = F(TR(LOGIC_COLUMN_HEATUP, "Разгон колонны"));
    } else if (Samovar_Mode == SAMOVAR_LUA_MODE) {
      // LUA исключён из «Разгона колонны» выше: сценарий колонны ему неприменим,
      // но текст статуса всё равно нужен - иначе local останется пустым.
      local = F(TR(LOGIC_RUNNING_LUA_SCRIPT, "Выполнение Lua скрипта"));
    } else if (SamovarStatusInt == SAMOVAR_STATUS_RECT_STABILIZING) {
      local = F(TR(LOGIC_HEATUP_DONE_STAB, "Разгон завершен. Стабилизация/Работа на себя"));
    } else if (SamovarStatusInt == SAMOVAR_STATUS_RECT_STABLE) {
      local = F(TR(LOGIC_STAB_DONE, "Стабилизация завершена/Работа на себя"));
    }
  } else {
    mode_status_by_status(SamovarStatusInt, local);
  }
  return local;
}

// Продвигает FSM статуса и обновляет кэш SamovarStatus.
// Вызывается из секундного гейта triggerSysTicker (core 0) — раз в секунду.
// Веб и Blynk читают кэш SamovarStatus напрямую под runtime_state_lock.
String tick_status_fsm() {
  // Текст строим ДО перехода состояния - как раньше, когда обе вещи собирались в
  // одной ветке (текст читал то же состояние, которое эта же ветка затем меняла).
  // [фикс двойного чтения] stepper_safe_get_state()/nbk_transition_active() читаются
  // РОВНО ОДИН РАЗ за тик и передаются как параметры в format_status_fsm_text()/
  // decide_status_fsm() - иначе между двумя отдельными вызовами (двигателем управляет
  // прерывание, значение может смениться между ними) текст статуса и переход состояния
  // могли бы разойтись, выбрав разные ветки одного и того же каскада.
  bool stepperState = stepper_safe_get_state();
  bool nbkTransitionActive = nbk_transition_active();
  String local = format_status_fsm_text(stepperState, nbkTransitionActive);
  decide_status_fsm(stepperState, nbkTransitionActive);

  if (SamovarStatusInt == SAMOVAR_STATUS_RECT_WITHDRAWAL || SamovarStatusInt == SAMOVAR_STATUS_RECT_AUTOPAUSE || (SamovarStatusInt == SAMOVAR_STATUS_BEER && PowerOn)) {
    // [C-2/2c] WthdrwTimeS/WthdrwTimeAllS пишутся SysTicker под замком → читаем под
    // тем же замком. Блок короткий и не перекрывается с финальным блоком записи кэша.
    String localWtS, localWtAllS;
    {
      bool locked = runtime_state_lock(pdMS_TO_TICKS(50));
      if (locked) {
        localWtS = WthdrwTimeS;
        localWtAllS = WthdrwTimeAllS;
        runtime_state_unlock(true);
      }
    }
    // Пусто, когда время строки неизвестно (строка L, строка без цели по объёму).
    if (localWtS.length() > 0) local += TR(LOGIC_LEFT, "; Осталось:") + localWtS + "|" + localWtAllS;
  }
  if (SteamSensor.BodyTemp > 0) {
    local += TR(LOGIC_BODY_T_STEAM, ";Т тела пар:") + format_float(SteamSensor.BodyTemp, 3) + TR(LOGIC_BODY_T_PIPE, ";Т тела царга:") + format_float(PipeSensor.BodyTemp, 3);
  }

  // [C-2] Под замком обновляем кэш SamovarStatus; веб/Blynk читают его отдельно.
  {
    bool locked = runtime_state_lock(pdMS_TO_TICKS(50));
    if (locked) {
      SamovarStatus = local;
      runtime_state_unlock(true);
    }
  }
  return local;
}

// Установить емкость
void set_capacity(uint8_t cap) {
  if (cap > CAPACITY_NUM) return;
  capacity_num = cap;

#ifdef SERVO_PIN
  int p = ((int)cap * SERVO_ANGLE) / (int)CAPACITY_NUM + servoDelta[cap];
  servo.write(p);
#elif USER_SERVO
  user_set_capacity(cap);
#endif
}

// Переход к следующей емкости
void next_capacity(void) {
  set_capacity(capacity_num + 1);
}

// Получить программу
String get_program(uint8_t s) {
  uint8_t k = PROGRAM_END;
  if (s == PROGRAM_END) {
    s = 0;
  } else {
    k = s + 1;
  }
  return program_serialize_rows(s, k, program_append_rect_row);
}

static void reset_rect_program_pause_state(bool resumeStepper = true) {
  t_min = 0;
  program_Pause = false;
  program_Wait = false;
  PauseOn = false;
  rectManualPauseActive = false;
  if (!set_program_wait_type(PROGRAM_WAIT_NONE, pdMS_TO_TICKS(500))) {
    SendMsg(TR(LOGIC_AUTOPAUSE_RESET_FAIL, "Не удалось сбросить тип автоматической паузы."), WARNING_MSG);
  }
  if (resumeStepper) pause_withdrawal(false);
  RowStopPauseCount = 0;  // [П3-2] сброс счетчика стоп-пауз при смене строки/старте
  program_done_hold_since = 0;  // [П3-6] сброс холда завершения программы
}

/**
 * @brief [П3-5] Проверка стартовой готовности программы ректификации: пустая
 *        программа (ProgramLen==0 — старт ничего не делает, но статус переходит
 *        в "работает") и строки H/B/C/T без условия завершения (Volume==0 И
 *        Temp==0 — ни TargetStepps!=0, ни температурный выход не могут сработать).
 */
inline bool validate_rect_program_startable(String& errorMessage) {
  // [Б1.1] TargetStepps = Volume * SamSetup.StepperStepMl (run_program()); при
  // StepperStepMl==0 цель всегда 0, а rect_row_transition_requested() требует
  // targetSteps != 0 - переход по объёму не сработает никогда. Переход по
  // температуре в ректификации не используется (решение владельца), поэтому
  // строка не завершится вообще, а отбор при этом идёт со скоростью 0.
  bool needsWithdrawalPump = false;
  for (uint8_t i = 0; i < ProgramLen && i < PROGRAM_END; i++) {
    if (program_type_one_of(program[i].WType, "HBCT")) needsWithdrawalPump = true;
  }
  if (needsWithdrawalPump && SamSetup.StepperStepMl == 0) {
    errorMessage = TR(LOGIC_PUMP_NOT_CALIBRATED, "Насос не откалиброван (шагов на мл = 0). Старт ректификации невозможен.");
    return false;
  }
  if (ProgramLen == 0 || program_type_empty(program[0].WType)) {
    errorMessage = TR(LOGIC_RECT_PROG_LINE_UNSET, "Ошибка программы ректификации: строка не задана");
    return false;
  }
#ifdef SAMOVAR_USE_POWER
  // [Б7.3] Программа могла попасть в program[] мимо валидатора program_io.h (файл на
  // SPIFFS от старой прошивки, редактирование program[0] через меню энкодера) -
  // та же проверка, что в prepare_program_for_mode().
  if (program[0].WType != 'L' && !(program[0].Power > PROGRAM_POWER_ABS_THRESHOLD)) {
    errorMessage = TR(LOGIC_RECT_PROG_FIRST_LINE, "Ошибка программы: первая строка должна задавать абсолютную мощность/напряжение. Старт ректификации невозможен.");
    return false;
  }
#endif
  for (uint8_t i = 0; i < ProgramLen && i < PROGRAM_END; i++) {
    ProgramType t = program[i].WType;
    if (program_type_empty(t)) break;
    if (program_type_one_of(t, "HBCT") && program[i].Volume == 0 && program[i].Temp == 0) {
      errorMessage = TR(LOGIC_PROG_ERR_LINE, "Ошибка программы: строка ") + String(i + 1) + TR(LOGIC_PROG_LINE_NEVER_ENDS, " никогда не завершится (не заданы объём и температура)");
      return false;
    }
  }
  return true;
}

// Метка @L1 сообщения о старте строки: номер строки и ёмкость журнал сайта читает из неё,
// а не из переводимого текста (PIN_SPEC.md §6).
inline String program_line_start_tag(uint8_t num) {
  String tag = "@L1;n=";
  append_fixed_hex(tag, num + 1, 2);
  return tag;
}

// Запустить программу
void run_program(uint8_t num) {
  rectProgramCommandFailed = false;
#ifdef USE_LUA
  if (luaSequenceStage.active) {
    lua_sequence_stage_request_exit(num);
    return;
  }
#endif
  if (num >= PROGRAM_MAX) {
    if (!rect_stop_second_i2c_pump_if_running()) {
      rect_fail_second_i2c_pump(TR(LOGIC_ACTION_PROGRAM_END, "завершение программы"));
      return;
    }
    // PROGRAM_END — sentinel завершения; его нельзя публиковать в ProgramNum.
    runtime_pair_close_mode(SAMOVAR_RECTIFICATION_MODE, RUNTIME_PAIR_PROCESS_END,
                            TR(LOGIC_PROGRAM_FINISHED, "Программа завершена"), NOTIFY_MSG);
    reset_rect_program_pause_state();
    ProgramNum = 0;
    startval = SAMOVAR_STARTVAL_IDLE;
    stopService();
    stepper_safe_stop_reset();
    rectSecondPumpHeadsRow = false;
    rectSecondPumpPaused = false;
    set_capacity(0);
    if (!request_data_log_close()) SendMsg(TR(LOGIC_LOG_BUSY_CLOSE_SKIPPED, "Файл лога занят: закрытие пропущено"), WARNING_MSG);
    stop_process(TR(LOGIC_PROGRAM_DONE_MSG, "Выполнение программы завершено."));
    TargetStepps = stepper_safe_get_target();
    return;
  }

  // Проверяем смену типа программы для сброса детектора
  // Сбрасываем детектор при переходе между "накоплением тела" (B/C) и остальными типами:
  // - H (головы) -> B/C (тело/предзахлеб)
  // - B/C (тело/предзахлеб) -> T (хвосты)
  // НЕ сбрасываем при переходе B <-> C (между телом и предзахлебом - оба входят в накопление тела)
  bool needReset = true;

  if (num < PROGRAM_MAX && !program_type_empty(program[num].WType)) {
    ProgramType currentType = program[num].WType;

    if (num > 0 && !program_type_empty(program[num - 1].WType)) {
      ProgramType prevType = program[num - 1].WType;
      bool prevWasBodyPick = program_type_one_of(prevType, "BC");
      bool currentIsBodyPick = program_type_one_of(currentType, "BC");
      needReset = (prevWasBodyPick != currentIsBodyPick);
    }
    // иначе — первая строка программы или предыдущая не определена: сбрасываем (needReset остаётся true)
  }
  // иначе — тип текущей строки не определён: сбрасываем (needReset остаётся true)
  
  ProgramNum = num;
  if (ProgramNum < PROGRAM_MAX && !program_type_empty(program[ProgramNum].WType)) {
    detector_on_program_start();
  }
  
  // Сбрасываем детектор только если нужно
  if (needReset) {
    reset_impurity_detector();
  }
  
  reset_rect_program_pause_state();

  if (program[num].WType == 'L') {
    stopService();
    stepper_safe_stop_reset();
    TargetStepps = stepper_safe_get_target();
#ifdef USE_LUA
    if (!lua_sequence_stage_begin(num, millis())) {
      SendMsg(TR(LOGIC_LUA_LINE_SCRIPT_NOT_STARTED, "Ошибка Lua: скрипт строки не запущен"), ALARM_MSG);
      run_program(PROGRAM_END);
      return;
    }
    runtime_pair_close_mode(SAMOVAR_RECTIFICATION_MODE, RUNTIME_PAIR_ROW_CHANGE,
                            TR(LOGIC_NEXT_LINE, "Переход к следующей строке"), NOTIFY_MSG);
    runtime_pair_begin(UI_WAIT_LUA_KNOWN, TR(LOGIC_LUA_OP_STARTED, "Lua-операция начата"), NOTIFY_MSG);
    SendMsg(program_line_start_tag(num) + "|" + TR(LOGIC_PROG_LINE_START_LUA, "Программа: старт строки №") + String(num + 1) + ", Lua", NOTIFY_MSG);
#else
    SendMsg(TR(LOGIC_PROG_TYPE_L_NEEDS_LUA, "Ошибка программы: тип L требует USE_LUA"), ALARM_MSG);
    run_program(PROGRAM_END);
#endif
    return;
  }

  //запоминаем текущие значения температур
  SteamSensor.StartProgTemp = SteamSensor.avgTemp;
  PipeSensor.StartProgTemp = PipeSensor.avgTemp;
  WaterSensor.StartProgTemp = WaterSensor.avgTemp;
  TankSensor.StartProgTemp = TankSensor.avgTemp;

  String p_s;
  String p_tag = program_line_start_tag(num);
  // [Ф3][Ф4] Новая строка - новая опора автоподъёма Т тела и никакого ожидающего захвата.
  body_temp_row_base = 0;
  body_temp_pipe_row_base = 0;
  body_temp_capture_deadline = 0;
  // [Б5] Если новая строка не 'C' - гасим весь тракт "охоты" за предзахлёбом:
  // alarm_c_min, alarm_c_low_min, prev_target_power_volt, alarm_h_min (решение
  // владельца: "использовать только те параметры, которые заданы в новой строке
  // программы отбора"). Если C идёт подряд за C - ничего не трогаем, счётчики
  // продолжают идти как шли. alarm_h_min гасится здесь же, ВНЕ #ifdef
  // SAMOVAR_USE_POWER: она объявлена и используется безусловно (Samovar.h,
  // alarm.h под USE_HEAD_LEVEL_SENSOR - буззер и сообщение о захлёбе не зависят
  // от регулятора мощности), поэтому на сборках без регулятора её сброс не
  // должен зависеть от макроса.
  if (program[num].WType != 'C') {
    alarm_h_min = 0;
  }
#ifdef SAMOVAR_USE_POWER
  apply_program_power_row(program[num].Power);
  vTaskDelay(500 / portTICK_PERIOD_MS);
  // [П16] alarm_c_low_min - АБСОЛЮТНАЯ метка millis() срока наступления (см.
  // соглашение beer.h:31 и ветку check_alarm(), alarm.h: "alarm_c_low_min = millis()
  // + 1000 * 60 * TIME_C"). Раньше здесь писался момент СТАРТА строки, а читающая
  // сторона трактует поле как момент НАСТУПЛЕНИЯ - условие в check_alarm()
  // срабатывало почти сразу после старта, и выдержка TIME_C минут перед подъёмом
  // напряжения фактически не работала. Формат записи - как во второй ветке того же
  // check_alarm(), чтобы читатели поля трактовали его одинаково.
  if (program[num].WType == 'C') {
    if (alarm_c_low_min == 0) alarm_c_low_min = millis() + 1000 * 60 * TIME_C;
  } else {
    alarm_c_min = 0;
    alarm_c_low_min = 0;
    prev_target_power_volt = 0;
  }
#endif
  p_s = TR(LOGIC_PROG_LINE_START, "Программа: старт строки  №") + (String)(num + 1);
  if (!rect_apply_second_pump_for_row(program[num])) {
    rect_fail_second_i2c_pump(TR(LOGIC_ACTION_LINE_START, "старт строки ") + String(num + 1));
    return;
  }
  runtime_pair_close_mode(SAMOVAR_RECTIFICATION_MODE, RUNTIME_PAIR_ROW_CHANGE,
                          TR(LOGIC_NEXT_LINE, "Переход к следующей строке"), NOTIFY_MSG);
  if (program_type_one_of(program[num].WType, "HBTC")) {
    if (program_type_one_of(program[num].WType, "HT")) {
      SteamSensor.BodyTemp = 0;
      PipeSensor.BodyTemp = 0;
      WaterSensor.BodyTemp = 0;
      TankSensor.BodyTemp = 0;
    }
    p_s += TR(LOGIC_TAKEOFF_TO_CONTAINER, ", отбор в ёмкость ") + (String)program[num].capacity_num;
    p_tag += ";v=";
    append_fixed_hex(p_tag, program[num].capacity_num, 2);
    //устанавливаем параметры для текущей программы отбора
    set_capacity(program[num].capacity_num);
    CurrrentStepperSpeed = rectSecondPumpHeadsRow
        ? (uint16_t)i2c_stepper_steps_from_rate(program[num].Speed)
        : (uint16_t)get_speed_from_rate(program[num].Speed);
    // [П6] get_speed_from_rate() зажимает результат по верхней границе молча (это
    // общая функция, дергается и из автоматики детектора); здесь же есть контекст
    // (номер строки программы), поэтому предупреждаем оператора явно - иначе на
    // экране останется введённое им число, а насос поедет на пределе.
    if (CurrrentStepperSpeed >= 65535) {
      SendMsg(TR(LOGIC_PROG_LINE_SPEED, "Программа: скорость строки №") + (String)(num + 1) + " (" + (String)program[num].Speed +
                  TR(LOGIC_SPEED_OVER_PUMP_LIMIT, " л/ч) превышает предел насоса, ограничена до ") + (String)get_liquid_rate_by_step(CurrrentStepperSpeed) + TR(LOGIC_UNIT_LPH_DOT, " л/ч."),
              WARNING_MSG);
    }
    // Детектор управляет локальным отбором B/C, поэтому его базой служит достижимая
    // команда локального привода, а не исходное значение строки. На головах работает
    // второй I2C-насос, но детектор там только наблюдает и его скорость не корректирует.
    const float appliedVolumePerHour = rectSecondPumpHeadsRow
        ? program[num].Speed
        : get_liquid_rate_by_step(CurrrentStepperSpeed);
    CurrentBaseSpeedRate = appliedVolumePerHour;
    TargetStepps = rectSecondPumpHeadsRow
        ? rectSecondPumpTargetSteps
        : (uint32_t)program[num].Volume * (uint32_t)SamSetup.StepperStepMl;
    if (!rectSecondPumpHeadsRow) {
      stepper_safe_set_max_speed(CurrrentStepperSpeed);
      stepper_safe_set_current(0);
      stepper_safe_set_target(TargetStepps);
      startService();
    } else {
      stopService();
      stepper_safe_stop_reset();
    }
    ActualVolumePerHour = appliedVolumePerHour;
    ui_note_withdrawal_control_source(UI_CONTROL_SOURCE_PROGRAM);
    // [L-3] Семантика поля Temp строк B/C (согласно UI-документации data/index.htm):
    //   Temp == 0  → не используется (переход только по объёму)
    //   0 < Temp < 20 → дельта: переход на следующую строку, когда
    //                   SteamSensor.avgTemp > StartProgTemp + Temp
    //   Temp >= 20 → абсолютный порог: переход, когда avgTemp > Temp
    // BodyTemp — это отдельная переменная для паузы по превышению температуры
    // (логика pause-by-steam). Устанавливать BodyTemp = program.Temp НЕЛЬЗЯ:
    //   - при Temp >= 20 условие завершения строки (avgTemp > Temp) срабатывает
    //     раньше, чем условие паузы (avgTemp >= BodyTemp + SetTemp), поэтому
    //     пауза по пару никогда не достигается;
    //   - при 0 < Temp < 20 значение кладётся как абсолютная BodyTemp, а не
    //     дельта → условие паузы (avgTemp >= ~0..19 + SetTemp) всегда истинно →
    //     неснимаемая пауза.
    // BodyTemp всегда захватывается автоматически через set_body_temp() из
    // текущей avgTemp при старте строки (см. блок ниже).
    // Поле program.Temp используется ТОЛЬКО в ветке завершения строки в withdrawal().

    //Если у первой программы отбора тела не задана температура, при которой начинать отбор, считаем, что она равна текущей
    //Считаем, что колонна стабильна
    //Итак, текущая температура - это температура, которой Самовар будет придерживаться во время всех программ отобора тела.
    //Если она будет выходить за пределы, заданные в настройках, отбор будет ставиться на паузу, и продолжится после возвращения температуры в колонне к заданному значению.
    if (program_type_one_of(program[num].WType, "BC")) {
#ifdef SAMOVAR_USE_POWER
      const bool rowChangesPower = program[num].Power != 0;
#else
      const bool rowChangesPower = false;
#endif
      if (rowChangesPower) {
        // [Ф3] Строка меняет мощность - прежняя Т тела (в т.ч. унаследованная от
        // предыдущей строки) больше не опора: колонна отреагирует на новую мощность
        // позже, чем через 0.5 с выдержки выше. Захват откладывается до стабилизации
        // пара или на DETECTOR_STEAM_STABLE_MS - см. withdrawal().
        SteamSensor.BodyTemp = 0;
        PipeSensor.BodyTemp = 0;
        WaterSensor.BodyTemp = 0;
        TankSensor.BodyTemp = 0;
        body_temp_capture_deadline = millis() + DETECTOR_STEAM_STABLE_MS;
      } else if (SteamSensor.BodyTemp == 0) {
        set_body_temp();
      }
    }
  } else if (program[num].WType == 'P') {
    //Сбрасываем Т тела, так как при изменении напряжения на регуляторе изменяется Т в царге.
    body_temp_avg_reset();
    SteamSensor.BodyTemp = 0;
    PipeSensor.BodyTemp = 0;
    WaterSensor.BodyTemp = 0;
    TankSensor.BodyTemp = 0;

    //устанавливаем параметры ожидания для программы паузы. Время в секундах задано в program[num].Volume
    p_s += TR(LOGIC_COMMA_PAUSE, ", пауза ") + (String)program[num].Volume + TR(LOGIC_UNIT_SEC, " сек.");
    t_min = millis() + program[num].Volume * 1000;
    program_Pause = true;
    runtime_pair_begin(UI_WAIT_RECT_PROGRAM_PAUSE, TR(LOGIC_PROGRAM_PAUSE, "Программная пауза"), NOTIFY_MSG);
    stopService();
    stepper_safe_set_max_speed(0);
    CurrrentStepperSpeed = 0;
    stepper_safe_stop_reset();
  }

  p_s = p_tag + "|" + p_s;
  if (SamSetup.ChangeProgramBuzzer) {
    set_buzzer(true);
    SendMsg(p_s, ALARM_MSG);
  } else {
    SendMsg(p_s, NOTIFY_MSG);
  }

  // Головы со вторым насосом: цель уже взята у I2C-насоса, встроенный шаговик сброшен в 0.
  if (!rectSecondPumpHeadsRow) TargetStepps = stepper_safe_get_target();
}

// Установить температуру тела
void set_body_temp() {
  reset_impurity_detector();
  ProgramType currentType = current_program_type();
  if (program_type_one_of(currentType, "BCP")) {
    SteamSensor.Start_Pressure = bme_pressure;
    // Первый захват - по среднему за минуту. Повторный (автоподъём, ручная установка) -
    // по текущему показанию: на росте среднее отстаёт, условие автоподъёма осталось бы
    // истинным и Т тела переставлялась бы на каждом проходе loop().
    const bool firstCapture = SteamSensor.BodyTemp == 0;
    SteamSensor.BodyTemp = firstCapture ? body_temp_average(body_temp_avg_steam, SteamSensor.avgTemp) : SteamSensor.avgTemp;
    PipeSensor.BodyTemp = firstCapture ? body_temp_average(body_temp_avg_pipe, PipeSensor.avgTemp) : PipeSensor.avgTemp;
    WaterSensor.BodyTemp = WaterSensor.avgTemp;
    TankSensor.BodyTemp = TankSensor.avgTemp;
    // [Ф4] Первый захват в строке - опора предела автоподъёма BODY_TEMP_AUTOSET_MAX_RISE.
    if (body_temp_row_base <= 0.0f) {
      body_temp_row_base = SteamSensor.BodyTemp;
      body_temp_pipe_row_base = PipeSensor.BodyTemp;
    }
    SendMsg(TR(LOGIC_NEW_BODY_T_STEAM, "Новые Т тела: пар = ") + String(SteamSensor.BodyTemp) + TR(LOGIC_COMMA_PIPE_EQ, ", царга = ") + String(PipeSensor.BodyTemp), WARNING_MSG);
  } else {
    SendMsg((TR(LOGIC_BODY_T_SET_FAIL, "Не возможно установить Т тела.")), WARNING_MSG);
  }
}

#include "valve_buzzer.h"
#include "power_regulator.h"

struct AlcoholTablePoint {
  float temperature;
  float tankAbv;
  float steamAbv;
};

static const AlcoholTablePoint ALCOHOL_TABLE[] = {
  // Lai 2014, водная ветвь при 101,3 кПа; x/y пересчитаны по OIML R22 в ABV20.
  // Температура уже один раз приведена существующей поправкой давления датчика.
  {100.000000f, 0.000000f, 0.000000f},
  {96.120000f, 4.708548f, 35.359976f},
  {92.460000f, 10.582202f, 55.280043f},
  {86.640000f, 27.074223f, 73.718532f},
  {83.510000f, 43.478043f, 80.332667f},
  {81.730000f, 59.236769f, 84.072362f},
  {80.740000f, 70.052927f, 85.542446f},
  {79.910000f, 78.685755f, 87.494459f},
  {79.580000f, 81.508834f, 88.534304f},
  {78.890000f, 86.617200f, 90.610020f},
  {78.520000f, 92.091596f, 93.352720f},
  {78.490000f, 93.841006f, 94.566318f},
  {78.250000f, 95.730555f, 95.959930f},
  {78.170000f, 97.086581f, 97.086581f},
};

inline bool alcohol_estimate_valid(float value) {
  return value >= 0.0f && value <= 100.0f;
}

inline float get_alcohol_from_table(float t, bool steam) {
  if (!boil_started || !isfinite(t) ||
      t < ALCOHOL_TABLE[13].temperature || t > ALCOHOL_TABLE[0].temperature) {
    return -1.0f;
  }
  for (uint8_t i = 0; i < 13; i++) {
    const AlcoholTablePoint& high = ALCOHOL_TABLE[i];
    const AlcoholTablePoint& low = ALCOHOL_TABLE[i + 1];
    if (t <= high.temperature && t >= low.temperature) {
      const float highAbv = steam ? high.steamAbv : high.tankAbv;
      const float lowAbv = steam ? low.steamAbv : low.tankAbv;
      return lowAbv + (highAbv - lowAbv) *
          (t - low.temperature) / (high.temperature - low.temperature);
    }
  }
  return -1.0f;
}

float get_steam_alcohol(float t) {
  return get_alcohol_from_table(t, true);
}

float get_alcohol(float t) {
  return get_alcohol_from_table(t, false);
}

void set_boiling() {
  //Учитываем задержку измерения Т кипения
  if (!boil_started) {
    //началось кипение, запоминаем Т кипения
    boil_started = true;
    //Проверяем наличие датчика куба (Т >= 2 означает наличие датчика)
    if (TankSensor.avgTemp >= 2) {
      boil_temp = TankSensor.avgTemp;
      alcohol_s = get_alcohol(TankSensor.avgTemp);
    } else {
      //Если датчик куба отсутствует, устанавливаем значения по умолчанию
      boil_temp = 0;
      alcohol_s = -1.0f;
    }
#ifdef USE_WATER_PUMP
    wp_count = -10;
#endif
  }
}

enum BoilingEvidence : uint8_t {
  BOILING_EVIDENCE_NONE = 0,
  BOILING_EVIDENCE_STEAM,
  BOILING_EVIDENCE_PIPE,
  BOILING_EVIDENCE_TANK_AND_WATER,
  BOILING_EVIDENCE_TANK,
  BOILING_EVIDENCE_WATER,
};

BoilingEvidence boiling_evidence = BOILING_EVIDENCE_NONE;

inline void record_boiling_evidence(BoilingEvidence evidence) {
  if (boiling_evidence == BOILING_EVIDENCE_NONE) boiling_evidence = evidence;
}

bool check_boiling() {
  if (boil_started || !PowerOn || !valve_status) {
    return false;
  }

  //Определяем наличие датчиков (Т < 2 означает отсутствие датчика)
  bool has_tank_sensor = TankSensor.avgTemp >= 2;
  bool has_water_sensor = WaterSensor.avgTemp >= 2;

  //Если оба датчика отсутствуют, не можем определить кипение
  if (!has_tank_sensor && !has_water_sensor) {
    return false;
  }

  //Если есть датчик куба, проверяем минимальную температуру
  if (has_tank_sensor && TankSensor.avgTemp < 70) {
    return false;
  }

  //учтем задержку в 60 секунд до начала процесса определения кипения, чтобы датчик температуры воды успел остыть, если он нагрелся
  // [C-13] overflow-safe: разность millis()-b_t_time_delay < 60000 означает "ещё не прошло 60 сек"
  if (b_t_time_delay == 0 || ((int32_t)(millis() - b_t_time_delay) < 60 * 1000)) {
    if (b_t_time_delay == 0) {
      b_t_time_delay = millis();
    }
    return false;
  }

  bool boiling_detected = false;
  BoilingEvidence evidence = BOILING_EVIDENCE_NONE;

  if (has_tank_sensor && has_water_sensor) {
    //Оба датчика есть - определяем по совокупности факторов
    
    //Если минимальная температура воды охлаждения больше текущей, то запоминаем её
    if (d_s_temp_prev > WaterSensor.avgTemp || d_s_temp_prev == 0) {
      d_s_temp_prev = WaterSensor.avgTemp;
    }
    
    //Проверяем стабильность температуры в кубе
    bool tank_stable = false;
    if (TankSensor.avgTemp - b_t_temp_prev > 0.1) {
      b_t_temp_prev = TankSensor.avgTemp;
      b_t_time_min = millis();
    } else if ((millis() - b_t_time_min) > 50 * 1000 && b_t_time_min > 0) {
      tank_stable = true;
    }
    
    //Проверяем нагрев воды охлаждения
    bool water_heating = (WaterSensor.avgTemp - d_s_temp_prev > 8) || 
                         (abs(WaterSensor.avgTemp - SamSetup.SetWaterTemp) < 3 && WaterSensor.avgTemp - d_s_temp_prev > 2);
    
    //Кипение определяется при одновременном выполнении ОБОИХ условий (куб стабилен И вода нагревается) или при высокой температуре пара
    if (SteamSensor.avgTemp > CHANGE_POWER_MODE_STEAM_TEMP) {
      boiling_detected = true;
      evidence = BOILING_EVIDENCE_STEAM;
    } else if (tank_stable && water_heating) {
      boiling_detected = true;
      evidence = BOILING_EVIDENCE_TANK_AND_WATER;
    }
  } else if (has_tank_sensor) {
    //Только датчик куба - определяем по стабильности температуры в кубе
    if (TankSensor.avgTemp - b_t_temp_prev > 0.1) {
      b_t_temp_prev = TankSensor.avgTemp;
      b_t_time_min = millis();
    } else if ((millis() - b_t_time_min) > 50 * 1000 && b_t_time_min > 0) {
      boiling_detected = true;
      evidence = BOILING_EVIDENCE_TANK;
    }
    //Также можно использовать температуру пара как дополнительный индикатор
    if (SteamSensor.avgTemp > CHANGE_POWER_MODE_STEAM_TEMP) {
      boiling_detected = true;
      evidence = BOILING_EVIDENCE_STEAM;
    }
  } else if (has_water_sensor) {
    //Только датчик воды - определяем по нагреву воды охлаждения
    if (d_s_temp_prev > WaterSensor.avgTemp || d_s_temp_prev == 0) {
      d_s_temp_prev = WaterSensor.avgTemp;
    }
    if (WaterSensor.avgTemp - d_s_temp_prev > 8) {
      boiling_detected = true;
      evidence = BOILING_EVIDENCE_WATER;
    }
    if (abs(WaterSensor.avgTemp - SamSetup.SetWaterTemp) < 3 && WaterSensor.avgTemp - d_s_temp_prev > 2) {
      boiling_detected = true;
      evidence = BOILING_EVIDENCE_WATER;
    }
    //Также можно использовать температуру пара как дополнительный индикатор
    if (SteamSensor.avgTemp > CHANGE_POWER_MODE_STEAM_TEMP) {
      boiling_detected = true;
      evidence = BOILING_EVIDENCE_STEAM;
    }
  }

  if (boiling_detected) {
    record_boiling_evidence(evidence);
    set_boiling();
    if (boil_started) {
      if (has_tank_sensor && alcohol_estimate_valid(alcohol_s)) {
        SendMsg(TR(LOGIC_BOILING_STARTED_ABV, "Началось кипение в кубе! Спиртуозность ") + format_float(alcohol_s, 1), WARNING_MSG);
      } else {
        SendMsg(TR(LOGIC_BOILING_STARTED, "Началось кипение в кубе!"), WARNING_MSG);
      }
    }
  }

  return boil_started;
}

#include "selftest.h"

#ifdef COLUMN_WETTING
// [L-36fix] File-scope флаг неудачного смачивания: виден из sensorinit.h (включается после logic.h).
// reset_process_state() сбрасывает его и состояние смачивания при стопе процесса, обеспечивая
// корректный новый запуск смачивания. В рамках одного прогона после таймаута удерживает false.
bool wetting_failed = false;

struct ColumnWettingState {
  unsigned long wetting_start_time = 0;
  unsigned long last_voltage_decrease_time = 0;
  bool wetting_started = false;
  bool voltage_decrease_started = false;
  float initial_voltage = 0;
  unsigned long total_wetting_time = 0;
  unsigned long min_voltage_time = 0;
};

static ColumnWettingState columnWettingState{};

inline void column_wetting_reset() {
  columnWettingState = {};
  wetting_failed = false;
}

// Функция для смачивания насадки колонны
bool column_wetting() {
  // Проверяем, что датчик уровня флегмы установлен
  #ifdef USE_HEAD_LEVEL_SENSOR
  if (SamSetup.UseHLS) {
    // [L-36] После неудачного смачивания удерживаем false до ручного сброса.
    if (wetting_failed) {
      return false;
    }
    // Инициализация процесса смачивания
    if (!columnWettingState.wetting_started) {
      SendMsg((TR(LOGIC_WETTING_START, "Начало смачивания насадки колонны. Следите за уровнем флегмы!")), WARNING_MSG);
      
      columnWettingState.wetting_start_time = millis();
      columnWettingState.last_voltage_decrease_time = 0;
      columnWettingState.total_wetting_time = millis();
      columnWettingState.min_voltage_time = 0;
      columnWettingState.wetting_started = true;
      columnWettingState.voltage_decrease_started = false;
      if (target_power_volt > 40) {
        columnWettingState.initial_voltage = target_power_volt;
      } else {
#ifdef SAMOVAR_USE_SEM_AVR
#ifndef WETTING_POWER
#define WETTING_POWER 2200 //мощность (для SEM_AVR) регулятора при смачивании насадки
#endif
        columnWettingState.initial_voltage = WETTING_POWER;
#else
        columnWettingState.initial_voltage = 220;
#endif
      }
    }

    // Максимальное время смачивания до начала понижения напряжения - 120 секунд
    unsigned long max_wetting_time = 120 * 1000;
    // Интервал снижения напряжения - 50 секунд
    unsigned long voltage_decrease_interval = 50 * 1000;
    // Минимальное допустимое напряжение (80% от начального)
    float min_voltage = columnWettingState.initial_voltage * 0.8;
    // Максимальное общее время процесса смачивания - 20 минут (1200 секунд)
    unsigned long max_total_time = 1200 * 1000;
    // Время ожидания на минимальном напряжении перед автоматическим завершением - 3 минуты
    unsigned long min_voltage_wait_time = 180 * 1000;
    
    // Проверяем условия завершения
    
    // 1. Датчик сработал - смачивание успешно завершено
    if (head_level_sensor_holded()) {
      SendMsg((TR(LOGIC_WETTING_OK, "Насадка колонны успешно смочена!")), NOTIFY_MSG);
      // Возвращаем базовую мощность до сброса состояния, чтобы alarm.h считал
      // apply_program_power_row от исходной уставки, а не от сниженных 80%.
      if (columnWettingState.voltage_decrease_started && columnWettingState.initial_voltage >= POWER_WORK_MODE_THRESHOLD) {
        if (set_current_power(columnWettingState.initial_voltage) != ACTUATOR_COMMAND_FAILED) {
          // Регулятор применяет уставку асинхронно (задача-воркер), а apply_program_power_row()
          // в alarm.h считает дельту от target_power_volt уже в этом такте — поэтому базу
          // возвращаем сразу, не дожидаясь воркера.
          target_power_volt = columnWettingState.initial_voltage;
        }
      }
      column_wetting_reset();
      return true;
    }
    
    // 2. Превышено максимальное общее время процесса
    // [L-36] Возвращаем false (не успех!) — оператор должен видеть, что смачивание
    // не завершено. Вызывающий код при false НЕ переходит к стабилизации и НЕ
    // автостартует головы. wetting_failed удерживает false до ручного сброса процесса.
    if (millis() - columnWettingState.total_wetting_time >= max_total_time) {
      SendMsg((TR(LOGIC_WETTING_TIMEOUT, "Превышено максимальное время смачивания. Смачивание не удалось — остановите процесс вручную.")), ALARM_MSG);
      column_wetting_reset();
      wetting_failed = true;  // устанавливаем ПОСЛЕ reset (reset очищает флаг)
      return false;
    }
    
    // Проверяем превышение максимального времени до начала снижения напряжения
    if (millis() - columnWettingState.wetting_start_time >= max_wetting_time) {
      // Если время вышло и мы еще не начали снижать напряжение
      if (!columnWettingState.voltage_decrease_started) {
        SendMsg((TR(LOGIC_WETTING_VOLT_RAMP_START, "Начинаем постепенное снижение напряжения")), WARNING_MSG);
        columnWettingState.voltage_decrease_started = true;
        columnWettingState.last_voltage_decrease_time = millis();
      }
      
      // Проверяем, нужно ли снизить напряжение
      if (columnWettingState.voltage_decrease_started && (millis() - columnWettingState.last_voltage_decrease_time >= voltage_decrease_interval)) {
        // Снижаем напряжение на 2% от текущего
        float new_voltage = target_power_volt * 0.98;
        
        // Проверяем, не опустились ли мы ниже минимального значения
        if (new_voltage >= min_voltage) {
          set_current_power(new_voltage);
          SendMsg((TR(LOGIC_WETTING_VOLT_TO, "Снижение напряжения до ") + String(new_voltage)), WARNING_MSG);
          columnWettingState.last_voltage_decrease_time = millis();
        } else {
          // Если достигли минимального напряжения
          if (columnWettingState.min_voltage_time == 0) {
            columnWettingState.min_voltage_time = millis();
            SendMsg((TR(LOGIC_WETTING_MIN_VOLT, "Достигнуто минимальное напряжение: ") + String(min_voltage) + TR(LOGIC_WETTING_WAIT_SENSOR, ". Ожидаем срабатывания датчика.")), WARNING_MSG);
          }
          
          // 3. Ждем определенное время на минимальном напряжении и завершаем процесс
          // [L-36] Аналогично: возвращаем false — смачивание не было успешным.
          if (millis() - columnWettingState.min_voltage_time >= min_voltage_wait_time) {
            SendMsg((TR(LOGIC_WETTING_MIN_VOLT_TIMEOUT, "Превышено время ожидания на минимальном напряжении. Смачивание не удалось — остановите процесс вручную.")), ALARM_MSG);
            column_wetting_reset();
            wetting_failed = true;  // устанавливаем ПОСЛЕ reset (reset очищает флаг)
            return false;
          }
        }
      }
    }
    
    // Продолжаем процесс смачивания
    return false;
  }
  #endif

  // Если датчик не установлен
  SendMsg((TR(LOGIC_WETTING_NO_SENSOR, "Датчик уровня флегмы не установлен, смачивание насадки невозможно")), WARNING_MSG);
  column_wetting_reset();
  return true;  // Немедленно завершаем
}
#endif
