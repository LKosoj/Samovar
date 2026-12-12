#!/usr/bin/env python3
"""Проверяет загрузку исключений при каждом запросе списка файлов."""
from pathlib import Path
import subprocess
import tempfile
from smoke_helpers import extract_function_body, extract_braced_block_after

source = (Path(__file__).resolve().parents[1] / 'SPIFFSEditor.h').read_text()
functions = '\n'.join(signature + ' {' + extract_function_body(source, signature) + '}' for signature in (
    'static bool matchWild(const char *pattern, const char *testee)',
    'static bool addExclude(const char *item)',
    'static void loadExcludeList(fs::FS &_fs, const char *filename)',
    'static bool isExcluded(const char *filename)',
))
start = source.index('if (request->hasParam("list")) {', source.index('void SPIFFSEditor::handleRequest'))
end = source.index('    else if (request->hasParam("edit")', start)
listing = source[start:end].split('{', 1)[1].rsplit('}', 1)[0]
harness = r'''
#include <cstring>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <vector>
#include <memory>
#include <iostream>
using std::size_t;
class String {
 public:
  std::string s;
  String() {} String(const char* x):s(x) {} String(size_t x):s(std::to_string(x)) {}
  String& operator+=(const char* x) { s+=x; return *this; }
  String& operator+=(char x) { s+=x; return *this; }
  String& operator+=(const String& x) { s+=x.s; return *this; }
  bool operator!=(const char* x) const { return s!=x; }
};
namespace fs {
struct FS;
struct File {
  FS* fs = nullptr; int kind = 0; size_t pos = 0; int index = -1;
  explicit operator bool() const { return kind != 0; }
  bool isDirectory() const { return kind == 2; }
  size_t size() const;
  bool available() const;
  int read();
  void close() {}
  File openNextFile();
  const char* name() const;
};
struct FS {
  int opens = 0; bool exists = false; std::string text; std::vector<std::string> files;
  File open(const char* name, const char* = "r") { ++opens; if (!exists) return {}; return {this, 1}; }
  File open(const String&) { return {this, 2}; }
};
size_t File::size() const { return kind == 1 ? fs->text.size() : 1; }
bool File::available() const { return pos < fs->text.size(); }
int File::read() { return available() ? (unsigned char)fs->text[pos++] : -1; }
File File::openNextFile() { ++index; return index < (int)fs->files.size() ? File{fs, 3, 0, index} : File{}; }
const char* File::name() const { return fs->files[index].c_str(); }
}
using File = fs::File;
#define ESP32
#define SPIFFS_MAXLENGTH_FILEPATH 32
const char* excludeListFile = "/.exclude.files";
struct ExcludeListS { char* item; ExcludeListS* next; };
using ExcludeList = ExcludeListS;
static ExcludeList* excludes = nullptr;
@FUNCTIONS@
String spiffsEditorJsonEscape(const String& x) { return x; }
struct Param { String value() { return "/"; } };
struct Request { Param param; std::string output; Param* getParam(const char*) { return &param; }
 void send(int, const char*, const String& x) { output=x.s; } };
void list(fs::FS& _fs, Request* request) { @LISTING@ }
void check(bool value, const char* message) { if (!value) { std::cerr << "FAIL: " << message << '\n'; std::exit(1); } }
int main() {
 fs::FS fs; fs.files = {"a.txt", "b.log", "c.txt"}; Request request;
 list(fs, &request);
 check(fs.opens == 1, "missing file must be opened once per listing");
 check(request.output.find("a.txt") != std::string::npos && request.output.find("b.log") != std::string::npos, "missing file must show entries");
 fs.exists = true; fs.text = "*.txt\n";
 list(fs, &request);
 check(fs.opens == 2, "new exclude file must be discovered on next listing");
 check(request.output.find("a.txt") == std::string::npos && request.output.find("c.txt") == std::string::npos && request.output.find("b.log") != std::string::npos, "exclude wildcard must filter matching entries");
 fs.text = "*.log\n";
 list(fs, &request);
 check(fs.opens == 2 && request.output.find("a.txt") == std::string::npos && request.output.find("b.log") != std::string::npos, "loaded exclusions must retain existing cache behavior");
}
'''.replace('@FUNCTIONS@', functions).replace('@LISTING@', listing)

def run(text, expected=None):
    with tempfile.TemporaryDirectory() as d:
        p = Path(d)
        (p/'test.cpp').write_text(text)
        build = subprocess.run(['g++', '-std=c++17', str(p/'test.cpp'), '-o', str(p/'test')], capture_output=True, text=True)
        if build.returncode: raise RuntimeError(build.stderr)
        result = subprocess.run([str(p/'test')], capture_output=True, text=True)
        if expected is None and result.returncode: raise RuntimeError(result.stderr)
        if expected is not None and (result.returncode == 0 or 'FAIL: ' + expected not in result.stderr): raise RuntimeError('mutation missed: ' + result.stderr)

run(harness)
run(harness.replace('if (excludes == NULL) {\n        loadExcludeList(_fs, excludeListFile);\n      }', '').replace('if (isExcluded(entry.name()))', 'if ((loadExcludeList(_fs, excludeListFile), isExcluded(entry.name())))'), 'missing file must be opened once per listing')
run(harness.replace('if (excludes == NULL) {\n        loadExcludeList(_fs, excludeListFile);\n      }', 'static bool loaded = false; if (!loaded) { loaded = true; loadExcludeList(_fs, excludeListFile); }'), 'new exclude file must be discovered on next listing')
print('SPIFFS editor excludes smoke passed')
