#!/usr/bin/env python3
"""Проверка допустимого необязательного mode в веб-команде."""
import subprocess
import tempfile
from pathlib import Path
from smoke_helpers import extract_braced_block_after

web = (Path(__file__).resolve().parents[1] / 'WebServer.ino').read_text()
body, _ = extract_braced_block_after(web[web.index('void web_command('):], 'if (modeParam) {')
source = r'''
#include <cassert>
#include <string>
using String = std::string;
struct Param { String text; String value() const { return text; } };
int status = 200;
void send_web_command_response(void*, int code, const char*) { status = code; }
int check(const char *text) {
  status = 200; Param param = {text ? text : ""}; Param* modeParam = text ? &param : nullptr; void* request = nullptr;
  if (modeParam) { @BODY@ }
  return status;
}
int main() {
  assert(check(nullptr) == 200);
  assert(check("0") == 200); assert(check("7") == 200);
  assert(check("") == 400); assert(check("8") == 400); assert(check("-1") == 400);
  assert(check("00") == 400); assert(check("1x") == 400);
}
'''.replace('@BODY@', body.replace('return;', 'return status;'))
with tempfile.TemporaryDirectory() as d:
    cpp, exe = Path(d) / 'test.cpp', Path(d) / 'test'
    def run(text):
        cpp.write_text(text)
        subprocess.run(['g++', '-std=c++11', '-Wall', '-Wextra', '-Werror', str(cpp), '-o', str(exe)], check=True)
        return subprocess.run([str(exe)], capture_output=True, text=True)
    assert run(source).returncode == 0
    for token in ["modeText.length() != 1 || ", " || modeText[0] > '7'"]:
        assert token in source
        result = run(source.replace(token, '', 1))
        assert result.returncode != 0 and 'Assertion' in result.stderr, result.stderr
print('mode parameter validation and mutations: OK')
