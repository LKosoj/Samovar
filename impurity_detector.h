#ifndef IMPURITY_DETECTOR_H
#define IMPURITY_DETECTOR_H

#include <Arduino.h>
#include "Samovar.h"
#include "samovar_api.h"
#include "runtime_helpers.h"
#include <math.h>

// Грейс-период после старта строки/ручного продолжения (мс)
static unsigned long detector_grace_until = 0;
// Окно блокировки детектора после ручного продолжения (мс)
static unsigned long detector_manual_override_until = 0;
// Стабилизация пара перед стартом детектора
static uint32_t detector_steam_stable_since = 0;
enum DetectorSteamStabilityReason : uint8_t {
  DETECTOR_STEAM_FILLING = 0,
  DETECTOR_STEAM_RANGE_HIGH,
  DETECTOR_STEAM_VARIANCE_HIGH,
  DETECTOR_STEAM_HOLDING,
  DETECTOR_STEAM_READY,
};
static DetectorSteamStabilityReason detector_steam_stability_reason = DETECTOR_STEAM_FILLING;
static float detector_steam_stability_span = 0.0f;
static float detector_steam_stability_variance = 0.0f;
// Минимальное число точек истории для критического тренда
static const uint8_t DETECTOR_MIN_HISTORY_CRITICAL = 10;

// Шаг квантования DS18B20 в 12-битном режиме (sensorinit.h: setResolution(addr, 12)).
// Датчик физически не может выдать изменение мельче этого значения, поэтому все пороги,
// связанные с шумом температуры, считаются от него, а не от абстрактных долей градуса.
static const float DETECTOR_SENSOR_QUANT_C = 0.0625f;

// Интервал между точками истории. Показания DS обновляются раз в секунду
// (triggerSysTicker), в одну точку усредняются все чтения за интервал: усреднение
// четырёх чтений снижает шум наклона примерно вчетверо, а окно 30 * 4 с = 2 минуты
// делает порог 0.04 °C/мин измеримым (за 58-секундное окно он был мельче кванта датчика).
static const uint32_t DETECTOR_SAMPLE_INTERVAL_MS = 4000UL;

// Порог стабильности пара и окно стабилизации. Раньше здесь стояли 0.1 °C размаха и
// дисперсия 0.000625 (СКО 0.4 кванта) — ниже собственного шума квантования: температура,
// «дышащая» между двумя соседними квантами, давала дисперсию 0.000977 и гейт не проходил
// НИКОГДА, из-за чего детектор на первой строке тела молча не включался.
static const float DETECTOR_STEAM_STABLE_SPAN = DETECTOR_SENSOR_QUANT_C * 3.0f;
static const float DETECTOR_STEAM_STABLE_VARIANCE =
    DETECTOR_SENSOR_QUANT_C * DETECTOR_SENSOR_QUANT_C;
static const uint32_t DETECTOR_STEAM_STABLE_MS = 600000UL; // 10 минут

// Порог предупреждения. Раньше базовое значение задавалось вручную через плотность
// насадки: 0.03 + (100 - PackDens) * 0.0005, то есть весь диапазон настройки двигал порог
// на ±25%, тогда как автоматические поправки в get_adaptive_threshold дают разброс в разы.
// Теперь база измеряется: детектор набирает собственный фоновый шум тренда на спокойном
// участке строки и ставит порог по нему. DEFAULT используется, пока фон не набран.
static const float DETECTOR_DEFAULT_WARNING_TREND = 0.04f;
static const float DETECTOR_MIN_WARNING_TREND = 0.02f;
static const float DETECTOR_MAX_WARNING_TREND = 0.15f;
// Сколько замеров фона набрать (60 * 4 с = 4 минуты) и сколько сигм заложить в порог
static const uint16_t DETECTOR_BG_SAMPLES = 60;
static const float DETECTOR_BG_SIGMA_K = 4.0f;
// Фон засчитывается только на спокойном участке: если средний тренд за время замера
// выше этого значения, колонна уже идёт вверх (квантованная «лесенка» подъёма даёт
// большой разброс тренда, и порог по нему ослабил бы детектор). Замер отбрасывается
// и начинается заново, до набора действует дефолтный порог.
static const float DETECTOR_BG_MAX_MEAN_TREND = DETECTOR_MIN_WARNING_TREND;

// Сколько замеров подряд тренд должен держаться выше критического порога, чтобы отбор
// был остановлен. Критическая ветка — единственная, которая ничем не фильтровалась:
// одиночный щелчок кванта датчика посреди окна даёт наклон 0.094 °C/мин и этого хватало
// для паузы отбора при плотности насадки от 85%.
static const uint8_t DETECTOR_CRITICAL_CONFIRM = 2;

// Минимум точек истории для ЛЮБОЙ реакции (снижение скорости, восстановление,
// подтверждение критики). Ветка предупреждения раньше срабатывала уже на 5 точках
// (20 с) сразу после грейс-периода — тренд по полупустому окну шумный.
static const uint8_t DETECTOR_MIN_HISTORY_REACT = 15;

// Грейс-периоды: после старта строки / авто-возобновления и после ручного продолжения
static const uint32_t DETECTOR_GRACE_MS = 30000UL;
static const uint32_t DETECTOR_MANUAL_OVERRIDE_MS = 60000UL;

// Критический порог = порог предупреждения * множитель; гистерезис — доля порога,
// на которую пороги снижения (выше) и восстановления (ниже) отстоят от него.
static const float DETECTOR_CRITICAL_MULT = 2.5f;
static const float DETECTOR_HYSTERESIS_FRAC = 0.15f;

// Снижение скорости: нижний предел коэффициента, интервалы между шагами (базовый,
// при тренде выше 60 % критического, выше 80 %), интервал и доля шага восстановления.
static const float DETECTOR_CORRECTION_FLOOR = 0.7f;
static const uint32_t DETECTOR_CORRECTION_INTERVAL_MS = 25000UL;
static const uint32_t DETECTOR_CORRECTION_INTERVAL_FAST_MS = 10000UL;
static const uint32_t DETECTOR_CORRECTION_INTERVAL_URGENT_MS = 5000UL;
static const float DETECTOR_CORRECTION_FAST_RATIO = 0.6f;
static const float DETECTOR_CORRECTION_URGENT_RATIO = 0.8f;
static const uint32_t DETECTOR_RECOVERY_INTERVAL_MS = 30000UL;
static const float DETECTOR_RECOVERY_STEP_FRAC = 0.4f; // восстановление медленнее реакции

// Адаптивные поправки порога: по дисперсии (от var 0.01 = СКО 0.1 °C до var 0.36 =
// СКО 0.6 °C порог растёт линейно до x2), по скорости отбора и по фазе хвостов.
static const float DETECTOR_VAR_LOW = 0.01f;
static const float DETECTOR_VAR_HIGH = 0.36f;
static const float DETECTOR_VAR_MAX_FACTOR = 2.0f;
static const float DETECTOR_RATE_HIGH_LPH = 0.5f;
static const float DETECTOR_RATE_HIGH_FACTOR = 1.3f;
static const float DETECTOR_RATE_LOW_LPH = 0.2f;
static const float DETECTOR_RATE_LOW_FACTOR = 0.85f;
static const float DETECTOR_TAILS_FACTOR = 1.2f;

// Поправка температуры кипения на атмосферное давление, °C на 1 мм рт. ст.
// (та же, что в sensorinit.h для UsePreccureCorrect).
static const float DETECTOR_PRESSURE_TEMP_COEF = 0.037f;

// Почему детектор сейчас не реагирует (для телеметрии и интерфейса)
enum DetectorIdleReason : uint8_t {
  DETECTOR_IDLE_ACTIVE = 0,      // следит и реагирует
  DETECTOR_IDLE_OFF,             // выключен в настройках / не тот режим или статус
  DETECTOR_IDLE_HEADS,           // головы: только наблюдение
  DETECTOR_IDLE_GRACE,           // грейс-период после старта строки / возобновления
  DETECTOR_IDLE_MANUAL,          // окно после ручного продолжения
  DETECTOR_IDLE_STEAM_WAIT,      // первая строка тела: ждёт стабилизации пара
  DETECTOR_IDLE_FILLING,         // окно истории ещё не набрано
  DETECTOR_IDLE_PAUSE,           // пауза (своя, по датчику или ручная)
  DETECTOR_IDLE_TAILS = 8,       // хвосты: только наблюдение
};
static DetectorIdleReason detector_idle_reason = DETECTOR_IDLE_OFF;

// [M-29] Предыдущее состояние источника датчика (для детекции смены)
// -1 = не инициализировано, 0 = пар, 1 = царга
static int8_t detector_last_pipe_sensor = -1;

// Накопитель усреднения между точками истории: сумма показаний и их количество.
// detector_last_ds_counter отсекает повторные чтения одного и того же значения —
// process_impurity_detector() вызывается из loop() сотни раз в секунду, а датчик
// обновляется раз в секунду.
static double detector_avg_sum = 0.0;
static uint16_t detector_avg_count = 0;
static uint32_t detector_last_ds_counter = 0;

// Замер фонового шума тренда на спокойном участке строки: сумма, сумма квадратов,
// счётчик. detector_bg_threshold = 0 означает «фон ещё не набран, порог берём дефолтный».
// detector_bg_restart() обнуляет только накопители (порог остаётся прежним до нового
// набора) — так фон перемеряется после каждого возврата скорости к базовой.
static double detector_bg_sum = 0.0;
static double detector_bg_sumsq = 0.0;
static uint16_t detector_bg_count = 0;
static float detector_bg_threshold = 0.0f;

// [П3-1] Базовая скорость отбора текущей строки программы для детектора примесей.
// Обновляется при старте строки (run_program) и внешних/пользовательских вызовах
// set_pump_speed(updateBase=true). Корректировки самого детектора базу НЕ трогают
// (updateBase=false), чтобы не портить program[N].Speed при резюме после паузы.
volatile float CurrentBaseSpeedRate = 0.0f;

// [П3-2] Счетчик стоп-пауз текущей строки программы (по датчику пара/царги или от
// детектора), кумулятивный за время строки (не только подряд идущие). Сбрасывается
// при смене строки и при срабатывании лимита (авто-снижение скорости).
volatile uint8_t RowStopPauseCount = 0;

// [Ф3] Отложенный захват Т тела. При старте строки B/C с ненулевой мощностью
// (run_program) старая Т тела обнуляется: колонна ещё не отреагировала на новую
// мощность, и захват через 0.5 с дал бы опору от прежнего режима. Новая Т тела берётся
// в withdrawal(), когда пар устоялся (is_steam_stable()) или истёк этот срок
// (DETECTOR_STEAM_STABLE_MS от старта строки - когда детектор выключен, история не
// ведётся и стабильность не наступает никогда). 0 = захват не ожидается.
static uint32_t body_temp_capture_deadline = 0;

// [Ф4] Т тела первого захвата в текущей строке - опора для предела автоподъёма
// BODY_TEMP_AUTOSET_MAX_RISE. Обнуляется при старте строки и ручной установке Т тела.
static float body_temp_row_base = 0.0f;
static float body_temp_pipe_row_base = 0.0f;

// Скользящее среднее Т пара и царги за последнюю минуту - для первого захвата Т тела.
// avgTemp - это последнее показание с шагом DETECTOR_SENSOR_QUANT_C, и одно случайное
// чтение сдвигало бы опору всех пауз строки. Детектор ведёт историю только одного
// датчика и бывает выключен, поэтому окно своё: точка раз в 4 чтения датчиков (~4 с).
static const uint8_t BODY_TEMP_AVG_POINTS = 15;
static const uint8_t BODY_TEMP_AVG_STEP = 4;
static float body_temp_avg_steam[BODY_TEMP_AVG_POINTS];
static float body_temp_avg_pipe[BODY_TEMP_AVG_POINTS];
static uint8_t body_temp_avg_count = 0;
static uint8_t body_temp_avg_index = 0;
static uint32_t body_temp_avg_ds_counter = 0;

inline void body_temp_avg_reset() {
  body_temp_avg_count = 0;
  body_temp_avg_index = 0;
}

inline void body_temp_avg_tick() {
  const uint32_t dsCounter = DSUpdateCounter;
  const uint32_t elapsed = dsCounter - body_temp_avg_ds_counter;
  if (elapsed < BODY_TEMP_AVG_STEP) return;
  // Сбор прерывался (другой режим, простой) - старые точки к колонне уже не относятся.
  if (elapsed > BODY_TEMP_AVG_STEP * 3) body_temp_avg_reset();
  body_temp_avg_ds_counter = dsCounter;
  body_temp_avg_steam[body_temp_avg_index] = SteamSensor.avgTemp;
  body_temp_avg_pipe[body_temp_avg_index] = PipeSensor.avgTemp;
  body_temp_avg_index = (body_temp_avg_index + 1) % BODY_TEMP_AVG_POINTS;
  if (body_temp_avg_count < BODY_TEMP_AVG_POINTS) body_temp_avg_count++;
}

// Пока точек нет, среднее - это само текущее показание.
inline float body_temp_average(const float* points, float current) {
  if (body_temp_avg_count == 0) return current;
  float sum = 0.0f;
  for (uint8_t i = 0; i < body_temp_avg_count; i++) sum += points[i];
  return sum / body_temp_avg_count;
}

// [Ф4] Разрешён ли ещё автоподъём Т тела в этой строке: ни пар, ни царга не ушли
// выше своей опоры больше, чем на BODY_TEMP_AUTOSET_MAX_RISE. Без опор - не разрешён.
inline bool body_temp_autoset_allowed() {
#ifdef USE_BODY_TEMP_AUTOSET
  return body_temp_row_base > 0.0f &&
         body_temp_pipe_row_base > 0.0f &&
         SteamSensor.avgTemp <= body_temp_row_base + BODY_TEMP_AUTOSET_MAX_RISE &&
         PipeSensor.avgTemp <= body_temp_pipe_row_base + BODY_TEMP_AUTOSET_MAX_RISE;
#else
  return false;
#endif
}

// Сброс накопителя усреднения и замера фона. Оба привязаны к истории: если история
// очищена, усреднять и калиброваться надо заново.
inline void detector_bg_restart() {
  detector_bg_sum = 0.0;
  detector_bg_sumsq = 0.0;
  detector_bg_count = 0;
}

inline void detector_reset_sampling() {
  detector_avg_sum = 0.0;
  detector_avg_count = 0;
  detector_bg_restart();
  detector_bg_threshold = 0.0f;
}

// Сброс истории температур и накопителей детектора: применяется при инициализации,
// полном сбросе и смене датчика-источника (пар/царга). Очищает буферы истории и
// времени выборки, обнуляет статистику окна и lastSampleTime — для немедленного
// начала сбора данных.
inline void detector_reset_history() {
  memset(impurityDetector.tempHistory, 0, sizeof(impurityDetector.tempHistory));
  memset(impurityDetector.sampleTime, 0, sizeof(impurityDetector.sampleTime));
  impurityDetector.historyIndex = 0;
  impurityDetector.historySize = 0;
  impurityDetector.historySum = 0.0f;
  impurityDetector.historySumSquares = 0.0f;
  impurityDetector.historyMin = 0.0f;
  impurityDetector.historyMax = 0.0f;
  impurityDetector.lastSampleTime = 0;
  impurityDetector.currentTrend = 0;
  impurityDetector.criticalConfirm = 0;
  impurityDetector.tempVariance = 0.0f;
  detector_reset_sampling();
}

// Полный сброс состояния детектора поверх detector_reset_history(): дополнительно
// обнуляет статус, коэффициент коррекции, время последней коррекции (задаёт
// вызывающий — 0 при инициализации, millis() при полном сбросе) и состояние
// стабилизации пара / выбора датчика.
inline void detector_reset_full(unsigned long lastCorrectionTimeValue) {
  detector_reset_history();
  impurityDetector.detectorStatus = 0;
  impurityDetector.correctionFactor = 1.0f;
  impurityDetector.lastCorrectionTime = lastCorrectionTimeValue;
  detector_steam_stable_since = 0;
  detector_steam_stability_reason = DETECTOR_STEAM_FILLING;
  detector_steam_stability_span = 0.0f;
  detector_steam_stability_variance = 0.0f;
  detector_last_pipe_sensor = -1; // [M-29] сброс выбора датчика
}

/**
 * Инициализация детектора
 */
void init_impurity_detector() {
  detector_reset_full(0);
}

/**
 * Полный сброс состояния (вызывается при смене программы или ручной установке Т тела)
 */
void reset_impurity_detector() {
  detector_reset_full(millis());
}

// Вызывается при старте новой строки программы
void detector_on_program_start() {
  detector_grace_until = millis() + DETECTOR_GRACE_MS; // общий грейс-период
  detector_manual_override_until = 0;
  detector_steam_stable_since = 0;
  detector_steam_stability_reason = DETECTOR_STEAM_FILLING;
  detector_steam_stability_span = 0.0f;
  detector_steam_stability_variance = 0.0f;
}

// Вызывается при ручном продолжении отбора
void detector_on_manual_resume() {
  reset_impurity_detector();
  detector_manual_override_until = millis() + DETECTOR_MANUAL_OVERRIDE_MS;
  detector_grace_until = detector_manual_override_until;
}

// Вызывается при авто-продолжении после детекторной паузы
void detector_on_auto_resume() {
  reset_impurity_detector();
  detector_grace_until = millis() + DETECTOR_GRACE_MS;
  detector_manual_override_until = 0;
}

/**
 * Дисперсия температуры в окне истории.
 * Считается по инкрементальным суммам, которые ведёт update_detector_history():
 * отдельный цикл по буферу для той же величины больше не нужен.
 */
float detector_history_variance() {
  const uint8_t n = impurityDetector.historySize;
  if (n < 5) return 0.0f; // Нужно минимум 5 точек для расчета

  const double mean = impurityDetector.historySum / n;
  double variance = impurityDetector.historySumSquares / n - mean * mean;
  if (variance < 0.0) variance = 0.0; // защита от накопленной ошибки округления
  return static_cast<float>(variance);
}

/**
 * Проверка стабилизации температуры пара по скользящему диапазону и дисперсии.
 */
bool is_steam_stable() {
  const uint32_t now = millis();
  const uint8_t count = impurityDetector.historySize;
  if (count < 30) {
    detector_steam_stable_since = 0;
    detector_steam_stability_reason = DETECTOR_STEAM_FILLING;
    detector_steam_stability_span = 0.0f;
    detector_steam_stability_variance = 0.0f;
    return false;
  }

  const float variance = detector_history_variance();
  detector_steam_stability_span =
      impurityDetector.historyMax - impurityDetector.historyMin;
  detector_steam_stability_variance = variance;

  if (detector_steam_stability_span > DETECTOR_STEAM_STABLE_SPAN) {
    detector_steam_stable_since = 0;
    detector_steam_stability_reason = DETECTOR_STEAM_RANGE_HIGH;
    return false;
  }
  if (variance > static_cast<double>(DETECTOR_STEAM_STABLE_VARIANCE)) {
    detector_steam_stable_since = 0;
    detector_steam_stability_reason = DETECTOR_STEAM_VARIANCE_HIGH;
    return false;
  }
  if (detector_steam_stable_since == 0) detector_steam_stable_since = now;
  if (now - detector_steam_stable_since < DETECTOR_STEAM_STABLE_MS) {
    detector_steam_stability_reason = DETECTOR_STEAM_HOLDING;
    return false;
  }
  detector_steam_stability_reason = DETECTOR_STEAM_READY;
  return true;
}

/**
 * Добавление температуры в историю
 * @param columnTemp - усреднённое показание за интервал между замерами
 * @param sampleMillis - момент замера, по нему считается наклон в calculate_temperature_trend
 */
void update_detector_history(float columnTemp, uint32_t sampleMillis) {
  if (impurityDetector.historySize == 30) {
    const float replaced =
        impurityDetector.tempHistory[impurityDetector.historyIndex];
    impurityDetector.historySum -= replaced;
    impurityDetector.historySumSquares -= static_cast<double>(replaced) * replaced;
  }
  impurityDetector.tempHistory[impurityDetector.historyIndex] = columnTemp;
  impurityDetector.sampleTime[impurityDetector.historyIndex] = sampleMillis;
  impurityDetector.historyIndex = (impurityDetector.historyIndex + 1) % 30;
  if (impurityDetector.historySize < 30) impurityDetector.historySize++;
  impurityDetector.historySum += columnTemp;
  impurityDetector.historySumSquares += static_cast<double>(columnTemp) * columnTemp;

  const uint8_t oldest =
      (impurityDetector.historyIndex - impurityDetector.historySize + 30) % 30;
  impurityDetector.historyMin = impurityDetector.tempHistory[oldest];
  impurityDetector.historyMax = impurityDetector.tempHistory[oldest];
  for (uint8_t i = 1; i < impurityDetector.historySize; i++) {
    const uint8_t index = (oldest + i) % 30;
    const float value = impurityDetector.tempHistory[index];
    if (value < impurityDetector.historyMin) impurityDetector.historyMin = value;
    if (value > impurityDetector.historyMax) impurityDetector.historyMax = value;
  }

  // Дисперсия считается из тех же инкрементальных сумм за O(1), поэтому обновляется
  // каждый замер (раньше был отдельный цикл по буферу и счётчик "раз в 5 обновлений").
  impurityDetector.tempVariance = detector_history_variance();
}

/**
 * Расчет температурного тренда (°C/мин) методом линейной регрессии
 */
float calculate_temperature_trend() {
  uint8_t n = impurityDetector.historySize;
  if (n < 5) return 0.0f; // Нужно минимум 5 точек для расчета тренда

  const uint8_t oldest = (impurityDetector.historyIndex - n + 30) % 30;
  const uint32_t baseTime = impurityDetector.sampleTime[oldest];

  float sumX = 0, sumY = 0, sumXY = 0, sumX2 = 0;
  for (uint8_t i = 0; i < n; i++) {
    // Индекс в кольцевом буфере: от самого старого к самому новому
    uint8_t idx = (oldest + i) % 30;
    // Секунды от начала окна по ФАКТИЧЕСКОМУ времени замера. Раньше здесь стояло
    // x = i * 2.0f — предположение "точки идут ровно через 2 секунды". Реальный шаг
    // плавает (загруженный веб-сервер, запись на файловую систему), и наклон искажался.
    // Разность беззнаковых корректна и при переполнении millis().
    float x = static_cast<float>(impurityDetector.sampleTime[idx] - baseTime) / 1000.0f;
    float y = impurityDetector.tempHistory[idx];

    sumX += x;
    sumY += y;
    sumXY += x * y;
    sumX2 += x * x;
  }

  float denominator = (n * sumX2 - sumX * sumX);
  if (denominator == 0) return 0.0f;

  float slope = (n * sumXY - sumX * sumY) / denominator;
  return slope * 60.0f; // Изменение в минуту
}

/**
 * Один такт сбора данных: накопить показание датчика и, если интервал истёк,
 * положить в историю усреднённое значение и пересчитать тренд.
 * @return true, если добавлена новая точка (тренд пересчитан)
 *
 * Усреднение здесь — ключевая часть: показания DS18B20 квантованы шагом 0.0625 °C,
 * и на коротком окне тренд получался ступенчатым (либо ровно 0, либо сразу ~0.09 °C/мин).
 * Среднее нескольких чтений даёт дробное значение между квантами.
 */
bool detector_sample_tick(float detectorTemp, uint32_t now) {
  // Одно и то же показание датчика не должно попадать в среднее несколько раз:
  // детектор вызывается из loop() сотни раз в секунду, датчик обновляется раз в секунду.
  const uint32_t dsCounter = DSUpdateCounter;
  if (dsCounter != detector_last_ds_counter) {
    detector_last_ds_counter = dsCounter;
    detector_avg_sum += detectorTemp;
    detector_avg_count++;
  }

  if (now - impurityDetector.lastSampleTime < DETECTOR_SAMPLE_INTERVAL_MS) return false;

  // Если новых чтений датчика не было (сбои опроса), берём текущее значение как есть.
  const float sample = (detector_avg_count > 0)
                           ? static_cast<float>(detector_avg_sum / detector_avg_count)
                           : detectorTemp;
  detector_avg_sum = 0.0;
  detector_avg_count = 0;

  update_detector_history(sample, now);
  impurityDetector.currentTrend = calculate_temperature_trend();
  impurityDetector.lastSampleTime = now;
  return true;
}

/**
 * Замер фонового шума тренда. Пока детектор спокоен, копим разброс собственных
 * показаний тренда, а по набору статистики выставляем порог предупреждения =
 * DETECTOR_BG_SIGMA_K сигм разброса. Это заменяет ручной ввод плотности насадки:
 * разброс учитывает и шум датчика, и то, как дышит колонна.
 * Среднее в порог НЕ входит, а замер на подъёме (средний тренд выше
 * DETECTOR_BG_MAX_MEAN_TREND) отбрасывается: иначе начало проскока «съело» бы порог
 * и детектор ослаб бы именно тогда, когда нужен.
 */
void detector_update_background() {
  if (detector_bg_count >= DETECTOR_BG_SAMPLES) return; // фон уже набран
  if (impurityDetector.historySize < 30) return;        // окно ещё не заполнено

  const double trend = impurityDetector.currentTrend;
  detector_bg_sum += trend;
  detector_bg_sumsq += trend * trend;
  detector_bg_count++;
  if (detector_bg_count < DETECTOR_BG_SAMPLES) return;

  const double mean = detector_bg_sum / detector_bg_count;
  if (mean > static_cast<double>(DETECTOR_BG_MAX_MEAN_TREND)) {
    detector_bg_restart(); // участок не спокойный - меряем заново
    return;
  }
  double variance = detector_bg_sumsq / detector_bg_count - mean * mean;
  if (variance < 0.0) variance = 0.0;

  float threshold = static_cast<float>(DETECTOR_BG_SIGMA_K * sqrt(variance));
  if (threshold < DETECTOR_MIN_WARNING_TREND) threshold = DETECTOR_MIN_WARNING_TREND;
  if (threshold > DETECTOR_MAX_WARNING_TREND) threshold = DETECTOR_MAX_WARNING_TREND;
  detector_bg_threshold = threshold;
}

/**
 * Получить адаптивный порог с учетом дисперсии, скорости отбора и фазы процесса
 * @param variance - дисперсия температуры
 *                   Порог сравнения: variance > 0.01 соответствует stdDev > 0.1°C
 */
float get_adaptive_threshold(float baseThreshold, float variance, float volumePerHour, ProgramType processPhase) {
  float adaptiveThreshold = baseThreshold;

  // 1. Корректировка на основе дисперсии (стандартного отклонения)
  // Если дисперсия высокая, увеличиваем порог пропорционально
  // variance > 0.01 соответствует stdDev > 0.1°C (0.1^2 = 0.01)
  // variance > 0.36 соответствует stdDev > 0.6°C (0.6^2 = 0.36)
  if (variance > DETECTOR_VAR_LOW) {
    // Линейная аппроксимация: при DETECTOR_VAR_LOW -> фактор 1.0, при DETECTOR_VAR_HIGH -> DETECTOR_VAR_MAX_FACTOR
    float varianceFactor = 1.0f + (variance - DETECTOR_VAR_LOW) *
                                      ((DETECTOR_VAR_MAX_FACTOR - 1.0f) / (DETECTOR_VAR_HIGH - DETECTOR_VAR_LOW));
    if (varianceFactor > DETECTOR_VAR_MAX_FACTOR) varianceFactor = DETECTOR_VAR_MAX_FACTOR;
    adaptiveThreshold *= varianceFactor;
  }

  // 2. Корректировка на основе скорости отбора
  // При высокой скорости отбора (> 0.5 л/ч) порог должен быть выше
  // При низкой скорости (< 0.1 л/ч) порог может быть ниже
  if (volumePerHour > 0.1f) {
    if (volumePerHour > DETECTOR_RATE_HIGH_LPH) {
      adaptiveThreshold *= DETECTOR_RATE_HIGH_FACTOR;
    } else if (volumePerHour < DETECTOR_RATE_LOW_LPH) {
      adaptiveThreshold *= DETECTOR_RATE_LOW_FACTOR;
    }
  }

  // 3. Корректировка на основе фазы процесса
  // Тело: стандартный порог
  // Хвосты: менее чувствительный (больше примесей ожидается)
  // Головы ('H') сюда не попадают - на них детектор только наблюдает
  // (см. process_impurity_detector)
  if (processPhase == 'T') {
    adaptiveThreshold *= DETECTOR_TAILS_FACTOR; // Хвосты - менее чувствительный (больше примесей ожидается)
  }
  // "B" (тело) и "C" (предзахлеб) - без изменений

  return adaptiveThreshold;
}

/**
 * Проверка, является ли текущая программа первой программой отбора тела (B/C) после голов (H)
 * Учитывает возможность наличия программ паузы (P) между H и B/C
 * @return true если текущая программа - первая B/C после H, false иначе
 */
bool is_first_body_program_after_heads(uint8_t currentProgram, ProgramType currentType) {
  // Текущая программа должна быть B или C
  if (currentProgram >= PROGRAM_MAX || (currentType != 'B' && currentType != 'C')) {
    return false;
  }

  // Тело первой строкой программы: голов перед ним нет по определению. Ниже цикл дал бы
  // тот же ответ (i стартует с -1 и сразу проваливает условие), но намерение читалось бы
  // только вместе с типом счётчика. Проверка явная, чтобы это не приходилось выводить.
  if (currentProgram == 0) {
    return false;
  }

  // Проверяем предыдущие программы, пропуская P
  for (int i = currentProgram - 1; i >= 0; i--) {
    ProgramType previousType = program_type_at(static_cast<uint8_t>(i));
    if (program_type_empty(previousType)) {
      break; // Конец списка программ
    }

    // Пропускаем программы паузы
    if (previousType == 'P') {
      continue;
    }

    // Если нашли программу отбора голов - это первая программа тела
    if (previousType == 'H') {
      return true;
    }

    // Если нашли другую программу (не H и не P), то это не первая программа тела
    // Например, если между предыдущей B/C и текущей был другой тип
    return false;
  }

  // Если не нашли H в предыдущих программах - это не первая программа тела после голов
  return false;
}

/**
 * [П3-2] Политика реакции на повторяющиеся стоп-паузы одной строки программы:
 * если подряд накопилось PROGRAM_ROW_STOP_PAUSE_LIMIT пауз (по датчику пара/царги
 * или от детектора) без смены строки - снижаем базовую скорость строки на фиксированный
 * процент, чтобы колонна не продолжала раз за разом упираться в тот же предел.
 */
inline void apply_row_stop_pause_policy() {
  if (RowStopPauseCount < PROGRAM_ROW_STOP_PAUSE_LIMIT) return;
  RowStopPauseCount = 0;
  if (CurrentBaseSpeedRate <= 0) return;
  float reducedRate = CurrentBaseSpeedRate * (1.0f - PROGRAM_ROW_STOP_PAUSE_SPEED_CUT_PCT / 100.0f);
  float reducedStepSpeed = get_speed_from_rate(reducedRate);
  set_pump_speed(reducedStepSpeed, false, true, UI_CONTROL_SOURCE_AUTO_SPEED);  // continue_process=false: насос остаётся стоять, меняем только базу на будущее резюме
  SendMsg(TR(DET_LINE_NUM, "Строка №") + String(ProgramNum + 1) + ": " + String(PROGRAM_ROW_STOP_PAUSE_LIMIT) +
          TR(DET_STOP_PAUSES_RATE_CUT, " стоп-паузы подряд. Базовая скорость снижена до ") + String(reducedRate, 2) + TR(DET_UNIT_LPH_DOT, " л/ч."), ALARM_MSG);
}

/**
 * Базовый порог предупреждения (°C/мин) до адаптивных поправок.
 * Пока фон не набран — фиксированный дефолт, дальше — измеренный шум тренда.
 */
inline float detector_base_warning_threshold() {
  return (detector_bg_threshold > 0.0f) ? detector_bg_threshold
                                        : DETECTOR_DEFAULT_WARNING_TREND;
}

/**
 * Полный порог предупреждения с адаптивными поправками.
 * Единственное место, где он считается: и рабочая логика в process_impurity_detector,
 * и порог восстановления для withdrawal() зовут именно эту функцию. Раньше формула
 * была продублирована, и правка в одном месте разводила пороги реакции и возврата.
 */
inline float detector_warning_threshold() {
  const ProgramType currentType = program_type_at(ProgramNum);
  const float currentVolumePerHour = (CurrentBaseSpeedRate > 0) ? CurrentBaseSpeedRate : 0.24f;
  const ProgramType processPhase = !program_type_empty(currentType) ? currentType : 'B';
  return get_adaptive_threshold(detector_base_warning_threshold(),
                                impurityDetector.tempVariance,
                                currentVolumePerHour, processPhase);
}

/**
 * [П3-4] Порог восстановления тренда.
 * Используется withdrawal() для проверки "тренд устоялся" перед резюме
 * после паузы, поставленной детектором.
 */
inline float detector_current_recovery_threshold() {
  const float warningThreshold = detector_warning_threshold();
  return warningThreshold - warningThreshold * DETECTOR_HYSTERESIS_FRAC;
}

inline bool detector_trend_settled() {
  return impurityDetector.currentTrend < detector_current_recovery_threshold();
}

/**
 * @brief [П3-7] Шаг коррекции (доля 0.01-0.20) на основе SamSetup.autospeed
 * (0-99%, "Процент изменения скорости"). 0/не задано -> дефолт 5%. Клампим
 * до 20%, чтобы одна коррекция не могла резко обрушить скорость (веб-форма
 * допускает до 99%, а это поле раньше было полностью мёртвым/непроверенным).
 */
inline float get_detector_correction_step() {
  uint8_t pct = SamSetup.autospeed;
  if (pct < 1) pct = 5;
  if (pct > 20) pct = 20;
  return pct / 100.0f;
}

inline float detector_temperature_for_history(float rawTemperature) {
  if (!SamSetup.UsePreccureCorrect && bme_pressure > 0) {
    rawTemperature += (760.0f - bme_pressure) * DETECTOR_PRESSURE_TEMP_COEF;
  }
  return rawTemperature;
}

// Пересчёт и применение скорости насоса под текущий correctionFactor детектора.
// Общий код для веток коррекции и восстановления скорости в process_impurity_detector().
// Возвращает, изменилась ли фактическая команда привода. Коэффициент может меняться
// без изменения целого числа шагов в секунду, и тогда переставлять таймер и сообщать
// о снижении скорости нельзя.
inline bool apply_detector_speed_correction(float baseSpeedRate) {
  if (program_type_at(ProgramNum) == 'T') return false;
  if (baseSpeedRate <= 0) return false;
  const float previousActualVolumePerHour = ActualVolumePerHour;
  float baseStepSpeed = get_speed_from_rate(baseSpeedRate);
  float targetStepSpeed = baseStepSpeed * impurityDetector.correctionFactor;
  if (targetStepSpeed < 1.0f ||
      (uint16_t)targetStepSpeed == CurrrentStepperSpeed) {
    ActualVolumePerHour = previousActualVolumePerHour;
    return false;
  }
  set_pump_speed(targetStepSpeed, true, false, UI_CONTROL_SOURCE_DETECTOR);
  return true;
}

/**
 * Основная логика работы детектора
 */
void process_impurity_detector() {
  // [L-20/M-30] Детектор выключен в настройках — сбрасываем всё и выходим.
  // useDetector — единственный выключатель детектора; на B/C он управляет и может
  // поставить критическую паузу, на H/T только ведёт наблюдение. useautospeed лишь
  // разрешает снижение и восстановление скорости на B/C.
  if (!SamSetup.useDetector) {
    impurityDetector.detectorStatus = 0;
    detector_idle_reason = DETECTOR_IDLE_OFF;
    // [T05] Применяем сброшенный correctionFactor к скорости насоса, иначе накопленная
    // ранее коррекция навсегда останется в скорости после выключения детектора/автоскорости.
    // Только по факту сброса: process_impurity_detector() зовётся из loop() (~200 раз в
    // секунду), а когда коррекции уже нет, переставлять насосу ту же скорость незачем -
    // это перезапись периода таймера степпера на каждом обороте без единого изменения.
    if (impurityDetector.correctionFactor != 1.0f) {
      impurityDetector.correctionFactor = 1.0f;
      apply_detector_speed_correction(CurrentBaseSpeedRate);
    }
    return;
  }

  // Корректировку скорости выключили при накопленной коррекции — вернуть базовую скорость.
  if (!SamSetup.useautospeed && impurityDetector.correctionFactor != 1.0f) {
    impurityDetector.correctionFactor = 1.0f;
    apply_detector_speed_correction(CurrentBaseSpeedRate);
  }

  // Паузы в ходе активного цикла (статус 15 = program_Wait, статус 40 = PauseOn):
  // сохраняем correctionFactor, только снимаем статус детектора
  if (SamovarStatusInt == SAMOVAR_STATUS_RECT_AUTOPAUSE || SamovarStatusInt == SAMOVAR_STATUS_PAUSED) {
    impurityDetector.detectorStatus = 0;
    detector_idle_reason = DETECTOR_IDLE_PAUSE;
    // correctionFactor НЕ трогаем — накопленная коррекция сохраняется на время паузы
    // [П3-4] Во время паузы, поставленной САМИМ детектором, тренд продолжаем обновлять —
    // иначе withdrawal() никогда не увидит "тренд устоялся" (значение замороженное
    // на критическом уровне момента входа в паузу). Паузы по пару/царге и ручная —
    // тренд по-прежнему замораживаем (данные при остановленном насосе нерепрезентативны).
    ProgramWaitType pauseWaitType = PROGRAM_WAIT_NONE;
    bool isDetectorOwnPause = program_Wait && copy_program_wait_type(pauseWaitType) && pauseWaitType == PROGRAM_WAIT_DETECTOR;
    if (isDetectorOwnPause) {
      bool usePipeSensor = (detector_last_pipe_sensor == 1);
      float detectorTemp = detector_temperature_for_history(
          usePipeSensor ? PipeSensor.avgTemp : SteamSensor.avgTemp);
      detector_sample_tick(detectorTemp, millis());
      return;
    }
    return;
  }

  // Любой другой статус, кроме активного отбора (10) — сброс
  if (SamovarStatusInt != SAMOVAR_STATUS_RECT_WITHDRAWAL) {
    impurityDetector.detectorStatus = 0;
    detector_idle_reason = DETECTOR_IDLE_OFF;
    // [T05] см. пояснение выше: применяем сброс correctionFactor к скорости насоса -
    // один раз, по факту сброса, а не на каждом обороте loop().
    if (impurityDetector.correctionFactor != 1.0f) {
      impurityDetector.correctionFactor = 1.0f;
      apply_detector_speed_correction(CurrentBaseSpeedRate);
    }
    return;
  }

  // Детектор работает только в режиме ректификации
  if (Samovar_Mode != SAMOVAR_RECTIFICATION_MODE) {
    impurityDetector.detectorStatus = 0;
    detector_idle_reason = DETECTOR_IDLE_OFF;
    return;
  }

  const uint8_t currentProgram = ProgramNum;
  const ProgramType currentType = program_type_at(currentProgram);

  // Детектор не работает во время программы типа "P" (Пауза)
  // Во время паузы отбор должен быть полностью остановлен и не возобновляться детектором
  if (currentType == 'P') {
    impurityDetector.detectorStatus = 0;
    detector_idle_reason = DETECTOR_IDLE_PAUSE;
    // Не меняем correctionFactor, чтобы сохранить состояние на момент паузы
    return;
  }

  ProgramWaitType currentWaitType = PROGRAM_WAIT_NONE;
  if (program_Wait && !copy_program_wait_type(currentWaitType)) {
    SendMsg(TR(DET_PAUSE_TYPE_BUSY, "Детектор: тип автоматической паузы занят. Проверка пропущена."), WARNING_MSG);
    impurityDetector.detectorStatus = 0;
    detector_idle_reason = DETECTOR_IDLE_PAUSE;
    return;
  }

  // Детектор не работает во время паузы по царге или пару (автоматическая пауза из-за превышения температуры)
  // При такой паузе детектор был сброшен при её установке, и должен оставаться неактивным
  if (program_Wait && (currentWaitType == PROGRAM_WAIT_PIPE || currentWaitType == PROGRAM_WAIT_STEAM)) {
    impurityDetector.detectorStatus = 0;
    detector_idle_reason = DETECTOR_IDLE_PAUSE;
    return;
  }

  unsigned long now = millis();
  if (detector_manual_override_until > 0 && (int32_t)(now - detector_manual_override_until) < 0) {
    impurityDetector.detectorStatus = 0;
    detector_idle_reason = DETECTOR_IDLE_MANUAL;
    return;
  }

  // [M-29] Выбор датчика температуры с гистерезисом ±0.5°C вокруг 92°:
  // - при Т куба < 91.5°C: контроль по пару
  // - при Т куба >= 92.5°C: контроль по царге
  // - в зоне [91.5, 92.5): сохраняем предыдущий источник (гистерезис, без дребезга)
  //
  // [fix] При невалидной Т куба (≤ 0: ошибка DS18B20 = -127, неинициализировано = 0)
  // НЕ переключаем источник и НЕ сбрасываем историю — сохраняем текущий выбор датчика
  // до восстановления валидной температуры.
  bool usePipeSensor;
  bool sensorChanged = false;
  if (TankSensor.avgTemp <= 0.0f) {
    // Невалидная Т куба: блок выбора/смены датчика пропускается целиком.
    // detector_last_pipe_sensor не изменяется; sensorChanged остаётся false.
    if (detector_last_pipe_sensor < 0) {
      // Датчик ещё не инициализирован — безопасный дефолт: пар
      usePipeSensor = false;
    } else {
      usePipeSensor = (detector_last_pipe_sensor == 1);
    }
  } else if (detector_last_pipe_sensor < 0) {
    // Первая инициализация при валидной Т куба: выбираем без гистерезиса
    usePipeSensor = (TankSensor.avgTemp >= 92.0f);
    // sensorChanged = false: история пуста, очищать нечего
    detector_last_pipe_sensor = usePipeSensor ? 1 : 0;
  } else if (TankSensor.avgTemp >= 92.5f) {
    usePipeSensor = true;
    sensorChanged = (detector_last_pipe_sensor != 1);
    detector_last_pipe_sensor = 1;
  } else if (TankSensor.avgTemp < 91.5f) {
    usePipeSensor = false;
    sensorChanged = (detector_last_pipe_sensor != 0);
    detector_last_pipe_sensor = 0;
  } else {
    // Зона гистерезиса — сохраняем предыдущий источник
    usePipeSensor = (detector_last_pipe_sensor == 1);
  }

  // При фактической смене источника датчика — очищаем историю тренда,
  // чтобы линейная регрессия не считалась по смешанным данным двух датчиков
  if (sensorChanged) {
    // [fix M-29] detector_reset_history() тот же сброс истории/накопителей, что при
    // инициализации и полном сбросе, включая lastSampleTime = 0 — немедленный старт
    // сбора с нового датчика. detectorStatus/correctionFactor/lastCorrectionTime и
    // detector_steam_*/detector_last_pipe_sensor намеренно НЕ трогаются: это состояние
    // строки программы и выбора датчика, а не истории.
    detector_reset_history();
    // Короткий грейс-период: дать буферу заполниться свежими данными (30 сек)
    unsigned long detector_new_grace_until = now + DETECTOR_GRACE_MS;
    if (detector_grace_until == 0 || (int32_t)(detector_grace_until - detector_new_grace_until) < 0) {
      detector_grace_until = detector_new_grace_until;
    }
  }

  float detectorTemp = detector_temperature_for_history(
      usePipeSensor ? PipeSensor.avgTemp : SteamSensor.avgTemp);

  // Сбор данных: показания усредняются, точка ложится в историю раз в интервал
  const bool trendUpdated = detector_sample_tick(detectorTemp, now);

  // Головы: рост Т пара штатен, это не проскок примесей. Хвосты тоже наблюдаем без
  // управляющих действий; на H/T нельзя менять скорость или ставить паузу.
  // История и тренд выше уже обновлены - телеметрия и лог перегона остаются живыми.
  // correctionFactor держим равным 1.0: скорость задаёт только строка программы
  // (run_program), детектор её не трогает.
  if (currentType == 'H' || currentType == 'T') {
    impurityDetector.detectorStatus = 0;
    impurityDetector.correctionFactor = 1.0f;
    impurityDetector.criticalConfirm = 0;
    detector_idle_reason = currentType == 'H' ? DETECTOR_IDLE_HEADS : DETECTOR_IDLE_TAILS;
    return;
  }

  // Грейс-период после старта строки/продолжения: не реагируем.
  // Подтверждения критики обнуляем: пока детектор молчит, накопленные замеры
  // относятся к прошлому состоянию колонны и не должны сработать сразу после грейса.
  if (detector_grace_until > 0 && (int32_t)(now - detector_grace_until) < 0) {
    impurityDetector.detectorStatus = 0;
    impurityDetector.criticalConfirm = 0;
    detector_idle_reason = DETECTOR_IDLE_GRACE;
    return;
  }

  // Для первой программы тела/предзахлеба после голов: ждать стабилизацию 10 минут.
  // Проверка идёт по ТОМУ ЖЕ датчику, что выбран выше (пар или царга): is_steam_stable()
  // считает диапазон и дисперсию по истории детектора, а история ведётся по detectorTemp.
  // Раньше здесь стояло условие !usePipeSensor, и при уходе контроля на царгу
  // (Т куба >= 92.5) защита первой строки тела молча отключалась.
  if (is_first_body_program_after_heads(currentProgram, currentType)) {
    if (!is_steam_stable()) {
      impurityDetector.detectorStatus = 0;
      detector_idle_reason = DETECTOR_IDLE_STEAM_WAIT;
      return;
    }
  }

  // Окно истории ещё не набрано до минимума — тренд по нему шумный, не реагируем.
  if (impurityDetector.historySize < DETECTOR_MIN_HISTORY_REACT) {
    impurityDetector.detectorStatus = 0;
    impurityDetector.criticalConfirm = 0;
    detector_idle_reason = DETECTOR_IDLE_FILLING;
    return;
  }
  detector_idle_reason = DETECTOR_IDLE_ACTIVE;

  // Замер фона: пока детектор спокоен и никто не вмешивался в скорость, копим
  // статистику собственного шума тренда. Из неё берётся базовый порог — вместо
  // ручной плотности насадки. Считаем только по новым точкам, иначе за секунду
  // набралось бы столько "замеров", сколько раз вызвался loop().
  if (trendUpdated && impurityDetector.detectorStatus == 0 &&
      impurityDetector.correctionFactor >= 1.0f && !program_Wait && !PauseOn) {
    detector_update_background();
  }

  // Порог предупреждения с адаптивными поправками (дисперсия, скорость отбора, фаза)
  float warningThreshold = detector_warning_threshold();

  float criticalThreshold = warningThreshold * DETECTOR_CRITICAL_MULT;

  // Гистерезис для предотвращения частых переключений (доля адаптивного порога)
  float hysteresis = warningThreshold * DETECTOR_HYSTERESIS_FRAC;
  float correctionThreshold = warningThreshold + hysteresis;  // Порог для снижения скорости
  float recoveryThreshold = warningThreshold - hysteresis;    // Порог для восстановления скорости

  // Подтверждение критического тренда. Считаем ТОЛЬКО по новым точкам: одиночный
  // выброс (щелчок кванта датчика, скачок атмосферного давления) даёт наклон около
  // 0.09 °C/мин и раньше этого хватало, чтобы мгновенно остановить отбор.
  bool hasCriticalHistory = (impurityDetector.historySize >= DETECTOR_MIN_HISTORY_CRITICAL);
  if (trendUpdated) {
    if (hasCriticalHistory && impurityDetector.currentTrend > criticalThreshold) {
      if (impurityDetector.criticalConfirm < 255) impurityDetector.criticalConfirm++;
    } else {
      impurityDetector.criticalConfirm = 0;
    }
  }

  // Реакция на тренд
  // Пауза детектора не меняется ни одной из веток ниже раньше своего чтения
  // (program_Wait выставляется только внутри критической ветки, уже после
  // использования isDetectorPause), а сами ветки взаимоисключающие - поэтому
  // значение можно посчитать один раз до цепочки if/else if.
  bool isDetectorPause = (program_Wait && currentWaitType == PROGRAM_WAIT_DETECTOR);
  if (impurityDetector.criticalConfirm >= DETECTOR_CRITICAL_CONFIRM) {
    // КРИТИЧЕСКИЙ ПРОСКОК: Ставим на ПАУЗУ (всегда реагируем на критический)
    // Но только если нет ручной паузы пользователя
    if (!program_Wait && !PauseOn) {
      if (!set_program_wait_type(PROGRAM_WAIT_DETECTOR, pdMS_TO_TICKS(500))) {
        SendMsg(TR(DET_PAUSE_TYPE_SET_FAILED, "Детектор: не удалось установить тип паузы."), WARNING_MSG);
        impurityDetector.detectorStatus = 0;
        return;
      }
      impurityDetector.detectorStatus = 2; // Breakthrough
      program_Wait = true;
      pause_withdrawal(true);
      if (PauseOn) runtime_pair_begin(UI_WAIT_RECT_DETECTOR,
                                      TR(DET_PAUSE_CRITICAL_TREND, "Пауза отбора: критический тренд"), ALARM_MSG);
      uint16_t delaySec = usePipeSensor ? PipeSensor.Delay : SteamSensor.Delay;
      t_min = now + delaySec * 1000;
      set_buzzer(true);
      SendMsg(TR(DET_CRITICAL_TREND_PAUSE, "Детектор: Критический тренд! Пауза отбора. (тренд: ") +
              String(impurityDetector.currentTrend, 3) + ", variance: " +
              String(impurityDetector.tempVariance, 4) + ")", ALARM_MSG);
      RowStopPauseCount++;
      apply_row_stop_pause_policy();
    } else if (isDetectorPause && impurityDetector.detectorStatus != 2) {
      // Пауза уже установлена детектором, но статус почему-то не 2 - восстанавливаем
      impurityDetector.detectorStatus = 2; // Breakthrough
    }
  } else if (impurityDetector.currentTrend > correctionThreshold) {
    // ПРЕДУПРЕЖДЕНИЕ: Постепенно снижаем скорость
    // Но только если нет ручной паузы пользователя
    // И не устанавливаем статус "коррекция", если пауза уже установлена детектором
    if (!PauseOn && !isDetectorPause) {
      impurityDetector.detectorStatus = 1; // Correction

      // Для первой программы отбора тела после голов: вместо снижения скорости
      // устанавливаем новую температуру тела
      bool isFirstBodyProgram = is_first_body_program_after_heads(currentProgram, currentType);

      // [Ф4] Подъём Т тела ограничен BODY_TEMP_AUTOSET_MAX_RISE от первого захвата в
      // строке - выше него предупреждение детектора обрабатывается как в обычной строке.
      if (isFirstBodyProgram && body_temp_autoset_allowed()) {
        // Это первая программа тела - устанавливаем новую Т тела вместо снижения скорости
        set_body_temp();
        SendMsg(TR(DET_NEW_BODY_T, "Детектор: Установка новой Т тела (первая программа тела, тренд ") +
                String(impurityDetector.currentTrend, 3) + ", variance: " +
                String(impurityDetector.tempVariance, 4) + ")", WARNING_MSG);
        // Не снижаем скорость сразу, дадим детектору время адаптироваться к новой Т тела
        impurityDetector.lastCorrectionTime = now;
        return; // Выходим, чтобы не применять снижение скорости в этом цикле
      }

      // Без корректировки скорости детектор только сообщает о росте (статус 1)
      // и ждёт критического порога для паузы.
      if (!SamSetup.useautospeed) return;

      // Обычная логика снижения скорости (для не первой программы тела)
      // Адаптивный интервал коррекции: при быстром росте температуры корректируем чаще
      unsigned long correctionInterval = DETECTOR_CORRECTION_INTERVAL_MS;
      float trendRatio = impurityDetector.currentTrend / criticalThreshold;
      if (trendRatio > DETECTOR_CORRECTION_URGENT_RATIO) {
        correctionInterval = DETECTOR_CORRECTION_INTERVAL_URGENT_MS;
      } else if (trendRatio > DETECTOR_CORRECTION_FAST_RATIO) {
        correctionInterval = DETECTOR_CORRECTION_INTERVAL_FAST_MS;
      }

      if (now - impurityDetector.lastCorrectionTime > correctionInterval) {
        float correctionStep = get_detector_correction_step();
        const float previousFactor = impurityDetector.correctionFactor;
        impurityDetector.correctionFactor *= (1.0f - correctionStep);
        if (impurityDetector.correctionFactor < DETECTOR_CORRECTION_FLOOR) impurityDetector.correctionFactor = DETECTOR_CORRECTION_FLOOR;
        impurityDetector.lastCorrectionTime = now;
        // Коэффициент упёрся в нижний предел 0.7 - скорость больше не меняется. Без этой
        // проверки сообщение уходило каждые 5-25 сек до конца строки (спам на хвостах).
        const bool factorChanged = impurityDetector.correctionFactor != previousFactor;

        // Сообщаем о снижении только после изменения фактической команды.
        if (factorChanged) {
          bool speedApplied = apply_detector_speed_correction(CurrentBaseSpeedRate);
          if (speedApplied) {
            SendMsg(TR(DET_RATE_REDUCTION, "Детектор: Снижение скорости (тренд ") + String(impurityDetector.currentTrend, 3) +
                    TR(DET_THRESHOLD, ", порог: ") + String(warningThreshold, 3) + ", variance: " +
                    String(impurityDetector.tempVariance, 4) + ")", NOTIFY_MSG);
          }
        }
      }
    }
  } else if (impurityDetector.currentTrend < recoveryThreshold) {
    // СТАБИЛЬНО: Плавное восстановление скорости (используется гистерезис)
    // НЕ сбрасываем detectorStatus в 0, если пауза была установлена детектором
    // Статус должен оставаться 2 (критический проскок), пока пауза активна
    if (!isDetectorPause) {
      impurityDetector.detectorStatus = 0; // Stable - только если пауза НЕ от детектора
    }
    // Восстанавливаем скорость только если нет паузы (ни ручной, ни автоматической от детектора)
    // Если пользователь поставил на паузу вручную, или есть автоматическая пауза - не возобновляем
    if (impurityDetector.correctionFactor < 1.0f && !PauseOn && !program_Wait) {
      if (now - impurityDetector.lastCorrectionTime > DETECTOR_RECOVERY_INTERVAL_MS) { // Восстанавливаем медленно
        impurityDetector.correctionFactor += get_detector_correction_step() * DETECTOR_RECOVERY_STEP_FRAC;
        if (impurityDetector.correctionFactor >= 1.0f) {
          impurityDetector.correctionFactor = 1.0f;
          // Скорость вернулась к базовой: перемерить фон, чтобы порог отражал текущее
          // состояние колонны, а не первые минуты строки. Старый порог действует до нового набора.
          detector_bg_restart();
        }
        impurityDetector.lastCorrectionTime = now;

        // Применяем новую скорость
        apply_detector_speed_correction(CurrentBaseSpeedRate);
      }
    }
  }
  // Зона между recoveryThreshold и correctionThreshold - зона нечувствительности (гистерезис)
}

// Состояние детектора для телеметрии: почему не реагирует и как идёт ожидание
// стабилизации пара (размах окна, °C; сколько секунд осталось держать стабильность).
inline uint8_t detector_idle_reason_code() {
  return static_cast<uint8_t>(detector_idle_reason);
}

inline float detector_steam_wait_span() {
  return detector_steam_stability_span;
}

inline uint16_t detector_steam_wait_left_sec() {
  if (detector_idle_reason != DETECTOR_IDLE_STEAM_WAIT) return 0;
  if (detector_steam_stability_reason != DETECTOR_STEAM_HOLDING) return DETECTOR_STEAM_STABLE_MS / 1000;
  const uint32_t held = millis() - detector_steam_stable_since;
  return held >= DETECTOR_STEAM_STABLE_MS ? 0 : static_cast<uint16_t>((DETECTOR_STEAM_STABLE_MS - held) / 1000);
}

#endif
