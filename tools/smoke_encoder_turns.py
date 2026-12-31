"""Повороты и обе кнопки при занятом меню с GyverEncoder и GyverButton из прошивки."""
from pathlib import Path
import subprocess
import tempfile
from smoke_helpers import extract_function_body, I18N_INCLUDE

ROOT = Path(__file__).resolve().parents[1]
LIB = ROOT / "libraries/GyverEncoder/src"
BUTTON = ROOT / "libraries/GyverButton/src"
source = (ROOT / "Samovar.ino").read_text()
assert "setup_encoder_interrupts();" in source, "Повороты между опросами меню теряются"
menu = (ROOT / "Menu.ino").read_text()
loop = source[source.index("// Обработка энкодера"):source.index("encoder_getvalue();") + len("encoder_getvalue();")]
code = source[source.index("static QueueHandle_t encoderQueue"):source.index("void setup() {")]
guard = menu[menu.index("struct LcdLockGuard"):menu.index("const char* get_power_text(){")]
scroll = menu[menu.index("// Все изменения LiquidMenu"):menu.index("void set_menu_screen(uint8_t param)")]
handler = menu[menu.index("static void menu_web_calibration_event("):]
screen = "void set_menu_screen(uint8_t param) {" + extract_function_body(menu, "void set_menu_screen(uint8_t param)") + "}"

arduino = r"""
#pragma once
#include <stdint.h>
using boolean = bool;
using byte = uint8_t;
#define BTN_PIN 3
enum {INPUT, INPUT_PULLUP, CHANGE, ENC_CLK=0, ENC_DT=1, ENC_SW=2};
inline int pins[] = {1,1,1,0};
inline unsigned now = 100;
inline unsigned millis() { return now; }
inline int digitalRead(int i) { return pins[i]; }
inline void pinMode(int,int) {}
"""

test = I18N_INCLUDE + r"""
#include <cassert>
#include <deque>
#include <string>
#define ESP32 1
#include <GyverEncoder.h>
#include <GyverButton.h>
GButton btn(BTN_PIN);
using BaseType_t = int;
using StaticTask_t = int;
using StackType_t = uint8_t;
constexpr int pdFALSE = 0, portMAX_DELAY=99999;
#define pdMS_TO_TICKS(ms) (ms)
#define portYIELD_FROM_ISR()
void (*worker)(void*);
void xTaskCreateStatic(void (*fn)(void*), const char*, int, void*, int, StackType_t*, StaticTask_t*) {
  worker = fn;
}
#define IRAM_ATTR
Encoder encoder(ENC_CLK, ENC_DT, ENC_SW, TYPE2);
void (*irq[4])();
void attachInterrupt(int pin, void (*fn)(), int mode) {
  assert(mode == CHANGE);
  irq[pin] = fn;
}
struct StaticQueue_t { std::deque<uint8_t> data; unsigned limit; };
using QueueHandle_t = StaticQueue_t*;
QueueHandle_t xQueueCreateStatic(unsigned n, int size, uint8_t*, QueueHandle_t q) {
  assert(size == 1);
  q->limit = n;
  return q;
}
void xQueueSendFromISR(QueueHandle_t q, uint8_t* value, void*) {
  if (q->data.size() < q->limit) q->data.push_back(*value);
}
template<class T> void xQueueSend(QueueHandle_t q, T* value, int) {
  uint8_t item = *value;
  xQueueSendFromISR(q, &item, nullptr);
}
void step(int wait);
template<class T> bool xQueueReceive(QueueHandle_t q, T* value, int wait) {
  if (wait && q->data.empty()) step(wait);
  if (q->data.empty()) return false;
  *value = q->data.front();
  q->data.pop_front();
  return true;
}
uint8_t webCalibrationAddress = UINT8_MAX;
bool lcd_found = true, lcdSleeping = false;
unsigned queueChecks;
unsigned uxQueueMessagesWaiting(QueueHandle_t queue) { ++queueChecks; return queue->data.size(); }
@CODE@
using TickType_t = int;
constexpr int pdTRUE=1, portTICK_RATE_MS=1, portTICK_PERIOD_MS=1, LCD_RESET_PERIOD_MS=240000;
constexpr int SAMOVAR_STARTVAL_CALIBRATION=1, SAMOVAR_STARTVAL_IDLE=0;
int multiplier, startval, CurMin, OldMin, xI2CSemaphore;
bool busy, heldLock, callable;
int renders, actions, starts, glyphs;
using TaskHandle_t = void*;
using portMUX_TYPE = int;
#define portMUX_INITIALIZER_UNLOCKED 0
#define portENTER_CRITICAL(x) ((void)(x))
#define portEXIT_CRITICAL(x) ((void)(x))
TaskHandle_t activeTask = nullptr;
TaskHandle_t xTaskGetCurrentTaskHandle() { return activeTask; }
struct LiquidScreen { bool hidden = false; void hide(bool value) { hidden = value; } };
LiquidScreen setup_temp_screen, setup_set_temp_screen, setup_stepper_settings, setup_back_screen;
LiquidScreen main_screen, main_screen1, main_screen2, main_screen_beer, main_screen_reset, main_screen4;
constexpr int SAMOVAR_RECTIFICATION_MODE = 0, SAMOVAR_BEER_MODE = 1;
int Samovar_Mode = 0;
void xQueueReset(QueueHandle_t queue) { queue->data.clear(); }

int CurrrentStepperSpeed, I2CPumpCmdSpeed;
bool I2CPumpCalibrating;
bool web_calibration_active() { @ACTIVE@ }
using String = std::string;
enum OperationError { OPERATION_ERROR_NONE };
const int WARNING_MSG = 1;
void SendMsg(String, int) { assert(false); }
const char* operation_error_code(OperationError) { return ""; }
struct PendingLocalCalCmd { bool is_finish; int adjust; };
struct PendingI2CCalCmd : PendingLocalCalCmd { uint8_t address; };
int lastAdjust, stops;
OperationError execute_pending_local_calibration(const PendingLocalCalCmd& c) {
  assert(webCalibrationAddress == 0 && !heldLock);
  if (c.is_finish) { ++stops; startval = 0; }
  else lastAdjust = c.adjust;
  return OPERATION_ERROR_NONE;
}
OperationError execute_pending_i2c_calibration(const PendingI2CCalCmd& c) {
  assert(c.address == 10 && !heldLock);
  if (c.is_finish) { ++stops; I2CPumpCalibrating = false; }
  else lastAdjust = c.adjust;
  return OPERATION_ERROR_NONE;
}
struct {
  String lines[4]; int row, frames;
  void beginFrame() { ++frames; assert(heldLock); for(auto& line : lines) line.clear(); }
  void setCursor(int x, int y) { assert(x >= 0 && y < 4); row = y; lines[row].append(x, ' '); }
  void print(const char* text) { lines[row] += text; }
  void print(int n) { lines[row] += std::to_string(n); }
  void endFrame() { for(auto& line : lines) assert(line.size() <= 20); }
  bool ok = true; bool transferOk() const { return ok; } void begin(int, int) { ++starts; } void backlight() {} void rebegin() { ++starts; } } lcd;
constexpr int LCD_COLUMNS=20, LCD_ROWS=4;
void set_menu_screen(uint8_t);
bool xSemaphoreTake(int, int ms) { if (busy) now += ms; else { assert(!heldLock); heldLock = true; } return !busy; }
void xSemaphoreGive(int) { assert(!busy && heldLock); heldLock = false; }
void vTaskDelay(int ms) { now += ms; }
int up, down, finish;
void menu_calibrate() { ++up; }
void menu_calibrate_down() { ++down; }
int focusChanges, focusedScreen;
void menu_finish_calibration() { ++finish; startval = SAMOVAR_STARTVAL_IDLE; }
struct {
  int history = 0;
  void switch_focus() { assert(heldLock); ++renders; ++focusChanges; focusedScreen = history; }
  void clear_focus() {}
  void change_screen(LiquidScreen*, bool) {}
  void invalidate_glyphs() { ++glyphs; }
  bool is_callable(int) { return callable; }
  void call_function(int, bool refresh) { assert(!refresh && !heldLock); ++actions; }
  void next_screen() { assert(heldLock); ++renders; history = history * 10 + 1; }
  void previous_screen() { assert(heldLock); ++renders; history = history * 10 + 2; }
  void softUpdate() { assert(!busy); ++renders; }
} main_menu1;
@MENU@
void pollMenu() { @LOOP@ }
void edge(int pin) {
  pins[pin] ^= 1;
  assert(irq[pin]);
  irq[pin]();
}
// Симулируем время и прерывания, пока задача ждёт следующий снимок контактов.
void turn(int pin) { edge(pin); edge(1-pin); edge(pin); edge(1-pin); }
void step(int wait) {
  static int phase = 0;
  static unsigned start;
  if (wait == 5) {
    unsigned elapsed = now - start;
    if ((phase==3 || phase==4 || phase==6) && elapsed==115) edge(phase==6 ? BTN_PIN : ENC_SW);
    if (phase==5 && elapsed==10) edge(BTN_PIN);
    if (phase==7 && elapsed==1995) assert(mainButtonEvents->data.empty());
    if (phase==7 && elapsed==2000) assert(mainButtonEvents->data.size()==1);
    now += wait;
    if (phase==7 && elapsed==2095) edge(BTN_PIN);
    assert(elapsed < 2500 && "worker did not return to sleep");
    return;
  }
  start = now;
  assert(wait == portMAX_DELAY);
  uint8_t event;
  bool held;
  switch (++phase) {
    case 1:
      for (int i=0; i<10; ++i) turn(1);
      for (int i=0; i<6; ++i) turn(0);
      edge(ENC_SW); turn(1); edge(ENC_SW);
      break;
    case 2:
      for (int i=0; i<10; ++i) assert(xQueueReceive(menuEvents,&event,0) && event==MENU_LEFT);
      for (int i=0; i<6; ++i) assert(xQueueReceive(menuEvents,&event,0) && event==MENU_RIGHT);
      assert(xQueueReceive(menuEvents,&event,0) && event==MENU_LEFT_HELD);
      assert(!xQueueReceive(menuEvents,&event,0));
      for (int pin : {0,0,1,0,1}) turn(pin);
      break;
    case 3:
      busy=true;
      for (int i=0; i<8; ++i) pollMenu();
      assert(main_menu1.history == 0);
      edge(ENC_SW);
      break;
    case 4:
      busy=false; pollMenu(); pollMenu();
      assert(main_menu1.history == 11);
      busy=true; pollMenu(); pollMenu();
      assert(main_menu1.history == 11);
      busy=false;
      for (int i=0; i<10; ++i) pollMenu();
      assert(main_menu1.history == 11212 && "lost, duplicated or reordered screen changes");
      assert(focusChanges == 1 && focusedScreen == 11212 && "click applied to wrong screen");
      edge(ENC_SW);
      break;
    case 5:
      busy=true; pollMenu(); pollMenu();
      assert(focusChanges == 1);
      busy=false; pollMenu(); pollMenu();
      assert(focusChanges == 2 && "lost or repeated focus change after busy LCD");
      edge(BTN_PIN);
      break;
    case 6:
      assert(!xQueueReceive(mainButtonEvents,&held,0) && "bounce accepted");
      edge(BTN_PIN);
      break;
    case 7:
      assert(xQueueReceive(mainButtonEvents,&held,0) && !held && "lost main click");
      assert(!xQueueReceive(mainButtonEvents,&held,0));
      edge(BTN_PIN);
      break;
    case 8:
      assert(xQueueReceive(mainButtonEvents,&held,0) && held && "lost hold");
      assert(!xQueueReceive(mainButtonEvents,&held,0) && "extra click on release");
      throw 1;
  }
}
int main() {
  @BTN_SETUP@
  setup_encoder_interrupts();
  try { worker(nullptr); } catch (int) {}
  // Занятая шина при первом запуске: инициализация и кадр повторяются.
  lcdInitialized = false; pendingRedraw = true; busy = true; starts = 0; glyphs = 0;
  menu_softUpdate(); assert(!lcdInitialized && pendingRedraw && starts == 0);
  busy = false; menu_softUpdate(); assert(lcdInitialized && !pendingRedraw && starts == 1);
  busy = true; assert(!menu_reset_lcd() && starts == 1 && glyphs == 0);
  busy = false; assert(menu_reset_lcd() && starts == 2 && glyphs == 1);
  // Запрос из другой задачи применяется владельцем, а не изменяет меню сразу.
  menuOwner = reinterpret_cast<void*>(1); activeTask = reinterpret_cast<void*>(2);
  reset_focus(); set_menu_screen(2);
  assert(pendingFocusReset && pendingScreen == 2 && !main_screen_beer.hidden);
  activeTask = menuOwner; pollMenu();
  assert(!pendingFocusReset && pendingScreen == 0 && main_screen_beer.hidden);
  // Выбор сброшен внешней командой. Не обрабатывать поворот до показа сброса.
  busy = true; activeTask = reinterpret_cast<void*>(2); reset_focus(); activeTask = menuOwner;
  uint8_t turnAfterReset = MENU_LEFT;
  xQueueSend(menuEvents, &turnAfterReset, 0); pollMenu(); pollMenu();
  assert(!menuEvents->data.empty() && pendingNavigation == MENU_NONE);
  busy = false; pollMenu(); assert(!menuEvents->data.empty());
  pollMenu(); assert(menuEvents->data.empty());
  // Навигация сама рисует ровно один кадр.
  int beforeRender = renders; uint8_t nav = MENU_LEFT;
  xQueueSend(menuEvents, &nav, 0); pollMenu(); assert(renders == beforeRender + 1);
  // При занятой шине восстановление повторяется без промежуточного кадра.
  now = LCD_RESET_PERIOD_MS; busy = true; beforeRender = renders;
  int beforeStarts = starts; pollMenu();
  assert(starts == beforeStarts && renders == beforeRender);
  busy = false; pollMenu();
  assert(starts == beforeStarts + 1 && renders == beforeRender + 1);
  pollMenu(); assert(renders == beforeRender + 1);
  // Действие выполняется один раз, даже если его кадр придётся повторять.
  callable = true; busy = true; uint8_t e = MENU_RIGHT;
  xQueueSend(menuEvents, &e, 0); pollMenu();
  assert(actions == 1 && pendingRedraw); pollMenu(); assert(actions == 1);
  busy = false; pollMenu(); assert(actions == 1 && !pendingRedraw);
  // При медленной шине новые изменения уже выбранного значения не должны
  // заполнять очередь. После освобождения выводится один итоговый кадр.
  busy = true; beforeRender = renders;
  for (int i = 0; i < 40; ++i) { xQueueSend(menuEvents, &e, 0); pollMenu(); }
  assert(actions == 41 && menuEvents->data.empty() && renders == beforeRender);
  busy = false; pollMenu(); pollMenu();
  assert(actions == 41 && renders == beforeRender + 1);
  // Ошибка передачи выделения. Следующий поворот ждёт успешного вывода.
  e = MENU_CLICK; xQueueSend(menuEvents, &e, 0); pollMenu();
  int selected = focusChanges;
  lcd.ok = false; e = MENU_RIGHT; xQueueSend(menuEvents, &e, 0);
  now += 1000; pollMenu(); beforeRender = renders; pollMenu();
  assert(actions == 41 && !menuEvents->data.empty() && renders == beforeRender);
  now += 1000; pollMenu(); assert(renders == beforeRender + 1 && actions == 41);
  lcd.ok = true; pollMenu();
  assert(actions == 42 && menuEvents->data.empty() && focusChanges == selected);
  // Управление уже идущей калибровкой не ждёт восстановления дисплея.
  lcd.ok = false; busy = true; startval = SAMOVAR_STARTVAL_CALIBRATION;
  e = MENU_RIGHT; xQueueSend(menuEvents, &e, 0); pollMenu();
  e = MENU_LEFT; xQueueSend(menuEvents, &e, 0); pollMenu();
  e = MENU_CLICK; xQueueSend(menuEvents, &e, 0); pollMenu();
  assert(up == 1 && down == 1 && finish == 1 && menuEvents->data.empty());
  lcd.ok = true; busy = false;
  for (int address : {0, 10}) {
    webCalibrationAddress = address;
    I2CPumpCalibrating = address != 0;
    startval = address ? 0 : SAMOVAR_STARTVAL_CALIBRATION;
    CurrrentStepperSpeed = 1000; I2CPumpCmdSpeed = 8000;
    pollMenu();
    assert(lcd.lines[0].find("CALIBRATION") != String::npos);
    assert(lcd.lines[1] == (address ? "I2C #10 8000 step/s" : "Main 1000 step/s"));
    assert(lcd.lines[2].find("-10% / +10%") != String::npos);
    assert(lcd.lines[3].find("100 ml: PRESS") != String::npos);
    e = MENU_RIGHT; xQueueSend(menuEvents, &e, 0); pollMenu(); assert(lastAdjust == 1);
    e = MENU_LEFT; xQueueSend(menuEvents, &e, 0); pollMenu(); assert(lastAdjust == -1);
    if (address) I2CPumpCmdSpeed = 7200; else CurrrentStepperSpeed = 900;
    pollMenu(); assert(lcd.lines[1].find(address ? "7200" : "900") != String::npos);
    busy = true; lcd.ok = false; e = MENU_CLICK; xQueueSend(menuEvents, &e, 0); pollMenu();
    assert(!web_calibration_active() && stops == (address ? 2 : 1));
    e = MENU_LEFT; xQueueSend(menuEvents, &e, 0); busy = false; lcd.ok = true;
    beforeRender = renders; pollMenu();
    assert(menuEvents->data.empty() && renders > beforeRender && actions == 42);
  }
  // Пять минут от последнего поворота, независимо от периодического сброса.
  now += 240000; pollMenu();
  e = MENU_LEFT; xQueueSend(menuEvents, &e, 0);
  unsigned lastTurn = now; pollMenu(); assert(actions == 43);
  now = lastTurn + 299999; pollMenu(); assert(!lcdSleeping);
  now++; busy = true; pollMenu(); assert(!lcdSleeping);
  busy = false; pollMenu();
  assert(lcdSleeping && lcd.lines[1] == "   press enc btn");
  assert(lcd.lines[0].empty() && lcd.lines[2] == "     or rotate" && lcd.lines[3].empty());
  int savedFrames = lcd.frames, savedRenders = renders, savedStarts = starts, savedFocus = focusChanges;
  unsigned savedChecks = queueChecks;
  set_menu_screen(2); reset_focus();
  for (int i = 0; i < 10; ++i) {
    now += LCD_RESET_PERIOD_MS;
    pollMenu();
  }
  assert(lcdSleeping && !lcdWakeRequested && menuEvents->data.empty());
  assert(lcd.frames == savedFrames && renders == savedRenders && starts == savedStarts);
  assert(queueChecks == savedChecks && pendingScreen == 2 && pendingFocusReset);
  auto click = []() {
    for (int i = 0; i < 24; ++i) { poll_buttons(7); now += 5; }
    for (int i = 0; i < 24; ++i) { poll_buttons(3); now += 5; }
  };
  click(); assert(lcdWakeRequested);
  pollMenu(); pollMenu();
  assert(!lcdSleeping && !pendingScreen && !pendingFocusReset && renders > savedRenders);
  assert(actions == 43 && focusChanges == savedFocus && starts == savedStarts);
  click(); pollMenu(); assert(focusChanges == savedFocus + 1);
  // Первый поворот в любую сторону будит экран без изменения значения.
  for (int first : {1, 2}) {
    now += 300000; pollMenu(); assert(lcdSleeping);
    for (int pin : {first, 0, 3-first, 3}) poll_buttons(pin);
    assert(lcdWakeRequested && menuEvents->data.empty());
    pollMenu(); pollMenu();
    assert(!lcdSleeping && actions == 43 && focusChanges == savedFocus + 1);
  }
  // При переходе через ноль millis() сохраняем полный интервал.
  now = 0xffff0000U; e = MENU_CLICK; xQueueSend(menuEvents, &e, 0);
  pollMenu(); pollMenu();
  now += 299999; pollMenu(); assert(!lcdSleeping);
  now++; pollMenu(); assert(lcdSleeping);
  webCalibrationAddress = 10; I2CPumpCalibrating = true;
  pollMenu(); assert(!lcdSleeping && lcd.lines[0].find("CALIBRATION") != String::npos);
  now += 600000; pollMenu(); assert(!lcdSleeping);
  click(); pollMenu(); pollMenu(); assert(stops == 3 && !web_calibration_active());
  // При отсутствии LCD энкодер не выполняет действие.
  lcd_found = false; savedStarts = starts; savedRenders = renders;
  set_menu_screen(3); reset_focus();
  for (int pin : {2,0,1,3}) poll_buttons(pin);
  click(); now += 600000; pollMenu();
  assert(!pendingScreen && !pendingFocusReset && starts == savedStarts && renders == savedRenders);
  assert(actions == 43 && menuEvents->data.empty());
  // Без LCD сохраняется управление калибровкой, запущенной из браузера.
  webCalibrationAddress = 10; I2CPumpCalibrating = true;
  e = MENU_RIGHT; xQueueSend(menuEvents, &e, 0); pollMenu(); assert(lastAdjust == 1);
  e = MENU_CLICK; xQueueSend(menuEvents, &e, 0); pollMenu(); assert(stops == 4);
  return 0;
}
"""
with tempfile.TemporaryDirectory() as tmp:
    path = Path(tmp)
    (path / "Arduino.h").write_text(arduino)
    (path / "test.cpp").write_text(test.replace("@CODE@", code).replace("@ACTIVE@", extract_function_body(source, "static bool web_calibration_active()"))
        .replace("@BTN_SETUP@", source[source.index("btn.setType(LOW_PULL);"):source.index("btn.setTimeout(2000);") + len("btn.setTimeout(2000);")])
        .replace("@MENU@", guard + scroll + screen + handler).replace("@LOOP@", loop))
    subprocess.run(["g++", "-std=c++17", "-I", tmp, "-I", str(LIB), "-I", str(BUTTON), str(path / "test.cpp"),
                    str(LIB / "GyverEncoder.cpp"), str(BUTTON / "GyverButton.cpp"), "-o", str(path / "test")], check=True)
    subprocess.run([str(path / "test")], cwd=tmp, check=True)
print("OK encoder turns")
