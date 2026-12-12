#!/usr/bin/env python3
"""Browser contract for the universal six-field Cheese editor."""

import functools
import json
import os
import shutil
import tempfile
import threading
import http.server
from pathlib import Path

from test_accessibility_ui_browser import QuietHandler, render_site, run_cli


ROOT = Path(__file__).resolve().parents[1]

BOOTSTRAP = {
    "mode": 7, "version": "cheese-test", "powerUnit": "W",
    "program": "D;10;30;2;0^0^0^0;1\n", "description": "ignored",
    "luaButtonList": "", "steamColor": "#111111", "pipeColor": "#222222",
    "waterColor": "#333333", "tankColor": "#444444", "acpColor": "#555555",
    "steamVisible": True, "pipeVisible": True, "waterVisible": True,
    "tankVisible": True, "pressureVisible": True, "programNumberVisible": True,
    "i2cStepperVisible": True, "i2cPumpVisible": False, "hideProcessScheme": False,
    "beerBrewOrder": "allinone",
    "pwmLow": 0, "pwmValue": 0, "nbkDp": 0, "columnDiameter": 2,
    "columnHeight": 1.5, "packDensity": 80, "heaterResistance": 10,
    "mainsVoltage": 220, "heaterMaxPower": 4840, "stepperMaxSpeed": 1000,
    "stepperStepsPerMl": 100, "i2cSteppers": [{} for _ in range(10)],
    "calibrationRunning": False, "processRunning": False, "calibrationPump": "local", "cheesePhSlope": 1,
    "cheesePhAvailable": True, "cheesePhAds1115Address": 0,
    "cheesePhOffset": 0, "cheeseCoolingScheme": "pump",
}

BROWSER_TEST = r'''async page => {
  const baseUrl = __BASE_URL__;
  const bootstrap = __BOOTSTRAP__;
  const posts = [], commands = [], problems = [];
  let programPlan = "success", holdProgramOperation = false, releaseProgramOperation = null;
  const expect = (condition, message) => { if (!condition) throw new Error(message); };
  const telemetry = programNum => ({
    sessionId:101, version:"cheese-test", crnt_tm:"12:00", stm:"00:01", SteamTemp:40, PipeTemp:35,
    WaterTemp:20, TankTemp:31.25, ACPTemp:30, Status:"Дозирование", PrgType:"D",
    ProgramNum:programNum, WthdrwlProgress:25, CheesePh:5.3, CheesePhValid:true,
    CheeseWorkSeconds:75, CheeseTimeoutRemainingSeconds:1725, PowerOn:1,
    latestMessageSequence:0, heaterAlarmLatched:0, heaterAlarmReason:""
  });
  page.on("console", message => {
    if (["warning", "error"].includes(message.type())) problems.push(message.text());
  });
  page.on("pageerror", error => problems.push(error.message));
  await page.route("**/ui-bootstrap", route => route.fulfill({
    status: 200, contentType: "application/json", body: JSON.stringify(bootstrap)
  }));
  await page.route("**/cheese-recipes-bootstrap", route => route.fulfill({
    status: 200, contentType: "application/json", body: JSON.stringify({blynkToken:"", mode:7})
  }));
  await page.route("https://www.samovar-tool.ru/cheesexml/v1/**", route => route.fulfill({
    status: 200, contentType: "application/json", body: JSON.stringify({page:1,perPage:10,total:0,items:[]})
  }));
  await page.route("**/ajax*", async route => {
    const match = route.request().url().match(/[?&]operationId=(\d+)/);
    if (match) {
      if (holdProgramOperation) {
        await page.evaluate(() => { window.__cheeseOperationRequested = true; });
        await new Promise(resolve => { releaseProgramOperation = resolve; });
      }
      return route.fulfill({status:200, contentType:"application/json",
        body:JSON.stringify({operationId:Number(match[1]),state:"succeeded",error:"none"})});
    }
    return route.fulfill({status:200, contentType:"application/json", body:JSON.stringify(telemetry(1))});
  });
  await page.route("**/program", async route => {
    posts.push(await route.request().postDataBuffer());
    if (programPlan === "failure") return route.fulfill({status:200, contentType:"application/json",
      body:JSON.stringify({ok:false,err:"rejected by test",program:"",operationId:0,state:"failed",error:"rejected by test"})});
    return route.fulfill({status:202, contentType:"application/json",
      body:JSON.stringify({ok:true,err:"",program:"",operationId:41,state:"queued",error:"none"})});
  });
  await page.route("**/command", async route => {
    commands.push(await route.request().postDataBuffer());
    return route.fulfill({status:200, contentType:"text/plain",body:"OK"});
  });

  await page.goto(baseUrl + "/cheese.htm", {waitUntil:"load"});
  const recipesTab = page.getByRole("button", {name:"Рецепты"});
  expect(await recipesTab.isVisible(), "Cheese recipes tab is not visible");
  await Promise.all([
    page.waitForURL(baseUrl + "/cheese-recipes.htm"),
    recipesTab.click()
  ]);
  expect(await page.evaluate(() => location.pathname) === "/cheese-recipes.htm",
    "Cheese recipes tab opened the wrong page");
  await page.goto(baseUrl + "/cheese.htm", {waitUntil:"load"});
  await page.waitForFunction(() => document.querySelectorAll("#programRows .cheese-row").length === 1);
  await page.waitForFunction(() => document.getElementById("stageNumber").textContent === "1 из 1");
  expect(await page.locator("#Descr").count() === 0, "obsolete description field remains");
  expect(await page.locator("#stageType").textContent() === "Дозирование", "stage name is not localized");
  expect(await page.locator("#cheeseCoolingScheme").textContent() === "насос", "pump cooling is not localized");
  expect(await page.locator("#stageCurrent").textContent() === "—", "non-temperature stage shows a false sensor temperature");
  expect(await page.locator("#stageWorkTime").textContent() === "1 мин 15 с", "work time telemetry is wrong");
  expect(await page.locator("#stageTimeout").textContent() === "28 мин 45 с", "timeout telemetry is wrong");
  expect(await page.locator("#start").inputValue() === "Подтвердить", "manual dose is not a confirmation");
  const cheeseBubbles = page.locator('.bubbles:not(.is-hidden)').first();
  expect(await cheeseBubbles.evaluate(node => node.classList.contains('is-on')),
         "cheese bubbles are not enabled while heater voltage is on");
  const cheeseBubble = cheeseBubbles.locator('.bubble').first();
  const cheeseTransformBefore = await cheeseBubble.evaluate(node => getComputedStyle(node).transform);
  await page.waitForTimeout(120);
  const cheeseTransformAfter = await cheeseBubble.evaluate(node => getComputedStyle(node).transform);
  expect(cheeseTransformAfter !== cheeseTransformBefore,
         "cheese bubbles are visible but do not move while heater voltage is on");
  await page.evaluate(data => SamovarApp.renderScheme({...data, PowerOn:0}), telemetry(1));
  expect(!await cheeseBubbles.evaluate(node => node.classList.contains('is-on')),
         "cheese bubbles keep moving after heater voltage is off");
  await page.evaluate(data => SamovarApp.renderScheme(data), telemetry(1));
  await page.evaluate(() => { window.confirm = () => true; });
  await page.locator("#start").click();
  expect(commands.length === 1 && String(commands[0]).includes("start=1"), "confirmation did not use existing next command");

  await page.getByRole("button", {name:"Программа"}).click();
  const types = await page.locator(".cheese-type option").evaluateAll(nodes => nodes.map(node => node.value));
  expect(types.join("") === "HPCMDNWSFL", "editor offers wrong Cheese types: " + types);
  for (let index = 0; index < types.length; index++) {
    if (index) await page.locator(".cheese-row").last().locator(".cheese-add").click();
    const row = page.locator(".cheese-row").last();
    await row.locator(".cheese-type").selectOption(types[index]);
    if (types[index] === "L") {
      await row.locator(".cheese-lua-call").evaluate(node => { node.value = "test.lua"; });
    }
    const visible = await row.locator(".cheese-field").evaluateAll(nodes => nodes.filter(node => !node.hidden).map(node => node.querySelector("label").textContent));
    expect(visible.every(text => text && !text.includes("VALUE")), "technical field name is visible for " + types[index]);
  }
  expect(await page.locator(".cheese-row").count() === 10, "all ten types were not created");
  expect((await page.locator(".cheese-row-number").allTextContents()).join(",") === "01,02,03,04,05,06,07,08,09,10", "rows were not renumbered");

  const heat = page.locator(".cheese-row").filter({has: page.locator(".cheese-type")}).first();
  await heat.locator(".cheese-type").selectOption("H");
  await heat.locator(".cheese-mixer-device").selectOption("2");
  await heat.locator(".cheese-mixer-speed").fill("120");
  await heat.locator(".cheese-mixer-direction").selectOption("-1");
  await heat.locator(".cheese-mixer-on").fill("0");
  await heat.locator(".cheese-mixer-off").fill("0");
  const manualDose = page.locator(".cheese-row").nth(4);
  await manualDose.locator(".cheese-type").selectOption("D");
  const dosingMethods = await manualDose.locator(".cheese-value4 option").evaluateAll(nodes =>
    nodes.map(node => [node.value, node.textContent]));
  expect(JSON.stringify(dosingMethods) === JSON.stringify([
    ["1", "Вручную"], ["2", "Локальный шаговый двигатель"], ["3", "По шагам"], ["4", "I2C-насос"]
  ]), "D methods are wrong: " + JSON.stringify(dosingMethods));
  await manualDose.locator(".cheese-value4").selectOption("1");
  await manualDose.locator(".cheese-action-code").selectOption("2");
  expect(await manualDose.locator(".cheese-field").nth(2).locator("label").textContent() === "Компонент", "manual dose component label is wrong");
  expect(await manualDose.locator(".cheese-action-code").isVisible(), "manual dose has no component selector");
  const action = page.locator(".cheese-row").nth(6);
  await action.locator(".cheese-type").selectOption("W");
  expect(await action.locator(".cheese-action-code").isVisible(), "manual action has no action selector");
  await action.locator(".cheese-action-code").selectOption("7");
  const floc = page.locator(".cheese-row").nth(8);
  await floc.locator(".cheese-type").selectOption("F");
  const flocLabels = await floc.locator(".cheese-field").evaluateAll(nodes =>
    nodes.filter(node => !node.hidden).map(node => node.querySelector("label").textContent));
  expect(flocLabels.join("|") === "Рабочая температура, °C|Тайм-аут, мин|Множитель флока|Датчик",
    "F fields are wrong: " + flocLabels);
  await floc.locator(".cheese-value3").fill("4294967.295");

  await page.locator("#setprogram").click();
  await page.waitForFunction(() => document.getElementById("request_error").style.display === "none");
  expect(posts.length === 1, "valid program was not posted once");
  const serialized = await page.locator("#WProgram").inputValue();
  const lines = serialized.trim().split("\n");
  expect(lines.length === 10 && lines.every(line => line.split(";").length === 6), "program is not six-field: " + serialized);
  expect(lines[0].split(";")[4] === "2^-120^0^0", "I2C mixer was not serialized");
  expect(lines[4] === "D;10;30;2;0^0^0^0;1", "manual dosing serialization is wrong: " + lines[4]);
  expect(lines[6] === "W;0;30;7;0^0^0^0;0", "manual action serialization is wrong: " + lines[6]);
  expect(lines[8] === "F;32;60;4294967.295;0^0^0^0;0", "F serialization is wrong: " + lines[8]);

  await manualDose.locator(".cheese-value4").selectOption("3");
  await manualDose.locator(".cheese-value1").fill("20000000");
  expect(await manualDose.locator(".cheese-field").first().locator("label").textContent() === "Количество шагов",
    "direct-step D has the wrong target label");
  expect(await manualDose.locator(".cheese-value3").isHidden(), "direct-step D still shows rate input");
  expect((await page.evaluate(() => serializeCheeseRows())).split("\n")[4] ===
    "D;20000000;30;0;0^0^0^0;3", "direct-step D serialization is wrong");

  await manualDose.locator(".cheese-value4").selectOption("4");
  await manualDose.locator(".cheese-value1").fill("12.5");
  await manualDose.locator(".cheese-value3").fill("30");
  expect(await manualDose.locator(".cheese-field").first().locator("label").textContent() === "Объём, мл" &&
    await manualDose.locator(".cheese-value3").isVisible(), "I2C pump D does not ask for volume and rate");
  expect((await page.evaluate(() => serializeCheeseRows())).split("\n")[4] ===
    "D;12.5;30;30;0^0^0^0;4", "I2C pump D serialization is wrong");
  const doseRows = [
    [["12.5", "30", "30", "0^0^0^0", "4"], true], [["12.5", "30", "0", "0^0^0^0", "4"], false],
    [["0", "30", "30", "0^0^0^0", "4"], false], [["12.5", "30", "30", "0^0^0^0", "5"], false]
  ];
  for (const [values, ok] of doseRows) {
    expect(await page.evaluate(row => validateCheeseRow(["D", ...row]), values) === ok,
      "I2C pump D row validity is wrong: " + values.join(";"));
  }

  // Мешалка с реверсом после паузы: устройство 3, нужны и работа, и пауза.
  await heat.locator(".cheese-mixer-device").selectOption("3");
  await heat.locator(".cheese-mixer-on").fill("30");
  await heat.locator(".cheese-mixer-off").fill("10");
  expect((await page.evaluate(() => serializeCheeseRows())).split("\n")[0].split(";")[4] === "3^-120^30^10",
    "reversing I2C mixer was not serialized");
  const mixerRows = [["3^40^30^10", true], ["3^-40^30^10", true], ["3^40^30^0", false],
    ["3^40^0^0", false], ["3^0^30^10", false], ["4^40^30^10", false], ["2^40^30^0", true]];
  for (const [mixer, ok] of mixerRows) {
    expect(await page.evaluate(row => validateCheeseRow(row), ["M", "0", "5", "0", mixer, "0"]) === ok,
      "reversing mixer validity is wrong: " + mixer);
  }
  expect(await page.evaluate(() => parseCheeseProgram("M;0;5;0;3^-40^30^10;0\nD;12.5;30;30;0^0^0^0;4\n").length) === 2,
    "program with reversing mixer and I2C pump dose is not importable");
  await heat.locator(".cheese-mixer-device").selectOption("2");
  await heat.locator(".cheese-mixer-on").fill("0");
  await heat.locator(".cheese-mixer-off").fill("0");

  await page.getByRole("button", {name:"Процесс"}).click();
  await page.evaluate(data => renderTelemetry(data), {...telemetry(9),
    CheeseFlocActive:true, CheeseFlocFixed:false, CheeseFlocMultiplierMilli:2500,
    CheeseFlocRemainingSeconds:47});
  expect(await page.locator("#stageTarget").textContent() === "32", "active F target temperature is hidden");
  expect(await page.locator("#stageCurrent").textContent() === "31.25", "active F sensor temperature is hidden");
  expect(await page.locator("#stageFlocMeta").textContent() === "Ожидание фиксации, до тайм-аута 0 мин 47 с",
    "F before fixation is not shown");
  expect(await page.locator("#start").inputValue() === "Зафиксировать начало свёртывания", "F action is not distinct");
  await page.evaluate(() => { document.getElementById("start").click(); document.getElementById("start").click(); });
  await page.waitForFunction(() => document.getElementById("start").disabled);

  expect(commands.length === 2, "double click sent more than one F command");
  const pending = await page.evaluate(data => {
    const start = document.getElementById("start");
    const now = Date.now;
    try {
      Date.now = () => now() + 16000;
      renderTelemetry(data);
      const unknown = start.disabled;
      renderTelemetry({...data, CheeseFlocActive:true, CheeseFlocFixed:false, CheeseFlocRemainingSeconds:31});
      return [unknown, start.disabled];
    } finally { Date.now = now; }
  }, telemetry(9));
  expect(pending[0] && !pending[1], "F retry requires a fresh, explicit state after timeout");
  await page.evaluate(data => renderTelemetry(data), {...telemetry(9),
    CheeseFlocActive:true, CheeseFlocFixed:true, CheeseFlocActualSeconds:12,
    CheeseFlocMultiplierMilli:2500, CheeseFlocCutSeconds:30, CheeseFlocRemainingSeconds:18});
  expect(await page.locator("#stageFlocMeta").textContent() === "Флок 0 мин 12 с, до резки 0 мин 18 с",
    "F after fixation is not shown");
  await page.evaluate(data => renderTelemetry(data), telemetry(7));
  expect(await page.locator("#stageFlocMeta").evaluate(node => node.hidden),
    "F state remains visible outside F");
  expect(await page.locator("#start").inputValue() === "Подтвердить", "W is not a confirmation");
  await page.locator("#start").click();
  await page.evaluate(data => renderTelemetry(data), telemetry(8));
  expect(await page.locator("#start").inputValue() === "Подтвердить", "S is not a confirmation");
  await page.locator("#start").click();
  expect(commands.length === 4, "W and S confirmations did not use the existing next command");

  const exported = await page.evaluate(() => {
    var oldClick = HTMLAnchorElement.prototype.click, href = '';
    HTMLAnchorElement.prototype.click = function() { href = this.href; };
    try { SaveProgramToFile(); } finally { HTMLAnchorElement.prototype.click = oldClick; }
    return decodeURIComponent(href.split(',')[1]);
  });
  const exportedRows = exported.trim().split("\n").map(line => line.split(";"));
  const markerProgram = "N;31;91;5.1;0^0^0^0;0\n";
  await page.evaluate(marker => {
    document.getElementById("WProgram").value = marker;
    renderProgram(marker);
  }, markerProgram);
  await page.waitForFunction(marker => document.getElementById("WProgram").value === marker, markerProgram);
  await page.evaluate(text => loadFile(new File([text], "round-trip.txt", {type:"text/plain"})), exported);
  await page.waitForFunction(text => document.getElementById("WProgram").value === text, exported);
  const importedRows = await page.evaluate(() => serializeCheeseRows().trim().split("\n").map(line => line.split(";")));
  expect(importedRows.length === exportedRows.length && importedRows.every(row => row.length === 6), "import did not restore all six fields");
  expect(JSON.stringify(importedRows) === JSON.stringify(exportedRows), "export/import changed one of the six fields");

  await page.getByRole("button", {name:"Программа"}).click();
  await page.locator(".cheese-row").last().locator(".cheese-remove").click();
  await page.waitForFunction(() => document.querySelectorAll("#programRows .cheese-row").length === 9);
  const remainingTypes = await page.locator(".cheese-type").evaluateAll(nodes => nodes.map(node => node.value));
  expect(!remainingTypes.includes("L"), "remove did not delete the selected row");

  holdProgramOperation = true;
  await page.evaluate(() => {
    const postProgram = SamovarApp.postProgram;
    window.__cheeseApplyComplete = false;
    SamovarApp.postProgram = async function(form) {
      const result = await postProgram(form);
      window.__cheeseApplyComplete = true;
      return result;
    };
  });
  await heat.locator(".cheese-value2").fill("61");
  await page.locator("#setprogram").click();
  await page.waitForFunction(() => window.__cheeseOperationRequested === true);
  await heat.locator(".cheese-value2").fill("62");
  releaseProgramOperation();
  await page.waitForFunction(() => window.__cheeseApplyComplete === true);
  const pendingCheesePayload = String(posts.at(-1));
  const pendingCheeseEdit = await page.evaluate(() => {
    window.confirm = () => false;
    return {
      leave: SamovarApp.confirmLeave(),
      timeout: document.querySelector(".cheese-value2").value,
      message: JSON.parse(localStorage.getItem("samovarHistoryV2") || "[]").at(-1).msg
    };
  });
  expect(!pendingCheeseEdit.leave && pendingCheeseEdit.timeout === "62" &&
         pendingCheesePayload.includes("61") && !pendingCheesePayload.includes("62") &&
         pendingCheeseEdit.message === "Сырная программа применена.",
         "pending Cheese apply cleared newer draft or sent the wrong payload: " + JSON.stringify(pendingCheeseEdit));
  holdProgramOperation = false;

  const beforeInvalid = posts.length;
  await heat.locator(".cheese-mixer-device").selectOption("1");
  await heat.locator(".cheese-mixer-speed").fill("10");
  await page.locator("#setprogram").click();
  expect(posts.length === beforeInvalid, "invalid relay RPM reached server");
  expect((await page.locator("#request_error").textContent()).includes("этапа 1"), "invalid field error is not shown");
  await heat.locator(".cheese-mixer-speed").fill("0");

  const hold = page.locator(".cheese-row").nth(1);
  await hold.locator(".cheese-value2").fill("60");
  await hold.locator(".cheese-value3").fill("30");
  await page.locator("#setprogram").click();
  expect(posts.length === beforeInvalid, "P with total timeout shorter than hold reached server");
  await hold.locator(".cheese-value3").fill("60");

  const invalidFlocRows = [
    ["0", "60", "2.5", "0^0^0^0", "0"],
    ["32", "0", "2.5", "0^0^0^0", "0"],
    ["32", "60", "0.999", "0^0^0^0", "0"],
    ["32", "60", "4294967.296", "0^0^0^0", "0"],
    ["32", "60", "2.5", "1^10^0^0", "0"],
    ["32", "60", "2.5", "0^0^0^0", "5"]
  ];
  for (const values of invalidFlocRows) {
    expect(!await page.evaluate(row => validateCheeseRow(["F", ...row]), values),
      "invalid F row was accepted: " + values.join(";"));
  }
  expect(await page.evaluate(() => cheeseFlocMultiplierMilli(2.5005)) === 2501,
    "F multiplier does not use round-half-up");
  expect(await page.evaluate(() => cheeseFlocMultiplierMilli(4294967.295)) === 0xFFFFFFFF,
    "F uint32 maximum multiplier is rejected");
  expect(await page.evaluate(() => cheeseFlocMultiplierMilli(4294967.296)) === null,
    "F multiplier above uint32 maximum is accepted");

  const beforeBadMixerImport = await page.evaluate(() => serializeCheeseRows());
  const beforeBadMixerDraft = await page.locator("#WProgram").inputValue();
  await page.evaluate(() => loadFile(new File(["H;30;60;1;^^^;0\n"], "bad-mixer.txt", {type:"text/plain"})));
  await page.waitForFunction(() => document.getElementById("request_error").style.display !== "none");
  const afterBadMixerImport = await page.evaluate(() => serializeCheeseRows());
  expect(afterBadMixerImport === beforeBadMixerImport, "empty mixer import replaced input");
  expect(await page.locator("#WProgram").inputValue() === beforeBadMixerDraft,
    "empty mixer import replaced hidden draft");

  await page.evaluate(() => loadFile(new File(["N;30;90;5.2;0^0^0^0;0\n"], "cheese.txt", {type:"text/plain"})));
  await page.waitForFunction(() => document.querySelector(".cheese-type").value === "N");
  expect(await page.locator(".cheese-row").count() === 1, "new-format import did not replace rows");
  await page.evaluate(() => loadFile(new File(["A;30;0;0^0^0^0;0;0\n"], "old.txt", {type:"text/plain"})));
  await page.waitForFunction(() => document.getElementById("request_error").style.display !== "none");
  expect(await page.locator(".cheese-type").inputValue() === "N", "rejected old program replaced input");

  await page.locator(".cheese-value2").fill("91");
  const failedDraft = await page.evaluate(() => serializeCheeseRows());
  programPlan = "failure";
  await page.locator("#setprogram").click();
  await page.waitForFunction(() => document.getElementById("request_error").style.display !== "none");
  expect(await page.evaluate(() => serializeCheeseRows()) === failedDraft, "failed /program request discarded entered values");
  await page.evaluate(data => renderTelemetry(data), telemetry(7));
  expect(await page.locator("#stageType").textContent() === "Ручное действие", "active stage used unsaved draft instead of accepted program");

  bootstrap.program =
    "W;0.000000;30.000000;2.000000;2^222^120^6;0\n" +
    "W;0.000000;30.000000;4.000000;2^-222^120^0;0\n" +
    "D;10.000000;30.000000;7.000000;0^0^0^0;1\n";
  await page.goto(baseUrl + "/cheese.htm", {waitUntil:"load"});
  await page.waitForFunction(() => document.querySelectorAll("#programRows .cheese-row").length === 3);
  const reloadedActionCodes = await page.locator(".cheese-action-code").evaluateAll(nodes =>
    nodes.map(node => node.value));
  expect(reloadedActionCodes.join(",") === "2,4,7",
    "firmware-formatted action codes changed after reload: " + reloadedActionCodes.join(","));
  const reloadedNumbers = await page.locator("#programRows .cheese-row").last()
    .locator(".cheese-value1, .cheese-value2").evaluateAll(nodes => nodes.map(node => node.value));
  expect(reloadedNumbers.join(",") === "10,30",
    "firmware six-decimal numbers shown verbatim in fields: " + reloadedNumbers.join(","));

  bootstrap.program = "D;10;30;2;0^0^0^0;1\n";
  for (const [scheme, expected] of [["two-valves", "два клапана"], ["unavailable", "недоступно"]]) {
    bootstrap.cheeseCoolingScheme = scheme;
    await page.goto(baseUrl + "/cheese.htm", {waitUntil:"load"});
    await page.waitForFunction(() => document.querySelectorAll("#programRows .cheese-row").length === 1);
    expect(await page.locator("#cheeseCoolingScheme").textContent() === expected,
      "cooling scheme " + scheme + " is not localized");
  }

  const maxCheeseProgram = Array.from({length:30}, () => "N;30;90;5.2;0^0^0^0;0").join("\n") + "\n";
  await page.evaluate(text => loadFile(new File([text], "thirty-rows.txt", {type:"text/plain"})), maxCheeseProgram);
  await page.waitForFunction(() => document.querySelectorAll("#programRows .cheese-row").length === 30);
  await page.getByRole("button", {name:"Программа"}).click();
  await page.locator(".cheese-row").last().locator(".cheese-add").click();
  expect(await page.locator(".cheese-row").count() === 30, "editor allowed a 31st Cheese row");
  expect((await page.locator("#request_error").textContent()).includes("30"), "editor reports the wrong Cheese row limit");
  const tooManyRowsError = await page.evaluate(text => {
    try { parseCheeseProgram(text); return ""; } catch (error) { return error.message; }
  }, maxCheeseProgram + "N;30;90;5.2;0^0^0^0;0\n");
  expect(tooManyRowsError.includes("30"), "31-row Cheese import reports the wrong limit");
  await page.locator(".cheese-value2").first().fill("92");
  await page.getByRole("button", {name:"Дополнительно"}).click();
  await page.evaluate(() => { window.confirm = () => false; });
  await page.getByRole("button", {name:"Калибровка pH"}).click();
  expect(await page.evaluate(() => location.pathname) === "/cheese.htm",
         "pH navigation ignored Cancel with a dirty Cheese program");
  await page.evaluate(() => { window.confirm = () => true; });
  await Promise.all([
    page.waitForURL(baseUrl + "/calibrate_ph.htm"),
    page.getByRole("button", {name:"Калибровка pH"}).click()
  ]);

  await page.setViewportSize({width:390,height:844});
  expect(!await page.evaluate(() => document.documentElement.scrollWidth > document.documentElement.clientWidth), "mobile editor has horizontal overflow");
  expect(problems.length === 0, "console/page errors: " + problems.join("; "));
  return "ok";
}'''


def main() -> int:
    cli = shutil.which("playwright-cli")
    if not cli:
        print("playwright-cli is required for the cheese UI browser gate")
        return 1
    with tempfile.TemporaryDirectory(prefix="samovar-cheese-ui-") as temp_dir:
        temp = Path(temp_dir)
        site = temp / "site"
        render_site(site)
        server = http.server.ThreadingHTTPServer(
            ("127.0.0.1", 0), functools.partial(QuietHandler, directory=str(site))
        )
        thread = threading.Thread(target=server.serve_forever, daemon=True)
        thread.start()
        session = f"samovar-cheese-ui-{os.getpid()}"
        opened = False
        error = None
        try:
            config = temp / "playwright.json"
            config.write_text(json.dumps({"browser": {"browserName": "chromium", "launchOptions": {"chromiumSandbox": False}}}), encoding="utf-8")
            run_cli(cli, session, ["open", f"--config={config}"], temp, 30)
            opened = True
            code = BROWSER_TEST.replace("__BASE_URL__", json.dumps(f"http://127.0.0.1:{server.server_port}")).replace("__BOOTSTRAP__", json.dumps(BOOTSTRAP))
            run_cli(cli, session, ["run-code", code], temp, 60)
        except (OSError, RuntimeError) as caught:
            error = str(caught)
        finally:
            if opened:
                run_cli(cli, session, ["close"], temp, 30, check=False)
            server.shutdown()
            server.server_close()
            thread.join(timeout=5)
    if error:
        print(f"cheese UI browser gate failed: {error}")
        return 1
    print("cheese UI browser contract passed")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
