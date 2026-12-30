#include "Samovar.h"
#include "samovar_api.h"
#include "runtime_helpers.h"
#include <LiquidCrystal_I2C.h>
#include <LiquidMenu.h>
#include <Arduino.h>
#include <EEPROM.h>

const char str_BACK[] PROGMEM = "<BACK";
const char str_Steam_T[] PROGMEM = "Steam T: ";
const char str_Pipe_T[] PROGMEM = "Pipe T: ";
const char str_Water_T[] PROGMEM = "Water T: ";
const char str_Tank_T[] PROGMEM = "Tank T: ";
const char str_Pressure[] PROGMEM = "Atm: ";
const char str_Progress[] PROGMEM = "Progress: ";
const char str_Start[] PROGMEM = ">Start: ";
const char str_Speed[] PROGMEM = ">Speed l/h: ";
const char str_Pause[] PROGMEM = ">Pause: ";
const char str_Reset_W[] PROGMEM = ">Reset withdrawal: ";
const char str_Get_Power[] PROGMEM = ">Get power ";
const char str_Setup[] PROGMEM = "/Setup";
const char str_IP[] PROGMEM = "IP: ";
const char str_Set_Steam_T[] PROGMEM = "Set Steam T: ";
const char str_Set_Pipe_T[] PROGMEM = "Set Pipe T: ";
const char str_Set_Water_T[] PROGMEM = "Set Water T: ";
const char str_Set_Tank_T[] PROGMEM = "Set Tank T: ";
const char str_Step_Ml[] PROGMEM = "^Step/ml: ";
const char str_Calibrate[] PROGMEM = ">Calibrate: ";
const char str_Program[] PROGMEM = "Prog>";
const char str_Type[] PROGMEM = "^Type: ";
const char str_Volume[] PROGMEM = "^Volume: ";
const char str_Capacity[] PROGMEM = "^Capacity: ";
const char str_Temp[] PROGMEM = "^Temp: ";
const char str_Power[] PROGMEM = "^Power: ";
const char str_Reset_WiFi[] PROGMEM = ">Reset WiFi";

const char* get_calibrate_text();
const char* get_startval_text();
const char* get_timestr();
const char* get_welcomeStr1();
const char* get_welcomeStr2();
const char* get_welcomeStr3();
const char* get_welcomeStr4();
const char* get_pause_text();
const char* get_power_text();
const char* get_ipstr();

LiquidLine lql_back_line(0, 10, str_BACK);
LiquidLine lql_time(0, 10, get_timestr);

LiquidLine welcome_line1(0, 0, get_welcomeStr1);
LiquidLine welcome_line2(0, 1, get_welcomeStr2);
LiquidLine welcome_line3(0, 2, get_welcomeStr3);
LiquidLine welcome_line4(0, 3, get_welcomeStr4);
LiquidScreen welcome_screen(welcome_line1, welcome_line2, welcome_line3, welcome_line4);

LiquidLine lql_steam_temp(0, 0, str_Steam_T, SteamSensor.avgTemp);
LiquidLine lql_pipe_temp(0, 1, str_Pipe_T, PipeSensor.avgTemp);
LiquidLine lql_water_temp(0, 2, str_Water_T, WaterSensor.avgTemp);
LiquidScreen main_screen(lql_steam_temp, lql_pipe_temp, lql_water_temp, lql_time);

LiquidLine lql_tank_temp(0, 0, str_Tank_T, TankSensor.avgTemp);
LiquidLine lql_atm(0, 1, str_Pressure, bme_pressure);
LiquidLine lql_w_progress(0, 2, str_Progress, WthdrwlProgress);
LiquidScreen main_screen1(lql_tank_temp, lql_atm, lql_w_progress, lql_time);

LiquidLine lql_start(0, 0, str_Start, get_startval_text);
LiquidLine lql_pump_speed(0, 1, str_Speed, ActualVolumePerHour);
LiquidLine lql_pause(0, 2, str_Pause, get_pause_text);
LiquidLine lql_reset(0, 3, str_Reset_W);
LiquidScreen main_screen2(lql_start, lql_pump_speed, lql_pause, lql_reset);

LiquidLine lql_get_power(0, 0, str_Get_Power, get_power_text);
LiquidLine lql_setup(0, 1, str_Setup);
LiquidLine lql_ip(0, 2, str_IP, get_ipstr);
LiquidScreen main_screen4(lql_get_power, lql_setup, lql_ip, lql_time);

LiquidScreen main_screen5(lql_tank_temp, lql_atm, lql_water_temp, lql_time);

// [M2] Раньше здесь держался целый SetupEEPROM (492 байта постоянно в ОЗУ) ради 9 полей,
// которые реально правит LCD-меню. Полный SetupEEPROM собирается на стеке только на время
// сохранения - см. setup_go_back().
struct MenuSetupFields {
  float DeltaSteamTemp, DeltaPipeTemp, DeltaWaterTemp, DeltaTankTemp;
  float SetSteamTemp, SetPipeTemp, SetWaterTemp, SetTankTemp;
  uint16_t StepperStepMl;

  // Забрать 9 полей из полного SetupEEPROM (профиль/SamSetup).
  void load_from(const SetupEEPROM& src) {
    DeltaSteamTemp = src.DeltaSteamTemp;
    DeltaPipeTemp = src.DeltaPipeTemp;
    DeltaWaterTemp = src.DeltaWaterTemp;
    DeltaTankTemp = src.DeltaTankTemp;
    SetSteamTemp = src.SetSteamTemp;
    SetPipeTemp = src.SetPipeTemp;
    SetWaterTemp = src.SetWaterTemp;
    SetTankTemp = src.SetTankTemp;
    StepperStepMl = src.StepperStepMl;
  }

  // Записать 9 полей обратно в полный SetupEEPROM перед сохранением.
  void store_to(SetupEEPROM& dst) const {
    dst.DeltaSteamTemp = DeltaSteamTemp;
    dst.DeltaPipeTemp = DeltaPipeTemp;
    dst.DeltaWaterTemp = DeltaWaterTemp;
    dst.DeltaTankTemp = DeltaTankTemp;
    dst.SetSteamTemp = SetSteamTemp;
    dst.SetPipeTemp = SetPipeTemp;
    dst.SetWaterTemp = SetWaterTemp;
    dst.SetTankTemp = SetTankTemp;
    dst.StepperStepMl = StepperStepMl;
  }
};
static MenuSetupFields menuSetupCandidate{};

LiquidLine lql_setup_steam_temp(0, 0, str_Steam_T, menuSetupCandidate.DeltaSteamTemp);
LiquidLine lql_setup_pipe_temp(0, 1, str_Pipe_T, menuSetupCandidate.DeltaPipeTemp);
LiquidLine lql_setup_water_temp(0, 2, str_Water_T, menuSetupCandidate.DeltaWaterTemp);
LiquidLine lql_setup_tank_temp(0, 3, str_Tank_T, menuSetupCandidate.DeltaTankTemp);
LiquidScreen setup_temp_screen(lql_setup_steam_temp, lql_setup_pipe_temp, lql_setup_water_temp, lql_setup_tank_temp);

LiquidLine lql_setup_set_steam_temp(0, 0, str_Set_Steam_T, menuSetupCandidate.SetSteamTemp);
LiquidLine lql_setup_set_pipe_temp(0, 1, str_Set_Pipe_T, menuSetupCandidate.SetPipeTemp);
LiquidLine lql_setup_set_water_temp(0, 2, str_Set_Water_T, menuSetupCandidate.SetWaterTemp);
LiquidLine lql_setup_set_tank_temp(0, 3, str_Set_Tank_T, menuSetupCandidate.SetTankTemp);
LiquidScreen setup_set_temp_screen(lql_setup_set_steam_temp, lql_setup_set_pipe_temp, lql_setup_set_water_temp, lql_setup_set_tank_temp);

LiquidLine lql_setup_stepper_stepper_step_ml(0, 0, str_Step_Ml, menuSetupCandidate.StepperStepMl);
LiquidLine lql_setup_stepper_calibrate(0, 1, str_Calibrate, get_calibrate_text);
LiquidLine lql_setup_stepper_program(0, 2, str_Program);
LiquidScreen setup_stepper_settings(lql_setup_stepper_stepper_step_ml, lql_setup_stepper_calibrate, lql_setup_stepper_program, lql_time);

LiquidLine lql_setup_program_WType(0, 0, str_Type, program[0].WType);
LiquidLine lql_setup_program_Volume(0, 1, str_Volume, program[0].Volume);
LiquidLine lql_setup_program_Speed(0, 2, str_Speed, program[0].Speed);
LiquidLine lql_setup_program_capacity_num(0, 3, str_Capacity, program[0].capacity_num);
LiquidLine lql_setup_program_Temp(0, 4, str_Temp, program[0].Temp);
LiquidLine lql_setup_program_Power(0, 5, str_Power, program[0].Power);
LiquidScreen setup_program_settings(lql_setup_program_WType, lql_setup_program_Volume, lql_setup_program_Speed, lql_setup_program_capacity_num);

LiquidLine lql_setup_program_reset_wifi(0, 0, str_Reset_WiFi);
LiquidLine lql_setup_program_back_line(0, 1, str_BACK);
LiquidScreen setup_program_back(lql_setup_program_reset_wifi, lql_setup_program_back_line, lql_time);

LiquidScreen setup_back_screen(lql_back_line, lql_time);

#define LCD_UPDATE_TIMEOUT 200

// RAII-страж замка LCD/I2C: берёт xI2CSemaphore на LCD_UPDATE_TIMEOUT мс в
// конструкторе, отдаёт в деструкторе. Если лок не взят - acquired остаётся
// false и вызывающий код просто пропускает обновление экрана (прежнее
// поведение сохранено). Забыть xSemaphoreGive здесь невозможно, а захват
// виден tools/smoke_lock_order.py прямо в теле функции - слепой зоны для
// вложенных замков больше нет.
struct LcdLockGuard {
  bool acquired;

  explicit LcdLockGuard(TickType_t timeout = (TickType_t)(LCD_UPDATE_TIMEOUT / portTICK_RATE_MS))
      : acquired(xSemaphoreTake(xI2CSemaphore, timeout) == pdTRUE) {}
  ~LcdLockGuard() { if (acquired) xSemaphoreGive(xI2CSemaphore); }

  LcdLockGuard(const LcdLockGuard&) = delete;
  LcdLockGuard& operator=(const LcdLockGuard&) = delete;

  explicit operator bool() const { return acquired; }
};

const char* get_power_text(){
  return power_text_ptr;
}

const char* get_startval_text(){
  return startval_text_val;
}

const char* get_pause_text(){
  return pause_text_ptr;
}

const char* get_timestr(){
  return timestr;
}

const char* get_ipstr(){
  static char ip[sizeof(ipst)] = {};
  ipst_copy(ip);
  return ip;
}

const char* get_calibrate_text(){
  return calibrate_text_ptr;
}

const char* get_welcomeStr1(){
  return welcomeStr1;
}

const char* get_welcomeStr2(){
  return welcomeStr2;
}

const char* get_welcomeStr3(){
  return welcomeStr3;
}

const char* get_welcomeStr4(){
  return welcomeStr4;
}

void reset_focus() {
  LcdLockGuard lcdLock;
  if (lcdLock) {
    do {
      main_menu1.switch_focus();
    } while (main_menu1.is_callable(1));
  }
}

void change_screen(LiquidScreen* screen) {
  LcdLockGuard lcdLock;
  if (lcdLock) main_menu1.change_screen(screen);
}

void menu_update() {
  LcdLockGuard lcdLock;
  if (lcdLock) main_menu1.update();
}

void menu_softUpdate() {
  LcdLockGuard lcdLock;
  if (lcdLock) main_menu1.softUpdate();
}

static bool menu_scroll(int direction) {
  LcdLockGuard lcdLock(0);
  if (!lcdLock) return false;
  if (direction > 0) main_menu1.next_screen();
  else main_menu1.previous_screen();
  return true;
}

void menu_switch_focus() {
  LcdLockGuard lcdLock;
  if (lcdLock) main_menu1.switch_focus();
}

void menu_reset_lcd() {
  LcdLockGuard lcdLock;
  if (lcdLock) {
    // lcd.init() убран: внутри библиотеки он сам зовёт Wire.begin()/begin(),
    // это вторая задержка ~1 с и сброс настроек шины, выставленных в setup().
    lcd.begin(20, 4);
  }
}

void set_menu_screen(uint8_t param) {
  switch (param) {
    case 1:  //меню установок
      setup_temp_screen.hide(false);
      setup_set_temp_screen.hide(false);
      setup_stepper_settings.hide(false);
      setup_back_screen.hide(false);
      main_screen.hide(true);
      main_screen1.hide(true);
      main_screen2.hide(true);
      main_screen4.hide(true);
      main_screen5.hide(true);
      setup_program_settings.hide(true);
      setup_program_back.hide(true);
      change_screen(&setup_temp_screen);
      break;
    case 2:  //основное меню после включения колонны
      setup_set_temp_screen.hide(true);
      setup_temp_screen.hide(true);
      setup_stepper_settings.hide(true);
      setup_back_screen.hide(true);
      setup_program_settings.hide(true);
      setup_program_back.hide(true);
      main_screen.hide(false);
      main_screen1.hide(false);
      main_screen2.hide(false);
      main_screen4.hide(false);
      main_screen5.hide(true);
      change_screen(&main_screen);
      break;
    case 3:  //основное меню до включения колонны
      setup_set_temp_screen.hide(true);
      setup_temp_screen.hide(true);
      setup_stepper_settings.hide(true);
      setup_back_screen.hide(true);
      setup_program_settings.hide(true);
      setup_program_back.hide(true);
      main_screen.hide(false);
      main_screen1.hide(false);
      main_screen2.hide(true);
      main_screen4.hide(false);
      main_screen5.hide(true);
      change_screen(&main_screen);
      break;
    case 4:  //меню установки программ
      setup_set_temp_screen.hide(true);
      setup_temp_screen.hide(true);
      setup_stepper_settings.hide(true);
      setup_back_screen.hide(true);
      main_screen.hide(true);
      main_screen1.hide(true);
      main_screen2.hide(true);
      main_screen4.hide(true);
      main_screen5.hide(true);
      setup_program_settings.hide(false);
      setup_program_back.hide(false);
      change_screen(&setup_program_settings);
      break;
  }
}

void menu_setup() {
  menuSetupCandidate.load_from(SamSetup);
  reset_focus();
  set_menu_screen(1);
  //menu.change_menu(setup_menu);
}

// Функция обратного вызова будет прикреплена к back_line.
void setup_go_back() {
  reset_focus();
  set_menu_screen(2);

  // [M2] menuSetupCandidate хранит только 9 полей - полный кандидат для save_profile_nvs
  // и SamSetup собираем на стеке. [Осознанное изменение поведения] База берётся из ЖИВОГО
  // SamSetup в момент сохранения, а не из снимка на входе в меню - правки через веб,
  // сделанные пока открыто LCD-меню, больше не откатываются.
  SetupEEPROM profileCandidate = SamSetup;
  menuSetupCandidate.store_to(profileCandidate);

  const PersistResult persistResult = save_profile_nvs(profileCandidate);
  if (persistResult == PERSIST_OK) {
    // [T29] см. configMux в Samovar.ino - без спинлока async_tcp мог бы
    // прочитать SamSetup наполовину скопированной.
    portENTER_CRITICAL(&configMux);
    SamSetup = profileCandidate;
    portEXIT_CRITICAL(&configMux);
    apply_config_runtime();
  } else {
    menuSetupCandidate.load_from(SamSetup);
    String message = TR(MENU_SETTINGS_NOT_SAVED, "Настройки меню не сохранены: ");
    message += persist_result_code(persistResult);
    SendMsg(message, ALARM_MSG);
  }
  // Данная функция ссылается на необходимое меню.
  //main_menu1.change_menu(main_menu);
}

void writeString(String Str, uint8_t num) {
  switch (num) {
    case 1:
      copyStringSafe(welcomeStrArr1, Str);
      break;
    case 2:
      copyStringSafe(welcomeStrArr2, Str);
      break;
    case 3:
      copyStringSafe(welcomeStrArr3, Str);
      break;
    case 4:
      copyStringSafe(welcomeStrArr4, Str);
      break;
    case 0:
      menu_update();
      break;
  }
  menu_softUpdate();
}

void menu_pump_speed_up() {
  if (ActualVolumePerHour + 0.01 * multiplier > RECT_RATE_MAX_LPH) return;
  set_pump_speed(get_speed_from_rate(ActualVolumePerHour + 0.01 * multiplier), true,
                 true, UI_CONTROL_SOURCE_MANUAL);
}
void menu_pump_speed_down() {
  set_pump_speed(get_speed_from_rate(ActualVolumePerHour - 0.01 * multiplier), true,
                 true, UI_CONTROL_SOURCE_MANUAL);
}

void set_delta_steam_temp_up() {
  menuSetupCandidate.DeltaSteamTemp += 0.01 * multiplier;
}
void set_delta_steam_temp_down() {
  menuSetupCandidate.DeltaSteamTemp -= 0.01 * multiplier;
}
void set_delta_pipe_temp_up() {
  menuSetupCandidate.DeltaPipeTemp += 0.01 * multiplier;
}
void set_delta_pipe_temp_down() {
  menuSetupCandidate.DeltaPipeTemp -= 0.01 * multiplier;
}
void set_delta_water_temp_up() {
  menuSetupCandidate.DeltaWaterTemp += 0.01 * multiplier;
}
void set_delta_water_temp_down() {
  menuSetupCandidate.DeltaWaterTemp -= 0.01 * multiplier;
}
void set_delta_tank_temp_up() {
  menuSetupCandidate.DeltaTankTemp += 0.01 * multiplier;
}
void set_delta_tank_temp_down() {
  menuSetupCandidate.DeltaTankTemp -= 0.01 * multiplier;
}

void set_delta_set_steam_temp_up() {
  menuSetupCandidate.SetSteamTemp += 0.01 * multiplier;
}
void set_delta_set_steam_temp_down() {
  menuSetupCandidate.SetSteamTemp -= 0.01 * multiplier;
}
void set_delta_set_pipe_temp_up() {
  menuSetupCandidate.SetPipeTemp += 0.01 * multiplier;
}
void set_delta_set_pipe_temp_down() {
  menuSetupCandidate.SetPipeTemp -= 0.01 * multiplier;
}
void set_delta_set_water_temp_up() {
  menuSetupCandidate.SetWaterTemp += 0.01 * multiplier;
}
void set_delta_set_water_temp_down() {
  menuSetupCandidate.SetWaterTemp -= 0.01 * multiplier;
}
void set_delta_set_tank_temp_up() {
  menuSetupCandidate.SetTankTemp += 0.01 * multiplier;
}
void set_delta_set_tank_temp_down() {
  menuSetupCandidate.SetTankTemp -= 0.01 * multiplier;
}

void stepper_step_ml_up() {
  menuSetupCandidate.StepperStepMl += 1 * multiplier;
}
void stepper_step_ml_down() {
  if (menuSetupCandidate.StepperStepMl > 0) {
    menuSetupCandidate.StepperStepMl -= 1 * multiplier;
  } else
    menuSetupCandidate.StepperStepMl = 0;
}

void menu_program() {
  reset_focus();
  set_menu_screen(4);
}
void menu_program_back() {
  reset_focus();
  set_menu_screen(1);
}

void menu_reset_wifi() {
  //Сбрасываем сохраненные настройки WiFi и перегружаем Самовар
  AsyncWiFiManager wifiManager(&server, &dns);
  wifiManager.resetSettings();
  ESP.restart();
}

void menu_get_power() {
  reset_focus();
  if (!PowerOn) {
    set_menu_screen(2);
    if (!queue_samovar_command(mode_power_on_command(Samovar_Mode))) {
      SendMsg(TR(MENU_QUEUE_BUSY_START, "Очередь команд занята: старт из меню не поставлен"), WARNING_MSG);
    }
  } else {
    set_menu_screen(3);
    samovar_reset();
  }
}

void menu_pause() {
  // [P7 п.4][P2 п.6][Ревью] Ветвление по старому суммарному состоянию паузы: PauseOn
  // (ректификация) ИЛИ beerManualPause (пиво) - pause_withdrawal сам по себе no-op для
  // пива, поэтому одного PauseOn недостаточно, иначе кнопка на LCD никогда не резюмировала бы
  // ручную паузу пива. Возобновление/пауза - через общие хелперы resume_from_pause()/
  // enter_manual_pause() (logic.h).
  bool wasPaused = PauseOn || beerManualPause;
  if (wasPaused) {
    resume_from_pause();
    pause_text_ptr = (char *)"Pause";
  } else {
    enter_manual_pause();
    pause_text_ptr = (char *)"Continue";
  }
}
void menu_calibrate() {
  if (startval > SAMOVAR_STARTVAL_IDLE && startval != SAMOVAR_STARTVAL_CALIBRATION) return;

  int stpspeed = stepper_safe_get_speed();
  if (startval == SAMOVAR_STARTVAL_CALIBRATION) {
    stpspeed = stpspeed + stpspeed / 10;
    pump_calibrate(stpspeed);
    return;
  }
  if (StepperMoving) {
    calibrate_text_ptr = (char *)"Stop";
    stpspeed = 0;
  } else {
    startval = SAMOVAR_STARTVAL_CALIBRATION;
    calibrate_text_ptr = (char *)"Start";
    stpspeed = STEPPER_MAX_SPEED;
  }
  pump_calibrate(stpspeed);
}

void menu_calibrate_down() {
  if (startval == SAMOVAR_STARTVAL_CALIBRATION) {
    int stpspeed = stepper_safe_get_speed();
    stpspeed = stpspeed - stpspeed / 10;
    if (stpspeed > 0) pump_calibrate(stpspeed);
    return;
  }
  menu_calibrate();
}
////////////////////////////////////////////////////////////
void menu_samovar_start() {
  if (Samovar_Mode != SAMOVAR_RECTIFICATION_MODE || !PowerOn) return;
  String Str;

  if (startval == SAMOVAR_STARTVAL_RECT_DONE) startval = SAMOVAR_STARTVAL_RECT_STOPPING;
  else if (ProgramNum >= ProgramLen - 1 && startval != SAMOVAR_STARTVAL_IDLE)
    startval = SAMOVAR_STARTVAL_RECT_DONE;

  if (startval == SAMOVAR_STARTVAL_IDLE) {
    Str = "Prg No 1";
    String programError;
    if (!validate_rect_program_startable(programError)) {
      mode_cancel_process_start(programError);
      return;
    }
    if (!create_data()) {
      mode_cancel_process_start(TR(MENU_LOG_CREATE_FAILED, "Ошибка создания файла лога. Старт ректификации отменён."));
      return;
    }
    String sessionDescription;
    if (!copy_start_session_description(sessionDescription, pdMS_TO_TICKS(50))) {
      mode_cancel_process_start(TR(MENU_DESCR_BUSY, "Описание сессии занято. Старт ректификации отменён."));
      mode_warn_log_close_failed();
      return;
    }
    session_begin(sessionDescription);
    run_program(0);
    if (rectProgramCommandFailed) return;
    SamovarStatusInt = SAMOVAR_STATUS_RECT_WITHDRAWAL;
    ProgramNum = 0;
    startval = SAMOVAR_STARTVAL_RECT_RUNNING;
  } else if (startval == SAMOVAR_STARTVAL_RECT_RUNNING) {
    ProgramNum++;
    Str = "Prg No " + (String)(ProgramNum + 1);
    run_program(ProgramNum);
    if (rectProgramCommandFailed) return;
    SamovarStatusInt = SAMOVAR_STATUS_RECT_WITHDRAWAL;
  } else if (startval == SAMOVAR_STARTVAL_RECT_DONE) {
    Str = "Prg finish";
    if (PROGRAM_DONE_AUTO_POWEROFF_MIN <= 0) {
      run_program(PROGRAM_END);
    } else {
      // [П3-6] "Работа на себя": глушим насос, нагрев НЕ трогаем.
      // Полное завершение — по таймауту (withdrawal()) или повторным Стартом
      // (ветка startval==STOPPING ниже сработает при СЛЕДУЮЩЕМ вызове).
      if (!rect_stop_second_i2c_pump_if_running()) {
        rect_fail_second_i2c_pump(TR(MENU_LAST_LINE_FINISH, "завершение последней строки"));
        return;
      }
      reset_rect_program_pause_state(false);
      stopService();
      stepper_safe_stop_reset();
      set_capacity(0);
      program_done_hold_since = millis();
      set_buzzer(true);
      SendMsg(TR(MENU_PROGRAM_DONE_SELF_RUN, "Выполнение программы завершено. Работа на себя (") + String(PROGRAM_DONE_AUTO_POWEROFF_MIN) + TR(MENU_MIN_TO_AUTO_OFF, " мин до автоотключения)."), ALARM_MSG);
    }
  } else {
    Str = "Stoped";
    runtime_pair_close_mode(SAMOVAR_RECTIFICATION_MODE, RUNTIME_PAIR_USER_STOP,
                            TR(MENU_STOPPED_BY_USER, "Остановлено пользователем"), NOTIFY_MSG);
    run_program(PROGRAM_END);
    reset_sensor_counter();
  }
  copyStringSafe(startval_text_val, Str);
  reset_focus();
  menu_update();
}

void samovar_reset() {
  copyStringSafe(startval_text_val, String("Stoped"));
  power_text_ptr = (char *)"ON";
  reset_focus();
  set_menu_screen(3);
  // [Решение владельца 25.08] Сброс завершает процесс ШТАТНОЙ командой режима, а не
  // гасит приводы поимённо: в реестре (mode_registry.h) поле .stopProcess так и описано -
  // "принудительная остановка активного процесса (смена режима/сброс)". У пива это
  // beer_finish() (нагрев, охлаждение с насосом и клапаном, мешалка, Lua-job по тикету),
  // у ректификации run_program(PROGRAM_END), у дистилляции/БК/НБК - их finish. Раньше
  // сюда приходили сразу на reset_sensor_counter(), то есть мимо завершения: мешалка и
  // Lua-job варки продолжали работать при статусе "простой".
  // Процесс не активен - функция дёшево чистит статус/startval/ProgramNum и выходит.
  stop_active_process_for_mode();
  // Сырный L-этап сам владеет Lua-job по тикету. cheese_finish() повторяется из
  // mode_tick_cheese(), пока beer_lua_job_idle() не подтвердит остановку. До этого
  // нельзя сбрасывать cheeseLuaStage: иначе теряется тикет и повторить stop некому.
  if (Samovar_Mode == SAMOVAR_CHEESE_MODE && cheese_lua_stop_pending()) return;
#ifdef USE_LUA
  // Та же пара вызовов, что делает смена режима (mode_switch.h::switch_samovar_mode):
  // штатный finish мог выйти раньше времени (занят лок, job ещё не подтвердил остановку),
  // и тогда Lua надо добить. Тикет здесь не сверяем - сбрасывается весь процесс.
  // Отличие от смены режима: та повторяет stop_active_process_for_mode() на следующих
  // тиках (фаза STOP_REQUESTED, дедлайн 30 с), а сброс зовёт один раз и сразу
  // финализирует. Ретрай ему и не нужен: приводы и нагрев сняты в любом случае
  // (beer_safe_lua_outputs() стоит до всех ранних выходов beer_finish()), хвост
  // состояния доводит beer_reset_stage_state() из reset_process_state() ниже, а
  // уведомление - проверка сразу за этим блоком.
  if (!request_lua_mode_stop()) SendMsg(TR(MENU_LUA_STOP_FAILED, "Не удалось остановить Lua: runtime lock занят."), WARNING_MSG);
  // После запроса остановки: дорабатывающий прогон уже не поднимет снятое реле
  // (lua_wrapper_digitalWrite).
  heater_lua_outputs_off();
#endif
  // Штатное завершение могло выйти раньше своего уведомления: у варки job Lua
  // подтверждает остановку лишь на следующем тике, и beer_finish() возвращается,
  // не дойдя до stop_process("Программа затирания завершена"). Тогда внешние
  // интеграции (веб) не получили бы о завершении процесса НИЧЕГО.
  // Признак "не дошёл" - процесс всё ещё числится активным: хвост любого finish
  // (у пива, дистилляции, БК - через stop_process(); у НБК - своими строками)
  // обязательно ставит SamovarStatusInt и startval в IDLE. Поэтому дубля с их
  // собственным уведомлением здесь не бывает, а при сбросе без активного процесса
  // (setup(), смена профиля) stop_active_process_for_mode() ставит IDLE сам - и
  // сообщения тоже не будет.
  if (SamovarStatusInt != SAMOVAR_STATUS_IDLE || startval != SAMOVAR_STARTVAL_IDLE) {
    SendMsg(TR(MENU_RESET_STOP_UNCONFIRMED, "Процесс остановлен сбросом: завершение не подтвердилось"), WARNING_MSG);
  }
  reset_sensor_counter();
}

void setupMenu() {

  // lcd.init() убран: внутри библиотеки он сам зовёт Wire.begin()/begin(),
  // это вторая задержка ~1 с и сброс настроек шины, выставленных в setup().
  lcd.begin(LCD_COLUMNS, LCD_ROWS);
  lcd.backlight();
  lcd.clear();

  lql_steam_temp.set_decimalPlaces(2);
  lql_setup_pipe_temp.set_decimalPlaces(2);
  lql_setup_water_temp.set_decimalPlaces(2);
  lql_setup_tank_temp.set_decimalPlaces(2);
  lql_pump_speed.set_decimalPlaces(2);

  // Function to attach functions to LiquidLine objects.
  lql_start.attach_function(1, menu_samovar_start);
  lql_start.attach_function(2, menu_samovar_start);
  lql_reset.attach_function(1, samovar_reset);
  lql_reset.attach_function(2, samovar_reset);

  lql_pump_speed.attach_function(1, menu_pump_speed_up);
  lql_pump_speed.attach_function(2, menu_pump_speed_down);

  lql_setup.attach_function(1, menu_setup);
  lql_setup.attach_function(2, menu_setup);

  lql_setup_steam_temp.attach_function(1, set_delta_steam_temp_up);
  lql_setup_steam_temp.attach_function(2, set_delta_steam_temp_down);
  lql_setup_pipe_temp.attach_function(1, set_delta_pipe_temp_up);
  lql_setup_pipe_temp.attach_function(2, set_delta_pipe_temp_down);
  lql_setup_water_temp.attach_function(1, set_delta_water_temp_up);
  lql_setup_water_temp.attach_function(2, set_delta_water_temp_down);
  lql_setup_tank_temp.attach_function(1, set_delta_tank_temp_up);
  lql_setup_tank_temp.attach_function(2, set_delta_tank_temp_down);

  lql_setup_set_steam_temp.attach_function(1, set_delta_set_steam_temp_up);
  lql_setup_set_steam_temp.attach_function(2, set_delta_set_steam_temp_down);
  lql_setup_set_pipe_temp.attach_function(1, set_delta_set_pipe_temp_up);
  lql_setup_set_pipe_temp.attach_function(2, set_delta_set_pipe_temp_down);
  lql_setup_set_water_temp.attach_function(1, set_delta_set_water_temp_up);
  lql_setup_set_water_temp.attach_function(2, set_delta_set_water_temp_down);
  lql_setup_set_tank_temp.attach_function(1, set_delta_set_tank_temp_up);
  lql_setup_set_tank_temp.attach_function(2, set_delta_set_tank_temp_down);

  lql_setup_stepper_stepper_step_ml.attach_function(1, stepper_step_ml_up);
  lql_setup_stepper_stepper_step_ml.attach_function(2, stepper_step_ml_down);
  lql_setup_stepper_calibrate.attach_function(1, menu_calibrate);
  lql_setup_stepper_calibrate.attach_function(2, menu_calibrate_down);
  lql_setup_stepper_program.attach_function(1, menu_program);
  lql_setup_stepper_program.attach_function(2, menu_program);
  lql_setup_program_back_line.attach_function(1, menu_program_back);
  lql_setup_program_back_line.attach_function(2, menu_program_back);
  lql_setup_program_reset_wifi.attach_function(1, menu_reset_wifi);
  lql_setup_program_reset_wifi.attach_function(2, menu_reset_wifi);

  lql_back_line.attach_function(1, setup_go_back);
  lql_back_line.attach_function(2, setup_go_back);

  lql_get_power.attach_function(1, menu_get_power);
  lql_get_power.attach_function(2, menu_get_power);

  lql_pause.attach_function(1, menu_pause);
  lql_pause.attach_function(2, menu_pause);



  lql_steam_temp.set_asProgmem(1);
  lql_pipe_temp.set_asProgmem(1);
  lql_water_temp.set_asProgmem(1);
  lql_tank_temp.set_asProgmem(1);
  lql_atm.set_asProgmem(1);
  lql_w_progress.set_asProgmem(1);
  lql_start.set_asProgmem(1);
  lql_pump_speed.set_asProgmem(1);
  lql_pause.set_asProgmem(1);
  lql_reset.set_asProgmem(1);
  lql_get_power.set_asProgmem(1);
  lql_setup.set_asProgmem(1);
  lql_ip.set_asProgmem(1);
  lql_setup_steam_temp.set_asProgmem(1);
  lql_setup_pipe_temp.set_asProgmem(1);
  lql_setup_water_temp.set_asProgmem(1);
  lql_setup_tank_temp.set_asProgmem(1);
  lql_setup_set_steam_temp.set_asProgmem(1);
  lql_setup_set_pipe_temp.set_asProgmem(1);
  lql_setup_set_water_temp.set_asProgmem(1);
  lql_setup_set_tank_temp.set_asProgmem(1);
  lql_setup_stepper_stepper_step_ml.set_asProgmem(1);
  lql_setup_stepper_calibrate.set_asProgmem(1);
  lql_setup_stepper_program.set_asProgmem(1);
  lql_setup_program_WType.set_asProgmem(1);
  lql_setup_program_Volume.set_asProgmem(1);
  lql_setup_program_Speed.set_asProgmem(1);
  lql_setup_program_capacity_num.set_asProgmem(1);
  lql_setup_program_Temp.set_asProgmem(1);
  lql_setup_program_Power.set_asProgmem(1);
  lql_setup_program_reset_wifi.set_asProgmem(1);
  lql_setup_program_back_line.set_asProgmem(1);


  main_menu1.add_screen(welcome_screen);
  main_menu1.add_screen(main_screen);
  main_menu1.add_screen(main_screen1);
  main_menu1.add_screen(main_screen2);
  main_menu1.add_screen(main_screen4);
  main_menu1.add_screen(main_screen5);

  main_menu1.add_screen(setup_temp_screen);
  main_menu1.add_screen(setup_set_temp_screen);
  main_menu1.add_screen(setup_stepper_settings);
  main_menu1.add_screen(setup_back_screen);
  main_menu1.add_screen(setup_program_settings);
  main_menu1.add_screen(setup_program_back);

  set_menu_screen(3);
  change_screen(&welcome_screen);

  menu_update();
  welcome_screen.hide(true);
}

void encoder_getvalue() {
  // Пока шина занята, сохраняем переход и не забираем следующий поворот из очереди.
  static int pendingScroll = 0;
  if (pendingScroll) {
    if (menu_scroll(pendingScroll)) pendingScroll = 0;
    return;
  }
  tick_encoder_turns();
  bool updscreen = true;

  // Check all the buttons
  if (encoder.isRight()) {
    multiplier = 1;
    //Если калибровка - энкодером регулируем скорость шагового двигателя
    if (startval == SAMOVAR_STARTVAL_CALIBRATION) {
      menu_calibrate();
      return;
    }
    if (!main_menu1.is_callable(1)) {
      updscreen = false;
      if (!menu_scroll(1)) pendingScroll = 1;
    } else {
      updscreen = false;
      main_menu1.call_function(1);
      vTaskDelay(5 / portTICK_PERIOD_MS);
    }
  } else if (encoder.isLeft()) {
    multiplier = 1;
    //Если калибровка - энкодером регулируем скорость шагового двигателя
    if (startval == SAMOVAR_STARTVAL_CALIBRATION) {
      menu_calibrate_down();
      return;
    }
    if (!main_menu1.is_callable(2)) {
      updscreen = false;
      if (!menu_scroll(-1)) pendingScroll = -1;
    } else {
      updscreen = false;
      main_menu1.call_function(2);
      vTaskDelay(5 / portTICK_PERIOD_MS);
    }
  } else if (encoder.isRightH()) {
    multiplier = 10;
    updscreen = false;
    main_menu1.call_function(1);
  } else if (encoder.isLeftH()) {
    multiplier = 10;
    updscreen = false;
    main_menu1.call_function(2);
  } else if (encoder.isClick()) {
    //Выход из режима калибровки - нажатие на кнопку.
    if (startval == SAMOVAR_STARTVAL_CALIBRATION) {
      startval = SAMOVAR_STARTVAL_IDLE;
      menu_calibrate();
    }
    updscreen = false;
    menu_switch_focus();
  }

  CurMin = (millis() / 1000);
  if (OldMin != CurMin) {
    //периодически инициализируем дисплей, так как он может слетать из-за рассинхронизации I2C
    static uint32_t next_lcd_reset_ms = LCD_RESET_PERIOD_MS;
    if ((int32_t)(millis() - next_lcd_reset_ms) >= 0) {
      menu_reset_lcd();
      next_lcd_reset_ms += LCD_RESET_PERIOD_MS;
    }

    if (updscreen) menu_softUpdate();

    OldMin = CurMin;
  }
}
