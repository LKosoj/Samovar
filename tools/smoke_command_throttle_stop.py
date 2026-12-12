#!/usr/bin/env python3
"""Повторный стоп допускается и обновляет последнюю принятую команду."""
import subprocess
import tempfile
from pathlib import Path

src = (Path(__file__).resolve().parents[1] / 'WebServer.ino').read_text()
a = src.index('  bool bypassThrottle =', src.index('void web_command('))
b = src.index('\n\n  if (action == "start")', a)
body = src[a:b].replace('return;', 'return false;')
source = r'''
#include <cassert>
#include <string>
using String = std::string;
unsigned long now = 100;
unsigned long millis() { return now; }
unsigned long last_command_time = 0;
String last_command_key;
void send_web_command_response(void*, int, const char*) {}
bool accept(String action, String commandKey, bool explicitStop) {
  void* request = nullptr;
  (void)explicitStop;
  @BODY@
  markAccepted();
  return true;
}
int main() {
  assert(accept("power", "power=1", false));
  assert(!accept("power", "power=1", false));
  assert(accept("power", "power=0", true));
  assert(accept("power", "power=0", true));
  assert(accept("power", "power=1", false));
  assert(!accept("power", "power=1", false));
  now += 1500;
  assert(accept("power", "power=1", false));
}
'''.replace('@BODY@', body)
with tempfile.TemporaryDirectory() as d:
    cpp, exe = Path(d) / 'test.cpp', Path(d) / 'test'
    def run(text):
        cpp.write_text(text)
        subprocess.run(['g++', '-std=c++11', '-Wall', '-Wextra', '-Werror', str(cpp), '-o', str(exe)], check=True)
        return subprocess.run([str(exe)], capture_output=True, text=True)
    assert run(source).returncode == 0
    for token in ['!explicitStop && ', '!bypassThrottle && commandKey.length() > 0']:
        assert token in source
        replacement = '' if token.startswith('!explicitStop') else '!bypassThrottle && !explicitStop && commandKey.length() > 0'
        result = run(source.replace(token, replacement, 1))
        assert result.returncode != 0 and 'Assertion' in result.stderr, result.stderr
print('stop throttle and mutations: OK')
