#!/usr/bin/env python3
"""Playwright: настройка скрывает схему во всех режимах прошивки."""

import functools
import http.server
import json
import os
import shutil
import tempfile
import threading
from pathlib import Path

from test_accessibility_ui_browser import QuietHandler, render_site, run_cli
from test_numeric_input_ui_browser import UI_BOOTSTRAP_FIXTURE


ROOT = Path(__file__).resolve().parents[1]

BROWSER_TEST = r'''async page => {
  const baseUrl = __BASE_URL__;
  const bootstrap = __BOOTSTRAP__;
  const pages = [
    ["index.htm", 0], ["distiller.htm", 1], ["beer.htm", 2],
    ["bk.htm", 3], ["nbk.htm", 4], ["cheese.htm", 7]
  ];
  const ajax = {
    version:"test", crnt_tm:"12:00:00", stm:"00:01:00", SteamTemp:78.1, PipeTemp:77.9,
    WaterTemp:20.2, TankTemp:82.3, ACPTemp:40.1, bme_pressure:760, start_pressure:759.5,
    prvl:1.2, VolumeAll:0, ActualVolumePerHour:0, WthdrwlProgress:0, CurrrentSpeed:0,
    CurrrentStepps:0, TargetStepps:0, WthdrwlStatus:0, ProgramNum:0, DetectorTrend:0,
    DetectorStatus:0, useautospeed:false, current_power_volt:0, target_power_volt:0,
    current_power_mode:"0", current_power_p:0, WFtotalMl:0, WFflowRate:0, bme_temp:24,
    heap:200000, rssi:-50, fr_bt:300000, UseBBuzzer:false, PauseOn:0, PrgType:"",
    Status:"Готов", Lstatus:"", TimeRemaining:0, TotalTime:0, alc:0, stm_alc:0,
    ISspd:0, wp_spd:0, i2c_pump_present:0, i2c_pump_running:0,
    i2c_pump_remaining_ml:0, i2c_pump_speed:0, PowerOn:0,
    heaterAlarmLatched:0, heaterAlarmReason:"", latestMessageSequence:0,
    BeerBrewOrder:"allinone", sessionId:1
  };
  let current = {...bootstrap};
  const problems = [];
  page.on("console", message => {
    if (["warning", "error"].includes(message.type())) problems.push(message.text());
  });
  page.on("pageerror", error => problems.push(error.message));
  await page.route("**/ui-bootstrap", route => route.fulfill({
    status:200, contentType:"application/json", body:JSON.stringify(current)
  }));
  await page.route("**/ajax?messageCursor=*", route => route.fulfill({
    status:200, contentType:"application/json", body:JSON.stringify(ajax)
  }));
  function expect(value, message) { if (!value) throw new Error(message); }
  for (const width of [1440, 390]) {
    await page.setViewportSize({width, height:900});
    for (const [name, mode] of pages) {
      for (const hidden of [false, true]) {
        current = {...bootstrap, mode, hideProcessScheme:hidden};
        await page.goto(baseUrl + "/" + name, {waitUntil:"load"});
        await page.waitForFunction(() => document.body.inert === false);
        if (name === "distiller.htm" && !hidden) {
          for (const layer of ["pipe", "feed"]) {
            const path = page.locator('#sec-scheme path.' + layer + '[d="M160 314 V80 H302 V100"]');
            expect(await path.count() === 1, "Паропровод не доходит до змеевика — " + layer);
          }
        }
        const result = await page.locator("#sec-scheme").evaluate(node => {
          const column = node.closest('.col-center');
          const grid = node.closest('.grid');
          return {
            hidden:node.hidden,
            display:getComputedStyle(node).display,
            columnDisplay:getComputedStyle(column).display,
            gridColumns:getComputedStyle(grid).gridTemplateColumns.split(' ').length
          };
        });
        expect(result.hidden === hidden,
          width + "px " + name + " hidden=" + hidden + ": " + JSON.stringify(result));
        expect((result.display === "none") === hidden,
          width + "px " + name + " scheme visibility=" + hidden + ": " + JSON.stringify(result));
        expect((result.columnDisplay === "none") === hidden,
          width + "px " + name + " column visibility=" + hidden + ": " + JSON.stringify(result));
        const expectedColumns = width > 1000 ? (hidden ? 2 : 3) : 1;
        expect(result.gridColumns === expectedColumns,
          width + "px " + name + " expected " + expectedColumns + " columns: " + JSON.stringify(result));
      }
    }
  }
  for (const width of [390, 1440]) {
    await page.setViewportSize({width, height:900});
    for (const cap of [2, 1, 0, 7]) {
      current = {...bootstrap, mode:1, hideProcessScheme:false, program:"T;80;0;190\nT;92;1;0\nT;97;2;0"};
      Object.assign(ajax, {ProgramNum:1, currentCapacity:cap, PowerOn:1, valve:1, Status:"Дистилляция"});
      await page.goto(baseUrl + "/distiller.htm");
      await page.waitForSelector('[data-jar].is-on .jar-num');
      expect(await page.locator('[data-jar].is-on .jar-num').textContent() === String(cap),
        'подсветка должна следовать фактической ёмкости ' + cap);
      expect(await page.locator('[data-jar].is-on').count() === 1, 'должна быть ровно одна фактическая ёмкость');
    }
    for (const [name, mode] of [["index.htm",0],["bk.htm",3],["nbk.htm",4]]) {
      current = {...bootstrap, mode, hideProcessScheme:false};
      await page.goto(baseUrl + "/" + name);
      await page.waitForSelector('.flow.is-on');
      const flows = await page.locator('.flow.is-on').evaluateAll(nodes => nodes.map(node => ({
        direction:getComputedStyle(node).animationDirection,
        endOffset:node.getAnimations()[0]?.effect.getKeyframes().at(-1).strokeDashoffset
      })));
      expect(flows.length === 2 && flows.every(f => f.direction === 'normal' && parseFloat(f.endOffset) === -14),
        name + ': вода должна двигаться по направлению каждой трубы ' + JSON.stringify(flows));
    }
  }
  expect(problems.length === 0, "console/page errors: " + problems.join("; "));
  return "ok";
}'''


def main() -> int:
    cli = shutil.which("playwright-cli")
    if not cli:
        print("playwright-cli is required for the process scheme visibility gate")
        return 1
    with tempfile.TemporaryDirectory(prefix="samovar-scheme-visibility-") as temp_dir:
        temp = Path(temp_dir)
        site = temp / "site"
        render_site(site)
        handler = functools.partial(QuietHandler, directory=str(site))
        server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), handler)
        thread = threading.Thread(target=server.serve_forever, daemon=True)
        thread.start()
        session = f"samovar-scheme-visibility-{os.getpid()}"
        script = BROWSER_TEST.replace(
            "__BASE_URL__", json.dumps(f"http://127.0.0.1:{server.server_port}")
        ).replace("__BOOTSTRAP__", json.dumps(UI_BOOTSTRAP_FIXTURE))
        try:
            config = temp / "playwright.json"
            config.write_text(
                json.dumps({"browser": {"browserName": "chromium", "launchOptions": {"chromiumSandbox": False}}}),
                encoding="utf-8",
            )
            run_cli(cli, session, ["open", f"--config={config}"], temp, timeout=30)
            run_cli(cli, session, ["run-code", script], ROOT, timeout=60)
        finally:
            run_cli(cli, session, ["close"], ROOT, timeout=15, check=False)
            server.shutdown()
            thread.join(timeout=5)
    print("process scheme visibility browser contract passed")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
