#!/usr/bin/env python3
import functools
import http.server
import io
import json
import os
import shutil
import subprocess
import sys
import tempfile
import threading
from pathlib import Path

from test_numeric_input_ui_browser import UI_BOOTSTRAP_FIXTURE

sys.path.insert(0, str(Path(__file__).resolve().parent))
from build_web_assets import resolve_includes

ROOT = Path(__file__).resolve().parents[1]
DATA = ROOT / "data_raw"

BROWSER_TEST = r'''async page => {
  const baseUrl = __BASE_URL__;
  const bootstrapFixture = __UI_BOOTSTRAP_FIXTURE__;
  const pages = ["index.htm", "beer.htm", "distiller.htm", "bk.htm", "nbk.htm"];
  const viewports = [
    { name: "desktop", width: 1440, height: 900 },
    { name: "mobile", width: 390, height: 844 }
  ];
  const base = {
    version: "test", crnt_tm: "12:00:00", stm: "00:01:00", SteamTemp: 78.1, PipeTemp: 77.9,
    WaterTemp: 20.2, TankTemp: 82.3, ACPTemp: 40.1, bme_pressure: 760, start_pressure: 759.5,
    prvl: 1.2, VolumeAll: 0, ActualVolumePerHour: 0, WthdrwlProgress: 0, CurrrentSpeed: 0,
    CurrrentStepps: 0, TargetStepps: 0, WthdrwlStatus: 0, ProgramNum: 0, DetectorTrend: 0,
    DetectorStatus: 0, useautospeed: false, current_power_volt: 0, target_power_volt: 0,
    current_power_mode: "0", current_power_p: 0, WFtotalMl: 0, WFflowRate: 0, bme_temp: 24,
    heap: 200000, rssi: -50, fr_bt: 300000, UseBBuzzer: false, PauseOn: 0, PrgType: "",
    Status: "Готов", Lstatus: "", TimeRemaining: 0,
    TotalTime: 0, alc: 0, stm_alc: 0, ISspd: 0, wp_spd: 0, i2c_pump_present: 0,
    i2c_pump_running: 0, i2c_pump_remaining_ml: 0, i2c_pump_speed: 0, PowerOn: 0,
    heaterAlarmLatched: 0, heaterAlarmReason: '', latestMessageSequence: 0, sessionId: 0
  };
  const remainingAttack = '<img src=x onerror="window.__i2cInjected=1">';
  const speedAttack = '<img src=x onerror="window.__i2cInjected=2">';
  let fixture = Object.assign({}, base);
  let scenario = "setup";
  const errors = [];
  const passed = [];

  page.on("console", message => {
    if (message.type() === "error") errors.push(scenario + " console: " + message.text());
  });
  page.on("pageerror", error => errors.push(scenario + " pageerror: " + error.message));
  await page.route("**/ajax?messageCursor=*", route => route.fulfill({
    status: 200,
    contentType: "application/json",
    body: JSON.stringify(fixture)
  }));
  await page.route("**/ui-bootstrap", route => route.fulfill({
    status: 200, contentType: "application/json", body: JSON.stringify(bootstrapFixture)
  }));

  for (const viewport of viewports) {
    await page.setViewportSize({ width: viewport.width, height: viewport.height });
    for (const file of pages) {
      scenario = viewport.name + "/" + file;
      fixture = Object.assign({}, base, {
        i2c_pump_present: 0,
        i2c_pump_remaining_ml: 99,
        i2c_pump_speed: 88,
        PowerOn: 1
      });
      await page.goto(baseUrl + "/" + file, { waitUntil: "load" });
      await page.waitForFunction(() => document.getElementById("power").value === "Выключить нагрев");

      let state = await page.evaluate(() => ({
        hidden: document.getElementById("i2c_pump_status").hidden,
        status: document.getElementById("i2c_status").textContent,
        remaining: document.getElementById("i2c_remaining").textContent,
        speed: document.getElementById("i2c_speed_cur").textContent,
        power: document.getElementById("power").value
      }));
      if (!state.hidden || state.status !== "Не подключён" || state.remaining !== "0" || state.speed !== "0" ||
          state.power !== "Выключить нагрев") {
        throw new Error(scenario + " initial absent mismatch: " + JSON.stringify(state));
      }

      fixture = Object.assign({}, base, {
        i2c_pump_present: 1,
        i2c_pump_running: 1,
        i2c_pump_remaining_ml: remainingAttack,
        i2c_pump_speed: speedAttack,
        PowerOn: 0
      });
      await page.evaluate(() => { delete window.__i2cInjected; });
      await page.waitForFunction(expected =>
        document.getElementById("i2c_pump_status").hidden === false &&
        document.getElementById("i2c_remaining").textContent === expected,
        remainingAttack,
        { timeout: 5000 }
      );
      state = await page.evaluate(() => ({
        hidden: document.getElementById("i2c_pump_status").hidden,
        status: document.getElementById("i2c_status").textContent,
        remaining: document.getElementById("i2c_remaining").textContent,
        speed: document.getElementById("i2c_speed_cur").textContent,
        power: document.getElementById("power").value,
        injectedNodes: document.getElementById("i2c_pump_status").querySelectorAll("img").length,
        injectedEvent: window.__i2cInjected
      }));
      if (state.hidden || state.status !== "Работает" || state.remaining !== remainingAttack ||
          state.speed !== speedAttack || state.power !== "Включить нагрев" || state.injectedNodes !== 0 ||
          state.injectedEvent !== undefined) {
        throw new Error(scenario + " present/injection mismatch: " + JSON.stringify(state));
      }

      fixture = Object.assign({}, base, {
        i2c_pump_present: 0,
        i2c_pump_remaining_ml: remainingAttack,
        i2c_pump_speed: speedAttack,
        PowerOn: 1
      });
      await page.waitForFunction(() =>
        document.getElementById("i2c_pump_status").hidden === true &&
        document.getElementById("power").value === "Выключить нагрев",
        null,
        { timeout: 5000 }
      );
      state = await page.evaluate(() => ({
        hidden: document.getElementById("i2c_pump_status").hidden,
        status: document.getElementById("i2c_status").textContent,
        remaining: document.getElementById("i2c_remaining").textContent,
        speed: document.getElementById("i2c_speed_cur").textContent,
        power: document.getElementById("power").value,
        injectedNodes: document.getElementById("i2c_pump_status").querySelectorAll("img").length,
        injectedEvent: window.__i2cInjected
      }));
      if (!state.hidden || state.status !== "Не подключён" || state.remaining !== "0" || state.speed !== "0" ||
          state.power !== "Выключить нагрев" || state.injectedNodes !== 0 || state.injectedEvent !== undefined) {
        throw new Error(scenario + " final absent mismatch: " + JSON.stringify(state));
      }
      passed.push(scenario);
    }
  }

  // Фактический статус I2C-насоса включает анимацию насоса независимо от
  // косвенных признаков мешалки и отбора.
  for (const testCase of [
    { file: "index.htm", order: "allinone" },
    { file: "beer.htm", order: "herms" },
    { file: "cheese.htm", order: "allinone" },
    { file: "nbk.htm", order: "allinone" }
  ]) {
    scenario = "animation/" + testCase.file;
    await page.goto(baseUrl + "/" + testCase.file, { waitUntil: "load" });
    const animation = await page.evaluate(({ base, order }) => {
      const running = Object.assign({}, base, {
        PowerOn: 1, mixer: 0, WthdrwlStatus: 0, ActualVolumePerHour: 0,
        i2c_pump_present: 1, i2c_pump_running: 1, BeerBrewOrder: order
      });
      SamovarApp.renderScheme(running);
      const elements = Array.from(document.querySelectorAll('[data-on="_pumpOn"]'));
      const on = elements.length > 0 && elements.every(element => element.classList.contains("is-on"));
      SamovarApp.renderScheme(Object.assign({}, running, { i2c_pump_running: 0 }));
      const off = elements.every(element => !element.classList.contains("is-on"));
      return { count: elements.length, on, off };
    }, { base, order: testCase.order });
    if (!animation.count || !animation.on || !animation.off) {
      throw new Error(scenario + " mismatch: " + JSON.stringify(animation));
    }
  }

  scenario = "animation/rectification-heads";
  await page.goto(baseUrl + "/index.htm", { waitUntil: "load" });
  await page.evaluate(base => {
    const rotor = document.querySelector('#sec-scheme [data-on="_pumpOn"]');
    for (const [type, pause, rate, rotating] of [
      ["B", 0, 0.5, true], ["P", 0, 0, false],
      ["B", 0, 1.75, true], ["B", 1, 0, false], ["B", 0, 1.75, true]
    ]) {
      SamovarApp.renderScheme({ ...base, PowerOn: 1, WthdrwlStatus: 1,
        PrgType: type, PauseOn: pause, ActualVolumePerHour: rate });
      if (rotor.classList.contains("is-on") !== rotating) {
        throw new Error("Состояние насоса при скорости " + rate + " на строке " + type);
      }
    }
  }, base);
  const rectAnimation = await page.evaluate(base => {
    const state = Object.assign({}, base, {
      PowerOn: 1, WthdrwlStatus: 1, ActualVolumePerHour: 1.5,
      i2c_pump_running: 1, i2c_second_pump: 1, i2c_second_pump_running: 1,
      PrgType: "H"
    });
    const mainFeed = document.querySelector('[data-show="_cp"] [data-on="_withdrawing"]');
    const mainPump = document.querySelector('#sec-scheme [data-on="_pumpOn"]');
    const headsPump = document.querySelector('[data-show="_cp"] [data-on="_cpPumpOn"]');
    const visible = document.querySelector('[data-show="_cp"]');
    function read() {
      return [!visible.classList.contains("is-hidden"),
        mainFeed.classList.contains("is-on"), mainPump.classList.contains("is-on"),
        headsPump.classList.contains("is-on")];
    }
    SamovarApp.renderScheme(state);
    const heads = read();
    SamovarApp.renderScheme(Object.assign({}, state, { PrgType: "B" }));
    const body = read();
    SamovarApp.renderScheme(Object.assign({}, state, {
      i2c_second_pump: 0, i2c_second_pump_running: 0
    }));
    const localHeads = document.querySelector('[data-show="_noCp"] [data-on="_withdrawing"]')
      .classList.contains("is-on");
    return { heads, body, localHeads, cpVisible: !visible.classList.contains("is-hidden") };
  }, base);
  if (JSON.stringify(rectAnimation.heads) !== JSON.stringify([true, false, false, true]) ||
      JSON.stringify(rectAnimation.body) !== JSON.stringify([true, true, true, true]) ||
      !rectAnimation.localHeads || rectAnimation.cpVisible) {
    throw new Error(scenario + " mismatch: " + JSON.stringify(rectAnimation));
  }

  // Тот же сценарий через настоящий опрос /ajax: index.htm рисует статус раньше схемы
  // и не должен портить код типа строки. На головах с ЦП основной насос стоит и его
  // подпись — 0, а подпись насоса голов — фактическая скорость ISspd.
  scenario = "poll/rectification-heads";
  const cpBase = Object.assign({}, base, {
    PowerOn: 1, WthdrwlStatus: 1, ProgramNum: 1,
    i2c_pump_present: 1, i2c_pump_running: 1, i2c_second_pump: 1, i2c_second_pump_running: 1
  });
  fixture = Object.assign({}, cpBase, { PrgType: "H", ActualVolumePerHour: 0.1, ISspd: 0.25 });
  await page.goto(baseUrl + "/index.htm", { waitUntil: "load" });
  function readPolled() {
    return page.evaluate(() => {
      const scheme = document.getElementById("sec-scheme");
      return {
        status: document.getElementById("Status").textContent,
        mainPump: scheme.querySelector('[data-on="_pumpOn"]').classList.contains("is-on"),
        mainRate: scheme.querySelector('[data-tele="_mainRate"]').textContent,
        headsRate: scheme.querySelector('[data-show="_cp"] [data-tele="ISspd"]').textContent
      };
    });
  }
  await page.waitForFunction(() =>
    document.getElementById("Status").textContent.startsWith("Головы; ") &&
    document.querySelector('#sec-scheme [data-tele="ISspd"]').textContent === "0.25",
    null, { timeout: 5000 });
  const polledHeads = await readPolled();
  fixture = Object.assign({}, cpBase, { PrgType: "B", ActualVolumePerHour: 0.7, ISspd: 0.4 });
  await page.waitForFunction(() =>
    document.querySelector('#sec-scheme [data-tele="ISspd"]').textContent === "0.40",
    null, { timeout: 5000 });
  const polledBody = await readPolled();
  if (polledHeads.mainPump || polledHeads.mainRate !== "0.00" || polledHeads.headsRate !== "0.25" ||
      !polledBody.status.startsWith("Тело; ") || !polledBody.mainPump ||
      polledBody.mainRate !== "0.70" || polledBody.headsRate !== "0.40") {
    throw new Error(scenario + " mismatch: " + JSON.stringify({ polledHeads, polledBody }));
  }

  // Колонна с ЦП сплошная: ЦП примыкает к дефлегматору, царга начинается не ниже ЦП.
  scenario = "geometry/rectification-cp";
  const cpGeometry = await page.evaluate(() => {
    const scheme = document.getElementById("sec-scheme");
    const box = el => ({ top: Number(el.getAttribute("y")), bottom: Number(el.getAttribute("y")) + Number(el.getAttribute("height")) });
    const metals = Array.from(scheme.querySelectorAll('[data-show="_cp"] > rect.metal')).map(box);
    const deflegmator = Array.from(scheme.querySelectorAll("svg > rect.metal"))
      .map(box).find(item => item.bottom - item.top === 66);
    return { deflegmator, metals };
  });
  const cpBox = cpGeometry.metals.find(item => item.bottom - item.top < 100);
  const pipeBox = cpGeometry.metals.find(item => item.bottom - item.top >= 100);
  if (!cpGeometry.deflegmator || !cpBox || !pipeBox ||
      cpBox.top !== cpGeometry.deflegmator.bottom || pipeBox.top > cpBox.bottom) {
    throw new Error(scenario + " mismatch: " + JSON.stringify(cpGeometry));
  }

  // У I2C-мешалки анимация следует подтверждённому Nano флагу RUNNING,
  // а не одному программному намерению mixer=true.
  scenario = "animation/i2c-mixer";
  await page.goto(baseUrl + "/beer.htm", { waitUntil: "load" });
  const mixerAnimation = await page.evaluate(base => {
    const state = Object.assign({}, base, {
      PowerOn: 1, mixer: 1, i2c_mixer_present: 1, i2c_mixer_running: 0
    });
    const elements = Array.from(document.querySelectorAll('[data-on="_mixerOn"]'));
    SamovarApp.renderScheme(state);
    const stopped = elements.length > 0 && elements.every(element => !element.classList.contains("is-on"));
    SamovarApp.renderScheme(Object.assign({}, state, { i2c_mixer_running: 1 }));
    const running = elements.every(element => element.classList.contains("is-on"));
    return { count: elements.length, stopped, running };
  }, base);
  if (!mixerAnimation.count || !mixerAnimation.stopped || !mixerAnimation.running) {
    throw new Error(scenario + " mismatch: " + JSON.stringify(mixerAnimation));
  }

  // В БК нарисован другой насос — насос охлаждающей воды. Он должен следовать
  // своей скорости wp_spd, а не состоянию внешнего I2C-насоса.
  scenario = "animation/bk.htm";
  await page.goto(baseUrl + "/bk.htm", { waitUntil: "load" });
  const bkAnimation = await page.evaluate(base => {
    const running = Object.assign({}, base, {
      PowerOn: 1, valve: 0, wp_spd: 120, i2c_pump_running: 0
    });
    SamovarApp.renderScheme(running);
    const elements = Array.from(document.querySelectorAll('[data-on="_flowOn"]'));
    const on = elements.length > 0 && elements.every(element => element.classList.contains("is-on"));
    SamovarApp.renderScheme(Object.assign({}, running, { wp_spd: 0 }));
    const off = elements.every(element => !element.classList.contains("is-on"));
    return { count: elements.length, on, off };
  }, base);
  if (!bkAnimation.count || !bkAnimation.on || !bkAnimation.off) {
    throw new Error(scenario + " mismatch: " + JSON.stringify(bkAnimation));
  }

  const missingMount = await page.evaluate(() => {
    document.getElementById("i2c_pump_status").remove();
    try {
      SamovarApp.renderI2cPumpStatus({ i2c_pump_present: 1 });
    } catch (error) {
      return error.message;
    }
    return "NO_ERROR";
  });
  if (missingMount !== "I2C pump UI contract: missing #i2c_pump_status") {
    errors.push("missing mount: " + missingMount);
  }
  if (errors.length > 0) throw new Error(errors.join("\n"));
  return { passed: passed, missingMount: missingMount };
}'''


class QuietHandler(http.server.SimpleHTTPRequestHandler):
  def log_message(self, format, *args):
    pass

  def send_head(self):
    # data_raw/*.htm может содержать <!--#include--> - серверу отдаём тот же
    # развёрнутый текст, что и build_web_assets.py кладёт в data/, а не
    # голый HTML-комментарий вместо разметки/JS партиала.
    path = self.translate_path(self.path)
    if path.endswith(".htm") and os.path.isfile(path):
      try:
        data = resolve_includes(os.path.basename(path), Path(path).read_bytes())
      except ValueError as exc:
        self.send_error(500, str(exc))
        return None
      self.send_response(200)
      self.send_header("Content-type", "text/html; charset=utf-8")
      self.send_header("Content-Length", str(len(data)))
      self.end_headers()
      return io.BytesIO(data)
    return super().send_head()


def run_cli(cli, session, arguments, cwd, timeout, check=True):
  result = subprocess.run(
    [cli, f"-s={session}", *arguments],
    cwd=cwd,
    stdout=subprocess.PIPE,
    stderr=subprocess.STDOUT,
    text=True,
    check=False,
    timeout=timeout,
  )
  if result.stdout:
    print(result.stdout, end="" if result.stdout.endswith("\n") else "\n")
  if check:
    command = arguments[0] if arguments else ""

    def has_marker(marker):
      # Настоящие заголовки playwright-cli ("### Error"/"### Modal state"/
      # "### Result") печатаются ТОЛЬКО в начале строки. Тот же текст может
      # случайно оказаться внутри блока "### Ran Playwright code" - туда CLI
      # эхом печатает наш же исполненный JS, включая комментарии. Проверка
      # substring без привязки к началу строки однажды поймала свой же
      # комментарий как признак заблокировавшего скрипт диалога.
      return result.stdout.startswith(marker) or ("\n" + marker) in result.stdout

    if result.returncode != 0:
      raise RuntimeError(f"playwright-cli {command} failed (exit {result.returncode})")
    if has_marker("### Error"):
      raise RuntimeError(f"playwright-cli {command} failed: '### Error' marker in output")
    if has_marker("### Modal state"):
      raise RuntimeError(
        f"playwright-cli {command} failed: '### Modal state' marker in output "
        "(a dialog blocked the script and was never handled)"
      )
    if command == "run-code" and not has_marker("### Result"):
      raise RuntimeError(f"playwright-cli {command} failed: '### Result' marker missing from output")
  return result.returncode


def cleanup_resources(cli, session, server, thread):
  errors = []
  try:
    try:
      close_code = run_cli(cli, session, ["close"], ROOT, 30, check=False)
      if close_code != 0:
        errors.append(f"playwright-cli close failed with exit {close_code}")
    except (OSError, subprocess.TimeoutExpired) as error:
      errors.append(f"playwright-cli close failed: {error}")
  finally:
    try:
      try:
        server.shutdown()
      except Exception as error:
        errors.append(f"HTTP server shutdown failed: {error}")
    finally:
      try:
        try:
          server.server_close()
        except Exception as error:
          errors.append(f"HTTP server close failed: {error}")
      finally:
        try:
          thread.join(timeout=5)
          if thread.is_alive():
            errors.append("HTTP server thread did not stop")
        except Exception as error:
          errors.append(f"HTTP server thread join failed: {error}")
  return errors


def main():
  cli = shutil.which("playwright-cli")
  if not cli:
    print("playwright-cli is required for this explicit browser gate", file=sys.stderr)
    return 2

  handler = functools.partial(QuietHandler, directory=str(DATA))
  server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), handler)
  thread = threading.Thread(target=server.serve_forever, daemon=True)
  thread.start()
  session = f"samovar-i2c-contract-{os.getpid()}"
  primary_error = None
  cleanup_errors = []

  try:
    with tempfile.TemporaryDirectory(prefix="samovar-i2c-browser-") as temp_dir:
      open_args = ["open"]
      if hasattr(os, "geteuid") and os.geteuid() == 0:
        config = Path(temp_dir) / "playwright.json"
        config.write_text(json.dumps({
          "browser": {
            "browserName": "chromium",
            "launchOptions": {"chromiumSandbox": False},
          }
        }), encoding="utf-8")
        open_args.append(f"--config={config}")

      run_cli(cli, session, open_args, temp_dir, 30)
      base_url = f"http://127.0.0.1:{server.server_port}"
      browser_test = (BROWSER_TEST
        .replace("__BASE_URL__", json.dumps(base_url))
        .replace("__UI_BOOTSTRAP_FIXTURE__", json.dumps(UI_BOOTSTRAP_FIXTURE)))
      run_cli(cli, session, ["run-code", browser_test], temp_dir, 120)
  except (OSError, RuntimeError, subprocess.TimeoutExpired) as error:
    primary_error = str(error)
  finally:
    cleanup_errors = cleanup_resources(cli, session, server, thread)

  if primary_error or cleanup_errors:
    if primary_error:
      print(f"I2C pump UI browser contract failed: {primary_error}", file=sys.stderr)
    for error in cleanup_errors:
      print(f"I2C pump UI browser cleanup failed: {error}", file=sys.stderr)
    return 1

  print("I2C pump UI browser contract passed")
  return 0


if __name__ == "__main__":
  sys.exit(main())
