#!/usr/bin/env python3
"""Проверяем открытие журнала под блокировкой и отправку после её снятия.
Выполняем настоящие обработчики, в том числе при отказе открыть файл.
"""
import sys
import subprocess
import tempfile
from pathlib import Path

from smoke_helpers import extract_braced_block_after, extract_function_body

ROOT = Path(__file__).resolve().parents[1]
errors: list[str] = []

SIGNATURE = "void get_data_log(AsyncWebServerRequest *request, String fn) {"

source = (ROOT / "WebServer.ino").read_text(encoding="utf-8")
try:
    body = extract_function_body(source, SIGNATURE)
except ValueError as exc:
    errors.append(f"WebServer.ino: {exc}")
    body = ""

try:
    static_body = extract_function_body(source, "static void send_cached_static_file(")
except ValueError as exc:
    errors.append(f"WebServer.ino: {exc}")
    static_body = ""

editor_source = (ROOT / "SPIFFSEditor.h").read_text(encoding="utf-8")
try:
    editor_body, _ = extract_braced_block_after(editor_source, "request->send(304);")
except ValueError as exc:
    errors.append(f"SPIFFSEditor.h: {exc}")
    editor_body = ""

harness = r'''
#include <cassert>
#include <string>
using String = std::string;
#define F(x) x
const String emptyString;
static bool locked, lockBusy, flushBusy, missing, openFailed, logRequest;
static int flushCalls, lockCalls, existsCalls, openCalls;
static String expectedPath;
static const int LOG_FLUSH_READY = 0;
int schedule_log_flush_if_needed() { ++flushCalls; return flushBusy ? 1 : 0; }
bool log_file_lock(int timeout) {
  assert(timeout == 0 && !locked);
  ++lockCalls;
  return locked = !lockBusy;
}
void log_file_unlock(bool acquired) {
  assert(acquired && locked);
  locked = false;
}
struct Files {
  bool exists(const String& path) {
    assert(locked == logRequest && path == expectedPath);
    ++existsCalls;
    return !missing;
  }
} SPIFFS;
struct AsyncWebServerResponse {
  String cache, encoding;
  void addHeader(const String& key, const String& value) {
    if (key == "Cache-Control") cache = value;
    if (key == "Content-Encoding") encoding = value;
  }
};
struct AsyncWebServerRequest {
  int status = 0;
  bool gzip = false;
  String message;
  AsyncWebServerResponse response;
  struct Encoding {
    bool gzip;
    int indexOf(String value) { return gzip && value == "gzip" ? 0 : -1; }
  };
  Encoding header(String name) { assert(name == "Accept-Encoding"); return {gzip}; }
  void send(int code, String mime, String text) {
    assert(!locked && !status && mime == "text/plain");
    status = code;
    message = text;
  }
  void send(AsyncWebServerResponse* result) {
    assert(!locked && !status && result == &response && !openFailed);
    status = 200;
  }
  AsyncWebServerResponse* beginResponse(Files&, String path, String mime,
                                        bool download = false, void* = nullptr) {
    assert(locked == logRequest && download == logRequest && path == expectedPath);
    if (path.find("/edit.") == 0) assert(mime == "text/html");
    if (logRequest) assert(existsCalls == 1);
    ++openCalls;
    return openFailed ? nullptr : &response;
  }
};
void get_data_log(AsyncWebServerRequest *request, String fn) {
@BODY@
}
void send_cached_static_file(AsyncWebServerRequest *request, const char* path, const char* cacheControl) {
@STATIC@
}
void editor(AsyncWebServerRequest *request) {
@EDITOR@
}
int main() {
  logRequest = true;
  for (String name : {"data.csv", "data_old.csv"}) {
    expectedPath = "/" + name;
    for (int failure : {0, 1, 2, 3, 4}) {
      flushBusy = failure == 1;
      lockBusy = failure == 2;
      missing = failure == 3;
      openFailed = failure == 4;
      flushCalls = lockCalls = existsCalls = openCalls = 0;
      AsyncWebServerRequest request;
      get_data_log(&request, name);
      bool waiting = flushBusy && name == "data.csv";
      assert(!locked && flushCalls == (name == "data.csv") && lockCalls == !waiting);
      if (waiting || lockBusy) {
        assert(!existsCalls && !openCalls && request.status == 503 && request.message == "BUSY");
      } else if (missing || openFailed) {
        assert(existsCalls == 1 && openCalls == !missing && request.status == (missing ? 400 : 404));
        assert(request.message == "Log file not found: " + name);
      } else {
        assert(openCalls == 1 && request.status == 200);
      }
    }
  }
  logRequest = false;
  for (int failure : {0, 1, 2}) {
    missing = failure == 1;
    openFailed = failure == 2;
    openCalls = 0;
    expectedPath = "/style.css";
    AsyncWebServerRequest request;
    send_cached_static_file(&request, expectedPath.c_str(), "max-age=123");
    assert(openCalls == !missing);
    if (failure) assert(request.status == 404 && request.message == "Missing /style.css");
    else assert(request.status == 200 && request.response.cache == "max-age=123");
  }
  missing = false;
  for (bool gzip : {false, true}) {
    expectedPath = gzip ? "/edit.htm.gz" : "/edit.htm";
    for (bool fail : {false, true}) {
      openFailed = fail;
      openCalls = 0;
      AsyncWebServerRequest request;
      request.gzip = gzip;
      editor(&request);
      assert(openCalls == 1);
      if (fail) assert(request.status == 404 && request.message == "Not Found");
      else {
        assert(request.status == 200 && request.response.cache == "max-age=5000");
        assert(request.response.encoding == (gzip ? "gzip" : ""));
      }
    }
  }
}
'''

def run_behavior(test_body):
    with tempfile.TemporaryDirectory() as directory:
        cpp = Path(directory) / "test.cpp"
        exe = Path(directory) / "test"
        source = (harness.replace("@BODY@", test_body)
                  .replace("@STATIC@", static_body)
                  .replace("@EDITOR@", editor_body))
        cpp.write_text(source, encoding="utf-8")
        compiled = subprocess.run(["g++", "-std=c++17", str(cpp), "-o", str(exe)], capture_output=True, text=True)
        if compiled.returncode:
            return compiled.returncode, compiled.stderr
        result = subprocess.run([str(exe)], cwd=directory, capture_output=True, text=True)
        return result.returncode, result.stderr

if not errors:
    code, output = run_behavior(body)
    if code:
        errors.append("file response behavioral test failed: " + output)
    for old, new in [
        ('fn == "data.csv" && ', ''),
        ('log_file_lock(0)', 'log_file_lock(50)'),
    ]:
        if body.count(old) != 1:
            errors.append("mutation token missing or repeated: " + old)
            continue
        code, output = run_behavior(body.replace(old, new, 1))
        if code == 0 or "Assertion" not in output:
            errors.append("mutation did not fail on assertion: " + old + " " + output)

if errors:
    print("log download lock smoke failed:")
    for error in errors:
        print(f" - {error}")
    sys.exit(1)

print("log download lock smoke passed")
