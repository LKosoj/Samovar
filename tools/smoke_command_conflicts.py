#!/usr/bin/env python3
"""Проверяет взаимное исключение отложенных команд на реальных функциях очереди."""
import subprocess
import tempfile
from pathlib import Path
from smoke_helpers import extract_function_body

root = Path(__file__).resolve().parents[1]
web = (root / 'WebServer.ino').read_text()
runtime = (root / 'runtime_helpers.h').read_text()
flag = extract_function_body(web, 'static bool queue_pending_flag(volatile bool& flag, bool bypassBarrier, TickType_t timeout)')
nbk = extract_function_body(web, 'static bool queue_pending_nbk(const ControlNbkCommand& value, TickType_t timeout)')
value = extract_function_body(runtime, 'inline bool queue_pending_value(volatile bool& flag, volatile T& valueSlot, T value, TickType_t timeout = pdMS_TO_TICKS(50))')
source = r'''
#include <cassert>
using TickType_t = int;
#define pdMS_TO_TICKS(x) (x)
volatile bool pending_water_auto_flag = false, pending_water_temp_flag = false;
volatile bool pending_nbkopt_flag = false, pending_pnbk_flag = false;
struct ControlNbkCommand { int value; };
ControlNbkCommand pending_pnbk_value = {};
bool mode_switch_in_progress() { return false; }
struct PendingCommandLockGuard { explicit PendingCommandLockGuard(int = 0) {} operator bool() const { return true; } };
static bool queue_pending_flag(volatile bool& flag, bool bypassBarrier, TickType_t timeout) { @FLAG@ }
static bool queue_pending_nbk(const ControlNbkCommand& value, TickType_t timeout) { @NBK@ }
template <typename T> bool queue_pending_value(volatile bool& flag, volatile T& valueSlot, T value, TickType_t timeout = 0) { @VALUE@ }
int main() {
 volatile int water = 0;
 assert(queue_pending_value(pending_water_temp_flag, water, 10));
 assert(!queue_pending_flag(pending_water_auto_flag, false, 0));
 pending_water_temp_flag = false;
 assert(queue_pending_flag(pending_water_auto_flag, false, 0));
 assert(!queue_pending_value(pending_water_temp_flag, water, 20));
 pending_water_auto_flag = false;
 assert(queue_pending_value(pending_water_temp_flag, water, 20));
 assert(water == 20);
 assert(queue_pending_nbk({1}, 0));
 assert(!queue_pending_flag(pending_nbkopt_flag, false, 0));
 pending_pnbk_flag = false;
 assert(queue_pending_flag(pending_nbkopt_flag, false, 0));
 assert(!queue_pending_nbk({2}, 0));
 pending_nbkopt_flag = false;
 assert(queue_pending_nbk({2}, 0));
 assert(pending_pnbk_value.value == 2);
}
'''.replace('@FLAG@', flag).replace('@NBK@', nbk).replace('@VALUE@', value)
with tempfile.TemporaryDirectory() as d:
    cpp = Path(d) / 'test.cpp'
    cpp.write_text(source)
    exe = Path(d) / 'test'
    subprocess.run(['g++', '-std=c++17', '-Wall', '-Wextra', '-Werror', str(cpp), '-o', str(exe)], check=True)
    subprocess.run([str(exe)], check=True)
    for needle in (
        '(&flag == &pending_water_auto_flag && pending_water_temp_flag)',
        '(&flag == &pending_nbkopt_flag && pending_pnbk_flag)',
        'pending_pnbk_flag || pending_nbkopt_flag',
        '(&flag == &pending_water_temp_flag && pending_water_auto_flag)',
    ):
        assert needle in source, needle
        replacement = 'pending_pnbk_flag' if needle.startswith('pending_pnbk_flag ||') else 'false'
        cpp.write_text(source.replace(needle, replacement, 1))
        subprocess.run(['g++', '-std=c++17', '-Wall', '-Wextra', '-Werror', str(cpp), '-o', str(exe)], check=True)
        result = subprocess.run([str(exe)], capture_output=True, text=True)
        assert result.returncode != 0 and 'Assertion' in result.stderr, (needle, result.stderr)
print('command conflicts and mutations: OK')
