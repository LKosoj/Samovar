#!/usr/bin/env python3
"""Браузерная проверка замка страницы при обрыве связи на /index.htm.

При обрыве applyStaleVisuals() вешает html.connection-lost (вся страница
приглушается) и document.body.inert (клики, клавиатура, правки). Иначе
оператор жмёт по застывшей кнопке нагрева.

Тест гоняет НАСТОЯЩИЙ index.htm в Chromium через реальный цикл
SamovarApp.startTelemetryPage -> pollAjax -> fetch('/ajax') и проверяет:
  a) пока связь жива - замок снят, кнопка показывает актуальное состояние;
  b) после нескольких подряд неудачных /ajax страница заблокирована,
     кнопка нагрева и температура застывают на последнем известном значении;
  c) после восстановления связи замок снимается, кнопка обновляется.
"""
import functools
import http.server
import json
import os
import shutil
import subprocess
import sys
import tempfile
import threading
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from test_numeric_input_ui_browser import QuietHandler, render_site, run_cli

ROOT = Path(__file__).resolve().parents[1]

# Та же фикстура, что уже проверена реальным рендером index.htm в
# tools/test_runtime_event_ui_browser.py (кейс mode_index) - переиспользуем
# её без изменений (кроме PowerOn), чтобы не гадать заново, какие поля
# renderTelemetry() требует, и не словить исключение рендера на посторонней
# для этого теста причине.
FIXTURE_ON = r'''{
    version: 'test', crnt_tm: '12:00:00', stm: '00:01:00', SteamTemp: 78.1,
    PipeTemp: 77.9, WaterTemp: 20.2, TankTemp: 82.3, ACPTemp: 40.1,
    bme_pressure: 760, start_pressure: 759.5, prvl: 1.2, VolumeAll: 0,
    ActualVolumePerHour: 0, WthdrwlProgress: 0, CurrrentSpeed: 0,
    CurrrentStepps: 0, TargetStepps: 0, WthdrwlStatus: 0, ProgramNum: 0,
    DetectorTrend: 0, DetectorStatus: 0, useautospeed: false,
    current_power_volt: 0, target_power_volt: 0, current_power_mode: '0',
    current_power_p: 0, WFtotalMl: 0, WFflowRate: 0, bme_temp: 24,
    heap: 200000, rssi: -50, fr_bt: 300000, UseBBuzzer: true, PauseOn: 0,
    PrgType: '', Status: 'Готов', Lstatus: '', TimeRemaining: 0, TotalTime: 0,
    alc: 0, stm_alc: 0, ISspd: 0, wp_spd: 0, i2c_pump_present: 0,
    i2c_pump_running: 0, i2c_pump_remaining_ml: 0, i2c_pump_speed: 0,
    PowerOn: 1, StepperStepMl: 111,
    heaterAlarmLatched: 0, heaterAlarmReason: '', latestMessageSequence: 0, sessionId: 0
  }'''
# Тот же снимок, но нагрев уже выключен - именно это должна показать кнопка
# ПОСЛЕ восстановления связи (доказывает, что после реконнекта состояние не
# "залипает" на старом, а честно обновляется).
FIXTURE_RECOVERED = FIXTURE_ON.replace("PowerOn: 1", "PowerOn: 0")

BROWSER_TEST = r'''async page => {
  const baseUrl = __BASE_URL__;
  const errors = [];
  page.on('console', message => {
    // net::ERR_FAILED - это собственный лог Chrome о сети, вызванный НАШИМ ЖЕ
    // route.abort('failed') (мы намеренно моделируем обрыв связи ниже) - это не
    // баг страницы, отфильтровываем только его, остальные console error ловим.
    if (message.type() === 'error' && !message.text().includes('net::ERR_FAILED')) {
      errors.push('console: ' + message.text());
    }
  });
  page.on('pageerror', error => errors.push('pageerror: ' + error.message));

  // window.Audio заменяем на безобидную заглушку (тот же приём, что и
  // tools/test_runtime_event_ui_browser.py::testModePage): реальный
  // конструктор Audio() не нужен для проверки, а setConnectionOk() после
  // восстановления связи дергает playSound(false), который его создаёт.
  await page.addInitScript(() => {
    window.Audio = function () {
      this.loop = false;
      this.preload = '';
      this.autoplay = false;
      this.play = function () { window.__alarmPlaying = true; return Promise.resolve(); };
      this.pause = function () { window.__alarmPlaying = false; };
    };
  });

  const fixtureOn = __FIXTURE_ON__;
  const fixtureRecovered = __FIXTURE_RECOVERED__;
  let phase = 'starting';
  const invalid = {...fixtureOn};
  fixtureRecovered.latestMessageSequence = 1;
  fixtureRecovered.events = [{messageSequence:1, Msg:'Тревога после обрыва', msglvl:0}];
  delete invalid.latestMessageSequence;
  await page.clock.install();
  let resumeAllowed;
  let releaseFirst;
  const firstAllowed = new Promise(resolve => { releaseFirst = resolve; });
  await page.route('**/ajax*', async route => {
    if (phase === 'resuming') await resumeAllowed;
    if (phase === 'starting') await firstAllowed;
    if (phase === 'invalid') return route.fulfill({json: invalid});
    if (phase === 'offline') {
      await route.abort('failed');
      return;
    }
    await route.fulfill({
      status: 200,
      contentType: 'application/json',
      body: JSON.stringify(phase === 'recovered' ? fixtureRecovered : fixtureOn)
    });
  });

  await Promise.all([
    page.waitForRequest('**/ajax*', {timeout: 60000}),
    page.goto(baseUrl + '/index.htm', { waitUntil: 'load' })
  ]);
  const waiting = await page.evaluate(() => {
    try { SamovarApp.sendCommand('power=1'); } catch { return document.body.inert; }
    return false;
  });
  phase = 'online';
  releaseFirst();
  if (!waiting) throw new Error('Controls must be locked before the first valid reading');
  await page.waitForFunction(() => {
    const status = document.getElementById('Status');
    return status && status.textContent === 'Готов';
  }, null, { timeout: 10000 });

  // --- (a) связь жива - страница не заблокирована, кнопка показывает "нагрев ВКЛ" ---
  const before = await page.evaluate(() => ({
    locked: document.documentElement.classList.contains('connection-lost'),
    inert: document.body.inert,
    powerLabel: document.getElementById('power').value,
    steamTemp: document.getElementById('SteamTemp').innerHTML
  }));
  if (before.locked || before.inert) {
    throw new Error('page must not be locked while online, got ' + JSON.stringify(before));
  }
  if (before.powerLabel !== 'Выключить нагрев') {
    throw new Error('expected power button to show heating ON label while online, got ' + JSON.stringify(before.powerLabel));
  }

  // Браузер приостановил таймеры фоновой вкладки. Ждём новый ответ без сирены.
  for (const sleepDuringRequest of [false, true]) {
    let releaseResume;
    resumeAllowed = new Promise(resolve => { releaseResume = resolve; });
    phase = 'resuming';
    const nextRequest = page.waitForRequest('**/ajax*');
    if (!sleepDuringRequest) await page.clock.fastForward(22000);
    await nextRequest;
    if (sleepDuringRequest) await page.clock.fastForward(22000);
    const pending = await page.evaluate(() => {
      try { SamovarApp.sendCommand('power=1'); } catch {
        return document.body.inert && !window.__alarmPlaying &&
          !document.documentElement.classList.contains('connection-lost');
      }
      return false;
    });
    if (!pending) throw new Error('Returning to a suspended tab must lock controls without an alarm');
    phase = 'online';
    releaseResume();
    await page.waitForFunction(() => !document.body.inert, null, {timeout: 10000});
    if (await page.locator('#messages').getByText('Обрыв связи!').count()) {
      throw new Error('False disconnect logged on tab resume');
    }
  }

  // При обрыве связи время с последнего достоверного ответа продолжает расти.
  phase = 'offline';
  await page.waitForFunction(() => document.documentElement.classList.contains('connection-lost') && document.body.inert === true, null, { timeout: 25000 });

  const during = await page.evaluate(() => ({
    locked: document.documentElement.classList.contains('connection-lost'),
    inert: document.body.inert,
    pointerEvents: getComputedStyle(document.documentElement).pointerEvents,
    powerLabel: document.getElementById('power').value,
    steamTemp: document.getElementById('SteamTemp').innerHTML,
    status: document.getElementById('Status').textContent
  }));
  if (!during.locked || !during.inert || during.pointerEvents !== 'none') {
    throw new Error('page must be locked while offline, got ' + JSON.stringify(during));
  }
  if (during.powerLabel !== before.powerLabel) {
    throw new Error('power button must stay on its last-known label while offline (not blank/reset), got ' + JSON.stringify(during.powerLabel));
  }
  if (during.steamTemp !== before.steamTemp) {
    throw new Error('SteamTemp must stay on its last-known value while offline, got ' + JSON.stringify(during.steamTemp));
  }
  if (during.status !== 'Готов') {
    throw new Error('Status text must stay on its last-known value while offline, got ' + JSON.stringify(during.status));
  }
  const blocked = await page.evaluate(() => {
    let clicks = 0;
    const power = document.getElementById('power');
    const onClick = function () { clicks += 1; };
    power.addEventListener('click', onClick);
    power.click();
    power.removeEventListener('click', onClick);
    let commandThrew = false;
    try { SamovarApp.sendCommand('power=0'); } catch (err) { commandThrew = true; }
    return { clicks: clicks, commandThrew: commandThrew };
  });
  if (blocked.clicks !== 0) {
    throw new Error('power click must not run while the page is locked, got clicks=' + blocked.clicks);
  }
  if (!blocked.commandThrew) {
    throw new Error('sendCommand must throw while offline');
  }

  const dialog = page.locator('#connectionLostDialog');
  const mute = dialog.getByRole('button', { name: 'Отключить звук' });
  if (!(await dialog.isVisible()) || !(await page.evaluate(() => window.__alarmPlaying))) {
    throw new Error('connection alarm must sound with a visible mute dialog');
  }
  await mute.click();
  if (await page.evaluate(() => window.__alarmPlaying)) {
    throw new Error('mouse mute must stop connection alarm while page stays locked');
  }
  if (!(await page.evaluate(() => document.body.inert))) {
    throw new Error('muting alarm must not unlock device controls');
  }
  await page.keyboard.press('Escape');
  if (!(await dialog.isVisible())) throw new Error('Escape must keep offline mute dialog visible');

  // --- (c) связь восстановлена - замок снимается, кнопка
  // обновляется на актуальное (новое) состояние, а не остаётся "залипшей" ---
  phase = 'recovered';
  await page.waitForFunction(() => !document.documentElement.classList.contains('connection-lost') && document.body.inert !== true, null, { timeout: 15000 });
  await page.waitForFunction(() => document.getElementById('power').value === 'Включить нагрев', null, { timeout: 10000 });

  const after = await page.evaluate(() => ({
    locked: document.documentElement.classList.contains('connection-lost'),
    inert: document.body.inert,
    powerLabel: document.getElementById('power').value
  }));
  if (after.locked || after.inert) {
    throw new Error('page must unlock after reconnect, got ' + JSON.stringify(after));
  }
  if (after.powerLabel !== 'Включить нагрев') {
    throw new Error('power button must reflect the fresh (recovered) heating-OFF state, got ' + JSON.stringify(after.powerLabel));
  }

  if (!(await page.locator('#messages').textContent()).includes('Тревога после обрыва')) {
    throw new Error('First event after reconnect was lost');
  }
  if (await dialog.isVisible()) throw new Error('connection dialog must close after reconnect');

  // Ответы приходят, но не проходят проверку. На экране остаётся последнее
  // подтверждённое состояние, повторы ошибки не вытесняют другие сообщения.
  await page.waitForFunction(() => /[0-9]/.test(document.getElementById('telemetryAgeLive')?.textContent));
  phase = 'invalid';
  await page.waitForFunction(() => document.getElementById('connectionLostDialog').open, null, { timeout: 25000 });
  if (!(await page.evaluate(() => window.__alarmPlaying)) || !(await mute.isEnabled())) {
    throw new Error('second disconnect must sound again and enable mute');
  }
  const repeats = await page.locator('#messages > div').filter({hasText:'Ошибка обновления интерфейса'}).allTextContents();
  if (repeats.length !== 1 || !(Number(repeats[0].match(/×(\d+)/)?.[1]) >= 2)) {
    throw new Error('Expected one counted update error, got ' + JSON.stringify(repeats));
  }
  const age = await page.locator('#telemetryAge').textContent();
  if (!(parseInt(age.match(/\d+/)?.[0], 10) >= 20)) throw new Error('Incorrect age of stale data: ' + age);
  if (!(await page.evaluate(() => document.body.inert && document.getElementById('power').value === 'Включить нагрев'))) {
    throw new Error('Invalid responses changed the last confirmed state or left controls active');
  }
  await page.waitForFunction(previous => document.getElementById('telemetryAge').textContent !== previous, age);
  await mute.focus();
  await page.keyboard.press('Enter');
  if (await page.evaluate(() => window.__alarmPlaying)) {
    throw new Error('keyboard mute must stop connection alarm');
  }

  phase = 'online';
  await page.waitForFunction(() => !document.body.inert && document.getElementById('power').value === 'Выключить нагрев');
  if (errors.length > 0) throw new Error(errors.join('\n'));
  return { before, during, after };
}'''


def main():
    cli = shutil.which("playwright-cli")
    if not cli:
        print("playwright-cli is required for this explicit browser gate", file=sys.stderr)
        return 2

    primary_error = None
    cleanup_errors = []
    with tempfile.TemporaryDirectory(prefix="samovar-stale-telemetry-dimming-") as temp_dir:
        temp = Path(temp_dir)
        site = temp / "site"
        render_site(site)
        handler = functools.partial(QuietHandler, directory=str(site))
        server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), handler)
        thread = threading.Thread(target=server.serve_forever, daemon=True)
        thread.start()
        session = f"samovar-stale-telemetry-dimming-{os.getpid()}"

        try:
            open_args = ["open"]
            if hasattr(os, "geteuid") and os.geteuid() == 0:
                config = temp / "playwright.json"
                config.write_text(json.dumps({
                    "browser": {"browserName": "chromium", "launchOptions": {"chromiumSandbox": False}}
                }), encoding="utf-8")
                open_args.append(f"--config={config}")

            run_cli(cli, session, open_args, temp, 30)
            base_url = f"http://127.0.0.1:{server.server_port}"
            browser_test = (
                BROWSER_TEST
                .replace("__BASE_URL__", json.dumps(base_url))
                .replace("__FIXTURE_ON__", FIXTURE_ON)
                .replace("__FIXTURE_RECOVERED__", FIXTURE_RECOVERED)
            )
            run_cli(cli, session, ["run-code", browser_test], temp, 90)
        except (OSError, RuntimeError, subprocess.TimeoutExpired) as error:
            primary_error = str(error)
        finally:
            try:
                if run_cli(cli, session, ["close"], ROOT, 30, check=False) != 0:
                    cleanup_errors.append("playwright-cli close failed")
            except (OSError, subprocess.TimeoutExpired) as error:
                cleanup_errors.append(f"playwright-cli close failed: {error}")
            try:
                server.shutdown()
            except Exception as error:
                cleanup_errors.append(f"HTTP server shutdown failed: {error}")
            try:
                server.server_close()
            except Exception as error:
                cleanup_errors.append(f"HTTP server close failed: {error}")
            thread.join(timeout=5)
            if thread.is_alive():
                cleanup_errors.append("HTTP server thread did not stop")

    if primary_error or cleanup_errors:
        if primary_error:
            print(f"Stale telemetry dimming browser contract failed: {primary_error}", file=sys.stderr)
        for error in cleanup_errors:
            print(f"Stale telemetry dimming browser cleanup failed: {error}", file=sys.stderr)
        return 1

    print("Stale telemetry dimming browser contract passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
