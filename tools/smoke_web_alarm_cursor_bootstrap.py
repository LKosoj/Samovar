#!/usr/bin/env python3
"""Behavioral check for the /ajax message-cursor bootstrap + heater-alarm siren.

Executes the real data/app.js in a Node vm context (fetch/DOM/localStorage/Audio
stubbed) so the assertions exercise SamovarApp.pollAjax()/removeLastMessage()
exactly as shipped, not a regex-pinned reflection of the source text. Covers two
bugs fixed together:

  (a) A fresh page load (messageCursor == 0) must not replay the up-to-32-entry
      backlog of the runtime event ring one message per 2s poll - it must jump
      straight to the ring's current end (mirrors reset_lua_message_cursor()).
  (b) The alarm siren tracks the hardware latch (heaterAlarmLatched) and a
      confirmed connection loss. The latch reason lives in heaterAlarmReason
      (same lifetime as the latch: until ESP reboot) so the operator still sees
      why heat is blocked after the event ring has overwritten the original
      SendMsg. A live message_0 toast (sensor error, detector, ...) is shown
      in the message list but must not loop alarm.mp3 by itself; otherwise
      opening the page with UseBBuzzer=1 and a leftover TSA error screams
      immediately. "Обрыв связи!" is a connection-loss alarm, not a leftover
      toast, and must sound while the page is offline.
"""
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]

DRIVER = r'''
"use strict";
const fs = require("fs");
const vm = require("vm");

const appPath = process.argv[2];
const appSource = fs.readFileSync(appPath, "utf8");

const failures = [];
function check(condition, message) {
  if (!condition) failures.push(message);
}

function freshEnv() {
  const storage = {};
  const rootClasses = new Set();
  function makeElement() {
    return {
      style: {}, dataset: {}, innerHTML: "", scrollTop: 0, scrollHeight: 0, open: false,
      querySelector: function () { return { disabled: false }; },
      showModal: function () { this.open = true; },
      close: function () { this.open = false; },
      setAttribute: function () {},
      getAttribute: function () { return null; },
      removeAttribute: function () {},
    };
  }
  // Пред-созданы как в реальном DOM: реальные .htm уже содержат #messagesBox/#messages
  // до загрузки app.js, поэтому byId() их только находит, а не лениво создаёт.
  const elements = { messagesBox: makeElement(), messages: makeElement() };
  function AudioStub() {
    this.loop = false;
    this.preload = "";
    this.autoplay = false;
    this.currentTime = 0;
    this.playing = false;
    AudioStub.instances.push(this);
  }
  AudioStub.instances = [];
  AudioStub.prototype.play = function () {
    this.playing = true;
    return Promise.resolve();
  };
  AudioStub.prototype.pause = function () {
    this.playing = false;
  };

  const env = {
    window: {
      addEventListener: function () {},
      matchMedia: function () { return { matches: false }; },
    },
    document: {
      getElementById: function (id) {
        if (!elements[id]) elements[id] = makeElement();
        return elements[id];
      },
      documentElement: {
        classList: {
          add: function (name) { rootClasses.add(name); },
          remove: function (name) { rootClasses.delete(name); },
          contains: function (name) { return rootClasses.has(name); },
        },
      },
      body: { inert: false, getAttribute: function () { return null; } },
      querySelector: function () { return null; },
      querySelectorAll: function () { return []; },
      activeElement: null,
      addEventListener: function () {},
      removeEventListener: function () {},
    },
    localStorage: {
      getItem: function (key) {
        return Object.prototype.hasOwnProperty.call(storage, key) ? storage[key] : null;
      },
      setItem: function (key, value) {
        storage[key] = String(value);
      },
    },
    Audio: AudioStub,
    getComputedStyle: function () {
      return { getPropertyValue: function () { return ""; } };
    },
    // Тосты аварий (message_0) теперь спрашивают подтверждение перед скрытием
    // (см. app.js removeLastMessage), чтобы случайный тап не гасил сирену вместе
    // с сообщением. В headless-браузере confirm() нет - эмулируем реального
    // пользователя, который подтверждает закрытие, чтобы сценарий по-прежнему
    // проверял поведение removeLastMessage() после подтверждённого закрытия.
    confirm: function () { return true; },
    console: console,
    setTimeout: setTimeout,
    clearTimeout: clearTimeout,
    AbortController: AbortController,
  };
  return { env: env, elements: elements, audio: AudioStub.instances, rootClasses: rootClasses };
}

function loadApp(fetchImpl, now) {
  const fresh = freshEnv();
  fresh.env.fetch = fetchImpl;
  if (now) fresh.env.Date = class extends Date { static now() { return now(); } };
  const context = vm.createContext(fresh.env);
  vm.runInContext(appSource, context, { filename: "app.js" });
  return { app: context.window.SamovarApp, elements: fresh.elements, audio: fresh.audio,
    rootClasses: fresh.rootClasses };
}

function makeFetch(responses) {
  let index = 0;
  const calls = [];
  const fetchImpl = function (url) {
    calls.push(url);
    const body = responses[Math.min(index, responses.length - 1)];
    index++;
    return Promise.resolve({
      ok: true,
      status: 200,
      json: function () { return Promise.resolve(body); },
    });
  };
  fetchImpl.calls = calls;
  return fetchImpl;
}

const noopRender = function () {};

async function scenarioBootstrapSkipsBacklogText() {
  const fetchImpl = makeFetch([
    { events: [{ messageSequence: 3, Msg: "old backlog message", msglvl: 2 }],
      heaterAlarmLatched: 0, heaterAlarmReason: '', latestMessageSequence: 5 },
  ]);
  const { app, elements } = loadApp(fetchImpl);
  const ok = await app.pollAjax(noopRender);
  check(ok, "bootstrap poll must report success");
  check(elements.messages.innerHTML === "",
    "bootstrap must not render the ring backlog as a live message");

  await app.pollAjax(noopRender);
  check(fetchImpl.calls[1].indexOf("messageCursor=5") !== -1,
    "bootstrap must jump the cursor straight to latestMessageSequence, " +
    "not replay the backlog one entry at a time (got: " + fetchImpl.calls[1] + ")");
}

async function scenarioBootstrapDoesNotSoundStaleAlarm() {
  const fetchImpl = makeFetch([
    { events: [{ messageSequence: 3, Msg: "STALE ALARM must not resound", msglvl: 0 }],
      heaterAlarmLatched: 0, heaterAlarmReason: '', latestMessageSequence: 5 },
  ]);
  const { app, audio } = loadApp(fetchImpl);
  await app.pollAjax(noopRender);
  check(audio.length === 1 && audio[0].playing === false,
    "a replayed backlog ALARM_MSG must not trigger the siren");
}

async function scenarioHardwareLatchSoundsWithoutAnyMessage() {
  const reason = "Аварийное отключение! Прекращена подача воды.";
  const fetchImpl = makeFetch([
    { heaterAlarmLatched: 1, heaterAlarmReason: reason, latestMessageSequence: 0 },
  ]);
  const { app, audio, elements } = loadApp(fetchImpl);
  await app.pollAjax(noopRender);
  check(elements.messages.innerHTML.indexOf(reason) !== -1,
    "защёлка обязана показать heaterAlarmReason даже когда кольцо пусто " +
    "(причина не живёт только в вытесняемом SendMsg)");
  check(elements.messages.innerHTML.indexOf("Нагрев заблокирован до перезагрузки контроллера") !== -1,
    "причина защёлки без живого сообщения обязана пояснять, что это запомненная авария " +
    "(страница могла открыться уже в другом режиме)");
  check(audio.length === 1 && audio[0].playing === true,
    "heaterAlarmLatched=1 must sound the siren even with an empty event ring " +
    "(covers reload/second-tab mid-alarm)");
}

async function scenarioLiveAlarmMessageStillSounds() {
  const fetchImpl = makeFetch([
    { events: [{ messageSequence: 1, Msg: "bootstrap filler", msglvl: 2 }],
      heaterAlarmLatched: 0, heaterAlarmReason: '', latestMessageSequence: 1 },
    { events: [{ messageSequence: 2, Msg: "Сработал датчик захлёба!", msglvl: 0 }],
      heaterAlarmLatched: 0, heaterAlarmReason: '', latestMessageSequence: 2 },
  ]);
  const { app, audio, elements } = loadApp(fetchImpl);
  await app.pollAjax(noopRender);
  await app.pollAjax(noopRender);
  check(elements.messages.innerHTML.indexOf("message_0") !== -1,
    "a genuine live ALARM_MSG must still render (non-regression)");
  check(audio.length === 0 || audio[0].playing !== true,
    "a live ALARM_MSG toast must not loop the siren unless heaterAlarmLatched is set");
}

async function scenarioFirstEventEverOnEmptyRingIsNotSwallowed() {
  const fetchImpl = makeFetch([
    // Кольцо пустое: сервер не отдаёт событие, latestMessageSequence = 0.
    { heaterAlarmLatched: 0, heaterAlarmReason: '', latestMessageSequence: 0 },
    // Первое в жизни устройства событие - авария, которая НЕ взводит аппаратную
    // защёлку, поэтому существует только как текст сообщения.
    { events: [{ messageSequence: 1, Msg: "Сработал датчик захлёба!", msglvl: 0 }],
      heaterAlarmLatched: 0, heaterAlarmReason: '', latestMessageSequence: 1 },
  ]);
  const { app, audio, elements } = loadApp(fetchImpl);
  await app.pollAjax(noopRender);
  check(elements.messages.innerHTML === "",
    "пустое кольцо на бутстрапе не должно ничего рендерить");

  await app.pollAjax(noopRender);
  check(elements.messages.innerHTML.indexOf("Сработал датчик захлёба!") !== -1,
    "первое в жизни устройства событие обязано отображаться: бутстрап считается " +
    "выполненным по флагу, а не по messageCursor === 0, иначе на пустом кольце " +
    "курсор остаётся нулевым и первое событие молча съедается");
  check(elements.messages.innerHTML.indexOf("разрыв") === -1,
    "sequence 1 после пустого кольца - это не разрыв последовательности");
  check(audio.length === 0 || audio[0].playing !== true,
    "первое событие-авария без heaterAlarmLatched не включает сирену");
}

async function scenarioLatchReasonDoesNotDuplicateLiveMessage() {
  const reason = "Аварийное отключение! Сыр: нет данных датчика куба";
  const fetchImpl = makeFetch([
    { events: [{ messageSequence: 1, Msg: "bootstrap filler", msglvl: 2 }],
      heaterAlarmLatched: 0, heaterAlarmReason: '', latestMessageSequence: 1 },
    { events: [{ messageSequence: 2, Msg: reason, msglvl: 0 }],
      heaterAlarmLatched: 1, heaterAlarmReason: reason, latestMessageSequence: 2 },
  ]);
  const { app, elements } = loadApp(fetchImpl);
  await app.pollAjax(noopRender);
  await app.pollAjax(noopRender);
  check(elements.messages.innerHTML.split(reason).length === 2,
    "живое сообщение об аварии уже на экране - причина защёлки не дублируется");
}

async function scenarioDismissingToastKeepsSirenWhileLatched() {
  const fetchImpl = makeFetch([
    { events: [{ messageSequence: 1, Msg: "bootstrap filler", msglvl: 2 }],
      heaterAlarmLatched: 0, heaterAlarmReason: '', latestMessageSequence: 1 },
    { events: [{ messageSequence: 2, Msg: "Сработал датчик захлёба!", msglvl: 0 }],
      heaterAlarmLatched: 0, heaterAlarmReason: '', latestMessageSequence: 2 },
    // Аппаратный latch сработал уже после того, как тост показан.
    { heaterAlarmLatched: 1, heaterAlarmReason: 'Аварийное отключение! Прекращена подача воды.', latestMessageSequence: 2 },
  ]);
  const { app, audio, elements } = loadApp(fetchImpl);
  await app.pollAjax(noopRender);
  await app.pollAjax(noopRender);
  await app.pollAjax(noopRender);
  app.removeLastMessage();
  app.removeLastMessage();
  check(elements.messagesBox.style.display === "none",
    "dismissing the toasts must hide the message box");
  check(audio.length === 1 && audio[0].playing === true,
    "dismissing the toast must NOT silence the siren while heaterAlarmLatched " +
    "is still true (hardware alarm outlives the toast)");
}

async function scenarioBatchDeliversConsecutiveEventsWithoutGap() {
  const logs = [];
  const fetchImpl = makeFetch([
    { heaterAlarmLatched: 0, heaterAlarmReason: '', latestMessageSequence: 0 },
    {
      crnt_tm: "12:00:01",
      events: [
        { Msg: "lua console pair", msglvl: 2, messageSequence: 1 },
        { LogMsg: "lua log pair", messageSequence: 2 },
        { Msg: "lua operator msg", msglvl: 1, messageSequence: 3 }
      ],
      heaterAlarmLatched: 0, heaterAlarmReason: '', latestMessageSequence: 3
    },
    { heaterAlarmLatched: 0, heaterAlarmReason: '', latestMessageSequence: 3 }
  ]);
  const { app, elements } = loadApp(fetchImpl);
  const nativeLog = console.log;
  console.log = function () {
    logs.push(Array.from(arguments).join(" "));
    nativeLog.apply(console, arguments);
  };
  try {
    await app.pollAjax(noopRender);
    await app.pollAjax(noopRender);
    await app.pollAjax(noopRender);
  } finally {
    console.log = nativeLog;
  }
  check(elements.messages.innerHTML.indexOf("lua console pair") !== -1,
    "batch must deliver the first Msg of the poll");
  check(elements.messages.innerHTML.indexOf("lua operator msg") !== -1,
    "batch must deliver later Msg events from the same poll");
  check(logs.some(function (line) { return line.indexOf("lua log pair") !== -1; }),
    "batch must deliver LogMsg from the same poll");
  check(elements.messages.innerHTML.indexOf("разрыв") === -1,
    "consecutive events in one poll must not report a sequence gap");
  check(fetchImpl.calls[2].indexOf("messageCursor=3") !== -1,
    "after a 3-event batch the next poll must advance the cursor to 3 (got: " +
    fetchImpl.calls[2] + ")");
}

async function scenarioTypedPairDisplaysHumanTextOnly() {
  const typedResume = "@P1;s=6AA3CDEF;b=54477DF9;p=0000000B;e=E;m=0;r=0D;q=01;o=00;t=0000000001D0619A;u=6AA44E4B|Отбор возобновлён";
  const typedWarning = "Предупреждение! @P1;s=6AA3CDEF;b=54477DF9;p=0000000C;e=E;m=0;r=0D;q=01;o=01;t=0000000001D0619B|Отбор остановлен";
  const malformed = "@P1;s=BAD|Не обрезать";
  const fetchImpl = makeFetch([
    { heaterAlarmLatched: 0, heaterAlarmReason: '', latestMessageSequence: 0 },
    {
      events: [
        { messageSequence: 1, Msg: typedResume, msglvl: 2 },
        { messageSequence: 2, Msg: typedWarning, msglvl: 1 },
        { messageSequence: 3, Msg: malformed, msglvl: 2 }
      ],
      heaterAlarmLatched: 0, heaterAlarmReason: '', latestMessageSequence: 3
    }
  ]);
  const { app, elements } = loadApp(fetchImpl);
  await app.pollAjax(noopRender);
  await app.pollAjax(noopRender);
  check(elements.messages.innerHTML.indexOf("Отбор возобновлён") !== -1,
    "typed @P1 message must display its human-readable text");
  check(elements.messages.innerHTML.indexOf("Предупреждение! Отбор остановлен") !== -1,
    "typed @P1 warning must preserve its visible warning prefix");
  check(elements.messages.innerHTML.indexOf("@P1;s=6AA3CDEF") === -1,
    "valid typed @P1 metadata must not be visible in the message list");
  check(elements.messages.innerHTML.indexOf(malformed) !== -1,
    "malformed @P1 text must remain unchanged instead of being truncated");
}

async function scenarioSiteEventTagIsHidden() {
  const hops = "@H1|Засыпьте хмель!";
  const line = "@L1;n=03;v=02|Программа: старт строки  №3, отбор в ёмкость 2";
  const fetchImpl = makeFetch([
    { heaterAlarmLatched: 0, heaterAlarmReason: '', latestMessageSequence: 0 },
    {
      events: [
        { messageSequence: 1, Msg: hops, msglvl: 2 },
        { messageSequence: 2, Msg: line, msglvl: 2 }
      ],
      heaterAlarmLatched: 0, heaterAlarmReason: '', latestMessageSequence: 2
    }
  ]);
  const { app, elements } = loadApp(fetchImpl);
  await app.pollAjax(noopRender);
  await app.pollAjax(noopRender);
  check(elements.messages.innerHTML.indexOf("Засыпьте хмель!") !== -1 &&
        elements.messages.innerHTML.indexOf("@H1|") === -1,
    "@H1 tag must be hidden, hop text shown");
  check(elements.messages.innerHTML.indexOf("Программа: старт строки  №3, отбор в ёмкость 2") !== -1 &&
        elements.messages.innerHTML.indexOf("@L1;") === -1,
    "@L1 tag with fields must be hidden, line text shown");
}

async function scenarioEspRebootDoesNotWarnSequenceGap() {
  const fetchImpl = makeFetch([
    {
      events: [{ messageSequence: 50, Msg: "pre-reboot backlog", msglvl: 2 }],
      heaterAlarmLatched: 0, heaterAlarmReason: '', latestMessageSequence: 50
    },
    {
      events: [
        { messageSequence: 1, Msg: "после перезагрузки", msglvl: 2 },
        { messageSequence: 2, Msg: "второе после ребута", msglvl: 2 }
      ],
      heaterAlarmLatched: 0, heaterAlarmReason: '', latestMessageSequence: 2
    }
  ]);
  const { app, elements } = loadApp(fetchImpl);
  await app.pollAjax(noopRender);
  await app.pollAjax(noopRender);
  check(elements.messages.innerHTML.indexOf("разрыв") === -1,
    "живой курсор после перезагрузки ESP (50→1) не должен считаться разрывом очереди");
  check(elements.messages.innerHTML.indexOf("после перезагрузки") !== -1,
    "сообщения нового прогона после ребута должны отображаться");
}

async function scenarioConnectionLossSoundsSiren() {
  let now = 1000;
  const { app, audio, elements, rootClasses } = loadApp(makeFetch([
    { heaterAlarmLatched: 0, heaterAlarmReason: '', latestMessageSequence: 0 },
  ]), () => now);
  app.setSoundEnabled(true);
  now += 19999;
  for (let i = 0; i < 10; i++) app.setConnectionError();
  check(audio.length === 0 || audio[0].playing !== true,
    "repeated failures must not sound the siren before 20 seconds");
  ++now;
  app.setConnectionError();
  check(elements.messages.innerHTML.indexOf("Обрыв связи") !== -1,
    "20 seconds without data must show the connection-loss toast");
  check(audio.length === 1 && audio[0].playing === true,
    "confirmed connection loss must loop the siren when the browser buzzer is on");
  await new Promise(function (resolve) { setTimeout(resolve, 150); });
  check(rootClasses.has("connection-lost"),
    "confirmed connection loss must disable the page through html.connection-lost");
  app.removeLastMessage();
  check(audio[0].playing === true,
    "dismissing the connection-loss toast must not silence the siren while still offline");
  app.setConnectionOk();
  check(audio[0].playing === false,
    "restored connection must stop the siren unless heaterAlarmLatched is set");
  check(!rootClasses.has("connection-lost"),
    "restored connection must re-enable the page");
}

async function scenarioMessagesDomStableOnUnchangedPoll() {
  const fetchImpl = makeFetch([
    { heaterAlarmLatched: 0, heaterAlarmReason: '', latestMessageSequence: 0 },
    { events: [{ messageSequence: 1, Msg: "Первое сообщение", msglvl: 2 }],
      heaterAlarmLatched: 0, heaterAlarmReason: '', latestMessageSequence: 1 },
    { heaterAlarmLatched: 0, heaterAlarmReason: '', latestMessageSequence: 1 },
  ]);
  const { app, elements } = loadApp(fetchImpl);
  let innerHtmlWrites = 0;
  let scrollTopWrites = 0;
  let rawHtml = elements.messages.innerHTML;
  let rawScrollTop = elements.messagesBox.scrollTop;
  Object.defineProperty(elements.messages, "innerHTML", {
    get: function () { return rawHtml; },
    set: function (value) { innerHtmlWrites += 1; rawHtml = value; },
    configurable: true,
  });
  Object.defineProperty(elements.messagesBox, "scrollTop", {
    get: function () { return rawScrollTop; },
    set: function (value) { scrollTopWrites += 1; rawScrollTop = value; },
    configurable: true,
  });
  await app.pollAjax(noopRender);
  await app.pollAjax(noopRender);
  const writesAfterEvent = innerHtmlWrites;
  const scrollAfterEvent = scrollTopWrites;
  check(writesAfterEvent > 0, "new message must render into #messages");
  await app.pollAjax(noopRender);
  check(innerHtmlWrites === writesAfterEvent,
    "unchanged poll must not rebuild #messages innerHTML (before=" + writesAfterEvent + ", after=" + innerHtmlWrites + ")");
  check(scrollTopWrites === scrollAfterEvent,
    "unchanged poll must not reset #messagesBox scrollTop (before=" + scrollAfterEvent + ", after=" + scrollTopWrites + ")");
}

async function scenarioMessagesCappedAtLimit() {
  const { app, elements } = loadApp(makeFetch([
    { heaterAlarmLatched: 0, heaterAlarmReason: '', latestMessageSequence: 0 },
  ]));
  for (let i = 1; i <= 210; i++) {
    app.notify("msg-" + i + "-end", 2);
  }
  check(elements.messages.innerHTML.indexOf("msg-1-end") === -1 &&
        elements.messages.innerHTML.indexOf("msg-10-end") === -1,
    "oldest messages beyond MESSAGE_LIMIT=200 must be dropped");
  check(elements.messages.innerHTML.indexOf("msg-11-end") !== -1 &&
        elements.messages.innerHTML.indexOf("msg-210-end") !== -1,
    "latest 200 messages must be retained");
}

async function scenarioLocalStorageThrowSafety() {
  const fresh = freshEnv();
  fresh.env.fetch = makeFetch([]);
  fresh.env.document.documentElement.setAttribute = function () {};
  fresh.env.document.documentElement.removeAttribute = function () {};
  fresh.env.document.documentElement.getAttribute = function () { return "light"; };
  fresh.env.localStorage = {
    getItem: function () { throw new Error("SecurityError"); },
    setItem: function () { throw new Error("QuotaExceededError"); },
  };
  const context = vm.createContext(fresh.env);
  vm.runInContext(appSource, context, { filename: "app.js" });
  const app = context.window.SamovarApp;
  let threw = false;
  try {
    app.initTheme({ implicitSystemTheme: false });
    app.toggleTheme();
    app.addMessage("storage throw safe", 2);
    app.clearHistory();
  } catch (err) {
    threw = true;
  }
  check(!threw, "initTheme/toggleTheme/saveHistory/clearHistory must not throw when localStorage throws");
}

async function scenarioStartPollLoopRecoversFromThrow() {
  const fresh = freshEnv();
  const timers = [];
  let stopped = false;
  fresh.env.fetch = makeFetch([]);
  fresh.env.setTimeout = function (fn, ms) {
    if (stopped) return 0;
    const id = setTimeout(fn, ms);
    timers.push(id);
    return id;
  };
  const context = vm.createContext(fresh.env);
  vm.runInContext(appSource, context, { filename: "app.js" });
  const app = context.window.SamovarApp;
  let calls = 0;
  let secondRun;
  const done = new Promise(function (resolve) { secondRun = resolve; });
  app.startPollLoop(async function () {
    calls += 1;
    if (calls === 1) throw new Error("transient poll error");
    if (calls === 2) secondRun();
  }, 15);
  try {
    await Promise.race([
      done,
      new Promise(function (_, reject) { setTimeout(function () { reject(new Error("pollLoop stalled")); }, 500); }),
    ]);
  } finally {
    stopped = true;
    timers.forEach(function (id) { clearTimeout(id); });
  }
  check(calls >= 2, "startPollLoop must reschedule after callback throws");
}

async function main() {
  await scenarioBootstrapSkipsBacklogText();
  await scenarioBootstrapDoesNotSoundStaleAlarm();
  await scenarioHardwareLatchSoundsWithoutAnyMessage();
  await scenarioLiveAlarmMessageStillSounds();
  await scenarioFirstEventEverOnEmptyRingIsNotSwallowed();
  await scenarioLatchReasonDoesNotDuplicateLiveMessage();
  await scenarioDismissingToastKeepsSirenWhileLatched();
  await scenarioBatchDeliversConsecutiveEventsWithoutGap();
  await scenarioTypedPairDisplaysHumanTextOnly();
  await scenarioSiteEventTagIsHidden();
  await scenarioEspRebootDoesNotWarnSequenceGap();
  await scenarioConnectionLossSoundsSiren();
  await scenarioMessagesDomStableOnUnchangedPoll();
  await scenarioMessagesCappedAtLimit();
  await scenarioLocalStorageThrowSafety();
  await scenarioStartPollLoopRecoversFromThrow();

  if (failures.length) {
    for (const message of failures) console.error("FAIL: " + message);
    process.exit(1);
  }
  console.log("web alarm cursor bootstrap smoke passed (16 scenarios)");
}

main().catch(function (err) {
  console.error("FAIL: uncaught error: " + (err && err.stack ? err.stack : err));
  process.exit(1);
});
'''


def run_driver(app_js_path: Path) -> subprocess.CompletedProcess:
    node = shutil.which("node")
    if not node:
        print("FAIL: node executable not found on PATH", file=sys.stderr)
        raise SystemExit(1)
    with tempfile.TemporaryDirectory(prefix="samovar-alarm-bootstrap-") as tmp:
        driver_path = Path(tmp) / "driver.js"
        driver_path.write_text(DRIVER, encoding="utf-8")
        return subprocess.run(
            [node, str(driver_path), str(app_js_path)],
            cwd=ROOT,
            capture_output=True,
            text=True,
            check=False,
        )


def main() -> int:
    app_js_path = ROOT / "data_raw" / "app.js"
    if len(sys.argv) > 1:
        app_js_path = Path(sys.argv[1]).resolve()
    if not app_js_path.exists():
        print(f"FAIL: {app_js_path} not found", file=sys.stderr)
        return 1

    result = run_driver(app_js_path)
    if result.stdout:
        print(result.stdout, end="" if result.stdout.endswith("\n") else "\n")
    if result.returncode != 0:
        if result.stderr:
            print(result.stderr, end="" if result.stderr.endswith("\n") else "\n", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
