#ifndef __SAMOVAR_S_I_H_
#define __SAMOVAR_S_I_H_
#include <Arduino.h>
#include <DallasTemperature.h>
#include "Samovar.h"
#include "samovar_api.h"
#include "program_io.h"
#include "runtime_helpers.h"
#include "pumppwm.h"

#ifdef USE_LUA
#include "lua.h"
#endif

#include "debug_ds_emu.h"

// [Б7.2] Дефолт (не-SEM_AVR) для ректификации и общий дефолт для Lua -
// раньше был продублирован литералом в обеих ветках switch ниже, расхождение
// между копиями компилятор не поймал бы. Литерал остаётся литералом (#define,
// не const char*, - лишнего объекта в ОЗУ/флеше не заводим), просто с одним
// источником текста на обе ветки.
#define DEFAULT_PROGRAM_HBH45 "H;450;0.1;1;0;45\nB;450;1;1;0;45\nH;450;0.1;1;0;45\n"

ProgramParseResult prepare_default_program_for_mode(
    SAMOVAR_MODE mode,
    ProgramDraft& draft) {
  const char* defaultProgram = nullptr;
  switch (mode) {
    case SAMOVAR_BEER_MODE:
    case SAMOVAR_SUVID_MODE:
      defaultProgram = "M;45;0;0^0^0^0^0;0\nP;45;1;0^0^0^0^0;0\nP;60;1;0^0^0^0^0;0\nW;0;0;0^0^0^0^0;0\nB;0;1;0^0^0^0^0;0\nC;30;0;0^0^0^0^0;0\n";
      break;
    case SAMOVAR_DISTILLATION_MODE:
      defaultProgram = "A;80.00;1;0\nS;0.50;2;0\nS;0.30;3;0\n";
      break;
    case SAMOVAR_NBK_MODE:
      defaultProgram = NBK_DEFAULT_PROGRAM;
      break;
    case SAMOVAR_RECTIFICATION_MODE:
      // [Б7.2] Power=45 - абсолютная уставка при вольтовом пороге 40, но для SEM_AVR
      // порог 400 Вт: без отдельной ветки дефолт не прошёл бы новую проверку первой
      // строки, и load_default_program_for_mode() уходил бы в аварийную блокировку при
      // КАЖДОЙ загрузке (ректификация - режим по умолчанию на новом приборе).
      // 500 Вт - минимальная выразимая абсолютная уставка ваттного регулятора;
      // это программа-заглушка, оператор задаёт свою. Проверка первой строки
      // (program_io.h::prepare_program_for_mode(), logic.h::validate_rect_program_startable())
      // гейтится строго по SAMOVAR_RECTIFICATION_MODE, поэтому Lua в этот
      // #ifdef не заведён - его дефолт делит DEFAULT_PROGRAM_HBH45 с #else-веткой
      // ниже. У БК теперь собственная ветка ниже и собственное правило
      // (program_io.h::prepare_program_for_mode - как у дистилляции), но его
      // дефолт с Power=0 под это правило не попадает. [БК п.9]
#ifdef SAMOVAR_USE_SEM_AVR
      defaultProgram = "H;450;0.1;1;0;500\nB;450;1;1;0;500\nH;450;0.1;1;0;500\n";
#else
      defaultProgram = DEFAULT_PROGRAM_HBH45;
#endif
      break;
    case SAMOVAR_BK_MODE:
      // [БК п.9] Одна строка: тип T (порог = целевая T куба, как у дистилляции),
      // порог 93 (не влияет на переход - переход БК на BKPower зависит от
      // закипания/пара, см. BK.h), мощность 0 (её задаёт SamSetup.BKPower,
      // задача 9b), Тпара=0 (вода дефлегматора вручную). Пустая программа
      // парсером отвергается (PROGRAM_PARSE_EMPTY_INPUT), поэтому дефолт не
      // может быть "".
      defaultProgram = "T;93;1;0;0\n";
      break;
    case SAMOVAR_LUA_MODE:
      defaultProgram = DEFAULT_PROGRAM_HBH45;
      break;
    case SAMOVAR_CHEESE_MODE:
      defaultProgram =
          "H;63;90;1.0;1^0^0^0;0\n"
          "P;63;30;45;1^0^0^0;0\n"
          "C;34;45;0;1^0^0^0;0\n"
          "W;0;15;1;0^0^0^0;0\n"
          "P;34;15;25;1^0^0^0;0\n"
          "W;0;15;2;0^0^0^0;0\n"
          "M;0;1;0;1^0^30^0;0\n"
          "P;34;30;45;0^0^0^0;0\n"
          "W;0;15;4;0^0^0^0;0\n"
          "P;34;5;10;0^0^0^0;0\n"
          "M;0;10;0;1^0^0^0;0\n"
          "S;0;15;0;0^0^0^0;0\n"
          "W;0;15;3;0^0^0^0;0\n"
          "M;0;15;0;1^0^0^0;0\n"
          "W;0;30;5;0^0^0^0;0\n"
          "W;0;360;6;0^0^0^0;0\n";
      break;
    default:
      return program_parse_result(
          PROGRAM_PARSE_UNSUPPORTED_MODE,
          0,
          TR(SENS_UNSUPPORTED_DEFAULT_MODE, "неподдерживаемый режим default-программы"));
  }
  return prepare_program_for_mode(mode, String(defaultProgram), draft);
}

ProgramParseResult load_default_program_for_mode(SAMOVAR_MODE mode) {
  ProgramDraft draft{};
  ProgramParseResult result = prepare_default_program_for_mode(mode, draft);
  if (result.ok()) program_commit(draft);
  return result;
}

#ifdef USE_BME680
#define BME_STRING "BME680"
#include <Adafruit_BME680.h>
Adafruit_BME680 bme;  // I2C
#endif

#ifdef USE_BMP180
#include <Adafruit_BMP085_U.h>
#include "bmp180_pressure_filter.h"
#define BME_STRING "BMP180"
Adafruit_BMP085_Unified bme;  // I2C
static Bmp180PressureFilter bmp180PressureFilter = {0.0f, false, 0};
#endif

#ifdef USE_BMP280
#include <Adafruit_BMP280.h>
#include "bmp180_pressure_filter.h"
#define BME_STRING "BMP280"
Adafruit_BMP280 bme;  // I2C
#endif

#ifdef USE_BME280
#include <Adafruit_BME280.h>
#include "bmp180_pressure_filter.h"
#define BME_STRING "BME280"
Adafruit_BME280 bme;  // I2C
#endif

//**************************************************************************************************************
// Функции для работы с сенсорами
//**************************************************************************************************************

static const uint8_t SAMOVAR_DS_ADDRESS_MAX = 6;

struct DSAddressSnapshot {
  DeviceAddress addr[SAMOVAR_DS_ADDRESS_MAX];
  uint8_t count;
};

struct DSTemperatureSnapshot {
  DSAddressSnapshot addresses;
  float temperature[SAMOVAR_DS_ADDRESS_MAX];
  bool pending;
};

static DSTemperatureSnapshot dsTemperatureSnapshot = {};

extern portMUX_TYPE dsAddressMux;

inline void CopyDSAddress(const uint8_t* DevSAddress, uint8_t* DevTAddress) {
  for (uint8_t dsj = 0; dsj < 8; dsj++) {
    DevTAddress[dsj] = DevSAddress[dsj];
  }
}

inline void set_invalid_ds_address(uint8_t* address) {
  for (uint8_t dsj = 0; dsj < 8; dsj++) {
    address[dsj] = 255;
  }
}

inline bool ds_address_equal(const uint8_t* left, const uint8_t* right) {
  for (uint8_t dsj = 0; dsj < 8; dsj++) {
    if (left[dsj] != right[dsj]) return false;
  }
  return true;
}

inline void copy_ds_address_snapshot(DSAddressSnapshot& snapshot) {
  snapshot.count = 0;
  for (uint8_t i = 0; i < SAMOVAR_DS_ADDRESS_MAX; i++) {
    set_invalid_ds_address(snapshot.addr[i]);
  }

  portENTER_CRITICAL(&dsAddressMux);
  uint8_t count = DScnt;
  if (count > SAMOVAR_DS_ADDRESS_MAX) count = SAMOVAR_DS_ADDRESS_MAX;
  snapshot.count = count;
  for (uint8_t i = 0; i < count; i++) {
    CopyDSAddress(DSAddr[i], snapshot.addr[i]);
  }
  portEXIT_CRITICAL(&dsAddressMux);
}

inline void refresh_ds_address_temperatures() {
  DSTemperatureSnapshot snapshot = {};
  copy_ds_address_snapshot(snapshot.addresses);
  for (uint8_t i = 0; i < snapshot.addresses.count; i++) {
    snapshot.temperature[i] = sensors.getTempC(snapshot.addresses.addr[i]);
  }
  portENTER_CRITICAL(&dsAddressMux);
  dsTemperatureSnapshot = snapshot;
  portEXIT_CRITICAL(&dsAddressMux);
}

//***************************************************************************************************************
// считываем параметры с датчика BME680
//***************************************************************************************************************
void BME_getvalue(bool fl) {
  if (!bmefound) {
    bme_temp = -1;
    bme_pressure = -1;
    return;
  }
  // Считаем чтение неудачным, пока не получено правдоподобное давление: при сбое
  // bme_pressure остаётся прежним, предупреждает tick_report_sensor_errors().
  if (bme_err_count < UINT8_MAX) bme_err_count++;
  if (xSemaphoreTake(xI2CSemaphore, (TickType_t)(50 / portTICK_RATE_MS)) == pdTRUE) {
#ifdef USE_BME680
    // Tell BME680 to begin measurement.
    if (bme.beginReading() == 0) {
      xSemaphoreGive(xI2CSemaphore);
      return;
    }

    if (!bme.endReading()) {
      xSemaphoreGive(xI2CSemaphore);
      return;
    }

    bme_temp = bme.temperature;
    bme_pressure = bme.pressure / 100 * 0.75;
    bme_err_count = 0;
    //bme_humidity = bme.humidity;

    //filtered_val += (val - filtered_val) * 0.01;
#endif

#ifdef USE_BMP180
    sensors_event_t event;
    bme.getEvent(&event);
    if (event.pressure) {
      const float rawMmHg = event.pressure * 0.75f;
      if (bmp180_pressure_filter_update(bmp180PressureFilter, rawMmHg)) {
        bme_pressure = bmp180PressureFilter.value;
        bme_err_count = 0;
      }
      float temp;
      bme.getTemperature(&temp);
      bme_temp = temp;
    }
#endif

#ifdef USE_BMP280
    bme_temp = bme.readTemperature();
    // Библиотека не сообщает об ошибке I2C, а возвращает мусор - отсекаем по диапазону.
    const float rawMmHg = bme.readPressure() / 100 * 0.75;
    if (bmp180_pressure_raw_plausible(rawMmHg)) {
      bme_pressure = rawMmHg;
      bme_err_count = 0;
    }
#endif

#ifdef USE_BME280
    bme_temp = bme.readTemperature();
    // Библиотека не сообщает об ошибке I2C, а возвращает мусор - отсекаем по диапазону.
    const float rawMmHg = bme.readPressure() / 100 * 0.75;
    if (bmp180_pressure_raw_plausible(rawMmHg)) {
      bme_pressure = rawMmHg;
      bme_err_count = 0;
    }
#endif
    xSemaphoreGive(xI2CSemaphore);
  }
}

//***************************************************************************************************************
// считываем параметры с датчика XGZP6897D или MPX5010D
//***************************************************************************************************************
#if defined(USE_PRESSURE_XGZ) || defined(USE_PRESSURE_MPX)
void pressure_sensor_get() {
  if (!use_pressure_sensor) {
    pressure_value = -1;
    return;
  }
  float t;
#ifdef USE_PRESSURE_XGZ
  if (xSemaphoreTake(xI2CSemaphore, (TickType_t)(30 / portTICK_RATE_MS)) == pdTRUE) {
    float raw_pressure_value;
    bool pressure_read = pressure_sensor.readSensor(t, raw_pressure_value);
    xSemaphoreGive(xI2CSemaphore);
    if (pressure_read) {
      pressure_value = raw_pressure_value / 133.32; //переводим паскали в мм. рт. столба
      pressure_value = (old_pressure_value + pressure_value) / 2;
      old_pressure_value = pressure_value;
      pressure_err_count = 0; // [П7]
    } else {
      // [П7] чтение не удалось - старое pressure_value остаётся, но факт неудачи учитываем
      if (pressure_err_count < INT32_MAX) pressure_err_count++;
    }
  } else {
    // [П7] семафор I2C не захвачен - тоже неудачное чтение
    if (pressure_err_count < INT32_MAX) pressure_err_count++;
  }
#elif defined(USE_PRESSURE_MPX)
  pressure_value = (analogRead(LUA_PIN) - SamSetup.MpxZeroAdc) /
      SamSetup.MpxCountsPerMmHg;
  pressure_value = (old_pressure_value + pressure_value) / 2;
  old_pressure_value = pressure_value;
#else
  pressure_value = -1;
#endif
}
#endif

// Дельта своя у каждого датчика (SamSetup.DeltaSteamTemp/.../DeltaACPTemp).
// Порядок обязан совпадать с sensorList (Samovar.h): Steam,Pipe,Water,Tank,ACP.
struct SensorDeltaField {
  DSSensor* sensor;
  float SetupEEPROM::*delta;
};

static const SensorDeltaField kSensorDeltaFields[DS_SENSOR_COUNT] = {
    {sensorList[0], &SetupEEPROM::DeltaSteamTemp},
    {sensorList[1], &SetupEEPROM::DeltaPipeTemp},
    {sensorList[2], &SetupEEPROM::DeltaWaterTemp},
    {sensorList[3], &SetupEEPROM::DeltaTankTemp},
    {sensorList[4], &SetupEEPROM::DeltaACPTemp},
};

//***************************************************************************************************************
// считываем температуры с датчиков DS18B20
//***************************************************************************************************************
void DS_getvalue(void) {
#ifdef __SAMOVAR_DEBUG
  debug_ds_emulate_temperatures();
  DSUpdateCounter++;
  return;
#endif

  float ss, ps, ws, ts, acp;
  float correctT = 0;

  // Считаем корректировку температуры от атмосферного давления.
  // ВАЖНО: применять только если включена настройка "Учитывать атмосферное давление".
  if (SamSetup.UsePreccureCorrect && bme_pressure > 0 && PowerOn) {
    correctT = (760 - bme_pressure) * 0.037;
  }

  // [T32] Сырые показания библиотеки датчика - ДО поправки на давление и
  // пользовательскую дельту. Нужны отдельно ниже, чтобы поймать заводской
  // артефакт DS18B20 "85.0°C сразу после сбоя питания": под поправками он
  // перестаёт быть равен ровно 85.0, и проверка станет мёртвой.
  float ssRaw = sensors.getTempC(SteamSensor.Sensor);  // считываем температуру с датчика 0
  float psRaw = sensors.getTempC(PipeSensor.Sensor);   // считываем температуру с датчика 1
  float wsRaw = sensors.getTempC(WaterSensor.Sensor);  // считываем температуру с датчика 2
  float tsRaw = sensors.getTempC(TankSensor.Sensor);   // считываем температуру с датчика 3
  float acpRaw = sensors.getTempC(ACPSensor.Sensor);   // считываем температуру с датчика 4

  ss = correctT + ssRaw;
  ps = correctT + psRaw;
  ws = wsRaw;
  ts = correctT + tsRaw;
  acp = acpRaw;

#ifdef USE_PRESSURE_1WIRE
  float pv;
  uint8_t p_addr[8] = USE_PRESSURE_1WIRE;
  pv = sensors.getTempC(p_addr);   // считываем давление с расширителя по 1Wire
  if (pv > -120) {
    pressure_value = pv;
    use_pressure_sensor = true;
    pressure_err_count = 0; // [П7]
  } else {
    //pressure_value = -1;
    //use_pressure_sensor = false;
    // [П7] обрыв 1-Wire - раньше эта ветка была пуста, защита от захлёба
    // молча снималась (overflow() сравнивал по старому pressure_value).
    // use_pressure_sensor НЕ восстанавливаем в false - это навсегда сняло бы
    // защиту после одного сбоя. Считаем неудачу вместо этого.
    if (pressure_err_count < INT32_MAX) pressure_err_count++;
  }

#endif

  sensors.requestTemperatures();

  const float raw[DS_SENSOR_COUNT] = {ss, ps, ws, ts, acp};
  const float rawLib[DS_SENSOR_COUNT] = {ssRaw, psRaw, wsRaw, tsRaw, acpRaw};
  for (uint8_t i = 0; i < DS_SENSOR_COUNT; i++) {
    DSSensor& sensor = *kSensorDeltaFields[i].sensor;
    if (raw[i] > -10) {
      // [T32] DS18B20 при сбое питания отдаёт заводское значение регистра
      // 85.0°C, пока не пройдёт первое реальное измерение. 85°C - и обычная
      // рабочая температура в кубе, поэтому отбрасываем её ТОЛЬКО если она
      // пришла резким скачком (>10°C) относительно последнего принятого
      // показания; иначе датчик "ослепнет" при реальном нагреве до 85°C.
      // На артефакт проверяем rawLib (сырое, до поправки на давление И до
      // дельты) - иначе при ненулевой дельте/поправке 85.0 "размывается" и
      // проверка перестаёт что-либо ловить. Скачок же считаем по corrected
      // (со всеми поправками) против avgTemp, потому что avgTemp тоже хранится
      // с поправками. avgTemp>=2.0f - идиома "показание уже набрано" (см.
      // [L-34] в alarm.h); пока оно не набрано (холодный старт/смена адреса
      // датчика), скачок не проверяем - иначе avgTemp никогда не наберётся с нуля.
      float corrected = raw[i] + SamSetup.*kSensorDeltaFields[i].delta;
      bool isPowerOnArtifact = fabsf(rawLib[i] - 85.0f) < 0.05f &&
                                sensor.avgTemp >= 2.0f &&
                                fabsf(corrected - sensor.avgTemp) > 10.0f;
      if (isPowerOnArtifact) {
        if (sensor.ErrCount < INT32_MAX) sensor.ErrCount++;
      } else {
        sensor.avgTemp = corrected;
        sensor.PrevTemp = sensor.avgTemp;
        sensor.ErrCount = 0;
      }
    } else {
      // [П17] Раньше счётчик рос только если PrevTemp>0 - датчик, ни разу не
      // ответивший с самого старта (PrevTemp==0), никогда не набирал ErrCount,
      // и защита держалась лишь на побочном эффекте avgTemp==0. Считаем любой
      // неудачный цикл, с насыщением, чтобы не переполнить int.
      if (sensor.ErrCount < INT32_MAX) sensor.ErrCount++;
    }
  }

#ifdef __SAMOVAR_DEBUG1
  SteamSensor.avgTemp = SamSetup.DeltaSteamTemp;
  PipeSensor.avgTemp = SamSetup.DeltaPipeTemp;
  WaterSensor.avgTemp = SamSetup.DeltaWaterTemp;
  TankSensor.avgTemp = SamSetup.DeltaTankTemp;
  ACPSensor.avgTemp = SamSetup.DeltaACPTemp;
#endif

  DSUpdateCounter++;
}

void scan_ds_adress() {
  sensors.begin();  // стартуем датчики температуры

  uint8_t dc = 0;
  DeviceAddress foundAddr[SAMOVAR_DS_ADDRESS_MAX];

  for (uint8_t i = 0; i < SAMOVAR_DS_ADDRESS_MAX; i++) {
    set_invalid_ds_address(foundAddr[i]);
  }

  while (dc < SAMOVAR_DS_ADDRESS_MAX && sensors.getAddress(foundAddr[dc], dc)) {
    sensors.setResolution(foundAddr[dc], 12);  // устанавливаем разрешение для датчика
    dc++;
  }

#ifdef __SAMOVAR_DEBUG
  debug_ds_fill_missing_found_addresses(foundAddr, dc);
#endif

  portENTER_CRITICAL(&dsAddressMux);
  DScnt = dc;
  for (uint8_t i = 0; i < SAMOVAR_DS_ADDRESS_MAX; i++) {
    CopyDSAddress(foundAddr[i], DSAddr[i]);
  }
  portEXIT_CRITICAL(&dsAddressMux);

  // определяем устройства на шине
#ifdef __SAMOVAR_DEBUG
  Serial.print("Locating DS18B20...");
  Serial.print("Found ");
  Serial.print(dc, DEC);
  Serial.println(" devices.");
#endif

#ifdef __SAMOVAR_DEBUG
  Serial.print("1 Sensor Address: ");  // пишем адрес датчика 0
  printAddress(foundAddr[0]);
  Serial.println();
  Serial.print("2 Sensor Address: ");  // пишем адрес датчика 1
  printAddress(foundAddr[1]);
  Serial.println();
  Serial.print("3 Sensor Address: ");  // пишем адрес датчика 2
  printAddress(foundAddr[2]);
  Serial.println();
  Serial.print("4 Sensor Address: ");  // пишем адрес датчика 3
  printAddress(foundAddr[3]);
  Serial.println();
  Serial.print("5 Sensor Address: ");  // пишем адрес датчика 4
  printAddress(foundAddr[4]);
  Serial.println();
  Serial.print("6 Sensor Address: ");  // пишем адрес датчика 5
  printAddress(foundAddr[5]);
  Serial.println();
#endif

  // До первого измерения DS18B20 хранит 85°C: не даём проверке охлаждения
  // принять это стартовое значение за горячую ТСА и открыть воду без нагрева.
  sensors.setWaitForConversion(true);
  sensors.requestTemperatures();
  sensors.setWaitForConversion(false);  // дальше работаем в асинхронном режиме

#ifdef __SAMOVAR_DEBUG
  Serial.print("1 Sensor Resolution: ");  // пишем разрешение для датчика 0
  Serial.print(sensors.getResolution(foundAddr[0]), DEC);
  Serial.println();
  Serial.print("2 Sensor Resolution: ");  // пишем разрешение для датчика 1
  Serial.print(sensors.getResolution(foundAddr[1]), DEC);
  Serial.println();
  Serial.print("3 Sensor Resolution: ");  // пишем разрешение для датчика 2
  Serial.print(sensors.getResolution(foundAddr[2]), DEC);
  Serial.println();
  Serial.print("4 Sensor Resolution: ");  // пишем разрешение для датчика 3
  Serial.print(sensors.getResolution(foundAddr[3]), DEC);
  Serial.println();
  Serial.print("5 Sensor Resolution: ");  // пишем разрешение для датчика 3
  Serial.print(sensors.getResolution(foundAddr[4]), DEC);
  Serial.println();
  debug_ds_bind_runtime_sensors();
  Serial.println(F("DS18B20 debug emulation enabled"));
#endif
}

void sensor_init(void) {
#ifdef __SAMOVAR_DEBUG
  Serial.println("Pressure sensor initialization");
#endif
#ifdef BME_STRING
  if (lcd_found) {
    writeString((String)BME_STRING + " init...     ", 3);
    delay(800);
  }

#ifdef USE_BMP280_ALT
  if (!bme.begin(BMP280_ADDRESS_ALT, BMP280_CHIPID)) {
#else
#ifdef USE_BMP180
  if (!bme.begin(BMP085_MODE_ULTRAHIGHRES)) {
#else
  if (!bme.begin()) {
#endif
#endif
    if (lcd_found) writeString((String)BME_STRING + " not found     ", 3);
#ifdef __SAMOVAR_DEBUG
    Serial.println((String)BME_STRING + " not found");
#endif
    bmefound = false;
  } else {
#ifdef USE_BME680
    // Set up oversampling and filter initialization
    bme.setTemperatureOversampling(BME680_OS_2X);
    bme.setHumidityOversampling(BME680_OS_2X);
    bme.setPressureOversampling(BME680_OS_4X);
    bme.setIIRFilterSize(BME680_FILTER_SIZE_3);
#endif

#ifdef USE_BMP280_1
    bme.setSampling(Adafruit_BMP280::MODE_FORCED,     /* Operating Mode. */
                    Adafruit_BMP280::SAMPLING_X1,     /* Temp. oversampling */
                    Adafruit_BMP280::SAMPLING_X4,     /* Pressure oversampling */
                    Adafruit_BMP280::FILTER_X2,       /* Filtering. */
                    Adafruit_BMP280::STANDBY_MS_500); /* Standby time. */

#endif
#ifdef USE_BME280_1
    bme.setSampling(Adafruit_BME280::MODE_FORCED,
                    Adafruit_BME280::SAMPLING_X1,  // temperature
                    Adafruit_BME280::SAMPLING_X4,  // pressure
                    Adafruit_BME280::SAMPLING_X1,  // humidity
                    Adafruit_BME280::FILTER_OFF);

#endif
  }
#else
  bmefound = false;
#endif

  if (lcd_found) writeString("DS1820 init...     ", 3);
  scan_ds_adress();
  if (lcd_found) {
    DSAddressSnapshot dsSnapshot;
    copy_ds_address_snapshot(dsSnapshot);
    writeString("Found " + (String)dsSnapshot.count + "         ", 4);
  }

  //Для шагового двигателя устанавливаем режим работы - следовать до позиции
  // установка макс. скорости в шагах/сек
  stepper.setMaxSpeed(STEPPER_MAX_SPEED);
  //Драйвер выключится по достижении позиции
  stepper.autoPower(true);
#ifdef STEPPER_REVERSE
  stepper.reverse(true);
#endif

#ifdef USE_WATERSENSOR
  //Настраиваем датчик потока
  pinMode(WATERSENSOR_PIN, INPUT);
#endif

#ifdef SAMOVAR_USE_SEM_AVR
  //Если SEM_AVR иницииурем порт
#ifdef __SAMOVAR_DEBUG
  Serial.println("Init SEM_AVR");
#endif
  xSemaphoreAVR = xSemaphoreCreateBinaryStatic(&xSemaphoreBufferAVR);
  xSemaphoreGive(xSemaphoreAVR);
  Serial2.setTimeout(500);
  Serial2.begin(9600, SERIAL_8N1, RXD2, TXD2);
#define USE_SERIAL
#endif


#ifdef SAMOVAR_USE_RMVK
#ifndef USE_SERIAL
#ifdef __SAMOVAR_DEBUG
  Serial.println("Init RMVK");
#endif
  //Иначе работаем с RMVK
  Serial2.begin(9600, SERIAL_8N1, RXD2, TXD2);
  Serial2.end();
  RMVK_init();
#define USE_SERIAL
#endif
#endif

#ifdef SAMOVAR_USE_POWER
#ifndef USE_SERIAL
#ifdef __SAMOVAR_DEBUG
  Serial.println("Init KVIC");
#endif
  Serial2.setTimeout(300);
  Serial2.setRxBufferSize(0);
#ifdef KVIC_USE_9600
  Serial2.begin(9600, SERIAL_8N1, RXD2, TXD2);
#else
  Serial2.begin(38400, SERIAL_8N1, RXD2, TXD2);
#endif

#define USE_SERIAL
#endif
#endif


#ifdef USE_WATER_PUMP
  init_pump_pwm(WATER_PUMP_PIN, PUMP_PWM_FREQ);
  set_pump_pwm(0);
#endif

  use_pressure_sensor = false;
#ifdef USE_PRESSURE_XGZ
#ifdef __SAMOVAR_DEBUG
  Serial.println("Init pressure sensor");
#endif

  if (!pressure_sensor.begin())  // initialize and check the device
  {
    use_pressure_sensor = false;
#ifdef __SAMOVAR_DEBUG
    Serial.println("Device not responding.");
#endif
  } else use_pressure_sensor = true;

#endif

#ifdef USE_PRESSURE_MPX
  use_pressure_sensor = true;
#endif

#ifdef USE_PRESSURE_1WIRE
  use_pressure_sensor = true;
#endif

  reset_sensor_counter();
  heaterPID.SetSampleTime(1000);
  heaterPID.SetOutputLimits(0, 100);
  heaterPID.SetTunings(SamSetup.Kp, SamSetup.Ki, SamSetup.Kd);
}

//Сбрасывает состояние процесса (счетчики, статус, FSM, PWM) — без операций с ФС и барометром.
void reset_process_state(void) {
  stopService();
  stepper_safe_set_max_speed(0);
  stepper_safe_stop_reset();
  StepperMoving = false;
  CurrrentStepps = 0;
  TargetStepps = 0;
  CurrrentStepperSpeed = 0;
  I2CStepperSpeed = 0;
  set_capacity(0);
  alarm_h_min = 0;
  alarm_t_min = 0;
  t_min = 0;
  b_t_temp_prev = 0;
  b_t_time_min = 0;
  b_t_time_delay = 0;
#ifdef SAMOVAR_USE_POWER
  alarm_c_min = 0;
  alarm_c_low_min = 0;
  prev_target_power_volt = 0;
#endif
  d_s_time_min = 0;
  d_s_temp_finish = 0;
  wetting_autostart = false;
#ifdef COLUMN_WETTING
  column_wetting_reset();  // [L-36fix] сброс состояния и флага при стопе — новый запуск может смачивать заново
#endif

  current_power_volt = 0.0;
  target_power_volt = 0.0;
  pressure_value = 0.0;
  old_pressure_value = 0.0;

  ProgramNum = 0;
  for (uint8_t i = 0; i < DS_SENSOR_COUNT; i++) sensorList[i]->BodyTemp = 0;
  for (uint8_t i = 0; i < DS_SENSOR_COUNT; i++) sensorList[i]->PrevTemp = 0;


  ActualVolumePerHour = 0;
  SamovarStatusInt = SAMOVAR_STATUS_IDLE;
  startval = SAMOVAR_STARTVAL_IDLE;
  // [Решение владельца 25.08] Состояние варки приводится РОВНО в то же положение,
  // что и после штатного beer_finish() - тем же самым хвостом (beer.h,
  // beer_reset_stage_state()), а не отдельным набором присваиваний здесь.
  // Зачем это нужно именно тут: beer_finish() имеет ранние выходы (job Lua
  // подтверждает остановку лишь на следующем тике, лок занят, исполнитель не
  // отключился) и в этих случаях до своего хвоста не доходит, а повторить его
  // после сброса уже некому - mode_dispatch_loop() зовёт тик режима только пока
  // SamovarStatusInt принадлежит режиму, здесь же он уже IDLE.
  // Что было бы иначе: заявка beerFinishPending залипала бы навсегда и съедала
  // следующий запуск варки (beer_proc() на первом тике повторил бы beer_finish()
  // и молча вернул только что стартовавшую сессию в IDLE); фаза beerLuaStage
  // оставалась бы в EXIT_QUEUED, и программа с ПЕРВОЙ строкой 'L' не запускалась
  // бы до перезагрузки платы; ручная пауза beerManualPause переживала бы сброс, и
  // следующая варка сразу вставала бы на гейте строк M/P/B/C/F.
  // Это не дубль штатного завершения: внутри ни приводов, ни локов, ни I2C - только
  // присваивания полям, как и всё остальное в этой функции.
  beer_reset_stage_state();
  cheese_reset_stage_state();
  PauseOn = false;
  program_Wait = false;
  SteamSensor.Start_Pressure = 0;
  WthdrwlProgress = 0;
  I2CPumpTargetSteps = 0;
  I2CPumpTargetMl = 0;
  I2CPumpCmdSpeed = 0;
  I2CPumpCalibrating = false;

  begintime = 0;

  d_s_temp_prev = 0;
  is_self_test = false;

	  boil_started = false;
	  boil_temp = 0;
	  alcohol_s = 0;
	  boiling_evidence = BOILING_EVIDENCE_NONE;
	  b_t_time_delay = 0;

	  // [C-7] xSemaphore и xSemaphoreAVR — бинарные мьютексы UART.
  // Безусловный Give здесь некорректен: reset_sensor_counter() не захватывала
  // этот семафор, поэтому Give может принудительно освободить семафор,
  // удерживаемый RMVK_cmd в другой задаче (до ~1.1 с), что приводит к
  // перемешиванию команд/ответов UART.
  // Семафоры создаются и инициализируются один раз при инициализации (RMVK_init /
  // sensor_init) и должны освобождаться только той задачей, которая их захватила.

  set_power(false, false);
  tick_status_fsm();

  // [БК п.4] Насос охлаждения ещё крутится (сброс состояния приходит и при
  // остановке процесса, когда клапан/насос дорабатывают до остывания): его
  // ШИМ не трогаем, иначе следующий set_pump_pwm(bk_pwm) из check_alarm_bk
  // молча уронит обороты до стартовых 400. Дефолт возвращаем только
  // остановленному насосу (pump_started объявлен для всех сборок, без
  // USE_WATER_PUMP он всегда false - поведение прежнее).
  if (!pump_started) bk_pwm = PWM_LOW_VALUE * 40;
  bk_reset_water_auto();   // [9b] auto/уставка/таймер воды БК - в тот же сброс,
                           // что и bk_pwm выше (тот же комментарий "[БК п.4]"
                           // объясняет, почему насос при этом не трогаем -
                           // bk_reset_water_auto() приводов не касается вовсе).

#ifdef SAMOVAR_USE_POWER
  power_err_cnt = 0;
#endif

#ifdef USE_LUA
  lua_sequence_stage_reset();
  if (!set_lua_status_value("")) SendMsg(TR(SENS_LUA_STATUS_RESET_FAILED, "Не удалось сбросить Lua_status: runtime lock занят."), WARNING_MSG);
#endif
}

//Обнуляем все счетчики
void reset_sensor_counter(void) {
  reset_process_state();

  if (!request_data_log_close()) SendMsg(TR(SENS_LOG_BUSY_CLOSE_SKIPPED, "Файл лога занят: закрытие пропущено"), WARNING_MSG);

  if (bme_pressure < 100) BME_getvalue(false);
  start_pressure = bme_pressure;
}

inline String format_float(float v, int d) {
  // [C-19] dtostrf не ограничивает длину вывода: при |v| >= ~1e11 или NaN/Inf
  // вывод выходит за границу буфера → порча стека.
  // Защита: клампируем до разумного диапазона датчиков (~-100..+300 °C / Па),
  // а NaN/Inf заменяем на "---". Нормальный формат для штатных значений не меняется.
  // Буфер 32 байта: знак + 10 цифр целой части + '.' + d цифр + '\0' — с запасом.
  char outstr[32];
  if (isnan(v) || isinf(v)) {
    return "---";
  }
  if (v > 99999.0f)  v = 99999.0f;
  if (v < -99999.0f) v = -99999.0f;
  dtostrf(v, 1, d, outstr);
  return outstr;
}

void printAddress(DeviceAddress deviceAddress)  // функция печати адреса DS18B20
{
  Serial.print(getDSAddress(deviceAddress));
}

String getDSAddress(DeviceAddress deviceAddress) {
  String dsaddr;
  for (uint8_t j = 0; j < 8; j++) {
    if (deviceAddress[j] < 16) dsaddr += "0";
    dsaddr += String(deviceAddress[j], HEX);
  }
  return dsaddr;
}

constexpr long DS_KEEP_SAVED_ADDRESS = -2;

String get_DSAddressList(DeviceAddress address) {
  DSAddressSnapshot snapshot;
  copy_ds_address_snapshot(snapshot);
  String s = "<option value='-1'>NONE</option>";
  bool found = false;
  for (uint8_t i = 0; i != snapshot.count; i++) {
    s += "<option value='" + String(i) + "'";
    if (ds_address_equal(address, snapshot.addr[i])) {
      s += " selected";
      found = true;
    }
    s += ">" + getDSAddress(snapshot.addr[i]) + "</option>";
  }
  if (!found && address[0] != 0xFF) {
    s += "<option value='" + String(DS_KEEP_SAVED_ADDRESS) + "' selected>" +
         getDSAddress(address) + " — " + TR(DS_ADDRESS_NOT_FOUND, "не найден при сканировании") + "</option>";
  }
  return s;
}
#endif

#ifndef GET_TASK_STACK_USAGE_DEFINED
#define GET_TASK_STACK_USAGE_DEFINED

// Функция для вывода статистики использования стека задачами FreeRTOS
// Помогает оптимизировать размеры стеков и выявлять проблемы переполнения
void get_task_stack_usage() {

  // Выводим статистику использования стека задачами
  Serial.println(F("=== Task Stack Usage ==="));
  // uxTaskGetStackHighWaterMark в ESP-IDF возвращает БАЙТЫ, а не слова: подпись "words"
  // завышала оставшийся запас вчетверо.
  Serial.printf("SysTicker:        %u bytes free (of %u)\n", uxTaskGetStackHighWaterMark(SysTickerTask1), SYS_TICKER_STACK_BYTES);
  Serial.printf("GetClock:         %u bytes free (of %u)\n", uxTaskGetStackHighWaterMark(GetClockTask1), GET_CLOCK_STACK_BYTES);
#ifdef USE_LUA
  if (DoLuaScriptTask) {
    Serial.printf("LuaScript:        %u bytes free (of %u)\n", uxTaskGetStackHighWaterMark(DoLuaScriptTask), LUA_SCRIPT_STACK_BYTES);
  }
#endif
#ifdef SAMOVAR_USE_POWER
  Serial.printf("PowerStatus:      %u bytes free (of %u)\n", uxTaskGetStackHighWaterMark(PowerStatusTask), POWER_STATUS_STACK_BYTES);
#endif
  Serial.println(F("========================"));
}

#endif // GET_TASK_STACK_USAGE_DEFINED
