"""V12 — совместимость и проверка режима до выбора команды."""
from pathlib import Path
import subprocess
import tempfile

from smoke_helpers import extract_function_body

root = Path(__file__).resolve().parents[1]
handler = extract_function_body((root / "Blynk.ino").read_text(), "BLYNK_WRITE(V12)")
source = r'''
#include "numeric_parse.h"
#include <cassert>
#define TR(k, s) s
#define WARNING_MSG 1
using SAMOVAR_MODE = int;
using SamovarCommands = int;
int Samovar_Mode, queued, rejected;
bool PowerOn = true, switching = false;
bool mode_switch_in_progress() { return switching; }
struct Param { const char *s; const char *asStr() { return s; } };
int mode_start_command(int mode) { return 100 + mode; }
bool queue_samovar_command(int command) { queued = command; return true; }
void report_blynk_numeric_error(int pin, NumericParseResult r) { assert(!r.ok()); rejected = pin; }
void report_blynk_refusal(int pin, const char*) { rejected = pin; }
void SendMsg(const char*, int) { assert(false); }
void handle(Param param) {
''' + handler + r'''
}
void check(int mode, const char *value, int command, int refusal) {
  Samovar_Mode = mode;
  queued = rejected = 0;
  handle({value});
  assert(queued == command && "V12 dispatched for wrong mode or failed to start");
  assert(rejected == refusal && "V12 missing or unexpected refusal");
}
int main() {
  check(0,"1",100,0); check(7,"1",107,0); check(4,"0",0,0);
  check(0,"1:0",100,0); check(7,"1:7",107,0);
  check(7,"1:0",0,12); check(0,"1:7",0,12);
  check(1,"1:1x",0,12); check(1,"1:",0,12); check(1,"0:1",0,12);
  check(1,"1:8",0,12); check(1,"11",0,12);
  switching = true; check(1,"1:1",0,0);
  switching = false; PowerOn = false; check(3,"1:3",0,0);
}
'''
with tempfile.TemporaryDirectory() as tmp:
    binary = Path(tmp) / "expected"
    subprocess.run(["g++", "-std=c++17", "-I", str(root), "-x", "c++", "-", "-o", str(binary)],
                   input=source, text=True, check=True)
    subprocess.run([binary], cwd=tmp, check=True)
print("V12 expected mode passed")
