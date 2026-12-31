#!/usr/bin/env python3
"""Проверка состава LCD-меню и изменения калибровки."""
import re
import subprocess
import tempfile
from pathlib import Path
from smoke_helpers import I18N_INCLUDE, extract_function_body

source = (Path(__file__).resolve().parents[1] / 'Menu.ino').read_text()
samovar = (Path(__file__).resolve().parents[1] / 'Samovar.ino').read_text()

def body(name):
    return extract_function_body(source, f'void {name}()')

assert re.search(r'LiquidLine lql_back_line\(0,\s*0,\s*str_BACK\)', source)
assert re.search(r'LiquidLine lql_time\(0,\s*3,\s*get_timestr\)', source)
assert 'main_screen5' not in source
assert 'setup_program_settings' not in source and 'lql_setup_stepper_program' not in source
assert 'menu_reset_wifi' not in body('setup_go_back')
assert 'set_menu_screen(PowerOn ? 2 : 3)' in body('setup_go_back')
assert re.search(r'LiquidScreen setup_back_screen\(lql_back_line,\s*lql_setup_program_reset_wifi,\s*lql_time\)', source)
assert 'menu_finish_calibration();' in extract_function_body(source, 'void encoder_getvalue()')
assert 'Reset withdrawal' not in source
assert 'LiquidScreen main_screen1(lql_tank_temp, lql_atm, lql_w_progress, lql_time)' in source
assert 'LiquidLine lql_beer_pause(0, 0, str_Pause, get_pause_text)' in source
assert 'LiquidLine lql_beer_reset(0, 1, str_Reset_W)' in source
assert 'LiquidScreen main_screen_beer(lql_beer_pause, lql_beer_reset, lql_time)' in source
assert 'LiquidLine lql_mode_reset(0, 0, str_Reset_W)' in source
assert 'LiquidScreen main_screen_reset(lql_mode_reset, lql_time)' in source
for line in ('lql_reset', 'lql_beer_reset', 'lql_mode_reset'):
    for direction in (1, 2):
        assert f'{line}.attach_function({direction}, samovar_reset)' in body('setupMenu')
for direction in (1, 2):
    assert f'lql_beer_pause.attach_function({direction}, menu_pause)' in body('setupMenu')

sync = extract_function_body(source, 'uint16_t menu_sync_stepper_step_ml()')
assert 'str_Step_Ml, menu_sync_stepper_step_ml)' in source
names = ['stepper_step_ml_up', 'stepper_step_ml_down', 'menu_apply_calibration', 'menu_finish_calibration']
functions = 'uint16_t menu_sync_stepper_step_ml() {' + sync + '}\n' + '\n'.join('void ' + n + '() {' + body(n) + '}' for n in names)
screen_body = extract_function_body(source, 'void set_menu_screen(uint8_t param)')
harness = r'''
#include <cstdint>
#include <cassert>
struct Setup { uint16_t StepperStepMl; } SamSetup, menuSetupCandidate;
uint16_t menuSetupOriginalStepperStepMl;
int multiplier = 1, startval = 42, switchCount = 0, calls = 0, result = 0;
const int SAMOVAR_STARTVAL_IDLE = 0, PUMP_CALIBRATION_OK = 0;
char* calibrate_text_ptr;
int pump_calibrate(int speed) { assert(speed == 0); ++calls; if (!result) SamSetup.StepperStepMl = 2345; return result; }
void menu_switch_focus() { ++switchCount; }
@FUNCTIONS@
struct Screen { bool hidden = false; void hide(bool h) { hidden = h; } };
Screen setup_temp_screen, setup_set_temp_screen, setup_stepper_settings, setup_back_screen;
Screen main_screen, main_screen1, main_screen2, main_screen4, main_screen_beer, main_screen_reset;
Screen* current;
void change_screen(Screen* s) { current = s; }
const int SAMOVAR_RECTIFICATION_MODE = 0, SAMOVAR_BEER_MODE = 2;
int Samovar_Mode;
bool lcd_found = true, lcdSleeping = false;
bool menu_on_owner() { return true; }
uint8_t pendingScreen;
#define portENTER_CRITICAL(x) ((void)0)
#define portEXIT_CRITICAL(x) ((void)0)
void set_menu_screen(uint8_t param) { @SCREEN@ }
int main() {
  SamSetup.StepperStepMl = menuSetupOriginalStepperStepMl = 3; menuSetupCandidate.StepperStepMl = 3; multiplier = 10; stepper_step_ml_down(); assert(menuSetupCandidate.StepperStepMl == 0);
  menuSetupCandidate.StepperStepMl = 65530; stepper_step_ml_up(); assert(menuSetupCandidate.StepperStepMl == 65535);
  multiplier = 1; stepper_step_ml_down(); assert(menuSetupCandidate.StepperStepMl == 65534); stepper_step_ml_up(); assert(menuSetupCandidate.StepperStepMl == 65535);
  menuSetupCandidate.StepperStepMl = 101; menuSetupOriginalStepperStepMl = 99; result = 1; menu_finish_calibration(); assert(menuSetupCandidate.StepperStepMl == 101 && menuSetupOriginalStepperStepMl == 99 && switchCount == 1 && calls == 1);
  result = 0; menu_finish_calibration(); assert(menuSetupCandidate.StepperStepMl == 2345 && menuSetupOriginalStepperStepMl == 2345 && switchCount == 2 && calls == 2);
  for (int mode : {0, 2, 3}) {
    Samovar_Mode = mode; set_menu_screen(2);
    assert(main_screen2.hidden == (mode != 0));
    assert(main_screen_beer.hidden == (mode != 2));
    assert(main_screen_reset.hidden == (mode == 0 || mode == 2));
    set_menu_screen(1); assert(main_screen2.hidden && main_screen_beer.hidden && main_screen_reset.hidden);
    set_menu_screen(3); assert(main_screen2.hidden && main_screen_beer.hidden && main_screen_reset.hidden);
  }
}
'''.replace('#include <cassert>', '#include <cassert>\n#include <initializer_list>').replace('@FUNCTIONS@', functions).replace('@SCREEN@', screen_body)
back_harness = I18N_INCLUDE + r'''
#include <cstdint>
#include <cassert>
#include <string>
using String = std::string;
#define ALARM_MSG 1
#define portENTER_CRITICAL(x) ((void)0)
#define portEXIT_CRITICAL(x) ((void)0)
struct SetupEEPROM { int StepperStepMl; int other; } SamSetup;
struct Candidate {
  int StepperStepMl;
  void store_to(SetupEEPROM& s) { s.StepperStepMl = StepperStepMl; }
  void load_from(const SetupEEPROM& s) { StepperStepMl = s.StepperStepMl; }
} menuSetupCandidate;
int configMux, selected, focused, saved, applied, messages;
int multiplier = 1;
int menuSetupOriginalStepperStepMl;
int startval, CurrrentStepperSpeed;
const int SAMOVAR_STARTVAL_IDLE = 0, SAMOVAR_STARTVAL_CALIBRATION = 100, PUMP_CALIBRATION_OK = 0;
bool I2CPumpCalibrating = false;
uint8_t webCalibrationAddress = 255;
bool stepper_safe_get_state() { return startval == SAMOVAR_STARTVAL_CALIBRATION; }
const int STEPPER_MAX_SPEED = 8000;
uint16_t calibration_adjusted_speed(uint16_t speed, int8_t direction) { @ADJUST@ }
char* calibrate_text_ptr;
int calibrationResult = PUMP_CALIBRATION_OK, calibrationValue = 4400;
int pump_calibrate(int speed) {
  startval = speed && !calibrationResult ? SAMOVAR_STARTVAL_CALIBRATION : SAMOVAR_STARTVAL_IDLE;
  if (!calibrationResult && speed) CurrrentStepperSpeed = speed;
  if (!calibrationResult && !speed) SamSetup.StepperStepMl = calibrationValue;
  return calibrationResult;
}
void menu_switch_focus() {}
bool PowerOn;
enum PersistResult { PERSIST_OK, PERSIST_FAIL } persist;
PersistResult save_profile_nvs(const SetupEEPROM& s) { saved = s.StepperStepMl; return persist; }
const char* persist_result_code(PersistResult) { return "error"; }
void SendMsg(const String&, int) { ++messages; }
void apply_config_runtime() { ++applied; }
void reset_focus() { ++focused; }
void set_menu_screen(int n) { selected = n; }
uint16_t menu_sync_stepper_step_ml() { @SYNC@ }
void stepper_step_ml_up() { @UP@ }
void stepper_step_ml_down() { @DOWN@ }
void menu_apply_calibration() { @APPLY@ }
void menu_finish_calibration() { @CALIBRATE@ }
enum OperationError { OPERATION_ERROR_NONE, OPERATION_ERROR_RUNTIME_BUSY, OPERATION_ERROR_CALIBRATION_INVALID_RESULT, OPERATION_ERROR_PROFILE_PERSIST_FAILED, OPERATION_ERROR_INTERNAL };
const int PUMP_CALIBRATION_INVALID_STATE = 1, PUMP_CALIBRATION_INVALID_RESULT = 2, PUMP_CALIBRATION_PROFILE_PERSIST_FAILED = 3;
struct PendingLocalCalCmd { bool is_finish; int speed; int adjust; };
OperationError execute_pending_local_calibration(const PendingLocalCalCmd& command) { @WEB@ }
void calibrate_stop() { switch (0) { case 0: @STOP@ } }
void menu_setup() { @SETUP@ }
void setup_go_back() { @BACK@ }
int main() {
  SamSetup = { 10, 99 }; menu_setup(); assert(menuSetupOriginalStepperStepMl == 10); menuSetupCandidate.StepperStepMl = 2345;
  PowerOn = false; persist = PERSIST_OK; setup_go_back();
  assert(selected == 3 && saved == 2345 && SamSetup.StepperStepMl == 2345 && SamSetup.other == 99 && applied == 1);
  menu_setup(); PowerOn = true; menuSetupCandidate.StepperStepMl = 2346; setup_go_back();
  assert(selected == 2 && saved == 2346 && SamSetup.StepperStepMl == 2346 && applied == 2);
  menu_setup(); SamSetup.StepperStepMl = 3210; menuSetupCandidate.StepperStepMl = 77; setup_go_back();
  assert(saved == 3210 && SamSetup.StepperStepMl == 3210);
  menu_setup(); menu_finish_calibration(); menuSetupCandidate.StepperStepMl = 4401; setup_go_back();
  assert(saved == 4401 && SamSetup.StepperStepMl == 4401);
  menu_setup(); menuSetupCandidate.StepperStepMl = 123; calibrationValue = 4401;
  startval = SAMOVAR_STARTVAL_CALIBRATION;
  assert(execute_pending_local_calibration({true, 0}) == OPERATION_ERROR_NONE); setup_go_back();
  assert(saved == 4401 && SamSetup.StepperStepMl == 4401);
  menu_setup(); menuSetupCandidate.StepperStepMl = 124; calibrationResult = PUMP_CALIBRATION_INVALID_RESULT;
  startval = SAMOVAR_STARTVAL_CALIBRATION;
  assert(execute_pending_local_calibration({true, 0}) == OPERATION_ERROR_CALIBRATION_INVALID_RESULT);
  assert(menuSetupCandidate.StepperStepMl == 124);
  assert(execute_pending_local_calibration({false, 20}) == OPERATION_ERROR_CALIBRATION_INVALID_RESULT);
  calibrationResult = PUMP_CALIBRATION_OK;
  assert(execute_pending_local_calibration({false, 20}) == OPERATION_ERROR_NONE && CurrrentStepperSpeed == 20 && menuSetupCandidate.StepperStepMl == 124);
  assert(webCalibrationAddress == 0);
  assert(execute_pending_local_calibration({false, 0, 1}) == OPERATION_ERROR_NONE && CurrrentStepperSpeed == 22);
  assert(execute_pending_local_calibration({false, 0, -1}) == OPERATION_ERROR_NONE && CurrrentStepperSpeed == 20);
  assert(calibration_adjusted_speed(7999, 1) == 8000 && calibration_adjusted_speed(1, -1) == 1);
  assert(calibration_adjusted_speed(2, 1) == 3 && calibration_adjusted_speed(1000, -1) == 900);
  calibrate_stop(); setup_go_back();
  assert(execute_pending_local_calibration({false, 0, 1}) == OPERATION_ERROR_RUNTIME_BUSY);
  assert(saved == 4401 && SamSetup.StepperStepMl == 4401);
  menu_setup(); menuSetupCandidate.StepperStepMl = 125; calibrationResult = PUMP_CALIBRATION_INVALID_STATE;
  calibrate_stop(); assert(menuSetupCandidate.StepperStepMl == 125); calibrationResult = PUMP_CALIBRATION_OK;
  menu_setup(); SamSetup.StepperStepMl = 5000; stepper_step_ml_up(); setup_go_back();
  assert(saved == 5001 && SamSetup.StepperStepMl == 5001);
  menu_setup(); SamSetup.StepperStepMl = 6000; stepper_step_ml_down(); setup_go_back();
  assert(saved == 5999 && SamSetup.StepperStepMl == 5999);
  menu_setup(); SamSetup.StepperStepMl = 7000; assert(menu_sync_stepper_step_ml() == 7000); stepper_step_ml_down(); setup_go_back();
  assert(saved == 6999 && SamSetup.StepperStepMl == 6999);
  menu_setup(); stepper_step_ml_up(); SamSetup.StepperStepMl = 8000; setup_go_back();
  assert(saved == 8000 && SamSetup.StepperStepMl == 8000);
  menu_setup(); persist = PERSIST_FAIL; menuSetupCandidate.StepperStepMl = 77; setup_go_back();
  assert(SamSetup.StepperStepMl == 8000 && menuSetupCandidate.StepperStepMl == 8000 && messages == 1 && focused == 23);
}
'''.replace('@SYNC@', sync).replace('@UP@', body('stepper_step_ml_up')).replace('@DOWN@', body('stepper_step_ml_down')).replace('@APPLY@', body('menu_apply_calibration')).replace('@BACK@', body('setup_go_back')).replace('@SETUP@', body('menu_setup')).replace('@CALIBRATE@', body('menu_finish_calibration')).replace('@ADJUST@', extract_function_body(samovar, 'static uint16_t calibration_adjusted_speed')).replace('@WEB@', extract_function_body(samovar, 'static OperationError execute_pending_local_calibration(\n    const PendingLocalCalCmd& command) {')).replace('@STOP@', samovar.split('case CALIBRATE_STOP:', 1)[1].split('case SAMOVAR_PAUSE:', 1)[0])
with tempfile.TemporaryDirectory() as tmp:
    cpp = Path(tmp) / 'test.cpp'
    exe = Path(tmp) / 'test'
    cpp.write_text(harness)
    subprocess.run(['g++', '-std=c++11', str(cpp), '-o', str(exe)], check=True)
    subprocess.run([str(exe)], check=True)
    cpp.write_text(back_harness)
    subprocess.run(['g++', '-std=c++11', str(cpp), '-o', str(exe)], check=True)
    subprocess.run([str(exe)], check=True)
print('LCD menu checks passed')
