#!/usr/bin/env python3
"""Exercise the real LiquidMenu sources with an in-memory display."""
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
SRC = ROOT / 'libraries/LiquidMenu/src'
DISPLAY = r'''
#pragma once
#include <cstdint>
#include <cstring>
#include <string>
#include <algorithm>
#define strlen_P strlen
#define pgm_read_byte_near(p) (*(p))
class Display {
public:
  int clears = 0, frames = 0, ends = 0, glyphs = 0, writes = 0, row = 0, col = 0;
  bool in_frame = false, glyphs_valid = false, ok = true, fail_glyph = false, fail_recovery = false;
  std::string events;
  uint8_t symbols[8][8] = {};
  std::string cells[4] = {std::string(20, ' '), std::string(20, ' '), std::string(20, ' '), std::string(20, ' ')};
  void clear() { ++clears; for (auto &s : cells) s.assign(20, ' '); }
#ifndef __AVR__
  bool prepareFrame() { if (!ok) { events += "R"; ok = !fail_recovery; } return ok; }
  bool glyphsValid() const { return glyphs_valid; }
  void invalidateGlyphs() { glyphs_valid = false; }
  void validateGlyphs() { glyphs_valid = ok; }
  void beginFrame() { if (in_frame) __builtin_abort(); in_frame = true; events += "F"; ++frames; for (auto &s : cells) s.assign(20, ' '); }
  void endFrame() { if (!in_frame) __builtin_abort(); in_frame = false; ++ends; }
#endif
  void createChar(uint8_t n, uint8_t* data) { if (in_frame) __builtin_abort(); ++glyphs; events += "G"; if (fail_glyph) { ok = false; glyphs_valid = false; } std::copy(data, data + 8, symbols[n & 7]); }
  void setCursor(uint8_t c, uint8_t r) { col = c; row = r; }
  void write(uint8_t c) { ++writes; if (row < 4 && col < 20) cells[row][col] = char(c); ++col; }
  void print(const char *s) { while (*s) write(*s++); }
  void print(char *s) { print(static_cast<const char *>(s)); }
  void print(char c) { write(c); }
  template<class T> void print(T v) { print(std::to_string(v).c_str()); }
  template<class T> void print(T v, int) { print(v); }
};
using LiquidCrystal_I2C = Display;
using LiquidCrystal_I2C2 = Display;
'''
HARNESS = r'''
#include "LiquidMenu.h"
#include <cassert>
#include <string>
void action() {}
int main() {
  Display d;
  const char empty[] = "", shortText[] = "ABC";
  const char longText[] = "xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx";
  LiquidLine a(1,0,empty), b(1,1,shortText), c(1,2,longText);
  assert(a.set_asProgmem(1) && b.set_asProgmem(1) && c.set_asProgmem(1));
  b.attach_function(1, action); c.attach_function(1, action);
  LiquidScreen first(a,b,c), hidden(a), last(b), missing(c);
  hidden.hide(true);
  LiquidMenu menu(d, first, hidden, last);
  menu.update();
  assert(d.cells[0][1] == ' ' && d.cells[1].substr(1,3) == "ABC" && d.cells[2].substr(1,19) == std::string(19,'x'));
  assert(d.glyphs == 3 && d.writes == 303);
#ifndef __AVR__
  assert(d.frames == 1 && d.ends == 1 && d.clears == 0);
#endif
  int frames = d.frames, clears = d.clears;
  assert(!menu.change_screen(&missing) && menu.get_currentScreen() == &first);
  assert(!menu.change_screen(uint8_t(0)) && !menu.change_screen(uint8_t(4)));
  assert(d.frames == frames && d.clears == clears);
  assert(menu.change_screen(&last, false) && menu.get_currentScreen() == &last);
  assert(d.frames == frames && d.clears == clears);
  assert(menu.change_screen(&first));
#ifndef __AVR__
  assert(d.frames == ++frames && d.ends == frames && d.clears == 0);
#endif
  menu.next_screen(); assert(menu.get_currentScreen() == &last);
  menu.previous_screen(); assert(menu.get_currentScreen() == &first);
#ifndef __AVR__
  frames += 2; assert(d.frames == frames && d.ends == frames && d.clears == 0);
#endif
  menu.switch_focus(); assert(menu.get_focusedLine() == 1 && d.cells[1][4] == 15);
  menu.switch_focus(); assert(menu.get_focusedLine() == 2 && d.cells[2][19] == 'x');
#ifndef __AVR__
  assert(d.cells[1][4] == ' ');
#endif
  menu.switch_focus(); assert(menu.get_focusedLine() == 3);
  menu.switch_focus(false); assert(menu.get_focusedLine() == 2);
#ifndef __AVR__
  frames += 4; assert(d.frames == frames && d.ends == frames && d.clears == 0);
#endif
  menu.clear_focus(); assert(menu.get_focusedLine() == 3 && !menu.is_callable(1));
#ifndef __AVR__
  assert(d.frames == frames);
#endif
  menu.invalidate_glyphs(); assert(d.glyphs == 3);
  menu.softUpdate(); assert(d.glyphs == 6);
  menu.softUpdate(); assert(d.glyphs == 6);
  menu.switch_focus(); assert(menu.get_focusedLine() == 1 && d.cells[1][4] == 15);
  frames = d.frames; clears = d.clears;
  assert(menu.set_focusedLine(2) && menu.get_focusedLine() == 2);
  assert(!menu.set_focusedLine(0) && !menu.set_focusedLine(3));
  assert(d.frames == frames && d.clears == clears);
  assert(menu.change_screen(uint8_t(3)) && menu.get_currentScreen() == &last);
#ifndef __AVR__
  assert(d.frames == frames + 1 && d.ends == d.frames && d.clears == 0);
#endif
  uint8_t custom[8] = {1,2,3,4,5,6,7,8};
  assert(menu.set_focusSymbol(Position::RIGHT, custom));
  int before = d.glyphs;
  LiquidMenu shared(d, first);
  shared.softUpdate(); shared.update();
  assert(d.glyphs == before && std::equal(custom, custom + 8, d.symbols[7]));
  Display secondDisplay;
  LiquidMenu second(secondDisplay, first);
  second.softUpdate();
#ifndef __AVR__
  assert(secondDisplay.glyphs == 3);
  second.softUpdate(); assert(secondDisplay.glyphs == 3);
  shared.invalidate_glyphs();
  menu.softUpdate(); assert(d.glyphs == before + 3);
  shared.softUpdate(); assert(d.glyphs == before + 3);
  d.invalidateGlyphs(); d.events.clear(); d.fail_glyph = true;
  shared.softUpdate(); assert(d.events == "GGG" && !d.glyphsValid());
  d.events.clear(); d.fail_glyph = false; d.fail_recovery = true;
  shared.softUpdate(); assert(d.events == "R" && !d.glyphsValid());
  d.events.clear(); d.fail_recovery = false;
  shared.softUpdate(); assert(d.events == "RGGGF" && d.glyphsValid());
  d.events.clear(); shared.softUpdate(); assert(d.events == "F");
#else
  assert(secondDisplay.glyphs == 0);
#endif
}
'''
with tempfile.TemporaryDirectory() as temp:
    tmp = Path(temp)
    (tmp / 'LiquidCrystal_I2C.h').write_text(DISPLAY)
    (tmp / 'LiquidCrystal_I2C2.h').write_text(DISPLAY)
    (tmp / 'avr').mkdir()
    (tmp / 'avr/pgmspace.h').write_text('#pragma once\n#include <cstring>\n#define strlen_P strlen\n#define pgm_read_byte_near(p) (*(p))\n')
    (tmp / 'test.cpp').write_text(HARNESS)
    for avr in (False, True):
        cmd = ['g++', '-std=gnu++11', '-g', '-fsanitize=address,undefined', '-fno-omit-frame-pointer', '-I', str(tmp), '-I', str(SRC)]
        if avr:
            cmd += ['-D__AVR__']
        cmd += [str(tmp / 'test.cpp')] + [str(SRC / f) for f in ('LiquidMenu.cpp', 'LiquidScreen.cpp', 'LiquidLine.cpp', 'recognizeType.cpp')]
        cmd += ['-o', str(tmp / 'test')]
        subprocess.run(cmd, check=True)
        subprocess.run([str(tmp / 'test')], check=True)
print('LiquidMenu rendering: ESP32 and AVR passed')
