#ifndef __SAMOVAR_H_
#define __SAMOVAR_H_

#define CONFIG_ASYNC_TCP_RUNNING_CORE 1      // force async_tcp task to be on same core as Arduino app (default is any core)
// Размер стека задачи async_tcp задан в самой библиотеке (libraries/Async_TCP/src/AsyncTCP.h).
// Отсюда он всё равно не действовал: библиотека — отдельная единица трансляции, define из
// заголовка прошивки до неё не доходит, зато конфликтовал с её собственным значением.

#ifndef ESP32
#error This code is designed to run on ESP32 platform, not Arduino nor ESP8266! Please check your Tools->Board setting.
#endif

#define SAMOVAR_VERSION F("7.03")

//#define __SAMOVAR_DEBUG
// При включении: эмуляция DS18B20 (адреса + рост температур при нагреве)
// и отключение аварийной проверки связи с регулятором напряжения.

// Дефолтное значение для I2C шагов/мл (внешний насос)
#ifndef I2C_STEPPER_STEP_ML_DEFAULT
#define I2C_STEPPER_STEP_ML_DEFAULT 16000
#endif

#include <OneWire.h>
#include <DallasTemperature.h>
#include <ESPAsyncWebServer.h>
#include <ESP32Servo.h>
#include <PID_v1.h>
#include <PID_AutoTune_v0.h>
#include <iarduino_I2C_connect.h>
#include <GyverEncoder.h>
#include <GyverButton.h>
#include <ESPmDNS.h>
#include <LiquidMenu.h>

//определение поддерживаемых плат
#define DEVKIT 1
#define LILYGO 2
#define ESP32S3 3


#define BitIsSet(reg, bit) ((reg & (1<<bit)) != 0)

#ifdef __SAMOVAR_DEBUG
#ifndef USE_WEB_SERIAL
//#define USE_WEB_SERIAL                      //использовать библиотеку WebSerial для отладки
#endif
#endif

#define WRITE_PROGNUM_IN_LOG                 // передавать на сервер номер текущей строки программы

#include "Samovar_ini.h"

#if __has_include("user_config_override.h")
#include "user_config_override.h"
#endif

#ifndef PUMP_PWM_FREQ
#define PUMP_PWM_FREQ 15
#else
#pragma message ("CUSTOM PUMP_PWM_FREQ")
#endif

#include "i18n.h"

// Иначе авария по воде сработает раньше снижения мощности. Стоит после
// user_config_override.h, чтобы проверялись и значения из него.
static_assert(ALARM_WATER_TEMP < MAX_WATER_TEMP, "ALARM_WATER_TEMP must be below MAX_WATER_TEMP");

#ifdef USE_MQTT
#ifndef MQTT_SERVER
#error USE_MQTT requires MQTT_SERVER
#endif
#ifndef MQTT_PORT
#error USE_MQTT requires MQTT_PORT
#endif
#ifndef MQTT_USER
#error USE_MQTT requires MQTT_USER
#endif
#ifndef MQTT_PASSWORD
#error USE_MQTT requires MQTT_PASSWORD
#endif
#ifndef MQTT_TOPIC
#error USE_MQTT requires MQTT_TOPIC
#endif
static_assert(sizeof(MQTT_SERVER) > 1, "MQTT_SERVER must not be empty");
static_assert(MQTT_PORT > 0 && MQTT_PORT <= 65535, "MQTT_PORT must be in range 1..65535");
static_assert(sizeof(MQTT_TOPIC) > 1, "MQTT_TOPIC must not be empty");
#endif

//Порядок удерживает tools/smoke_use_lua_define_order.py.
#ifdef SAMOVAR_BUILD_LUA
#define USE_LUA
#endif

#ifdef SAMOVAR_BUILD_NO_POWER
#undef SAMOVAR_USE_POWER
#endif

#if defined(SAMOVAR_BUILD_RMVK) || defined(SAMOVAR_BUILD_SEM)
#define SAMOVAR_USE_RMVK
#endif

#ifdef SAMOVAR_BUILD_SEM
#define SAMOVAR_USE_SEM_AVR
#endif

#if ( defined(ESP_ARDUINO_VERSION_MAJOR) && (ESP_ARDUINO_VERSION_MAJOR >= 3) )
//https://esp32.jgarrettcorbin.com/
//Если используется SDK >= 3 версии, отключаем использование OTA
#undef USE_UPDATE_OTA
#endif

#include "Samovar_pin.h"
#define PROGRAM_MAX 30                    // максимальное количество строк программы
#include "program_types.h"


#ifdef USE_PRESSURE_1WIRE
#undef USE_PRESSURE_XGZ
#endif

#ifdef USE_PRESSURE_MPX
#undef USE_PRESSURE_XGZ
#undef USE_PRESSURE_1WIRE
#endif

#ifndef SAM_NO_BEER_PRG
#define SAM_BEER_PRG
#endif

#ifdef USE_WEB_SERIAL
#include <WebSerial.h>
#endif

// --- Отключённая подсистема: клапан для регулировки напора охлаждающей воды (~11 строк в Samovar.ino и mode_common.h) ---
// Флаг: USE_WATER_VALVE. Нигде не определён: ни в одном из 7 окружений platformio.ini (включая всю его git-историю),
// ни в user_config_override.h; в Samovar_ini.h есть только закомментированный пример (см. `#define USE_WATER_VALVE`).
// Включать: раскомментировать строку в Samovar_ini.h или добавить #define в user_config_override.h.
// Взаимоисключение: если включён USE_WATER_PUMP (напор регулируется насосом), строка ниже
// принудительно гасит USE_WATER_VALVE — одновременно два способа регулировки не работают.
// Собирается: похоже, что да — WATER_PUMP_PIN, WaterSensor.avgTemp и SamSetup.SetWaterTemp,
// которые использует код под флагом, в текущей прошивке на месте (используются и без флага).
// Реальная сборка с флагом не проверялась — окружения для неё нет.
// Опция известна с 2021 года (коммит 00c8f164), ни разу не включалась ни в одном окружении.
#ifdef USE_WATER_PUMP
#undef USE_WATER_VALVE
#endif

#ifdef BLYNK_SAMOVAR_TOOL
#ifndef SAMOVAR_USE_BLYNK
#define SAMOVAR_USE_BLYNK
#endif
#endif

// Настройки библиотеки Blynk. Именно здесь, а не флагами -D в platformio.ini
// (их не видит Arduino IDE) и не в Samovar.ino после #include "logic.h" (он уже
// втянул BlynkConfig.h). Samovar.h - первое включение во всех заголовках с Blynk
// (logic.h, program_io.h, lua.h, runtime_helpers.h), а в BlynkConfig.h значения
// заданы через #ifndef. Проверка порядка: static_assert после #include
// <BlynkSimpleEsp32.h> в Samovar.ino.
#ifdef SAMOVAR_USE_BLYNK
// Blynk.run() зовётся из loop() и на зависшем сокете блокирует его ровно на это время
// (client->setTimeout, блокирующий readBytes). Заводские 6000 мс не влезают в бюджет
// одной итерации loop() под сторожем LOOP_WDT_TIMEOUT_S; 3000 мс подобраны по бюджету
// Blynk.run() отдельно от I2C (сторожит tools/smoke_loop_budget_vs_watchdog.py).
// Дисконнект по неактивности: 1000*BLYNK_HEARTBEAT(10) + 3*3000 = 19 с; логин
// Blynk.connect(BLYNK_TIMEOUT_MS) = 3 с (Samovar.ino зовёт без множителя x3).
#ifndef BLYNK_TIMEOUT_MS
#define BLYNK_TIMEOUT_MS 3000UL
#endif
// Интервал «сердцебиения» (ping при простое). Сервер считает устройство отключённым
// через 2.3*BLYNK_HEARTBEAT с молчания: с заводскими 45 с это 104 с, и приложения
// почти две минуты показывали «связь есть» после выключения питания; с 10 с - 23 с.
#ifndef BLYNK_HEARTBEAT
#define BLYNK_HEARTBEAT 10
#endif
// Буфер исходящей команды (BlynkApi.h: char mem[BLYNK_MAX_SENDBYTES] в virtualWrite).
// Заводские 128 байт молча обрезали программу в V24. Худший случай V24: 20 строк
// сыра с крайними значениями полей = 927 байт; V27 JSON режима <= 400.
#ifndef BLYNK_MAX_SENDBYTES
#define BLYNK_MAX_SENDBYTES 1024
#endif
// Клиентский ограничитель исходящих сообщений выключен. С заводскими 15/с каждый
// virtualWrite ждёт 66 мс после ЛЮБОЙ активности (в т.ч. входящей), крутя run() -
// при опросе виджетов приложением loop() был занят Blynk больше секунды в секунду,
// а обработчики BLYNK_READ выполнялись вложенно из любого virtualWrite на стеке
// чужой задачи (переполнение GetClockTicker). Темп ответов задаёт сервер своим
// опросом, порог флуда локального сервера (100/с) недостижим.
#ifndef BLYNK_MSG_LIMIT
#define BLYNK_MSG_LIMIT 0
#endif
#endif

// Окно (сек от millis() на момент старта сессии), в течение которого сессия,
// прерванная перезагрузкой и успешно восстановленная из /state.csv, считается
// продолжением прежней (тот же sessionId), а не новой. См. session_begin().
constexpr uint32_t SESSION_RESUME_WINDOW_S = 1800;
// Нижняя граница «правдоподобного» unix-времени от NTP.getEpochTime(): если
// NTP ни разу не синхронизировалось, библиотека отдаёт малое нереальное число -
// в этом случае для sessionId используется esp_random() вместо эпохи.
constexpr uint32_t NTP_PLAUSIBLE_MIN_EPOCH = 1700000000UL;

#ifdef SAMOVAR_USE_SEM_AVR
#ifndef SAMOVAR_USE_RMVK
#define SAMOVAR_USE_RMVK
#endif
#endif

#ifndef USE_HEAD_LEVEL_SENSOR
#ifndef IGNORE_HEAD_LEVEL_SENSOR_SETTING
#define IGNORE_HEAD_LEVEL_SENSOR_SETTING
#endif
#endif

SemaphoreHandle_t xSemaphore = NULL;
SemaphoreHandle_t xMsgSemaphore = NULL;
StaticSemaphore_t xMsgSemaphoreBuffer;

SemaphoreHandle_t xRuntimeStateSemaphore = NULL;
StaticSemaphore_t xRuntimeStateSemaphoreBuffer;

SemaphoreHandle_t xPendingCommandSemaphore = NULL;
StaticSemaphore_t xPendingCommandSemaphoreBuffer;

SemaphoreHandle_t xLogFileSemaphore = NULL;
StaticSemaphore_t xLogFileSemaphoreBuffer;

#ifdef USE_LUA
SemaphoreHandle_t xLuaSemaphore = NULL;
StaticSemaphore_t xLuaSemaphoreBuffer;
#endif

SemaphoreHandle_t xI2CSemaphore = NULL;
StaticSemaphore_t xI2CSemaphoreBuffer;

#ifdef SAMOVAR_USE_BLYNK
SemaphoreHandle_t xBlynkSemaphore = NULL;
StaticSemaphore_t xBlynkSemaphoreBuffer;
#endif

#ifdef USE_BMP280_ALT
#undef USE_BMP180
#undef USE_BME280
#undef USE_BME680
#ifndef USE_BMP280
#define USE_BMP280
#endif
#endif

#define PWR_FACTOR 1

#ifdef SAMOVAR_USE_RMVK
#undef PWR_FACTOR
#define PWR_FACTOR 2
#ifndef SAMOVAR_USE_POWER
#define SAMOVAR_USE_POWER
#endif
#endif

#ifdef __cplusplus
extern "C" {
#endif

uint8_t temprature_sens_read();

#ifdef __cplusplus
}
#endif

//#define __SAMOVAR_NOT_USE_WDT

//--------------------------------------------------------------------------------------------------------------
//--------------------------------------------------------------------------------------------------------------
//--------------------------------------------------------------------------------------------------------------
//--------------------------------------------------------------------------------------------------------------

//**************************************************************************************************************
// Режимы работы регулятора напряжения
#define POWER_WORK_MODE F("0")
#define POWER_SPEED_MODE F("1")
#define POWER_SLEEP_MODE F("2")
//**************************************************************************************************************

#ifdef SAMOVAR_USE_SEM_AVR
#undef PWR_FACTOR
#define PWR_FACTOR 20
static const char PWR_MSG_TEXT[] = TR(SAMH_PWR_MSG_POWER, "Мощность");
#define PWR_MSG PWR_MSG_TEXT
#define PWR_TYPE F("P")
static const char PWR_SIGN_TEXT[] = TR(SAMH_PWR_SIGN_W, "Вт");
#define PWR_SIGN PWR_SIGN_TEXT

SemaphoreHandle_t xSemaphoreAVR = NULL;
StaticSemaphore_t xSemaphoreBufferAVR;

#ifndef RMVK_DEFAULT_READ_TIMEOUT
#define RMVK_DEFAULT_READ_TIMEOUT 1100 // Таймаут по умолчанию (мс)
#endif
#ifndef RMVK_READ_DELAY
#define RMVK_READ_DELAY 300 // Задержка между запросами (мс)
#endif

#else
#ifdef SAMOVAR_USE_POWER
static const char PWR_MSG_TEXT[] = TR(SAMH_PWR_MSG_VOLTAGE, "Напряжение");
#define PWR_MSG PWR_MSG_TEXT
#define PWR_TYPE F("V")
static const char PWR_SIGN_TEXT[] = TR(SAMH_PWR_SIGN_V, "В");
#define PWR_SIGN PWR_SIGN_TEXT
#else
#define PWR_MSG ""
#define PWR_TYPE ""
#endif
#endif

#ifndef SAMOVAR_USE_POWER_START_TIME
#define SAMOVAR_USE_POWER_START_TIME 2000
#endif

#ifndef LUA_BEER
#define LUA_BEER ""
#endif

#ifndef LUA_DIST
#define LUA_DIST ""
#endif

#ifndef LUA_BK
#define LUA_BK ""
#endif

#ifndef LUA_NBK
#define LUA_NBK ""
#endif

#ifndef LUA_SUVID
#define LUA_SUVID ""
#endif

#ifndef LUA_RECT
#define LUA_RECT ""
#endif

#define USE_LittleFS

// --- Отключённая подсистема: обработчик сбоев — сохранение причины перезагрузки и диагностики в LittleFS (~185 строк в crash_handler.h и crash_handler.ino) ---
// Флаг: USE_CRASH_HANDLER. Нигде не определён: ни в одном из 7 окружений platformio.ini,
// ни в Samovar_ini.h, ни в user_config_override.h. Комментарий на этом месте раньше (до
// коммита 61020d96, 2026-01-07) утверждал, что флаг «теперь берётся из user_config_override.h» —
// это оказалось неверно: строку #define туда так и не добавили, флаг стал недостижим. До этого
// коммита прямо здесь была строка `//#define USE_CRASH_HANDLER`, которую и требовалось раскомментировать.
// Включать: добавить `#define USE_CRASH_HANDLER` в user_config_override.h — в Samovar_ini.h
// этой опции никогда не было, добавлять её туда для включения не обязательно.
// Собирается: похоже, что да — код в crash_handler.ino использует только штатные ESP32/Arduino
// API (SPIFFS-алиас, esp_reset_reason(), ESP.*, функции FreeRTOS) и не ссылается на переменные
// или функции, отсутствующие в текущей прошивке. Реальная сборка с флагом не проверялась.

#ifdef USE_LittleFS
#ifdef ESP_ARDUINO_VERSION
#include <LittleFS.h>
#define SPIFFS LittleFS
#else
#include <LITTLEFS.h>
#define SPIFFS LITTLEFS
#endif
#else
#pragma message ("USE SPIFFS")
#include <SPIFFS.h>
#endif

#include <FS.h>
#include "string_utils.h"

//**************************************************************************************************************
// Описание переменных
//**************************************************************************************************************

//**************************************************************************************************************
// Переменные для меню
uint8_t multiplier = 1;

extern char tst[32];
char ipst[16] = "000.000.000.000";
char welcomeStrArr1[20];
char welcomeStrArr2[20];
char welcomeStrArr3[20];
char welcomeStrArr4[20];
char* welcomeStr1 = (char*)welcomeStrArr1;
char* welcomeStr2 = (char*)welcomeStrArr2;
char* welcomeStr3 = (char*)welcomeStrArr3;
char* welcomeStr4 = (char*)welcomeStrArr4;

extern char* timestr;
char startval_text_val[20];
char* startval_text = (char*)startval_text_val;
char* power_text_ptr = (char*)"ON";
char* calibrate_text_ptr = (char*)"Start";
char* pause_text_ptr = (char*)"Pause";
String StrCrt;
String Crt;
uint8_t CurMin, OldMin;

//**************************************************************************************************************

/** Task handle for the  value read task */
TaskHandle_t SysTickerTask1 = NULL;
TaskHandle_t GetClockTask1 = NULL;
TaskHandle_t GetBMPTask = NULL;

static constexpr uint32_t SYS_TICKER_STACK_BYTES = 4608;

// Периоды отправки строки на сервер и записи в локальный файл, в секундах.
static constexpr uint8_t LOG_PERIOD_S = 4;
static constexpr uint8_t FILE_LOG_PERIOD_S = 16;
static constexpr uint32_t GET_CLOCK_STACK_BYTES = 5500;
static constexpr uint32_t LUA_SCRIPT_STACK_BYTES = 8192;
static constexpr uint32_t POWER_STATUS_STACK_BYTES = 3072;

// Переменные для управления пищалкой в основном цикле
volatile bool buzzer_active = false;     // Флаг активности пищалки
volatile uint8_t buzzer_beep_count = 0;  // Счетчик пищаний
volatile unsigned long buzzer_next_time = 0; // Время следующего изменения состояния
volatile bool buzzer_state = false;      // Текущее состояние пищалки (вкл/выкл)

#ifdef SAMOVAR_USE_POWER
TaskHandle_t PowerStatusTask = NULL;
#endif

AsyncWebServer server(80);

OneWire oneWire(ONE_WIRE_BUS);
DallasTemperature sensors(&oneWire);
DeviceAddress DSAddr[6];

LiquidCrystal_I2C lcd(LCD_ADDRESS, LCD_COLUMNS, LCD_ROWS);

Encoder encoder(ENC_CLK, ENC_DT, ENC_SW, TYPE2);


// Прерывание шагового двигателя должно работать и во время записи в файл: на это время
// ESP32 отключает кэш флеш-памяти и вместе с ним все прерывания, у которых нет флага
// ESP_INTR_FLAG_IRAM. Без флага мотор замирает на всё время записи (стирание сектора -
// до 45 мс) и доезжает до нужного положения с опозданием.
// Флаг требует, чтобы весь код внутри прерывания лежал в IRAM или в ПЗУ чипа: он включает
// в GyverStepper прямую запись в регистры GPIO вместо digitalWrite и задержку из ПЗУ
// вместо delayMicroseconds. Если строку закомментировать, вернётся прежнее поведение.
// Работает только на Arduino core 2.x: в core 3.x таймер живёт на драйвере gptimer,
// и флаг там задаётся при сборке IDF (CONFIG_GPTIMER_ISR_IRAM_SAFE), а не из скетча.
#define USE_STEPPER_IRAM_ISR

#ifdef USE_STEPPER_ACCELERATION
#define GS_FAST_PROFILE 10
#else
#define GS_NO_ACCEL
#endif

#include <GyverStepper2.h>
#include <DNSServer.h>
GStepper2< STEPPER2WIRE> stepper(STEPPER_STEPS, STEPPER_STEP, STEPPER_DIR, STEPPER_EN);

iarduino_I2C_connect I2C2;

#ifdef SERVO_PIN
Servo servo;  // create servo object to control a servo
#endif

#ifdef BTN_PIN
GButton btn(BTN_PIN);
#endif

#ifdef ALARM_BTN_PIN
GButton alarm_btn(ALARM_BTN_PIN);
#endif

// --- Отключённая подсистема: смачивание насадки колонны перед разгоном ректификации (~165 строк в Samovar.h, alarm.h, logic.h, samovar_api.h, sensorinit.h) ---
// Флаг: COLUMN_WETTING. Нигде не определён: ни в одном из 7 окружений platformio.ini,
// ни в user_config_override.h; в Samovar_ini.h есть только закомментированный пример (см. `#define COLUMN_WETTING`).
// Включать: раскомментировать строку в Samovar_ini.h или добавить #define в user_config_override.h
// (дополнительное условие — USE_HEAD_LEVEL_SENSOR — уже выполнено, он включён по умолчанию).
// Собирается: похоже, что да — SamSetup.UseHLS, head_level_sensor_holded(), target_power_volt,
// SendMsg и другие имена, которые использует column_wetting() в logic.h, в прошивке на месте.
// Судя по меткам [L-36]/[L-36fix] в logic.h и sensorinit.h, код правили совсем недавно, хотя он
// не участвует ни в одной сборке — это не заброшенный код, а незавершённая функция.
// Опция известна с 2024 года (коммит d2cb97c3), ни разу не включалась ни в одном окружении.
#ifdef COLUMN_WETTING
#ifndef USE_HEAD_LEVEL_SENSOR
#undef COLUMN_WETTING
#endif
#endif

#ifdef USE_EXPANDER
#include <PCF8575.h>
PCF8575 expander(&Wire, USE_EXPANDER, LCD_SDA, LCD_SCL);
#endif

#ifdef USE_ANALOG_EXPANDER
#include "PCF8591.h"
PCF8591 analog_expander(&Wire, USE_ANALOG_EXPANDER, LCD_SDA, LCD_SCL);
#endif

double Input, Output, Setpoint;
double Kp, Ki, Kd;

PID heaterPID(&Input, &Output, &Setpoint, Kp, Ki, Kd, DIRECT);
int periodInSeconds = 6;

uint8_t ATuneModeRemember = 2;
double aTuneStep = 50;
double aTuneNoise = 1;
unsigned int aTuneLookBack = 9;
boolean tuning = false;

PID_ATune *aTune = nullptr;  //объект ~1 КБ нужен только на время автонастройки ПИД в режиме пива - выделяется в куче по требованию

#ifdef WHLS_HIGH_PULL
#ifndef USE_HEAD_LEVEL_SENSOR
#define USE_HEAD_LEVEL_SENSOR
#endif
#endif

#ifdef USE_HEAD_LEVEL_SENSOR
GButton whls(WHEAD_LEVEL_SENSOR_PIN);
#endif

GButton nbkls(LUA_PIN);

LiquidMenu main_menu1(lcd);

#ifdef USE_WEB_SERIAL
#endif

DNSServer dns;

enum SamovarCommands {SAMOVAR_NONE, SAMOVAR_START, SAMOVAR_POWER, SAMOVAR_RESET, CALIBRATE_START, CALIBRATE_STOP, SAMOVAR_PAUSE, SAMOVAR_CONTINUE, SAMOVAR_SETBODYTEMP, SAMOVAR_DISTILLATION, SAMOVAR_BEER, SAMOVAR_BEER_NEXT, SAMOVAR_BK, SAMOVAR_BK_NEXT, SAMOVAR_NBK, SAMOVAR_SELF_TEST, SAMOVAR_DIST_NEXT, SAMOVAR_NBK_NEXT, SAMOVAR_POWER_OFF, SAMOVAR_CHEESE, SAMOVAR_CHEESE_NEXT, SAMOVAR_POWER_ON, SAMOVAR_TEST_VALVE, SAMOVAR_TEST_WATER_PUMP, SAMOVAR_TEST_STEPPER, SAMOVAR_TEST_CAPACITY};

enum SAMOVAR_MODE {SAMOVAR_RECTIFICATION_MODE, SAMOVAR_DISTILLATION_MODE, SAMOVAR_BEER_MODE, SAMOVAR_BK_MODE, SAMOVAR_NBK_MODE, SAMOVAR_SUVID_MODE, SAMOVAR_LUA_MODE, SAMOVAR_CHEESE_MODE};
volatile SAMOVAR_MODE Samovar_Mode;
volatile SAMOVAR_MODE Samovar_CR_Mode;

enum MESSAGE_TYPE {ALARM_MSG = 0, WARNING_MSG = 1, NOTIFY_MSG = 2, NONE_MSG = 100};
volatile MESSAGE_TYPE msg_type;

enum get_web_type {GET_CONTENT, SAVE_FILE_OVERRIDE, SAVE_FILE_IF_NOT_EXIST};

struct SetupEEPROM {
  uint8_t flag;                                                //Флаг для записи в память
  float DeltaSteamTemp;                                        //Корректировка температурного датчика
  float DeltaPipeTemp;                                         //Корректировка температурного датчика
  float DeltaWaterTemp;                                        //Корректировка температурного датчика
  float DeltaTankTemp;                                         //Корректировка температурного датчика
  uint16_t StepperStepMl;                                      //Количество шагов шагового двигателя на мл. жидкости
  float SetSteamTemp;                                          //Уставка температурного датчика
  float SetPipeTemp;                                           //Уставка температурного датчика
  float SetWaterTemp;                                          //Уставка температурного датчика
  float SetTankTemp;                                           //Уставка температурного датчика
  bool UsePreccureCorrect;                                     //Использовать корректировку температуры отбора тела при изменении давления
  uint16_t SteamDelay;                                         //Время задержки включения насоса в секундах при выходе температуры за значение уставки
  uint16_t PipeDelay;                                          //Время задержки включения насоса в секундах при выходе температуры за значение уставки
  uint16_t WaterDelay;                                         //Время задержки включения насоса в секундах при выходе температуры за значение уставки
  uint16_t TankDelay;                                          //Время задержки включения насоса в секундах при выходе температуры за значение уставки
  uint8_t TimeZone;                                            //Таймзона того места, где будет применяться устройство
  float HeaterResistant;                                       //Сопротивление тэна для расчета мощности
  char SteamColor[20];                                         //Цвета температур в интерфейсе
  char PipeColor[20];
  char WaterColor[20];
  char TankColor[20];
  bool rele1;                                                  //Уровни для реле
  bool rele2;
  bool rele3;
  bool rele4;
  uint8_t SteamAdress[8];                                      //адреса датчиков температуры
  uint8_t PipeAdress[8];
  uint8_t WaterAdress[8];
  uint8_t TankAdress[8];
  bool useautospeed;                                           //Настройка для использования автокорректировки скорости
  bool useDetector;                                            //Разрешить детектор примесей на всех строках программы (по умолчанию выкл)
  uint8_t autospeed;                                           //Процент изменения скорости
  char blynkauth[33];
  char videourl[120];                                          //URL для потокового видео с камеры
  float DistTemp;                                              //Температура, при которой завершится дистилляция
  int Mode;                                                    //Режим работы Самовара
  uint8_t ACPAdress[8];                                        //адрес датчиков температуры
  char ACPColor[20];                                           //Цвет температуры в интерфейсе
  float DeltaACPTemp;                                          //Корректировка температурного датчика
  float SetACPTemp;                                            //Уставка температурного датчика
  uint16_t ACPDelay;                                           //Время задержки включения насоса в секундах при выходе температуры за значение уставки
  float Kp;                                                    //Коэффициенты для PID-регулятора нагрева
  float Ki;
  float Kd;
  float StbVoltage;                                            //Напряжение регулятора в режиме поддержания температуры
  bool ChangeProgramBuzzer;                                    //Настройка для использования пищалки при смене программы
  bool UseBuzzer;                                              //Настройка для использования пищалки
  bool CheckPower;                                             //Параметр для контроля работы регулятора напряжения (если он подключен)
  bool UseBBuzzer;                                             //Настройка для использования пищалки в браузере
  bool UseWS;                                                  //Настройка использования датчика протока воды
  float BVolt;                                                 //Напряжение/мощность в режиме кипения
  bool UseST;                                                  //Настройка использования разгонного тэна в режиме кипения
  uint8_t DistTimeF;                                           //Время в минутах для контроля завершения процесса дистилляции
  bool UseHLS;                                                 //Использовать датчик флегмы
  float MaxPressureValue;                                      //Максимальное давление, при котором сработает аварийный режим
  float NbkIn;                                                 //Инерция
  float NbkDelta;                                              //Дельта
  float NbkDM;                                                 //Шаг мощности
  float NbkDP;                                                 //Шаг подачи
  float NbkSteamT;                                             //Т пара
  float NbkOwPress;                                            //Давление захлёба
  float ColDiam;                                               //Внутренний диаметр колонны в дюймах
  float ColHeight;                                             //Высота насадки в метрах
  uint8_t PackDens;                                            //Плотность насадки в процентах
  float NbkTn;                                                 //Т завершения НБК (нижняя граница по барде); 0 = не задано (дефолт 98.5 в nbk.h)
  float BKPower;                                               //Рабочая мощность/напряжение БК после закипания
  float MainsVoltage;                                          //Номинальное напряжение сети, В
  float SuvidTemp;                                             //Уставка термостата Су-вид; 0 = не задано (дефолт в suvid-логике)
  uint16_t SuvidHoldMinutes;                                   //Выдержка Су-вид в полосе уставки; 0 = бессрочный термостат
  uint8_t BeerBrewOrder;                                       //Варочный порядок пива: 0=all-in-one/BIAB, 1=HERMS, 2=RIMS
  float MpxZeroAdc;                                            //Показание АЦП датчика MPX при нулевом давлении
  float MpxCountsPerMmHg;                                      //Количество отсчётов АЦП на 1 мм рт. ст.
  float SecondI2CPumpRate;                                     //Скорость второго I2C-насоса, л/ч
  bool UseSecondI2CPump;                                       //Использовать второй I2C-насос отбора
  bool NbkUseStreamServo;                                      //Переключать поток НБК сервоприводом
  float CheesePhSlope;                                         //Коэффициент наклона калибровки pH
  float CheesePhOffset;                                        //Смещение калибровки pH
  bool HideProcessScheme;                                      //Не показывать схему процесса в веб-интерфейсе устройства
  float NbkOptimalPower;                                       //Сохранённая оптимальная мощность НБК
  float NbkOptimalFeed;                                        //Сохранённая оптимальная подача НБК
  uint8_t NbkProgramLength;                                    //Количество строк программы НБК
  float NbkProgramHSpeed;
  float NbkProgramHPower;
  float NbkProgramSSpeed;
  float NbkProgramSPower;
  float NbkProgramOSpeed;
  float NbkProgramOPower;
  float NbkProgramWSpeed;
  float NbkProgramWPower;
  float HeaterHorizon;                                         //Выученный горизонт предсказания нагрева пива/сыра, с; 0 = не выучен
};

struct ImpurityDetector {
  float tempHistory[30];        // Кольцевой буфер усреднённых замеров (окно = 30 * DETECTOR_SAMPLE_INTERVAL_MS)
  uint32_t sampleTime[30];      // millis() каждого замера: регрессия считается по фактическому времени
  uint8_t historyIndex;         // Текущий индекс в буфере
  uint8_t historySize;          // Фактически заполненный размер
  double historySum;            // Сумма заполненного окна
  double historySumSquares;     // Сумма квадратов заполненного окна
  float historyMin;             // Минимум заполненного окна
  float historyMax;             // Максимум заполненного окна
  unsigned long lastSampleTime; // Время последнего замера
  float currentTrend;           // Текущий тренд (°C/мин)
  uint8_t detectorStatus;       // Статус: 0=Stable, 1=Correction, 2=Breakthrough
  uint8_t criticalConfirm;      // Сколько замеров подряд тренд держится выше критического порога
  float correctionFactor;       // Коэффициент коррекции скорости (0.7-1.0)
  unsigned long lastCorrectionTime; // Время последней корректировки
  float tempVariance;           // Дисперсия температуры в окне истории (именно дисперсия, не СКО)
};

struct DSSensor {
  DeviceAddress Sensor;                                        //адрес датчика температуры
  // [П18] avgTemp/ErrCount пишутся из задачи опроса датчиков (DS_getvalue(),
  // sensorinit.h), а читаются как согласованная пара из аварийного надзора
  // (alarm.h::sensor_reading_valid и др.) и из других задач (веб). volatile - чтобы
  // компилятор не закэшировал/не переставил местами эти обращения между повторными
  // чтениями (см. seqlock-приём в alarm.h).
  volatile float avgTemp;                                      //средняя температура с датчика
  float SetTemp;                                               //уставка по температуре, при достижении которой требуется реакция
  float BodyTemp;                                              //температура, с которой начался отбор тела
  uint16_t Delay;                                              //Время задержки включения насоса в секундах при выходе температуры за значение уставки
  float PrevTemp;                                              //Предыдущая температура
  float Start_Pressure;                                        //Стартовое давление при начале отбора
  volatile int ErrCount;                                       //Счетчик ошибок для оповещения о не возможности провести чтение с датчика
  float LogPrevTemp;                                           //Хранение предыдущей температуры для записи лога
  float StartProgTemp;                                         //Хранение температуры, которая была на начало строки программы
};

struct WProgram {
  float Speed;                                                 //скорость отбора в л/ч
  float Temp;                                                  //температура, при которой отбирается эта часть погона. 0 - определяется автоматически
  float Power;                                                 //напряжение, при которой отбирается эта часть погона.
  float Time;                                                  //время, необходимое для отбора программы
  union {
    float Param;                                               //параметр программы для типов, кроме F и шагового D
    uint32_t FlocMultiplierMilli;                              //F: round-half-up(множитель * 1000)
  };
  uint16_t Volume;                                             //объем отбора в мл
  uint16_t LuaTextOffset;                                      //смещение текста строки L в общем буфере программы
  ProgramType WType;                                           //тип отбора - головы или тело
  uint8_t capacity_num;                                        //номер емкости для отбора
  uint8_t TempSensor;                                          //температурный сенсор, используемый в программе Пиво для контроля нагрева
};
// Порядок полей подобран под выравнивание (float/union по 4 байта первыми,
// затем uint16_t, затем однобайтовые) - экономит 8 байт на каждую запись:
// 30 строк в program[], слот операции профиля и черновик на стеке.
static_assert(sizeof(WProgram) == 28, TR(SAMH_ASSERT_WPROGRAM_SIZE, "WProgram: неожиданный размер структуры - проверь порядок полей и выравнивание"));

enum ProgramWaitType : uint8_t {
  PROGRAM_WAIT_NONE = 0,
  PROGRAM_WAIT_STEAM,
  PROGRAM_WAIT_PIPE,
  PROGRAM_WAIT_DETECTOR
};

// Снимок последнего состояния из /state.csv (пишется FS.ino, читается при загрузке).
// Первая строка файла - поля key=value через ';', дальше - текст программы режима.
struct StateSnapshot {
  uint8_t mode;         // режим на момент снимка (SAMOVAR_MODE числом)
  uint8_t programRow;   // номер текущей строки программы, 1-based (как в файле)
  uint8_t programLen;   // всего строк в программе
  bool powerOn;         // был ли включён нагрев - только по нему решаем, предупреждать ли
  uint32_t suvidHoldAccumulatedSec;  // накопленная выдержка Сувида на момент снимка, сек
  uint32_t sessionId;    // sessionId прерванной сессии (для возможного резюме, см. session_begin())
  String programText;   // текст программы в формате режима, пригодный для разбора
};

SetupEEPROM SamSetup;
ImpurityDetector impurityDetector;

DSSensor SteamSensor;                                          //сенсор температуры пара вверху колонны
DSSensor PipeSensor;                                           //сенсор температуры в царге на 2/3 высоты
DSSensor WaterSensor;                                          //сенсор температуры охлаждающей воды или флегмы
DSSensor TankSensor;                                           //сенсор температуры в кубе
DSSensor ACPSensor;                                            //сенсор температуры в ТСА

// Индексируемый доступ к пяти датчикам выше без переименования/удаления самих
// глобальных объектов (на них завязано 349 обращений вида SteamSensor.avgTemp
// по всей прошивке и 22 smoke-теста). Порядок индексов ЖЁСТКО зафиксирован и
// совпадает с PROFILE_SENSOR_RESET_* (Samovar.ino), kSaveDsAddrFields/
// kGetDsAddrFields (WebServer.ino) и колонками CSV-лога (FS.ino):
// Steam=0, Pipe=1, Water=2, Tank=3, ACP=4. Менять порядок нельзя.
static const uint8_t DS_SENSOR_COUNT = 5;
DSSensor* const sensorList[DS_SENSOR_COUNT] = {
    &SteamSensor, &PipeSensor, &WaterSensor, &TankSensor, &ACPSensor};

// Номер цикла опроса DS18B20: инкрементируется в конце DS_getvalue().
// Нужен потребителям, которым важно отличить НОВОЕ показание от повторного чтения
// того же значения (детектор примесей усредняет показания между своими замерами,
// а вызывается он на порядок чаще, чем обновляются датчики).
volatile uint32_t DSUpdateCounter = 0;

WProgram program[PROGRAM_MAX];                                 //массив строк для записи программы отбора.
char programTextPool[PROGRAM_TEXT_POOL_SIZE] = {0};             //имя Lua-файла и параметры строк L

//**************************************************************************************************************
const char* host = SAMOVAR_HOST;
// Константа испарения: ~4.8 мл/ч на 1 Вт мощности (для спирта 96%)
const float EVAPORATION_FACTOR = 4.8f;
//**************************************************************************************************************
uint8_t DScnt = 0;
uint8_t STcnt = 0;                                              // Счетчик для записи текущего статуса
bool bmefound = true;
volatile uint8_t bme_err_count = 0;                             // Неудачные чтения барометра подряд
volatile bool PowerOn = false;                                  // Индикатор включенного питания
volatile bool PauseOn = false;                                  // Индикатор постановки отбора на паузу
volatile bool StepperMoving = false;                            // Индикатор движущегося шагового двигателя
volatile bool program_Pause;                                    // Признак, что запущена программа паузы
volatile bool program_Wait;                                     // Признак, что программа ожидает возврата колонны в заданные параметры
volatile bool heater_state;                                     // Статус нагрева при затирке/сувиде
volatile bool loop_lua_fl = false;                              // Запускать lua скрипт в цикле
volatile bool show_lua_script = false;                          // Показывать выполняемый lua скрипт в логе и в Serial
volatile bool is_self_test;                                     // Находимся в режиме самотестирования
volatile bool SetScriptOff;                                     // Признак остановки Lua скрипта
bool boil_started;                                              // Флаг, определяющий, что кипение началось
bool valve_status;                                              // Состояние клапана подачи воды
bool pump_started;                                              // Признак стартовавшего насоса
bool msgfl;                                                     // Флаг для одноразовых сообщений
bool mixer_status;                                              // Статус работы мешалки
// Пиво: ручная пауза и учёт простоя строки (см. beer.h, Samovar.ino
// SAMOVAR_PAUSE/SAMOVAR_CONTINUE, logic.h get_beer_status_text)
bool rectManualPauseActive;            // Только attribution ручной паузы RECT для live UI
bool beerManualPause;                  // Ручная пауза пива (НЕ PauseOn — тот только для ректификации)
unsigned long beerStageIdleAccumMs;    // Накопленное время простоя текущей строки (ниже полосы гистерезиса на 'P' и/или ручная пауза)
unsigned long beerStageIdleSinceMs;    // Момент последнего учёта текущего простоя, 0 = простоя нет сейчас
unsigned long beerBoilActiveAccumMs;   // [П13] Накопленное АКТИВНОЕ время разгона до кипения на строке 'B' (пауза не тикает)
volatile bool alarm_event;                                      // Признак срабатывания кнопки тревоги
bool acceleration_heater;                                       // Признак включенного разгонного тэна
volatile bool is_reboot = false;                                // Признак перезагрузки
bool lcd_found = false;                                         // Признак наличия дисплея
bool wetting_autostart = false;                                 // Автостарт голов после смачивания
bool reg_online = false;                                        // Признак наличия связи с регулятором напряжения
volatile bool ota_running = false;                              // Флаг активного OTA обновления
unsigned long last_reg_online = 0;                              // Время последней связи с регулятором напряжения

//volatile float samovar_temp;                                  // Температура ESP32
volatile float bme_temp;                                        // Температура BME
volatile float start_pressure;                                  // Давление BME стартовое
volatile float bme_pressure;                                    // Давление BME
//float bme_humidity;                                           // Влажность
//float bme_altitude;                                           // Высота
//float bme_gas;                                                // Газ
String SamovarStatus;                                           // Текущий статус работы Самовара строкой
volatile int16_t SamovarStatusInt;                              // Текущий статус работы Самовара числом
volatile uint8_t capacity_num;                                  // Текущая позиция емкости для отбора

volatile uint8_t ProgramNum;                                    // Текущая программа отбора
volatile uint8_t ProgramLen;                                    // Количество строк программы отбора
volatile uint8_t WthdrwlProgress;                               // Прогресс текущего отбора
volatile int16_t startval = 0;                                  // Признак идущего отбора

// Значения SamovarStatusInt — публичный контракт (Lua getState(), см. lua.h).
// ЧИСЛА НЕ МЕНЯТЬ. 1..999 — под-статусы ректификации (см. mode_ops_by_status в mode_registry.h).
constexpr int16_t SAMOVAR_STATUS_IDLE              = 0;    // простой/готов (любой режим)
constexpr int16_t SAMOVAR_STATUS_RECT_WITHDRAWAL   = 10;   // ректификация: идёт отбор
constexpr int16_t SAMOVAR_STATUS_RECT_AUTOPAUSE    = 15;   // ректификация: автопауза между строками программы
constexpr int16_t SAMOVAR_STATUS_RECT_PROGRAM_DONE = 20;   // ректификация: программа выполнена
constexpr int16_t SAMOVAR_STATUS_RECT_CALIBRATION  = 30;   // ректификация: калибровка насоса отбора
constexpr int16_t SAMOVAR_STATUS_PAUSED            = 40;   // ручная пауза (PauseOn), выставляется вне зависимости от режима
constexpr int16_t SAMOVAR_STATUS_RECT_ACCEL        = 50;   // ректификация: разгон колонны
constexpr int16_t SAMOVAR_STATUS_RECT_STABILIZING  = 51;   // ректификация: разгон завершён / стабилизация
constexpr int16_t SAMOVAR_STATUS_RECT_STABLE       = 52;   // ректификация: стабилизация завершена
// Значение играет двойную роль: activeStatus режима "Дистилляция" И граница
// диапазона (< SAMOVAR_STATUS_DISTILLATION — под-статус ректификации). Это
// осознанно, отдельной константы-границы не заводим.
constexpr int16_t SAMOVAR_STATUS_DISTILLATION      = 1000; // activeStatus режима "Дистилляция"
constexpr int16_t SAMOVAR_STATUS_BEER              = 2000; // activeStatus режима "Пиво"
constexpr int16_t SAMOVAR_STATUS_BK                = 3000; // activeStatus режима "БК"
constexpr int16_t SAMOVAR_STATUS_NBK               = 4000; // activeStatus режима "НБК"
constexpr int16_t SAMOVAR_STATUS_CHEESE            = 5000; // activeStatus режима "Сыр"

// Значения startval — публичный контракт (JSON-ключ "WthdrwlStatus"). ЧИСЛА НЕ МЕНЯТЬ.
constexpr int16_t SAMOVAR_STARTVAL_IDLE           = 0;    // нет активного отбора/сессии
// Ректификация:
constexpr int16_t SAMOVAR_STARTVAL_RECT_RUNNING   = 1;    // отбор идёт, есть следующая строка программы
constexpr int16_t SAMOVAR_STARTVAL_RECT_DONE      = 2;    // дошли до конца программы, ждём "Следующая программа"
constexpr int16_t SAMOVAR_STARTVAL_RECT_STOPPING  = 3;    // внутр. однотактный переход к остановке (Menu.ino menu_samovar_start) — не наблюдается извне, транзиент
constexpr int16_t SAMOVAR_STARTVAL_CALIBRATION    = 100;  // калибровка шагового насоса отбора
// Пиво:
constexpr int16_t SAMOVAR_STARTVAL_BEER_START     = 2000; // сессия запущена, ждёт первого перехода программы
constexpr int16_t SAMOVAR_STARTVAL_BEER_HEATING   = 2001; // разогрев до температуры засыпи солода
constexpr int16_t SAMOVAR_STARTVAL_BEER_WAIT_MALT = 2002; // ожидание засыпи солода
// НБК:
constexpr int16_t SAMOVAR_STARTVAL_NBK_START      = 4000; // запуск, первая строка программы ещё не выбрана
constexpr int16_t SAMOVAR_STARTVAL_NBK_RUNNING    = 4001; // программа НБК идёт (после первой строки прогрева)
constexpr int16_t SAMOVAR_STARTVAL_CHEESE_START   = 5000; // запуск сыроварения, первая строка ещё не выбрана
volatile int currentstepcnt = 0;                                // Текущее количество шагов шагового двигателя
volatile float ActualVolumePerHour;                             // Скорость отбора в литрах в моменте
volatile uint16_t CurrrentStepperSpeed;                         // Скорость шагового двигателя
volatile uint16_t I2CStepperSpeed;                              // Скорость шагового двигателя
volatile uint32_t I2CPumpCmdSpeed;                               // Скорость внешнего I2C насоса (шаг/сек)
volatile uint32_t I2CPumpTargetSteps;                            // Целевые шаги внешнего I2C насоса
volatile float I2CPumpTargetMl;                                  // Целевой объем внешнего I2C насоса, мл
volatile bool I2CPumpCalibrating;                                // Флаг калибровки внешнего I2C насоса
volatile unsigned int CurrrentStepps;                           // Количество пройденных степпером шагов
volatile unsigned int TargetStepps;                             // Количество шагов до нужного объема
volatile ProgramWaitType program_Wait_Type;                     // Тип ожидания
unsigned long begintime;                                        // Время начала отбора
//unsigned long endtime;                                          // Время завершения отбора
// Общий таймер-дедлайн (абсолютная метка millis(), НЕ длительность) для четырёх
// взаимоисключающих механизмов паузы отбора, использующих его по очереди:
//   1) пауза по температуре пара (SteamSensor);
//   2) пауза по температуре царги (PipeSensor);
//   3) пауза детектора примесей;
//   4) отсчёт строки-паузы программы типа 'P' (program_Pause).
// Взаимоисключение (1)-(3) обеспечивает program_Wait_Type (см. пометку [L-1/M-31]
// в logic.h) - активен только один тип ожидания одновременно. С (4) пересечения
// нет по другой причине: пока program_Pause истинен, withdrawal() проверяет t_min
// и сразу делает return, не доходя до кода (1)-(3); а run_program() при старте
// любой новой строки сбрасывает t_min/program_Pause/program_Wait/program_Wait_Type
// разом через reset_rect_program_pause_state(). При добавлении пятого потребителя
// нужно либо расширять ProgramWaitType, либо заводить ему отдельный таймер -
// иначе он молча столкнётся дедлайнами с уже существующими.
unsigned long t_min;                                            // Время для паузы в секундах с момента старта ESP32
unsigned long alarm_t_min;                                      // Время для паузы в секундах для событий безопасности с момента старта ESP32
unsigned long alarm_h_min;                                      // Время для паузы в секундах для событий безопасности с момента старта ESP32
float d_s_temp_prev;                                            // Температура для определения начала кипения в режиме дистилляции
float d_s_temp_finish;                                          // Температура для определения завершения дистилляции
unsigned long d_s_time_min;                                     // Время для определения завершения дистилляции
float boil_temp;                                                // Температура куба, при которой началось кипение
float b_t_temp_prev;                                            // Температура для определения начала кипения
unsigned long b_t_time_min;                                     // Время для определения начала кипения
unsigned long b_t_time_delay;                                   // Задержка начала определения кипения
float alcohol_s;                                                // Спиртуозность, которая была при начале кипения
volatile uint16_t WFpulseCount = 0;                             // Счетчик для датчика потока
volatile uint16_t WFflowMilliLitres = 0;                        // Переменная для учета расхода воды
volatile uint32_t WFtotalMilliLitres = 0;                       // Переменная для учета расхода воды
volatile float WFflowRate;                                      // Переменная для учета расхода воды
volatile int WFAlarmCount;                                      // Переменная, считающая, сколько секунд не было подачи воды
uint16_t acceleration_temp;                                     // Счетчик для определения завершения разгона колонны
volatile float WthdrwTimeAll;                                   // Оставшееся время отбора
volatile float WthdrwTime;                                      // Время отбора текущей строки программы
String WthdrwTimeAllS;                                          // Оставшееся время отбора строкой
String WthdrwTimeS;                                             // Время отбора текущей строки программы строкой
int bk_pwm;                                                     // Значение PWM насоса при работе с БК
volatile bool bk_water_auto = false;                            // [9b] Авторежим воды дефлегматора по уставке пара
volatile float bk_steam_setpoint = 0.0f;                        // [9b] Уставка пара текущей строки программы БК, 0 = нет уставки
volatile uint32_t bk_water_last_adjust_ms = 0;                  // [9b] millis() последней правки ШИМ шаговым регулятором
uint32_t chipId = 0;                                            // Идентификатор ESP32
//String vr;                                                      // Причина перезагрузки ESP32
String SessionDescription;                                      // Описание параметров работы в свободном формате для сохранения в облаке
uint32_t currentSessionId = 0;                                  // Идентификатор текущей сессии для V34/V35 (см. session_begin())
volatile float test_num_val;                                    // Тестовое численное значение
float pressure_value;                                           // Давление от датчика давления
float old_pressure_value ;                                      // старое давление для усреднения //TODO для усреднения давления
bool use_pressure_sensor;                                       // Использовать датчик давления (по результатам инициализации)

// Переменные для расширенного логирования и анализа (п. 5)
volatile float CalculatedTargetFR = 0;    // Текущее целевое ФЧ

String test_str_val;                                            // Тестовое строковое значение
String Lua_status;                                              // Статус Lua
uint32_t total_byte;                                            // Доступно байт на файловой системе
uint32_t used_byte;                                             // Использовано байт на файловой системе
uint16_t water_pump_speed;                                      // Скорость насоса

String current_power_mode;                                      // Режим работы регулятора напряжения
volatile float target_power_volt = 0;                           // Заданное напряжение регулятора
volatile float current_power_volt = 0;                          // Текущее напряжение регулятора
unsigned long alarm_c_min;                                      // Время для ожидания возврата к заданному напряжению-1 Вольт для режима предзахлеба в секундах с момента старта ESP32
unsigned long alarm_c_low_min;                                  // Время для ожидания возврата к заданному напряжению-1 Вольт для режима предзахлеба в секундах с момента старта ESP32

#ifdef SAMOVAR_USE_POWER
volatile float prev_target_power_volt;                          // Предыдущее заданное напряжение регулятора
volatile uint16_t current_power_p;                              // Расчитанная мощность на регуляторе напряжения
uint8_t power_err_cnt;                                          // Счетчик ошибок по напряжению/мощности
#define TIME_C 4                                                // Время ожидания в минутах для программы режима предзахлеба
#endif

#ifdef USE_WATER_PUMP
int8_t wp_count;                                                // Переменная для расчета времени работы насоса на повышенной мощности при старте
#endif

#endif
