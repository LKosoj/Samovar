#!/usr/bin/env python3
"""Проверка ручного перехода БК во время ожидания рабочей мощности."""
import re
import subprocess
import tempfile
from pathlib import Path

source = (Path(__file__).resolve().parents[1] / 'Samovar.ino').read_text()
match = re.search(r'case SAMOVAR_BK_NEXT:\s*(.*?)\s*break;', source, re.S)
if not match:
    raise SystemExit('FAIL: обработчик команды БК не найден')
body = match.group(1)

def check(code):
    harness = '''#include <cstdint>
#include <iostream>
uint8_t ProgramNum = 0;
uint8_t ProgramLen = 10;
bool PowerOn = true;
const int SAMOVAR_BK_MODE = 3;
int Samovar_Mode = SAMOVAR_BK_MODE;
bool bk_work_power_pending = false;
int changes = 0;
void run_bk_program(uint8_t n) { ProgramNum = n; ++changes; }
void command() { BODY }
int main() {
  for (int n : {0, 3}) {
    ProgramNum = n; changes = 0; bk_work_power_pending = true;
    command(); command();
    if (changes != 0 || ProgramNum != n) { std::cerr << "FAIL: ручная команда меняет ёмкость во время ожидания мощности\\n"; return 1; }
    bk_work_power_pending = false; PowerOn = false; command();
    if (changes != 0 || ProgramNum != n) { std::cerr << "FAIL: переход после остановки изменил ёмкость\\n"; return 1; }
    PowerOn = true; command();
    if (changes != 1 || ProgramNum != n + 1) { std::cerr << "FAIL: после ожидания переход должен выполняться\\n"; return 1; }
  }
}
'''.replace('BODY', code)
    with tempfile.TemporaryDirectory() as temp:
        src = Path(temp) / 'test.cpp'
        binary = Path(temp) / 'test'
        src.write_text(harness)
        subprocess.run(['g++', '-std=c++11', '-Wall', '-Wextra', '-Werror', str(src), '-o', str(binary)], check=True)
        return subprocess.run([str(binary)]).returncode

if check(body):
    raise SystemExit(1)
mutant = body.replace(' && !bk_work_power_pending', '', 1)
if mutant == body or check(mutant) == 0:
    raise SystemExit('FAIL: тест не обнаружил отсутствие блокировки')
print('BK manual pending checks passed')
