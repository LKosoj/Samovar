#pragma once

#include "Samovar.h"
#include "samovar_command_queue.h"
#include "operation_store.h"
#include "safety_transition.h"

class AsyncWiFiManager;
struct ProgramDraft;
extern volatile bool mode_switch_barrier_active;
extern OperationStore operationStore;

enum ModeSwitchResult : uint8_t {
  MODE_SWITCH_PENDING = 0,
  MODE_SWITCH_SUCCEEDED,
  MODE_SWITCH_FAILED,
};

enum PersistResult : uint8_t {
  PERSIST_OK = 0,
  PERSIST_OPEN_FAILED,
  PERSIST_WRITE_FAILED,
  PERSIST_SHORT_WRITE,
  PERSIST_REOPEN_FAILED,
  PERSIST_STORED_SIZE_MISMATCH,
  PERSIST_READ_FAILED,
  PERSIST_SHORT_READ,
  PERSIST_READBACK_MAGIC,
  PERSIST_READBACK_VERSION,
  PERSIST_READBACK_PAYLOAD_SIZE,
  PERSIST_READBACK_CRC,
  PERSIST_READBACK_PAYLOAD_ENCODING,
  PERSIST_READBACK_MISMATCH,
};

enum ProfileLoadResult : uint8_t {
  PROFILE_LOAD_OK = 0,
  PROFILE_LOAD_NOT_FOUND,
  PROFILE_LOAD_OPEN_FAILED,
  PROFILE_LOAD_STORED_SIZE_MISMATCH,
  PROFILE_LOAD_READ_FAILED,
  PROFILE_LOAD_SHORT_READ,
  PROFILE_LOAD_MAGIC,
  PROFILE_LOAD_VERSION,
  PROFILE_LOAD_PAYLOAD_SIZE,
  PROFILE_LOAD_CRC,
  PROFILE_LOAD_PAYLOAD_ENCODING,
  PROFILE_LOAD_LEGACY_INVALID,
  PROFILE_LOAD_EEPROM_OPEN_FAILED,
  PROFILE_LOAD_MIGRATION_PERSIST_FAILED,
};

enum FsInitResult : uint8_t {
  FS_INIT_OK = 0,
  FS_INIT_MOUNT_FAILED,
  FS_INIT_FORMATTED,
};

enum PumpCalibrationResult : uint8_t {
  PUMP_CALIBRATION_OK = 0,
  PUMP_CALIBRATION_INVALID_STATE,
  PUMP_CALIBRATION_INVALID_RESULT,
  PUMP_CALIBRATION_PROFILE_PERSIST_FAILED,
};

// Core runtime and messaging
void writeString(String Str, uint8_t num, bool refresh = true);
void WriteConsoleLog(String StringLogMsg);
void SendMsg(const String& m, MESSAGE_TYPE msg_type);
void SendMsg(const char* m, MESSAGE_TYPE msg_type);
#include "runtime_pair_events.h"
void runtime_pair_begin(UiWaitReason reason, const char* tail, MESSAGE_TYPE level);
void runtime_pair_end(UiWaitReason reason, RuntimePairOutcome outcome,
                      const char* tail, MESSAGE_TYPE level,
                      uint32_t expectedPairId = 0);
void runtime_pair_close_mode(SAMOVAR_MODE mode, RuntimePairOutcome outcome,
                             const char* tail, MESSAGE_TYPE level);
void ui_note_withdrawal_control_source(uint8_t source);
void stopService(void);
void startService(void);
void send_ajax_json(AsyncWebServerRequest *request);
void apply_config_runtime();
bool sanitize_setup_profile_ranges(SetupEEPROM& profile, String& fixedFieldsOut);
void saveConfigCallback();
void configModeCallback(AsyncWiFiManager *myWiFiManager);

// NVS/profile and filesystem
void set_default_setup_profile(SetupEEPROM& candidate);
ProfileLoadResult load_profile_nvs(SetupEEPROM& candidate, PersistResult& persistResult);
ProfileLoadResult migrate_from_eeprom(SetupEEPROM& candidate);
PersistResult save_profile_nvs(const SetupEEPROM& candidate);
void persist_nbk_optimum(float optimalPower, float optimalFeed);
void persist_heater_horizon(float horizonSeconds);
const char* persist_result_code(PersistResult result);
const char* profile_load_result_code(ProfileLoadResult result);
void print_nvs_stats(const char* context);
void clear_migrated_legacy_profile_data();
FsInitResult FS_init(void);
void FS_register_web_handlers(void);
bool create_data();
String append_data();
bool request_data_log_close();
bool data_log_close_pending();
void process_pending_data_log_ops();
bool write_state_snapshot();
void process_state_snapshot();
void state_snapshot_mark_saved();
bool read_state_snapshot(StateSnapshot& snapshot);
bool exists(String path);

// Menu and local controls
void setupMenu();
void encoder_getvalue();
void menu_calibrate();
void menu_apply_calibration();
void menu_finish_calibration();
void menu_reset_wifi();
void menu_switch_focus();
void menu_samovar_start();
// Начало сессии для V35 - см. Samovar.ino. Вызывается из
// всех точек старта процесса (Menu.ino, beer.h, nbk.h, mode_common.h) после успешного
// прохождения предусловий, синхронно, без обращения к Blynk-библиотеке напрямую.
void session_begin(const String& sessionDescription);
void samovar_reset();
void set_menu_screen(uint8_t param);

// Web API
void WebServerInit(void);
void change_samovar_mode();
bool is_valid_samovar_mode(long mode);
bool mode_switch_in_progress();
// Определена в mode_switch.h, который подключается из WebServer.ino - позже
// Menu.ino, где samovar_reset() её зовёт. Отсюда объявление, а не оттуда.
void stop_active_process_for_mode();
void mode_switch_begin();
void mode_switch_end();
ModeSwitchResult switch_samovar_mode(SAMOVAR_MODE requestedMode);
void send_mode_specific_htm(AsyncWebServerRequest *request, const char *spiffsPath, SAMOVAR_MODE requiredMode);
bool copy_lua_button_list_cache(
    String &buttonList, TickType_t timeout = pdMS_TO_TICKS(50));
String setupKeyProcessor(const String &var);
void web_command(AsyncWebServerRequest *request);
void handleSave(AsyncWebServerRequest *request);
void web_program(AsyncWebServerRequest *request);
void calibrate_command(AsyncWebServerRequest *request);
void get_data_log(AsyncWebServerRequest *request, String fn);
String http_sync_request_get(String url);
String http_sync_request_custom(const String& method, const String& url, const String& body, const String& contentType);
String get_web_file(String fn, get_web_type type);
void get_web_interface();

// Generic parsing and formatting
String getValue(const String& data, char separator, int index);
inline String format_float(float v, int d);
inline bool copy_program_lua_text(uint8_t rowIndex, char* destination, size_t destinationSize);

// Rectification and shared process helpers
void withdrawal(void);
void run_program(uint8_t num);
String get_program(uint8_t s);
PumpCalibrationResult pump_calibrate(int stpspeed);
void pause_withdrawal(bool Pause);
// [P2 п.6] Определены в logic.h сразу после pause_withdrawal (enter_manual_pause
// перед resume_from_pause()).
void enter_manual_pause();
void resume_from_pause();
String tick_status_fsm();
String get_distiller_status_text();
String get_beer_status_text();
String get_bk_status_text();
String get_nbk_status_text();
int get_liquid_volume();
float get_liquid_volume_by_step(float StepCount);
float get_liquid_rate_by_step(int StepperSpeed);
float get_speed_from_rate(float volume_per_hour);
void set_body_temp();
void set_capacity(uint8_t cap);
void next_capacity(void);
void check_alarm();
ActuatorCommandResult open_valve(bool Val, bool msg);
void process_buzzer();
void set_buzzer(bool fl);
void set_alarm();
inline ActuatorCommandResult set_power(bool On, bool enqueueResetCommand = true);
inline bool emergency_trip_heater_outputs_locked();
inline void force_heater_output_off_locked(bool requestSleep, bool keepMainRelay = false);
inline bool heater_safety_latched();
inline bool heater_power_on();
inline bool heater_enable_outputs(uint8_t outputs);
inline void heater_boost_output_off();
inline void notify_power_worker();
inline void set_power_worker_ready(bool ready);
inline void tick_power_transition();
inline bool power_transition_active();
inline bool power_transition_start_pending();
inline bool safety_owner_generation_acquire(uint64_t& generation);
inline bool safety_owner_generation_valid(uint64_t generation);
inline void safety_owner_generation_release(uint64_t generation);
inline void process_pending_power_request();
inline void cancel_invalid_mode_heating_session();
inline bool mode_heating_start_active();
inline void mode_cancel_process_start(const String& message);
inline void mode_warn_log_close_failed();
// [P7 п.3a/F1] Определена в mode_common.h; нужна здесь - mode_registry.h (подключается раньше
// mode_common.h) взводит флаг из mode_apply_power_on_command. Параметр - целевой activeStatus,
// для которого взводится флаг (см. mode_consume_heating_start_request).
inline void mode_request_heating_start(int16_t activeStatus);
// [P2 п.8] Определена в mode_common.h, который подключается позже mode_registry.h
// (см. mode_registry.h::mode_alarm_beer) - нужна форвард-декларация здесь же,
// рядом с остальными mode_*, чтобы порядок включения не ломал компиляцию.
inline void mode_request_water_flow_emergency_if_needed();
inline ActuatorCommandResult set_current_power(float Volt, uint64_t* generation = nullptr,
                                               UiControlSource source = UI_CONTROL_SOURCE_OPERATION);
inline ActuatorCommandResult current_power_command_status(uint64_t generation);
// [T14] Определена в power_regulator.h; нужна форвард-декларация здесь -
// runtime_helpers.h/alarm.h (подключаются раньше power_regulator.h) флорят
// снижение мощности этим порогом.
inline float power_work_mode_threshold();
inline void apply_program_power_row(float power);
inline void set_power_mode(String Mode);
void check_power_error();
void tick_power_drift_warning();
void get_current_power();
float get_steam_alcohol(float t);
float get_alcohol(float t);
inline bool alcohol_estimate_valid(float value);
void set_boiling();
bool check_boiling();
inline bool self_test_active();
inline void start_self_test(uint8_t device = 0);
inline void tick_self_test(void);
inline void stop_self_test(void);
inline void request_emergency_stop(const String& reason);
inline void perform_emergency_stop();
inline void retry_i2c_pump_stop_if_unconfirmed();
inline void cancel_pending_emergency_actions();
inline void tick_pending_emergency_actions();
#ifdef USE_LUA
inline bool request_lua_mode_stop();
inline bool request_lua_emergency_stop();
inline bool lua_mode_owner_idle();
#endif
bool process_sensor_failed(const char* modeName, const char* sensorName);
inline bool samovar_process_active();
inline bool sensor_configured(const DSSensor& sensor);
inline bool sensor_reading_valid(const DSSensor& sensor);
inline bool sensor_valid(const DSSensor& sensor);
inline bool optional_sensor_failed(const DSSensor& sensor);
inline bool sensor_temp_at_least(const DSSensor& sensor, float temp);
inline bool rectification_ds_sensors_assigned();
inline void notify_rectification_sensors_unassigned();
#ifdef COLUMN_WETTING
extern bool wetting_failed;
bool column_wetting();
#endif

// Detector helpers
void init_impurity_detector();
void reset_impurity_detector();
void detector_on_program_start();
void detector_on_auto_resume();
void detector_on_manual_resume();
void process_impurity_detector();
void stop_process(String reason);

// Mode programs
void distiller_proc();
void distiller_finish();
void check_alarm_distiller();
void run_dist_program(uint8_t num);
String get_dist_program();
void resetTimePredictor();
void updateTimePredictor();
float get_dist_remaining_time();
float get_dist_predicted_total_time();
float get_dist_process_remaining_time();
float get_dist_row_predicted_total_time();
bool dist_row_prediction_available();
bool dist_process_prediction_available();

void beer_proc();
void beer_finish();
void beer_stage_tick();
void beer_check_cooling_limits();
void beer_check_wort_overheat_limit();
inline bool beer_cooling_pump_demanded();
void run_beer_program(uint8_t num);
String get_beer_program();
void check_mixer_state();
ActuatorCommandResult set_mixer_state(bool state, bool dir);
ActuatorCommandResult set_mixer(bool On);
void set_heater_state(float setpoint, float temp, float boostTarget = NAN);
void set_heater(double dutyCycle);
#ifdef SAMOVAR_USE_POWER
inline ActuatorCommandResult set_heater_regulator(
    double dutyCycle, float maximumTarget = SamSetup.StbVoltage,
    uint64_t* generation = nullptr);
#endif
void setHeaterPosition(bool state);
void set_heater_state_flag(bool state);
void StartAutoTune();
void FinishAutoTune();
void HopStepperStep();

void bk_proc();
void bk_finish();
void check_alarm_bk();
void set_water_temp(float duty);
void run_bk_program(uint8_t num);          // [9b]
#ifdef USE_WATER_PUMP
void bk_water_auto_resume();               // [9b]
#endif
void bk_reset_water_auto();                // [9b]

void nbk_proc();
inline void nbk_finish();
inline void nbk_emergency_finish();
inline void tick_nbk_transition();
inline void cancel_nbk_transition();
inline bool nbk_transition_blocks_process();
inline bool nbk_transition_active();
// [P7 F4] Уже правильно возвращает true только для фаз, где tick_nbk_transition() сам
// шлёт сообщение о прерывании - НЕ путать с nbk_transition_active() (true и на мягком
// финише, где никакого сообщения не будет). См. определение и обоснование в nbk.h.
inline bool nbk_transition_reports_interruption();
void check_alarm_nbk();
bool check_nbk_critical_alarms();
void run_nbk_program(uint8_t num, bool workConfirmed = false, bool optimumEntry = false);
String get_nbk_program();
float fromPower(float value);

inline void check_alarm_suvid();
inline void suvid_tick();
inline float suvid_target_temp();
inline int32_t suvid_hold_remaining_sec();

// Sensors and hardware
ProgramParseResult prepare_default_program_for_mode(SAMOVAR_MODE mode, ProgramDraft& draft);
ProgramParseResult load_default_program_for_mode(SAMOVAR_MODE mode);
void BME_getvalue(bool fl);
void pressure_sensor_get();
void DS_getvalue(void);
void scan_ds_adress();
void sensor_init(void);
void reset_process_state(void);
void reset_sensor_counter(void);
void printAddress(DeviceAddress deviceAddress);
String getDSAddress(DeviceAddress deviceAddress);
String get_DSAddressList(DeviceAddress address);
void CopyDSAddress(const uint8_t* DevSAddress, uint8_t* DevTAddress);
void get_task_stack_usage();
void init_pump_pwm(uint8_t pin, int freq);
ActuatorCommandResult set_pump_pwm(float duty);
void set_pump_speed_pid(float temp, bool soften = true);
void set_pump_speed(float pumpspeed, bool continue_process, bool updateBase = true,
                    UiControlSource source = UI_CONTROL_SOURCE_UNKNOWN);

// I2C stepper
inline float i2c_stepper_steps_from_rate(float volume_per_hour);
inline bool set_stepper_by_time(uint32_t spd, uint8_t direction, uint32_t time);
inline bool set_stepper_target(
    uint32_t spd,
    uint8_t direction,
    uint32_t target,
    bool requireI2c = true);
inline bool stop_i2c_pump_confirmed();
inline uint32_t get_stepper_speed(void);
inline uint32_t get_stepper_status(void);
inline bool set_mixer_pump_target(uint8_t on);
inline uint8_t get_mixer_pump_status(void);
inline uint8_t get_i2c_rele_state(uint8_t r);
struct I2CStepperDevice;
inline bool set_i2c_rele_state(uint8_t r, bool s, I2CStepperDevice* device = nullptr);
inline float i2c_get_liquid_volume_by_step(uint32_t stepCount);
inline float i2c_get_liquid_rate_by_step(uint32_t stepperSpeed);
inline float i2c_get_speed_from_rate(float volume_per_hour);

#ifdef USE_LUA
void lua_init();
String get_lua_script_list();
String get_lua_script(String fn);
bool run_lua_script(String fn);
String run_lua_string(String lstr);
bool load_lua_script();
void do_lua_script(void *parameter);
bool start_lua_script();
bool get_global_variables(String& variables);
String get_lua_mode_name(bool filename = true);
// [P8] Определены в mode_common.h, который подключается позже lua.h -
// нужны форвард-декларации здесь же для check_alarm_lua (lua.h).
inline void mode_clear_alarm_pause_if_expired();
inline void mode_request_overheat_emergency_if_needed();
inline void check_alarm_lua();
#endif

// Режим сыроварения (cheese.h подключается позже из Samovar.ino).
void cheese_proc();
void cheese_stage_tick();
void run_cheese_program(uint8_t num);
void cheese_finish();
inline void cheese_check_cooling_limits();
inline bool cheese_cooling_pump_demanded();
inline void cheese_ph_tick();
inline int cheese_ph_raw();
inline float cheese_ph_value();
inline bool cheese_ph_valid();
inline bool cheese_ph_raw_valid();
inline void cheese_reset_stage_state();
String get_cheese_status_text();
String get_cheese_program();

// [P8] mode_registry.h подключается ниже и в НЕ-Lua сборках тоже - макрос
// должен быть определён всегда, отдельно от Lua-only блока деклараций выше.
#ifdef USE_LUA
#define SAMOVAR_LUA_ALARM_FN check_alarm_lua
#else
#define SAMOVAR_LUA_ALARM_FN nullptr
#endif

// [WP17 п.45] Признак "режим доступен в этой сборке прошивки" для
// mode_registry_table(): НБК управляет мощностью через регулятор
// (SAMOVAR_USE_POWER, см. nbk.h run_nbk_program), Lua-режим требует USE_LUA.
// Без этих макросов оба режима оставались выбираемыми и сохраняемыми в
// любой сборке, а отказ обнаруживался только в момент старта (nbk.h) или
// не обнаруживался вовсе (Lua) - см. mode_available_in_build() в
// mode_registry.h.
#ifdef SAMOVAR_USE_POWER
#define SAMOVAR_NBK_BUILD_AVAILABLE true
#else
#define SAMOVAR_NBK_BUILD_AVAILABLE false
#endif
#ifdef USE_LUA
#define SAMOVAR_LUA_BUILD_AVAILABLE true
#else
#define SAMOVAR_LUA_BUILD_AVAILABLE false
#endif

// [WP12] ПОЧЕМУ include здесь, в самом конце файла (порядок строк - часть
// контракта): mode_registry.h строит таблицу режимов (mode_registry_table) и
// её функции (mode_alarm_beer, mode_alarm_nbk, mode_button_press_beer) по
// ИМЕНИ ссылаются на функции, которые реально ОПРЕДЕЛЕНЫ не здесь, а в других
// заголовках - alarm.h, distiller.h, beer.h, BK.h, nbk.h, suvid.h, logic.h,
// mode_common.h, lua.h. Эти заголовки сами подключают samovar_api.h (им
// нужны отсюда перечисления/типы) - обратный #include ИЗ них СЮДА воссоздал
// бы цикл (A подключает B, B подключает A). Цикл разорван форвард-
// декларациями (объявление функции БЕЗ тела - "сигнатура известна, код
// появится позже"): все функции, нужные mode_registry.h, уже объявлены ВЫШЕ
// в этом файле (см. пометки [P7 п.3a/F1], [P2 п.8], [P8] по тексту выше).
// К моменту, когда компилятор доходит до этой строки, сигнатуры уже видны, а
// тела подтянутся позже - все .ino этого проекта склеиваются в ОДНУ единицу
// трансляции (см. AGENTS.md), и alarm.h/distiller.h/.../mode_common.h/lua.h
// включаются дальше по сборке.
//
// ЧТО СЛОМАЕТСЯ, если тронуть порядок:
// - Передвинуть эту строку ВЫШЕ любой форвард-декларации из списка выше ->
//   ошибка компиляции "was not declared in this scope" ВНУТРИ mode_registry.h,
//   хотя причина - здесь, в samovar_api.h, и найти её по этой ошибке трудно.
// - Убрать любую из форвард-деклараций выше или переставить её НИЖЕ этой
//   строки - та же ошибка.
// - Новый код в этот файл можно добавлять только ДО этой строки: после неё
//   не должно быть ничего, кроме этого include.
// Инвариант проверяет tools/smoke_mode_registry_include_order.py.
#include "mode_registry.h"
