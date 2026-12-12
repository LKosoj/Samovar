#!/usr/bin/env python3
import functools
import http.server
import json
import os
import shutil
import tempfile
import threading
from pathlib import Path
from test_i2c_pump_ui_browser import run_cli, cleanup_resources, QuietHandler

ROOT = Path(__file__).resolve().parents[1]
JS = r'''async page => {
  const failures = [];
  for (const width of [320, 390, 1440]) {
    await page.setViewportSize({width, height: 900});
    await page.goto(URL);
    const result = await page.evaluate(width => {
      document.querySelectorAll('tspan[data-tele$="Temp"]').forEach(el => el.textContent = '100.00');
      const errors = [];
      if (document.documentElement.scrollWidth > width) errors.push('horizontal overflow');
      const buttons = [...document.querySelectorAll('.sec-actions .button')].map(e => e.getBoundingClientRect());
      if (width === 320 && (buttons.length !== 4 || buttons[0].y !== buttons[1].y || buttons[2].y !== buttons[3].y || buttons[2].y <= buttons[0].y)) errors.push('buttons must form two rows');
      if (width === 320 && buttons.some(r => r.width < 100 || r.height < 44 || r.right > width)) errors.push('button size or position');
      for (const text of document.querySelectorAll('.tag:has(> tspan[data-tele$="Temp"])')) {
        const label = text.previousElementSibling;
        const box = text.parentElement.querySelector('.tag-bg');
        if (!label || !box) continue;
        const a = text.getBoundingClientRect(), b = label.getBoundingClientRect(), c = box.getBoundingClientRect();
        if (a.top < b.bottom - .15 || a.bottom > c.bottom + .15 || a.right > c.right + .15) errors.push('temperature ' + text.textContent + ' overlap ' + [a.top - b.bottom, a.bottom - c.bottom, a.right - c.right]);
        if (parseFloat(getComputedStyle(text).fontSize) < 14) errors.push('temperature font too small');
      }
      return errors;
    }, width);
    failures.push(...result.map(e => width + ': ' + e));
  }
  if (failures.length) throw Error(failures.join('; '));
  return 'mobile layout passed';
}'''

def main():
  cli = shutil.which('playwright-cli')
  if not cli: raise RuntimeError('playwright-cli required')
  with tempfile.TemporaryDirectory() as d:
    tmp = Path(d)
    styles = (ROOT / 'data_raw/style.css').read_text()
    schemes = ''.join('<div class="scheme">' + p.read_text() + '</div>' for p in sorted((ROOT / 'data_raw/partials').glob('scheme_*.htm')))
    buttons = ''.join('<input type="button" class="button" value="' + label + '">' for label in ('Старт', 'Следующий шаг', 'Пауза', 'Стоп'))
    (tmp / 'index.html').write_text('<meta charset="utf-8"><meta name="viewport" content="width=device-width, initial-scale=1"><style>' + styles + '</style><div class="grid">' + schemes + '<section class="sec-actions">' + buttons + '</section></div>')
    (tmp / 'config.json').write_text(json.dumps({'browser': {'launchOptions': {'args': ['--no-sandbox']}}}))
    server = http.server.ThreadingHTTPServer(('127.0.0.1', 0), functools.partial(QuietHandler, directory=d))
    thread = threading.Thread(target=server.serve_forever, daemon=True); thread.start()
    session = f'sam-layout-{os.getpid()}'
    try:
      run_cli(cli, session, ['open', f'--config={tmp / "config.json"}'], d, 30)
      run_cli(cli, session, ['run-code', JS.replace('URL', json.dumps(f'http://127.0.0.1:{server.server_port}/'))], d, 120)
    finally:
      errors = cleanup_resources(cli, session, server, thread)
      if errors: raise RuntimeError('; '.join(errors))
if __name__ == '__main__': main()
