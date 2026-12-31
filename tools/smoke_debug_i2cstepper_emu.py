#!/usr/bin/env python3
"""Эмулятор плат I2CStepper для сборки с __SAMOVAR_DEBUG: мешалка на адресе 1, насос на 2.
Проверяется обмен теми же кадрами, что шлёт Самовар, и «вращение» по времени."""

import subprocess
import sys
import tempfile
from pathlib import Path
from smoke_helpers import extract_function_body

ROOT = Path(__file__).resolve().parents[1]
PROTOCOL = ROOT / "libraries" / "I2CStepperProtocol" / "src"
TRANSPORT = (ROOT / "I2CStepper.h").read_text(encoding="utf-8")

HARNESS = r'''
#define __SAMOVAR_DEBUG
#include <iostream>
#include "debug_i2cstepper_emu.h"

static int failures = 0;
static uint32_t seq = 0;
static void check(bool condition, const char* message) {
  if (!condition) { std::cerr << "FAIL: " << message << '\n'; failures++; }
}

static I2CStepperV3StatusSnapshot status(uint8_t address, uint32_t now) {
  uint8_t bytes[I2CSTEPPER_V3_STATUS_SIZE] = {};
  bool ok = false;
  I2CStepperV3StatusSnapshot snapshot{};
  check(debug_i2c_emu_read(address, I2CSTEPPER_V3_REG_STATUS, bytes, sizeof(bytes), now, ok) && ok &&
        i2cstepper_v3_decode_status(bytes, &snapshot), "status frame must decode");
  return snapshot;
}

static bool command(uint8_t address, uint8_t code, uint32_t now, bool newSeq = true) {
  I2CStepperV3CommandFrame frame{};
  frame.address = address;
  frame.command = code;
  frame.commandSeq = newSeq ? ++seq : seq;
  uint8_t bytes[I2CSTEPPER_V3_COMMAND_SIZE] = {};
  i2cstepper_v3_encode_command(bytes, &frame);
  bool ok = false;
  debug_i2c_emu_write(address, I2CSTEPPER_V3_REG_COMMAND, bytes, sizeof(bytes), now, ok);
  const I2CStepperV3StatusSnapshot snapshot = status(address, now);
  return ok && snapshot.ackSeq == frame.commandSeq &&
         snapshot.commandResult == I2CSTEPPER_V3_RESULT_SUCCESS;
}

static I2CStepperV3Config read_config(uint8_t address) {
  uint8_t a[I2CSTEPPER_V3_CONFIG_A_SIZE] = {}, b[I2CSTEPPER_V3_CONFIG_B_SIZE] = {};
  bool ok = false;
  I2CStepperV3Config config{};
  debug_i2c_emu_read(address, I2CSTEPPER_V3_REG_CONFIG_A, a, sizeof(a), 0, ok);
  debug_i2c_emu_read(address, I2CSTEPPER_V3_REG_CONFIG_B, b, sizeof(b), 0, ok);
  i2cstepper_v3_decode_config_a(a, &config);
  i2cstepper_v3_decode_config_b(b, &config);
  return config;
}

static void write_config(const I2CStepperV3Config& config) {
  uint8_t a[I2CSTEPPER_V3_CONFIG_A_SIZE] = {}, b[I2CSTEPPER_V3_CONFIG_B_SIZE] = {};
  bool ok = false;
  i2cstepper_v3_encode_config_a(a, &config);
  i2cstepper_v3_encode_config_b(b, &config);
  debug_i2c_emu_write(config.address, I2CSTEPPER_V3_REG_CONFIG_A, a, sizeof(a), 0, ok);
  debug_i2c_emu_write(config.address, I2CSTEPPER_V3_REG_CONFIG_B, b, sizeof(b), 0, ok);
}

struct I2CStepperDevice {
  uint8_t address;
  bool present;
  I2CStepperV3Config config;
  I2CStepperV3Motion motion;
} pumpDevice{};
struct PendingI2CCalCmd {
  uint8_t address;
  bool is_finish;
  int8_t adjust;
  uint32_t pumpMlHour, cmdSpeed;
};
enum OperationError { OPERATION_ERROR_NONE, OPERATION_ERROR_RUNTIME_BUSY,
  OPERATION_ERROR_I2C_REFRESH_FAILED, OPERATION_ERROR_I2C_CONFIG_BUSY, OPERATION_ERROR_I2C_COMMAND_FAILED };
static const int SAMOVAR_STARTVAL_IDLE = 0, STEPPER_MAX_SPEED = 8000;
int startval = 0, webCalibrationAddress = -1;
uint32_t I2CPumpTargetMl, I2CPumpCmdSpeed, nowMs;
bool I2CPumpCalibrating, locked, leased;
I2CStepperDevice* i2c_stepper_device(uint8_t addr) { return addr == 2 ? &pumpDevice : nullptr; }
bool i2c_stepper_config_begin(I2CStepperDevice&) { if (locked) return false; locked = true; return true; }
void i2c_stepper_config_end(I2CStepperDevice&) { locked = false; }
bool i2c_stepper_apply(I2CStepperDevice& d) {
  write_config(d.config);
  return command(d.address, I2CSTEPPER_V3_CMD_APPLY, nowMs);
}
bool i2c_stepper_write_motion(I2CStepperDevice& d) {
  uint8_t bytes[I2CSTEPPER_V3_MOTION_SIZE] = {};
  i2cstepper_v3_encode_motion(bytes, &d.motion);
  bool ok = false;
  debug_i2c_emu_write(d.address, I2CSTEPPER_V3_REG_MOTION, bytes, sizeof(bytes), nowMs, ok);
  return ok;
}
bool i2c_stepper_send_command(I2CStepperDevice& d, uint8_t code) { return command(d.address, code, nowMs); }
OperationError i2c_command_result(bool ok, const I2CStepperDevice&) {
  return ok ? OPERATION_ERROR_NONE : OPERATION_ERROR_I2C_COMMAND_FAILED;
}
bool i2c_stepper_read_config(I2CStepperDevice& d) { d.config = read_config(d.address); return d.config.stepsPerMl > 0; }
void i2c_stepper_web_lease_begin(uint8_t addr) { leased = addr == 2; }
void i2c_stepper_web_lease_clear(uint8_t addr) { if (addr == 2) leased = false; }
uint16_t calibration_adjusted_speed(uint16_t speed, int8_t direction) { @SPEED@ }
OperationError execute_pending_i2c_calibration(const PendingI2CCalCmd& command) { @EXEC@ }

int main() {
  uint8_t identityBytes[I2CSTEPPER_V3_IDENTITY_SIZE] = {};
  bool ok = false;
  I2CStepperV3Identity identity{};
  check(debug_i2c_emu_read(2, I2CSTEPPER_V3_REG_IDENTITY, identityBytes, sizeof(identityBytes), 0, ok) &&
        ok && i2cstepper_v3_decode_identity(identityBytes, &identity) && identity.address == 2 &&
        (identity.capabilities & I2CSTEPPER_V3_CAP_PUMP), "address 2 must answer as a pump");
  check(!debug_i2c_emu_read(3, I2CSTEPPER_V3_REG_IDENTITY, identityBytes, sizeof(identityBytes), 0, ok) &&
        !debug_i2c_emu_read(0x48, I2CSTEPPER_V3_REG_IDENTITY, identityBytes, 2, 0, ok),
        "other addresses must go to the real bus");
  check(status(1, 0).mode == I2CSTEPPER_V3_MODE_MIXER && status(2, 0).mode == I2CSTEPPER_V3_MODE_PUMP,
        "address 1 is a mixer, address 2 is a pump");

  // Мешалка: 30 об/мин * 400 / 60 = 200 шаг/с, цикл 10 с работы и 5 с паузы.
  I2CStepperV3Config mixer = read_config(1);
  mixer.mixerRpm = 30; mixer.mixerRunSec = 10; mixer.mixerPauseSec = 5;
  write_config(mixer);
  const uint32_t generation = status(1, 0).generation;
  check(command(1, I2CSTEPPER_V3_CMD_APPLY, 0) && status(1, 0).generation == generation + 1 &&
        read_config(1).mixerRpm == 30, "APPLY must activate the config and bump the generation");
  check(command(1, I2CSTEPPER_V3_CMD_START_CONFIGURED, 1000), "configured mixer start");
  I2CStepperV3StatusSnapshot s = status(1, 6000);
  check((s.status & I2CSTEPPER_V3_STATUS_RUNNING) && s.currentSpeedStepsPerSec == 200 &&
        s.remainingSteps == 1000, "mixer must run by time: 5 s of 10 s left = 1000 steps");
  s = status(1, 12000);
  check(!(s.status & I2CSTEPPER_V3_STATUS_RUNNING) && (s.status & I2CSTEPPER_V3_STATUS_PAUSED) &&
        s.currentSpeedStepsPerSec == 0, "mixer must pause after the run phase");
  check(status(1, 17500).status & I2CSTEPPER_V3_STATUS_RUNNING, "mixer must start the next cycle");
  check(command(1, I2CSTEPPER_V3_CMD_STOP, 18000) && status(1, 18000).status == 0 &&
        status(1, 18000).stopReason == I2CSTEPPER_V3_STOP_REMOTE, "STOP must stop the mixer");
  check(status(1, 60000).status == 0, "stopped mixer must not restart by itself");

  // Насос: доза 5000 шагов со скоростью 100 шаг/с = 50 с.
  I2CStepperV3Config pump = read_config(2);
  pump.mode = I2CSTEPPER_V3_MODE_FILLING;
  write_config(pump);
  check(command(2, I2CSTEPPER_V3_CMD_APPLY, 0), "pump mode change");
  I2CStepperV3Motion motion{};
  motion.mode = I2CSTEPPER_V3_MODE_FILLING; motion.speedStepsPerSec = 100; motion.targetSteps = 5000;
  uint8_t motionBytes[I2CSTEPPER_V3_MOTION_SIZE] = {};
  i2cstepper_v3_encode_motion(motionBytes, &motion);
  debug_i2c_emu_write(2, I2CSTEPPER_V3_REG_MOTION, motionBytes, sizeof(motionBytes), 0, ok);
  check(command(2, I2CSTEPPER_V3_CMD_START_FINITE, 0), "finite pump start");
  check(command(2, I2CSTEPPER_V3_CMD_START_FINITE, 20000, false) && status(2, 20000).remainingSteps == 3000,
        "repeated frame with the same number must not restart the dose");
  s = status(2, 50000);
  check(s.status == 0 && s.remainingSteps == 0 && s.stopReason == I2CSTEPPER_V3_STOP_COMPLETE,
        "dose must complete by itself");
  check(!command(2, I2CSTEPPER_V3_CMD_START_CONTINUOUS, 50000) &&
        status(2, 50000).error == I2CSTEPPER_V3_ERR_UNSUPPORTED_MODE,
        "continuous start in FILLING mode must be rejected like on the Nano");
  motion.speedStepsPerSec = 0;
  i2cstepper_v3_encode_motion(motionBytes, &motion);
  debug_i2c_emu_write(2, I2CSTEPPER_V3_REG_MOTION, motionBytes, sizeof(motionBytes), 0, ok);
  check(!command(2, I2CSTEPPER_V3_CMD_START_FINITE, 50000), "zero speed must be rejected");

  // Реле и калибровка: 100 мл/ч * 16000 / 3600 = 444 шаг/с, за 100 с = 44400 шагов = 444 шаг/мл.
  pump = read_config(2);
  pump.mode = I2CSTEPPER_V3_MODE_PUMP; pump.relayMask = 0x05;
  write_config(pump);
  check(command(2, I2CSTEPPER_V3_CMD_RELAY, 50000) && read_config(2).relayMask == 0x05 &&
        read_config(2).mode == I2CSTEPPER_V3_MODE_FILLING, "RELAY must apply only the relay mask");
  check(command(2, I2CSTEPPER_V3_CMD_APPLY, 50000), "back to PUMP mode");
  check(command(2, I2CSTEPPER_V3_CMD_CALIBRATE_START, 100000) &&
        (status(2, 100000).status & I2CSTEPPER_V3_STATUS_CALIBRATION), "calibration start");
  check(command(2, I2CSTEPPER_V3_CMD_CALIBRATE_FINISH, 200000) && read_config(2).stepsPerMl == 444 &&
        status(2, 200000).status == 0, "calibration must recalculate steps per ml");
  check(!command(1, I2CSTEPPER_V3_CMD_CALIBRATE_START, 200000), "mixer has no calibration");

  pump = read_config(2);
  pump.stepsPerMl = 0;
  write_config(pump);
  check(!command(2, I2CSTEPPER_V3_CMD_APPLY, 200000) && read_config(2).stepsPerMl == 444,
        "invalid config must be rejected and must not replace the active one");
  // Обе скорости передаются без повторного старта. 10 с на каждой из трёх скоростей.
  pumpDevice.address = 2;
  pumpDevice.present = true;
  pumpDevice.config = read_config(2);
  pumpDevice.config.stepsPerMl = 3600;
  pumpDevice.config.mode = I2CSTEPPER_V3_MODE_FILLING;
  nowMs = 210000;
  check(execute_pending_i2c_calibration({2,false,0,1000,1000}) == OPERATION_ERROR_NONE &&
        leased && I2CPumpCalibrating && !locked, "start addressed calibration");
  nowMs += 10000;
  check(execute_pending_i2c_calibration({4,false,1,0,0}) == OPERATION_ERROR_RUNTIME_BUSY, "reject another address");
  check(execute_pending_i2c_calibration({2,false,1,0,0}) == OPERATION_ERROR_NONE &&
        status(2,nowMs).currentSpeedStepsPerSec == 1100 && I2CPumpCmdSpeed == 1100, "increase on Nano");
  nowMs += 10000;
  check(execute_pending_i2c_calibration({2,false,-1,0,0}) == OPERATION_ERROR_NONE &&
        I2CPumpCmdSpeed == 990, "decrease from confirmed speed");
  nowMs += 10000;
  check(execute_pending_i2c_calibration({2,true,0,0,0}) == OPERATION_ERROR_NONE &&
        pumpDevice.config.stepsPerMl == 309 && !I2CPumpCalibrating && !leased && !locked,
        "finish must use the total 30900 steps and refresh changed stepsPerMl");
  check(execute_pending_i2c_calibration({2,false,1,0,0}) == OPERATION_ERROR_RUNTIME_BUSY &&
        !status(2,nowMs).status, "late adjustment must not restart pump");
  if (failures) return 1;
  std::cout << "I2CStepper debug emulator checks passed\n";
  return 0;
}
'''


def main() -> int:
  # Эмулятор бесполезен, если обмен по шине его не спрашивает, и вреден вне отладочной сборки.
  for hook in ("debug_i2c_emu_read(address, reg, data, len, millis(), emulated)",
               "debug_i2c_emu_write(address, reg, payload, payloadSize, millis(), emulated)"):
    before = TRANSPORT.split(hook)[0]
    if TRANSPORT.count(hook) != 1 or before.rfind("#ifdef __SAMOVAR_DEBUG") < before.rfind("#endif"):
      print(f"FAIL: transport hook is missing or not under __SAMOVAR_DEBUG: {hook}")
      return 1
  with tempfile.TemporaryDirectory(prefix="samovar-i2c-emu-") as temp:
    cpp = Path(temp) / "test.cpp"
    binary = Path(temp) / "test"
    source = (ROOT / 'Samovar.ino').read_text()
    executor = 'static OperationError execute_pending_i2c_calibration'
    cpp.write_text(HARNESS.replace('@SPEED@', extract_function_body(source, 'static uint16_t calibration_adjusted_speed'))
                   .replace('@EXEC@', extract_function_body(source[source.rindex(executor):], executor)), encoding="utf-8")
    result = subprocess.run(
        ["g++", "-std=c++11", "-Wall", "-Wextra", "-Werror", "-I", str(PROTOCOL), "-I", str(ROOT),
         str(cpp), "-o", str(binary)], capture_output=True, text=True, check=False)
    if result.returncode:
      print(result.stderr, end="")
      return 2
    return subprocess.run([str(binary)], check=False).returncode


if __name__ == "__main__":
  sys.exit(main())
