#!/usr/bin/env python3
import subprocess
import tempfile
from pathlib import Path
from smoke_helpers import extract_function_body

root = Path(__file__).resolve().parents[1]
source = (root / 'Samovar.ino').read_text()
report = extract_function_body(source, 'static void tick_report_sensor_errors()')
nbk = (root / 'nbk.h').read_text()
validate = extract_function_body(nbk, 'bool nbk_stage_sensors_valid')
alarm = (root / 'alarm.h').read_text()
stop = extract_function_body(alarm, 'inline void attempt_i2c_pump_emergency_stop(')
code = r'''
#include <cassert>
#include <cstdint>
#define DS_SENSOR_COUNT 2
#define ALARM_MSG 1
#define WARNING_MSG 2
#define F(x) x
#define TR(key, text) text
struct Sensor { int ErrCount; bool configured; } sensors[2];
Sensor* sensorList[] = {&sensors[0], &sensors[1]};
struct Field { int errorMessage; } kSensorSetupFields[] = {{0}, {1}};
bool PowerOn = true;
bool lua_heater_channel_raised() { return false; }
bool sensor_configured(Sensor& s) { return s.configured; }
int messages[2] = {};
void SendMsg(int n, int) { messages[n]++; }
void SendMsg(const char*, int) {}
const uint8_t bme_err_count = 0;
void report() { @REPORT@ }
using ProgramType = char;
Sensor SteamSensor, TankSensor;
bool sensor_valid(Sensor& s) { return s.configured && s.ErrCount <= 10; }
int failures = 0;
bool process_sensor_failed(const char*, const char*) { failures++; return true; }
bool validate(ProgramType wtype) { @VALIDATE@ }
struct I2CStepperDevice { uint8_t address; bool online; } devices[] = {{1, true}, {2, true}};
uint8_t i2cStepperLostPumpAddress = 0, i2cStepperSessionPumpAddress = 0;
bool i2c_stepper_session_active() { return i2cStepperSessionPumpAddress != 0; }
I2CStepperDevice* selected = nullptr;
I2CStepperDevice* i2c_stepper_selected_pump() { return selected; }
I2CStepperDevice* i2c_stepper_device(uint8_t a) { return &devices[a - 1]; }
int stops = 0, stopCounts[3] = {};
bool i2c_stepper_stop(I2CStepperDevice& d) { stops++; stopCounts[d.address]++; return d.online; }
bool i2c_pump_stop_unconfirmed = false;
void WriteConsoleLog(const char*) {}
void stop(I2CStepperDevice* selected = nullptr, I2CStepperDevice* lost = nullptr) { @STOP@ }
int main() {
 sensors[0].configured = sensors[1].configured = true;
 for (int i = 1; i <= 260; ++i) { sensors[0].ErrCount = i; report(); assert(sensors[0].ErrCount == i); }
 assert(messages[0] == 3 && messages[1] == 0);
 sensors[0].ErrCount = 0; report(); sensors[0].ErrCount = 11; report(); assert(messages[0] == 4);
 sensors[1].ErrCount = 11; report(); assert(messages[1] == 1);
 SteamSensor = {0, true}; TankSensor = {0, true}; assert(validate('S'));
 SteamSensor.ErrCount = 11; assert(!validate('S') && failures == 1);
 SteamSensor.ErrCount = 0; TankSensor.ErrCount = 11; assert(validate('S')); assert(!validate('W'));
 stop(); assert(stops == 0 && !i2c_pump_stop_unconfirmed);
 i2cStepperLostPumpAddress = 2; devices[1].online = false;
 selected = &devices[0]; stop(selected, &devices[1]);
 assert(stopCounts[1] == 1 && stopCounts[2] == 1 && i2c_pump_stop_unconfirmed);
 stop(); assert(stopCounts[1] == 1 && stopCounts[2] == 2 && i2c_pump_stop_unconfirmed);
 devices[1].online = true; stop();
 assert(stopCounts[1] == 1 && stopCounts[2] == 3 && !i2c_pump_stop_unconfirmed && i2cStepperLostPumpAddress == 0);
 devices[0].online = false; i2cStepperLostPumpAddress = 1;
 stop(&devices[0], &devices[0]); assert(stopCounts[1] == 2 && i2c_pump_stop_unconfirmed);
 devices[0].online = true; stop(); assert(stopCounts[1] == 3 && !i2c_pump_stop_unconfirmed);
}
'''.replace('@REPORT@', report).replace('@VALIDATE@', validate).replace('@STOP@', stop)
with tempfile.TemporaryDirectory() as d:
    cpp = Path(d) / 'test.cpp'
    cpp.write_text(code)
    exe = Path(d) / 'test'
    subprocess.run(['g++', '-std=c++11', '-Wall', '-Wextra', '-Werror', str(cpp), '-o', str(exe)], check=True)
    subprocess.run([str(exe)], check=True)
print('audit safety fixes passed')

# Проверяем, какой именно адрес запоминается при потере связи.
i2c = (root / 'I2CStepper.h').read_text()
loss = extract_function_body(i2c, 'inline void i2c_stepper_note_refresh_failure')
selection = extract_function_body(i2c, 'inline I2CStepperDevice* i2c_stepper_lowest_present(bool mixer)')
loss_code = r'''
#include <cassert>
#include <cstdint>
#define F(x) x
#define TR(key, text) text
#define ALARM_MSG 1
#define I2CSTEPPER_V3_ADDRESS_MIN 1
#define I2CSTEPPER_V3_ADDRESS_MAX 4
struct String { String(const char*) {} String operator+(int) const { return *this; } };
void SendMsg(String, int) {}
struct I2CStepperDevice { uint8_t address; bool present; } devices[] = {{1,false},{2,false},{3,false},{4,false}};
uint8_t i2cStepperSessionMixerAddress=0, i2cStepperSessionPumpAddress=0, i2cStepperLostPumpAddress=0;
bool i2cstepper_v3_address_is_mixer(uint8_t a) { return a % 2 == 1; }
I2CStepperDevice* i2c_stepper_device(uint8_t a) { return &devices[a-1]; }
I2CStepperDevice* i2c_stepper_lowest_present(bool mixer) { @SELECT@ }
void lose(I2CStepperDevice& device) { @LOSS@ }
int main() {
  lose(devices[1]); assert(i2cStepperLostPumpAddress == 0);
  devices[0].present = true; lose(devices[0]); assert(i2cStepperLostPumpAddress == 0);
  devices[1].present = devices[3].present = true;
  lose(devices[3]); assert(i2cStepperLostPumpAddress == 0);
  lose(devices[1]); assert(i2cStepperLostPumpAddress == 2);
  i2cStepperLostPumpAddress=0; devices[3].present=true; i2cStepperSessionPumpAddress=4;
  lose(devices[3]); assert(i2cStepperLostPumpAddress == 4);
}
'''.replace('@SELECT@', selection).replace('@LOSS@', loss)
with tempfile.TemporaryDirectory() as d:
    cpp = Path(d) / 'loss.cpp'; cpp.write_text(loss_code)
    exe = Path(d) / 'loss'
    subprocess.run(['g++', '-std=c++11', '-Wall', '-Wextra', '-Werror', str(cpp), '-o', str(exe)], check=True)
    subprocess.run([str(exe)], check=True)
print('lost pump selection passed')

relay = extract_function_body(i2c, 'inline bool set_mixer_pump_target(uint8_t on)')
relay_code = r'''
#include <cassert>
#include <cstdint>
struct I2CStepperDevice { uint8_t address; } devices[] = {{3}, {7}};
I2CStepperDevice* selected = nullptr;
uint8_t i2cStepperPumpRelayAddress = 0;
bool commandSuccess = true;
I2CStepperDevice* select_relay_capable_device() { return selected; }
I2CStepperDevice* i2c_stepper_device(uint8_t address) { return address == 3 ? &devices[0] : &devices[1]; }
uint8_t lastCommandAddress = 0;
bool set_i2c_rele_state(uint8_t relay, bool, I2CStepperDevice* device) { lastCommandAddress = device->address; return relay == 1 && commandSuccess; }
bool target(uint8_t on) { @RELAY@ }
int main() {
 assert(!target(1) && i2cStepperPumpRelayAddress == 0);
 selected = &devices[1]; assert(target(1) && i2cStepperPumpRelayAddress == 7);
 selected = &devices[0]; commandSuccess = false;
 assert(!target(1) && i2cStepperPumpRelayAddress == 7 && lastCommandAddress == 7);
 assert(!target(0) && i2cStepperPumpRelayAddress == 7 && lastCommandAddress == 7);
 commandSuccess = true; assert(target(0) && i2cStepperPumpRelayAddress == 0 && lastCommandAddress == 7);
 selected = &devices[0]; commandSuccess = false;
 assert(!target(1) && i2cStepperPumpRelayAddress == 3);
 commandSuccess = true; assert(target(1) && i2cStepperPumpRelayAddress == 3);
}
'''.replace('@RELAY@', relay)
with tempfile.TemporaryDirectory() as d:
    cpp = Path(d) / 'relay.cpp'; cpp.write_text(relay_code)
    exe = Path(d) / 'relay'
    subprocess.run(['g++', '-std=c++11', '-Wall', '-Wextra', '-Werror', str(cpp), '-o', str(exe)], check=True)
    subprocess.run([str(exe)], check=True)
print('program relay address passed')

# Успешная связь снимает память о потере, но не отменяет начатый STOP.
refresh = extract_function_body(i2c, 'inline bool i2c_stepper_refresh(')
refresh_code = r'''
#include <cassert>
#include <cstdint>
using TickType_t = int;
#define F(x) x
#define TR(key, text) text
#define ALARM_MSG 1
#define I2CSTEPPER_V3_STATUS_SIZE 4
#define I2CSTEPPER_V3_MODE_MIXER 1
#define I2CSTEPPER_V3_MODE_FILLING 3
#define I2CSTEPPER_V3_STOP_LOCAL 2
struct String { String(const char*) {} String operator+(int) const { return *this; } };
void SendMsg(String, int) {}
struct I2CStepperV3StatusSnapshot { uint8_t address=0, mode=1, stopReason=0; int stopEventSeq=0; };
struct I2CStepperDevice { uint8_t address; bool present=false, everPresent=false; int lastStopEventSeq=0; I2CStepperV3StatusSnapshot status; explicit I2CStepperDevice(uint8_t a) : address(a) {} };
uint8_t i2cStepperLostPumpAddress = 0;
bool readable = true;
bool i2c_stepper_config_busy(I2CStepperDevice&) { return false; }
bool i2c_stepper_read_block(uint8_t address, int, uint8_t* bytes, unsigned, TickType_t, bool*) { bytes[0]=address; return readable; }
#define I2CSTEPPER_V3_REG_STATUS 1
bool i2cstepper_v3_decode_status(uint8_t* bytes, I2CStepperV3StatusSnapshot* s) { s->address=bytes[0]; return true; }
void i2c_stepper_note_refresh_failure(I2CStepperDevice&) {}
void i2c_stepper_note_manual_control(uint8_t) {}
bool refresh(I2CStepperDevice& device, bool force, TickType_t lockWaitMs, bool noteFailure, bool* lockBusy) { @BODY@ }
int main() {
 I2CStepperDevice pump{7}, other{5};
 i2cStepperLostPumpAddress=7;
 assert(refresh(other, true, 0, true, nullptr)); assert(i2cStepperLostPumpAddress==7);
 readable=false; assert(!refresh(pump, true, 0, true, nullptr)); assert(i2cStepperLostPumpAddress==7);
 readable=true; assert(refresh(pump, true, 0, true, nullptr)); assert(i2cStepperLostPumpAddress==0);
}
'''.replace('@BODY@', refresh)
with tempfile.TemporaryDirectory() as d:
    cpp = Path(d) / 'refresh.cpp'; cpp.write_text(refresh_code)
    exe = Path(d) / 'refresh'
    subprocess.run(['g++', '-std=c++11', '-Wall', '-Wextra', '-Werror', str(cpp), '-o', str(exe)], check=True)
    subprocess.run([str(exe)], check=True)
print('lost pump recovery passed')

relay_stop = extract_function_body(alarm, 'inline void attempt_i2c_pump_relay_emergency_stop()')
retry = extract_function_body(alarm, 'inline void retry_i2c_pump_stop_if_unconfirmed()')
retry_code = r'''
#include <cassert>
#include <cstdint>
#define F(x) x
uint8_t i2cStepperPumpRelayAddress=7;
bool i2c_pump_relay_stop_unconfirmed=false, i2c_pump_stop_unconfirmed=false, connected=false;
int attempts=0, logs=0, pumpAttempts=0;
bool set_mixer_pump_target(uint8_t on) { assert(on==0); attempts++; if (connected) i2cStepperPumpRelayAddress=0; return connected; }
void WriteConsoleLog(const char*) { logs++; }
void attempt_i2c_pump_emergency_stop() { pumpAttempts++; }
void attempt_i2c_pump_relay_emergency_stop() { @RELAY_STOP@ }
void retry() { @RETRY@ }
int main() {
 attempt_i2c_pump_relay_emergency_stop(); assert(attempts==1 && logs==1 && i2c_pump_relay_stop_unconfirmed);
 retry(); assert(attempts==2 && logs==1 && i2c_pump_relay_stop_unconfirmed);
 connected=true; retry(); assert(attempts==3 && !i2c_pump_relay_stop_unconfirmed && i2cStepperPumpRelayAddress==0);
 retry(); assert(attempts==3 && pumpAttempts==0);
}
'''.replace('@RELAY_STOP@', relay_stop).replace('@RETRY@', retry)
with tempfile.TemporaryDirectory() as d:
    cpp = Path(d) / 'retry.cpp'; cpp.write_text(retry_code)
    exe = Path(d) / 'retry'
    subprocess.run(['g++', '-std=c++11', '-Wall', '-Wextra', '-Werror', str(cpp), '-o', str(exe)], check=True)
    subprocess.run([str(exe)], check=True)
print('relay retry passed')
