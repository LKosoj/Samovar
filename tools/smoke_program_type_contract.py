#!/usr/bin/env python3
import re
import subprocess
import sys
import tempfile
from pathlib import Path

from smoke_helpers import extract_function_body

ROOT = Path(__file__).resolve().parents[1]
errors: list[str] = []


def read_text(name: str) -> str:
    path = ROOT / name
    if not path.exists():
        errors.append(f"{name} not found")
        return ""
    return path.read_text(encoding="utf-8", errors="ignore")


def forbid_direct_current_wtype(name: str, body: str) -> None:
    forbidden = "program[ProgramNum].WType"
    if forbidden in body:
        errors.append(f"{name} reads {forbidden} directly")


samovar_h = read_text("Samovar.h")
runtime_helpers = read_text("runtime_helpers.h")

if samovar_h and not re.search(
        r"^\s*#define\s+PROGRAM_MAX\s+30\s*(?://.*)?$", samovar_h, re.MULTILINE):
    errors.append("Samovar.h must define PROGRAM_MAX as fixed value 30")

if runtime_helpers:
    try:
        by_index = extract_function_body(runtime_helpers, "inline ProgramType program_type_at")
        current = extract_function_body(runtime_helpers, "inline ProgramType current_program_type")
    except ValueError as exc:
        errors.append(str(exc))
    else:
        harness = r'''
#include <cassert>
#include <cstdint>
#include <string>
#include <type_traits>
struct String : std::string {
  String() = default;
  String(char ch) : std::string(1, ch) {}
};
#define PROGRAM_MAX 30
#include "program_types.h"
static_assert(std::is_same<ProgramType, char>::value, "program type must fit one character");
static_assert(PROGRAM_TYPE_NONE == '\0', "empty type must be NUL");
uint8_t ProgramNum;
struct Row { ProgramType WType; };
struct Program {
  Row operator[](unsigned index) const {
    assert(index < PROGRAM_MAX && "read past program end");
    return {static_cast<char>('A' + index)};
  }
} program;
ProgramType program_type_at(uint8_t index) {
@INDEX@
}
ProgramType current_program_type() {
@CURRENT@
}
int main() {
  for (int i = 0; i <= UINT8_MAX; ++i) {
    const char expected = i < PROGRAM_MAX ? 'A' + i : PROGRAM_TYPE_NONE;
    ProgramNum = UINT8_MAX - i;
    assert(program_type_at(i) == expected);
    ProgramNum = i;
    assert(current_program_type() == expected);
  }
}
'''.replace("@INDEX@", by_index).replace("@CURRENT@", current)
        with tempfile.TemporaryDirectory() as directory:
            binary = Path(directory) / "program_type"
            subprocess.run(["g++", "-std=c++17", "-I", ROOT, "-x", "c++", "-", "-o", binary],
                           input=harness, text=True, check=True)
            subprocess.run([binary], check=True, cwd=directory)

checks = [
    ("Samovar.ino", "void triggerSysTicker"),
    ("Samovar.ino", "static RuntimeAjaxSnapshotResult captureAjaxTelemetrySnapshot"),
    ("logic.h", "void withdrawal"),
    ("logic.h", "String get_nbk_status_text"),
    ("logic.h", "String get_beer_status_text"),
    ("logic.h", "void set_body_temp"),
    ("alarm.h", "void check_alarm"),
    ("impurity_detector.h", "bool is_first_body_program_after_heads"),
    ("impurity_detector.h", "void process_impurity_detector"),
    ("beer.h", "void beer_stage_tick"),
    ("nbk.h", "ActuatorCommandResult SetSpeed"),
    ("nbk.h", "bool check_nbk_critical_alarms"),
]

for file_name, signature in checks:
    text = read_text(file_name)
    if not text:
        continue
    try:
        body = extract_function_body(text, signature)
    except ValueError as exc:
        errors.append(str(exc))
        continue
    forbid_direct_current_wtype(f"{file_name}:{signature}", body)

snapshot_requirements = {
    "Samovar.ino:void triggerSysTicker": ["current_program_type()"],
    "Samovar.ino:static RuntimeAjaxSnapshotResult captureAjaxTelemetrySnapshot": [
        "current_program_type()"
    ],
    "logic.h:void withdrawal": ["program_type_at(currentProgram)"],
    "logic.h:String get_nbk_status_text": ["current_program_type()"],
    "logic.h:String get_beer_status_text": ["current_program_type()"],
    "logic.h:void set_body_temp": ["current_program_type()"],
    "alarm.h:void check_alarm": ["current_program_type()"],
    "impurity_detector.h:bool is_first_body_program_after_heads": ["program_type_at(static_cast<uint8_t>(i))"],
    "impurity_detector.h:void process_impurity_detector": [
        "const uint8_t currentProgram = ProgramNum;",
        "const ProgramType currentType = program_type_at(currentProgram);",
    ],
    "beer.h:void beer_stage_tick": ["current_program_type()"],
    "nbk.h:ActuatorCommandResult SetSpeed": ["current_program_type()"],
    "nbk.h:bool check_nbk_critical_alarms": ["current_program_type()"],
}

for key, tokens in snapshot_requirements.items():
    file_name, signature = key.split(":", 1)
    text = read_text(file_name)
    if not text:
        continue
    try:
        body = extract_function_body(text, signature)
    except ValueError:
        continue
    for token in tokens:
        if token not in body:
            errors.append(f"{key} missing ProgramType snapshot/helper token: {token}")

withdrawal_body = ""
logic_text = read_text("logic.h")
if logic_text:
    try:
        withdrawal_body = extract_function_body(logic_text, "void withdrawal")
    except ValueError as exc:
        errors.append(str(exc))

if withdrawal_body:
    if "ProgramLen - 3" in withdrawal_body:
        errors.append("logic.h:void withdrawal must not subtract from ProgramLen in unsigned bounds checks")
    if "bool hasTwoNextPrograms = currentProgram + 2 < ProgramLen;" not in withdrawal_body:
        errors.append("logic.h:void withdrawal missing explicit two-next-program bounds snapshot")
    if "program[ProgramNum].Speed = actualRate;" in withdrawal_body:
        errors.append("logic.h:void withdrawal writes Speed through live ProgramNum instead of currentProgram snapshot")
    if "program[currentProgram].Speed = actualRate;" in withdrawal_body:
        errors.append("logic.h:void withdrawal must not ratchet program[].Speed on resume (use CurrentBaseSpeedRate)")
    # withdrawal() no longer assigns CurrentBaseSpeedRate itself - it resumes at
    # CurrrentStepperSpeed via set_pump_speed(..., true), and set_pump_speed()
    # (updateBase param, default true) is the one that writes CurrentBaseSpeedRate.
    # Check the real call site, not a comment mentioning the variable name.
    base_speed_call = re.search(
        r"set_pump_speed\(\s*CurrrentStepperSpeed\s*,\s*true\s*(?:,\s*(true|false)\s*(?:,\s*uiWithdrawalControlSource\s*)?)?\)",
        withdrawal_body,
    )
    if not base_speed_call:
        errors.append(
            "logic.h:void withdrawal missing set_pump_speed(CurrrentStepperSpeed, true) call "
            "that refreshes CurrentBaseSpeedRate on resume"
        )
    elif base_speed_call.group(1) == "false":
        errors.append(
            "logic.h:void withdrawal calls set_pump_speed with updateBase=false - "
            "CurrentBaseSpeedRate is no longer refreshed on resume"
        )

detector_text = read_text("impurity_detector.h")
if detector_text:
    try:
        detector_body = extract_function_body(detector_text, "void process_impurity_detector")
        if "program[ProgramNum].Speed" in detector_body:
            errors.append("impurity_detector.h:void process_impurity_detector reads Speed through live ProgramNum")
        if "program[currentProgram].Speed" in detector_body:
            errors.append("impurity_detector.h:void process_impurity_detector must read CurrentBaseSpeedRate, not program[].Speed")
        if "CurrentBaseSpeedRate" not in detector_body:
            errors.append("impurity_detector.h:void process_impurity_detector missing CurrentBaseSpeedRate usage")
        if "is_first_body_program_after_heads(currentProgram, currentType)" not in detector_body:
            errors.append("impurity_detector.h:void process_impurity_detector does not pass ProgramType snapshot to first-body helper")
    except ValueError as exc:
        errors.append(str(exc))

if errors:
    print("Program type contract smoke check failed:")
    for err in errors:
        print(f" - {err}")
    sys.exit(1)

print("Program type contract smoke check passed")
