import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import { dirname, join } from "node:path";
import test from "node:test";
import { fileURLToPath } from "node:url";
import vm from "node:vm";

const testDirectory = dirname(fileURLToPath(import.meta.url));
export const repoRoot = join(testDirectory, "..", "..");

export const GET_COMMANDS = [
  "vehicle.getTrafficDensity",
  "vehicle.getDisableParticles",
  "vehicle.getAlwaysSkidMarks",
  "world.getNoWaterPhysics",
];

const DEFAULT_ORIGINALS = {
  "vehicle.getTrafficDensity": 1,
  "vehicle.getDisableParticles": false,
  "vehicle.getAlwaysSkidMarks": false,
  "world.getNoWaterPhysics": false,
};

const DEFAULT_PLAYER = {
  valid: true,
  health: 100,
  armour: 50,
  money: 1234,
  wantedLevel: 2,
  x: 12.5,
  y: 34.25,
  z: 8.75,
};

const DEFAULT_VEHICLE = {
  id: 42,
  modelId: 150,
  health: 900,
  lights: true,
  locked: false,
  visible: true,
};

const DEFAULT_WORLD = {
  hour: 12,
  minute: 30,
  weather: 4,
  gravity: 9.8,
};

export function readPlugin(relativeEntry) {
  return readFileSync(join(repoRoot, relativeEntry), "utf8");
}

export function allControls(spec) {
  return spec.pages.flatMap((page) => page.sections.flatMap((section) => section.controls));
}

export function controlById(spec, id) {
  const control = allControls(spec).find((item) => item.id === id);
  assert.ok(control, `missing control: ${id}`);
  return control;
}

export function uiStrings(source) {
  const values = [];
  for (const match of source.matchAll(/\b(?:label|title|subtitle|hint|placeholder)\s*:\s*"((?:[^"\\]|\\.)*)"/g)) {
    values.push(match[1]);
  }
  return values;
}

function snapshotFrom(state) {
  const snapshot = {
    worldReady: state.worldReady,
    menuVisible: state.menuVisible,
    frameDelta: state.frameDelta,
  };
  if (!state.worldReady) return snapshot;
  snapshot.player = structuredClone(state.player);
  snapshot.vehicle = structuredClone(state.vehicle);
  snapshot.world = structuredClone(state.world);
  return snapshot;
}

export function createHarness(relativeEntry, options = {}) {
  const source = options.source ?? readPlugin(relativeEntry);
  let clock = options.clock ?? 1_000_000;
  let nextTimerId = 1;

  const originals = { ...DEFAULT_ORIGINALS, ...options.originals };
  const supported = new Set(options.supported ?? GET_COMMANDS);
  const state = {
    worldReady: options.worldReady ?? false,
    menuVisible: false,
    frameDelta: 1 / 60,
    player: structuredClone(options.player ?? DEFAULT_PLAYER),
    vehicle: structuredClone(options.vehicle ?? DEFAULT_VEHICLE),
    world: structuredClone(options.world ?? DEFAULT_WORLD),
    ...options.state,
  };
  const keys = new Map(Object.entries(options.keys ?? {}));
  const stored = structuredClone(options.storage ?? {});

  const invokes = [];
  const invokedMessages = [];
  const storageWrites = [];
  const logs = [];
  const messages = [];
  const overlayCalls = [];
  const notifyCalls = [];
  const mounted = [];
  const valueBindings = new Map();
  const textBindings = new Map();
  const actionBindings = new Map();
  const timers = new Map();
  const timersCreated = [];
  const clearedTimers = [];
  const readCalls = [];

  let snapshotCalls = 0;
  let displaySizeCalls = 0;
  let showCount = 0;
  let hideCount = 0;
  let unmountCount = 0;
  let runtimeStatsCalls = 0;
  let memoryBytesCalls = 0;

  class FakeDate extends Date {
    static now() {
      return clock;
    }
  }

  const runtimeMemory = options.memoryBytes ?? 12 * 1024 * 1024;

  function schedule(callback, delayMs, repeat) {
    assert.equal(typeof callback, "function", "timer callback must be a function");
    if (timers.size >= 256) throw new RangeError("too many timers");
    const delay = Math.max(1, Number(delayMs) || 1);
    const timer = {
      id: nextTimerId,
      callback,
      delay,
      repeat,
      due: clock + delay,
    };
    nextTimerId += 1;
    timers.set(timer.id, timer);
    timersCreated.push({ id: timer.id, delay, repeat });
    return timer.id;
  }

  function clearTimer(id) {
    const numericId = Number(id);
    if (timers.delete(numericId)) clearedTimers.push(numericId);
  }

  function advance(milliseconds) {
    const end = clock + Math.max(0, milliseconds);
    for (;;) {
      let next = null;
      for (const timer of timers.values()) {
        if (timer.due > end) continue;
        if (!next || timer.due < next.due) next = timer;
      }
      if (!next) break;
      clock = next.due;
      if (next.repeat) {
        next.due += next.delay;
      } else {
        timers.delete(next.id);
      }
      next.callback();
    }
    clock = end;
  }

  const xbase = {
    version: "测试运行时",
    apiVersion: 1,
    log: {
      info: (message) => logs.push({ level: "info", message: String(message) }),
      warn: (message) => logs.push({ level: "warn", message: String(message) }),
      error: (message) => logs.push({ level: "error", message: String(message) }),
    },
    storage: {
      get: (key) => (stored[key] === undefined ? undefined : structuredClone(stored[key])),
      set: (key, value) => {
        const copy = structuredClone(value);
        stored[key] = copy;
        storageWrites.push({ key, value: structuredClone(copy) });
      },
    },
    timers: {
      setTimeout: (callback, delayMs) => schedule(callback, delayMs, false),
      setInterval: (callback, delayMs) => schedule(callback, delayMs, true),
      clearTimeout: clearTimer,
      clearInterval: clearTimer,
    },
    runtime: {
      stats: () => {
        runtimeStatsCalls += 1;
        return {
          memoryBytes: runtimeMemory,
          lastCallbackMs: 0.4,
          overBudgetCount: 0,
          state: "loaded",
          ...options.runtimeStats,
        };
      },
      memoryBytes: () => {
        memoryBytesCalls += 1;
        return runtimeMemory;
      },
    },
    game: {
      snapshot: () => {
        snapshotCalls += 1;
        return snapshotFrom(state);
      },
      read: (key) => {
        readCalls.push(key);
        const snapshot = snapshotFrom(state);
        if (key === undefined || key === null || key === "") return snapshot;
        return snapshot[key];
      },
      invoke: (command, args) => {
        const call = {
          command,
          args: args === undefined ? undefined : structuredClone(args),
        };
        invokes.push(call);
        if (command === "host.message") {
          invokedMessages.push(String(args?.text ?? ""));
          return { ok: true };
        }
        if (GET_COMMANDS.includes(command)) {
          if (!supported.has(command)) {
            throw new Error(`Unsupported: capability is not available on this game/backend`);
          }
          return { value: originals[command] };
        }
        return { ok: true };
      },
    },
    input: {
      isDown: (key) => keys.get(Number(key)) === true,
    },
    panel: {
      mount: (spec) => mounted.push(structuredClone(spec)),
      unmount: () => {
        unmountCount += 1;
      },
      bindValue: (id, read, write) => valueBindings.set(id, { read, write }),
      bindText: (id, read, write) => textBindings.set(id, { read, write }),
      bindAction: (id, action) => actionBindings.set(id, action),
      notify: (id, value) => notifyCalls.push({ kind: "value", id, value }),
      notifyText: (id, value) => notifyCalls.push({ kind: "text", id, value }),
      show: () => {
        showCount += 1;
      },
      hide: () => {
        hideCount += 1;
      },
    },
    overlay: {
      text: (x, y, color, value) => overlayCalls.push({
        name: "text",
        args: [x, y, color, value],
      }),
      rectFilled: (x1, y1, x2, y2, color) => overlayCalls.push({
        name: "rectFilled",
        args: [x1, y1, x2, y2, color],
      }),
      rect: (x1, y1, x2, y2, color, thickness) => overlayCalls.push({
        name: "rect",
        args: [x1, y1, x2, y2, color, thickness],
      }),
      line: (x1, y1, x2, y2, color, thickness) => overlayCalls.push({
        name: "line",
        args: [x1, y1, x2, y2, color, thickness],
      }),
      displaySize: () => {
        displaySizeCalls += 1;
        return options.displaySize ?? { width: 1920, height: 1080 };
      },
    },
    host: {
      message: (value) => messages.push(String(value)),
    },
  };

  const context = vm.createContext({ xbase, Date: FakeDate, console });
  new vm.Script(source, { filename: relativeEntry }).runInContext(context);
  const plugin = context.XBasePlugin;
  assert.equal(typeof plugin, "object", `${relativeEntry} must publish XBasePlugin`);

  const commands = () => invokes.map((call) => call.command);
  const setCalls = (command) => invokes.filter((call) => call.command === command);
  const settings = () => stored.settings;
  const lastMounted = () => mounted.at(-1);

  return {
    plugin,
    source,
    state,
    invokes,
    invokedMessages,
    storageWrites,
    logs,
    messages,
    overlayCalls,
    notifyCalls,
    mounted,
    valueBindings,
    textBindings,
    actionBindings,
    timers,
    timersCreated,
    clearedTimers,
    readCalls,
    commands,
    setCalls,
    settings,
    lastMounted,
    get snapshotCalls() {
      return snapshotCalls;
    },
    get displaySizeCalls() {
      return displaySizeCalls;
    },
    get showCount() {
      return showCount;
    },
    get hideCount() {
      return hideCount;
    },
    get unmountCount() {
      return unmountCount;
    },
    get runtimeStatsCalls() {
      return runtimeStatsCalls;
    },
    get memoryBytesCalls() {
      return memoryBytesCalls;
    },
    setWorldReady(value) {
      state.worldReady = value;
    },
    setKeyDown(key, value = true) {
      keys.set(Number(key), value);
    },
    setFrameDelta(value) {
      state.frameDelta = value;
    },
    setScene(next) {
      if (next.player) state.player = structuredClone(next.player);
      if (next.vehicle) state.vehicle = structuredClone(next.vehicle);
      if (next.world) state.world = structuredClone(next.world);
    },
    advance,
    tick(deltaSeconds = 1 / 60) {
      plugin.onFrame(deltaSeconds);
    },
    runAction(id) {
      const action = actionBindings.get(id);
      assert.equal(typeof action, "function", `missing action binding: ${id}`);
      action();
    },
    writeValue(id, value) {
      const binding = valueBindings.get(id);
      assert.equal(typeof binding?.write, "function", `missing write binding: ${id}`);
      binding.write(value);
    },
    writeText(id, value) {
      const binding = textBindings.get(id);
      assert.equal(typeof binding?.write, "function", `missing write binding: ${id}`);
      binding.write(value);
    },
    readValue(id) {
      const binding = valueBindings.get(id);
      assert.equal(typeof binding?.read, "function", `missing read binding: ${id}`);
      return binding.read();
    },
    readText(id) {
      const binding = textBindings.get(id);
      assert.equal(typeof binding?.read, "function", `missing read binding: ${id}`);
      return binding.read();
    },
  };
}

export const testApi = test;
