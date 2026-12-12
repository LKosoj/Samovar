#!/usr/bin/env python3
"""Команды NEXT из очереди не выполняются после остановки процесса."""
import re
import subprocess
import tempfile
from pathlib import Path

src = (Path(__file__).resolve().parents[1] / 'Samovar.ino').read_text()
names = ['BEER', 'CHEESE', 'DIST', 'BK', 'NBK']
cases = {}
for name in names:
    found = re.search(r'case SAMOVAR_' + name + r'_NEXT:\s*(.*?)\s*break;', src, re.S)
    if not found:
        raise SystemExit('missing case ' + name)
    cases[name] = found.group(1)

harness = r'''
#include <cassert>
#include <deque>
enum Mode { SAMOVAR_BEER_MODE, SAMOVAR_CHEESE_MODE, SAMOVAR_DISTILLATION_MODE, SAMOVAR_BK_MODE, SAMOVAR_NBK_MODE };
enum Cmd { OFF, BEER, CHEESE, DIST, BK, NBK };
int ProgramNum = 1, ProgramLen = 4, calls = 0;
Mode Samovar_Mode = SAMOVAR_BEER_MODE;
bool PowerOn = true, beerFinishPending = false, cheeseFinishPending = false, bk_work_power_pending = false;
void run_beer_program(int) { ++calls; }
void run_cheese_program(int) { ++calls; }
void run_dist_program(int) { ++calls; }
void run_bk_program(int) { ++calls; }
void run_nbk_program(int, bool) { ++calls; }
void execute(std::deque<Cmd>& queue) {
  while (!queue.empty()) {
    Cmd command = queue.front(); queue.pop_front();
    switch (command) {
      case OFF: PowerOn = false; break;
      case BEER: @BEER@ break;
      case CHEESE: @CHEESE@ break;
      case DIST: @DIST@ break;
      case BK: @BK@ break;
      case NBK: @NBK@ break;
    }
  }
}
int main() {
  Cmd commands[] = {BEER, CHEESE, DIST, BK, NBK};
  Mode modes[] = {SAMOVAR_BEER_MODE, SAMOVAR_CHEESE_MODE, SAMOVAR_DISTILLATION_MODE, SAMOVAR_BK_MODE, SAMOVAR_NBK_MODE};
  for (int i = 0; i < 5; ++i) {
    Samovar_Mode = modes[i]; PowerOn = true; calls = 0;
    std::deque<Cmd> stopped = {OFF, commands[i]}; execute(stopped); assert(calls == 0);
    PowerOn = true; std::deque<Cmd> active = {commands[i]}; execute(active); assert(calls == 1);
  }
  calls = 0; PowerOn = true; Samovar_Mode = SAMOVAR_BEER_MODE; beerFinishPending = true;
  std::deque<Cmd> beer = {BEER}; execute(beer); assert(calls == 0);
  beerFinishPending = false; Samovar_Mode = SAMOVAR_CHEESE_MODE; cheeseFinishPending = true;
  std::deque<Cmd> cheese = {CHEESE}; execute(cheese); assert(calls == 0);
}
'''
for name, body in cases.items():
    harness = harness.replace('@' + name + '@', body)
with tempfile.TemporaryDirectory() as d:
    cpp, exe = Path(d) / 'test.cpp', Path(d) / 'test'
    def run(text):
        cpp.write_text(text)
        subprocess.run(['g++', '-std=c++11', '-Wall', '-Wextra', '-Werror', str(cpp), '-o', str(exe)], check=True)
        return subprocess.run([str(exe)], capture_output=True, text=True)
    assert run(harness).returncode == 0
    for token in ['PowerOn && ', '!beerFinishPending && ', '!cheeseFinishPending && ']:
        assert token in harness
        result = run(harness.replace(token, '', 1))
        assert result.returncode != 0 and 'Assertion' in result.stderr, result.stderr
print('queued next commands and mutations: OK')
