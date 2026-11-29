import assert from "node:assert/strict";
import test from "node:test";
import {
  GET_COMMANDS,
  allControls,
  controlById,
  createHarness,
} from "./harness.mjs";

const PLUGIN = "plugins/performance/main.js";
const CHINESE = /[\u4e00-\u9fff]/;

function assertChineseUi(spec) {
  assert.match(spec.title, CHINESE, "插件标题必须使用中文");
  assert.match(spec.subtitle, CHINESE, "插件副标题必须使用中文");
  for (const control of allControls(spec)) {
    if (control.label) assert.match(control.label, CHINESE, `控件 ${control.id} 的标签必须使用中文`);
    if (control.hint) assert.match(control.hint, CHINESE, `控件 ${control.id} 的提示必须使用中文`);
    if (control.placeholder) {
      assert.match(control.placeholder, CHINESE, `控件 ${control.id} 的占位文本必须使用中文`);
    }
    for (const option of control.options ?? []) {
      assert.match(option.label, CHINESE, `控件 ${control.id} 的选项必须使用中文`);
    }
  }
  for (const page of spec.pages) {
    assert.match(page.label, CHINESE, `页面 ${page.id} 的标签必须使用中文`);
    for (const section of page.sections) {
      if (section.label) assert.match(section.label, CHINESE, `分区 ${section.id} 的标签必须使用中文`);
      if (section.hint) assert.match(section.hint, CHINESE, `分区 ${section.id} 的提示必须使用中文`);
    }
  }
}

function assertOverlayBounds(display, calls) {
  for (const call of calls) {
    if (call.name === "text") {
      const [x, y, , value] = call.args;
      assert.ok(x >= 0 && x < display.width, `文本横坐标越界：${x}`);
      assert.ok(y >= 0 && y < display.height, `文本纵坐标越界：${y}`);
      assert.match(value, CHINESE, "叠加层文本必须使用中文");
      continue;
    }
    const [x1, y1, x2, y2] = call.args;
    assert.ok(x1 >= 0 && x1 <= x2 && x2 <= display.width, `绘制区域横向越界：${call.name}`);
    assert.ok(y1 >= 0 && y1 <= y2 && y2 <= display.height, `绘制区域纵向越界：${call.name}`);
  }
}

test("加载生命周期并挂载中文面板控件", () => {
  const harness = createHarness(PLUGIN);

  harness.plugin.onLoad();
  assert.ok(harness.logs.some(
    (entry) => entry.level === "info"
      && entry.message.includes("性能监视插件已加载")
      && entry.message.includes("测试运行时"),
  ));

  harness.plugin.onEnable();
  assert.equal(harness.mounted.length, 1);
  const spec = harness.lastMounted();
  assertChineseUi(spec);

  assert.deepEqual(
    allControls(spec).map((control) => control.id),
    [
      "title",
      "fps",
      "metrics-separator",
      "stats",
      "game",
      "input",
      "tuning",
      "overlay-title",
      "overlay",
      "detailed",
      "position",
      "preset-title",
      "balanced",
      "performance",
      "restore",
      "report",
      "showPanel",
      "hidePanel",
    ],
  );
  assert.deepEqual([...harness.valueBindings.keys()], ["fps", "overlay", "detailed", "position"]);
  assert.deepEqual([...harness.textBindings.keys()], ["stats", "game", "input", "tuning"]);
  assert.deepEqual(
    [...harness.actionBindings.keys()],
    ["balanced", "performance", "restore", "report", "showPanel", "hidePanel"],
  );
  assert.deepEqual(
    controlById(spec, "position").options.map((option) => option.label),
    ["左上方", "右上方"],
  );
  assert.equal(harness.timers.size, 2, "启用后应创建运行时间间隔与欢迎提示两个定时器");

  harness.plugin.onDisable();
  assert.equal(harness.unmountCount, 1);
  assert.equal(harness.timers.size, 0, "停用后必须清理全部定时器");
  assert.equal(harness.clearedTimers.length, 2);
});

test("世界未就绪时暂存预设，就绪后再探测并应用", () => {
  const harness = createHarness(PLUGIN, { worldReady: false });
  harness.plugin.onLoad();
  harness.plugin.onEnable();
  harness.tick();
  harness.advance(600);
  harness.tick();

  harness.runAction("balanced");
  assert.equal(harness.invokes.length, 0, "世界未就绪时不得调用游戏命令");
  assert.deepEqual(harness.settings(), {
    overlay: true,
    detailed: true,
    position: "right",
    preset: "balanced",
  });

  harness.setWorldReady(true);
  harness.advance(600);
  harness.tick();

  assert.deepEqual(harness.commands().slice(0, 4), GET_COMMANDS);
  assert.deepEqual(harness.setCalls("vehicle.setTrafficDensity")[0].args, { value: 0.8 });
  assert.deepEqual(harness.setCalls("vehicle.setDisableParticles")[0].args, { enabled: false });
  assert.deepEqual(harness.setCalls("vehicle.setAlwaysSkidMarks")[0].args, { enabled: true });
  assert.deepEqual(harness.setCalls("world.setNoWaterPhysics")[0].args, { enabled: false });
});

test("应用两个预设并在恢复时写回原始值", () => {
  const harness = createHarness(PLUGIN, {
    worldReady: true,
    originals: {
      "vehicle.getTrafficDensity": 0.65,
      "vehicle.getDisableParticles": true,
      "vehicle.getAlwaysSkidMarks": true,
      "world.getNoWaterPhysics": true,
    },
  });
  harness.plugin.onLoad();
  harness.plugin.onEnable();
  harness.tick();

  harness.runAction("performance");
  assert.deepEqual(harness.setCalls("vehicle.setTrafficDensity").at(-1).args, { value: 0.4 });
  assert.deepEqual(harness.setCalls("vehicle.setDisableParticles").at(-1).args, { enabled: true });
  assert.deepEqual(harness.setCalls("vehicle.setAlwaysSkidMarks").at(-1).args, { enabled: false });
  assert.deepEqual(harness.setCalls("world.setNoWaterPhysics").at(-1).args, { enabled: true });

  harness.runAction("balanced");
  assert.deepEqual(harness.setCalls("vehicle.setTrafficDensity").at(-1).args, { value: 0.8 });
  assert.deepEqual(harness.setCalls("vehicle.setDisableParticles").at(-1).args, { enabled: false });
  assert.deepEqual(harness.setCalls("vehicle.setAlwaysSkidMarks").at(-1).args, { enabled: true });
  assert.deepEqual(harness.setCalls("world.setNoWaterPhysics").at(-1).args, { enabled: false });

  harness.runAction("restore");
  assert.deepEqual(harness.setCalls("vehicle.setTrafficDensity").at(-1).args, { value: 0.65 });
  assert.deepEqual(harness.setCalls("vehicle.setDisableParticles").at(-1).args, { enabled: true });
  assert.deepEqual(harness.setCalls("vehicle.setAlwaysSkidMarks").at(-1).args, { enabled: true });
  assert.deepEqual(harness.setCalls("world.setNoWaterPhysics").at(-1).args, { enabled: true });
  assert.equal(harness.settings().preset, "custom");
});

test("当前版本不支持调优时只探测一次且不写回", () => {
  const harness = createHarness(PLUGIN, {
    worldReady: false,
    supported: [],
    storage: {
      settings: {
        overlay: true,
        detailed: true,
        position: "right",
        preset: "balanced",
      },
    },
  });
  harness.plugin.onLoad();
  harness.plugin.onEnable();
  harness.setWorldReady(true);

  for (let index = 0; index < 12; index += 1) {
    harness.tick();
    harness.advance(600);
  }

  for (const command of GET_COMMANDS) {
    assert.equal(harness.setCalls(command).length, 1, `${command} 只应探测一次`);
  }
  assert.equal(harness.invokes.filter((call) => call.command.startsWith("vehicle.set")).length, 0);
  assert.equal(harness.logs.filter((entry) => entry.level === "warn").length, 4);
  assert.ok(harness.logs.some((entry) => entry.message.includes("未提供性能调优能力")));
});

test("停用后保留预设偏好并恢复原始值", () => {
  const harness = createHarness(PLUGIN, {
    worldReady: true,
    storage: {
      settings: {
        overlay: true,
        detailed: true,
        position: "right",
        preset: "balanced",
      },
    },
  });
  harness.plugin.onLoad();
  harness.plugin.onEnable();
  harness.tick();
  const storageWriteCount = harness.storageWrites.length;
  const invokeIndex = harness.invokes.length;

  harness.plugin.onDisable();

  assert.equal(harness.unmountCount, 1);
  assert.equal(harness.storageWrites.length, storageWriteCount);
  assert.equal(harness.settings().preset, "balanced");
  assert.deepEqual(
    harness.invokes.slice(invokeIndex).map((call) => call.command),
    [
      "vehicle.setTrafficDensity",
      "vehicle.setDisableParticles",
      "vehicle.setAlwaysSkidMarks",
      "world.setNoWaterPhysics",
    ],
  );
});

test("叠加层只在启用且世界就绪时绘制，并支持左右位置", () => {
  const harness = createHarness(PLUGIN, { worldReady: false });
  harness.plugin.onLoad();
  harness.plugin.onEnable();
  harness.tick();
  harness.plugin.onRender();
  assert.equal(harness.overlayCalls.length, 0);

  harness.setWorldReady(true);
  harness.advance(600);
  harness.tick();
  harness.plugin.onRender();

  const display = { width: 1920, height: 1080 };
  assert.ok(harness.overlayCalls.length > 0);
  assert.ok(harness.displaySizeCalls >= 1);
  assert.deepEqual(
    [...new Set(harness.overlayCalls.map((call) => call.name))].sort(),
    ["line", "rect", "rectFilled", "text"],
  );
  assertOverlayBounds(display, harness.overlayCalls);

  const drawCount = harness.overlayCalls.length;
  harness.writeValue("overlay", 0);
  assert.deepEqual(harness.settings(), {
    overlay: false,
    detailed: true,
    position: "right",
    preset: "custom",
  });
  harness.plugin.onRender();
  assert.equal(harness.overlayCalls.length, drawCount);

  harness.writeValue("overlay", 1);
  harness.writeValue("position", 0);
  harness.plugin.onRender();
  const filled = harness.overlayCalls.filter((call) => call.name === "rectFilled").at(-1);
  assert.equal(filled.args[0], 8, "左上方位置应贴近左边");
});

test("从存储恢复叠加层、位置、详细数据和预设", () => {
  const harness = createHarness(PLUGIN, {
    worldReady: true,
    storage: {
      settings: {
        overlay: false,
        detailed: false,
        position: "left",
        preset: "performance",
      },
    },
  });
  harness.plugin.onLoad();
  harness.plugin.onEnable();
  harness.tick();
  harness.plugin.onRender();

  assert.equal(harness.overlayCalls.length, 0);
  assert.equal(harness.displaySizeCalls, 0);
  assert.deepEqual(harness.setCalls("vehicle.setTrafficDensity")[0].args, { value: 0.4 });
  assert.deepEqual(harness.setCalls("vehicle.setDisableParticles")[0].args, { enabled: true });
  assert.deepEqual(harness.settings(), {
    overlay: false,
    detailed: false,
    position: "left",
    preset: "performance",
  });
});

test("向面板推送帧率、运行时、快照、输入与调优状态", () => {
  const harness = createHarness(PLUGIN, { worldReady: true });
  harness.plugin.onLoad();
  harness.plugin.onEnable();
  harness.tick();
  harness.advance(400);
  harness.tick();

  const fps = harness.notifyCalls.find((call) => call.id === "fps");
  assert.ok(fps);
  assert.ok(fps.value >= 0 && fps.value <= 144);

  const stats = harness.notifyCalls.find((call) => call.id === "stats");
  assert.match(stats.value, /脚本内存 \d+\.\d 兆字节 · 回调 \d+\.\d 毫秒/);
  const game = harness.notifyCalls.find((call) => call.id === "game");
  assert.match(game.value, /生命 100/);
  assert.match(game.value, /载具编号 42/);
  assert.match(game.value, /世界时间 12:30/);
  const input = harness.notifyCalls.find((call) => call.id === "input");
  assert.match(input.value, /加速键：松开/);
  const tuning = harness.notifyCalls.find((call) => call.id === "tuning");
  assert.match(tuning.value, /可调整交通密度/);
});

test("定时器更新运行时间与欢迎提示，停用后全部清理", () => {
  const harness = createHarness(PLUGIN, { worldReady: true });
  harness.plugin.onLoad();
  harness.plugin.onEnable();
  assert.equal(harness.timers.size, 2);
  assert.deepEqual(
    harness.timersCreated.map((timer) => timer.repeat),
    [true, false],
  );

  harness.advance(1000);
  harness.tick();
  const stats = harness.notifyCalls.find((call) => call.id === "stats");
  assert.match(stats.value, /运行 1 秒/);

  harness.advance(300);
  assert.ok(harness.messages.includes("性能监视已启用"));

  const messageCount = harness.messages.length;
  harness.plugin.onDisable();
  assert.equal(harness.timers.size, 0);
  harness.advance(5000);
  assert.equal(harness.messages.length, messageCount);
  assert.ok(harness.logs.some((entry) => entry.message.includes("性能监视插件已停用")));
});

test("状态提示动作写入游戏帮助文本，面板开合动作可调用", () => {
  const harness = createHarness(PLUGIN, { worldReady: true });
  harness.plugin.onLoad();
  harness.plugin.onEnable();
  harness.tick();

  harness.runAction("report");
  assert.match(harness.invokedMessages.at(-1), /性能监视：帧率 \d+\.\d 帧\/秒/);
  const report = harness.invokes.filter((call) => call.command === "host.message").at(-1);
  assert.equal(typeof report.args.text, "string");

  harness.runAction("showPanel");
  harness.runAction("hidePanel");
  assert.equal(harness.showCount, 1);
  assert.equal(harness.hideCount, 1);
});
