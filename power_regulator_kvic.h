#pragma once

static inline void commit_kvic_power_response(const PowerRegulatorTelemetry& parsed) {
  // Уставку и режим обновляем только при достоверных значениях.
  current_power_volt = parsed.currentValue;
  if (parsed.hasTarget) target_power_volt = parsed.targetValue;
  if (parsed.hasMode) set_current_power_mode_value(String(parsed.mode));
  portENTER_CRITICAL(&emergencyStopMux);
  mark_power_regulator_online();
  kvicLastValidMs = last_reg_online;
  portEXIT_CRITICAL(&emergencyStopMux);
}

static inline void check_kvic_response_streak(NumericParseResult result) {
  // При запуске КВИК первые 20 секунд принимаем данные, но не копим ошибки ответа.
  portENTER_CRITICAL(&emergencyStopMux);
  if (result.ok() || !SamSetup.CheckPower || (uint32_t)(millis() - kvicStartedMs) < 20000UL) {
    kvicErrors = 0;
  } else if (kvicErrors < 3) {
    ++kvicErrors;
  }
  const bool warn = kvicErrors == 3;
  portEXIT_CRITICAL(&emergencyStopMux);
  if (warn) report_power_response_error("KVIC", result);
}

void triggerPowerStatus(void *parameter) {
  KvicLine line = {};
  while (true) {
    process_pending_power_request();
    ulTaskNotifyTake(pdTRUE, 500 / portTICK_PERIOD_MS);
    PowerRegulatorTelemetry parsed = {};
    bool packetFound = false;
    const int available = Serial2.available();
    for (int i = 0; i < available; ++i) {
      const int c = Serial2.read();
      if (c < 0) break;
      if (!line.push((char)c)) continue;
      const NumericParseResult result = parse_kvic_power_response(line.data, parsed);
      check_kvic_response_streak(result);
      if (result.ok()) {
        packetFound = true;
        POWER_DEBUG_LOG(Serial.println("KVIC: " + String(line.data)));
      } else if (result.error == NUMERIC_PARSE_OUT_OF_RANGE) {
        portENTER_CRITICAL(&emergencyStopMux);
        mark_power_regulator_online();
        portEXIT_CRITICAL(&emergencyStopMux);
      }
    }
    // Парсер меняет parsed только при успехе. Применяем последнее верное измерение.
    if (packetFound) commit_kvic_power_response(parsed);
    // Если давно не было ответа от регулятора — считаем его оффлайн.
    portENTER_CRITICAL(&emergencyStopMux);
    if (reg_online && last_reg_online > 0 && (millis() - last_reg_online) > 15000UL) {
      reg_online = false;
    }
    portEXIT_CRITICAL(&emergencyStopMux);
  }
}

inline bool apply_regulator_voltage_blocking(float Volt, uint64_t powerGeneration) {
  POWER_DEBUG_LOG(WriteConsoleLog("Set current power =" + (String)Volt));
  vTaskDelay(100 / portTICK_PERIOD_MS);
  String hexString = String((int)(Volt * 10), HEX);
  const String command = "S" + hexString + "\r";
  if (!heater_uart_enqueue(
        UART_NUM_2,
        command.c_str(),
        command.length(),
        powerGeneration,
        true
      )) return false;
  target_power_volt = Volt;
  return true;
}

inline bool apply_regulator_mode_blocking(SafetyRegulatorMode mode, uint64_t powerGeneration) {
  const String Mode = regulator_mode_text(mode);
  if (Mode.length() == 0) return false;
  vTaskDelay(50 / portTICK_PERIOD_MS);
  const String command = "M" + Mode + "\r";
  if (!heater_uart_enqueue(
        UART_NUM_2,
        command.c_str(),
        command.length(),
        powerGeneration,
        mode != SAFETY_REGULATOR_MODE_SLEEP
      )) return false;
  vTaskDelay(300 / portTICK_PERIOD_MS);
  // [T14 п.29] Занятый лок -> false, но железо команду уже приняло: это не
  // отказ регулятора. Повтор записи кэша откладываем на process_pending_power_request().
  if (!set_current_power_mode_value(Mode)) arm_pending_power_mode_retry(mode);
  if (mode == SAFETY_REGULATOR_MODE_SLEEP) {
    target_power_volt = 0;
    current_power_volt = 0;
    current_power_p = 0;
  }
  return true;
}
