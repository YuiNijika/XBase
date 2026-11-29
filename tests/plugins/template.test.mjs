import assert from "node:assert/strict";
import test from "node:test";
import {
  allControls,
  controlById,
  createHarness,
} from "./harness.mjs";

const PLUGIN = "sdk/plugins/template/main.js";
const CHINESE = /[\u4e00-\u9fff]/;
const ALL_KINDS = [
  "action",
  "color",
  "float",
  "heading",
  "int",
  "multiselect",
  "progress",
  "radio",
  "select",
  "separator",
  "text",
  "textarea",
  "toggle",
];

function assertChineseUi(spec) {
  assert.match(spec.title, CHINESE);
  assert.match(spec.subtitle, CHINESE);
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
    assert.match(page.label, CHINESE);
    for (const section of page.sections) {
      if (section.label) assert.match(section.label, CHINESE);
      if (section.hint) assert.match(section.hint, CHINESE);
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

test("插件模板挂载三页中文界面并覆盖全部控件类型", () => {
  const harness = createHarness(PLUGIN, { worldReady: true });
  harness.plugin.onLoad();
  assert.ok(harness.logs.some(
    (entry) => entry.message.includes("插件模板已加载")
      && entry.message.includes("测试运行时"),
  ));

  harness.plugin.onEnable();
  assert.equal(harness.mounted.length, 1);
  const spec = harness.lastMounted();
  assertChineseUi(spec);
  assert.deepEqual(spec.pages.map((page) => page.label), ["概览", "控件", "动作"]);
  assert.deepEqual(
    [...new Set(allControls(spec).map((control) => control.kind))].sort(),
    ALL_KINDS,
  );

  assert.deepEqual([...harness.valueBindings.keys()], [
    "fps",
    "overlay",
    "detailed",
    "position",
    "profile",
    "layers",
    "accent",
    "sampleMs",
    "history",
  ]);
  assert.deepEqual([...harness.textBindings.keys()], [
    "status",
    "snapshot",
    "keys",
    "summary",
    "caption",
    "note",
  ]);
  assert.deepEqual([...harness.actionBindings.keys()], [
    "refresh",
    "message",
    "showPanel",
    "hidePanel",
    "reset",
  ]);

  assert.deepEqual(
    controlById(spec, "position").options.map((option) => option.label),
    ["左上方", "右上方"],
  );
  assert.deepEqual(
    controlById(spec, "profile").options.map((option) => option.label),
    ["安全", "平衡", "激进"],
  );
  assert.deepEqual(
    controlById(spec, "layers").options.map((option) => option.label),
    ["帧时间", "游戏快照", "输入状态"],
  );
  assert.equal(harness.timers.size, 2);
  assert.ok(harness.logs.some((entry) => entry.message.includes("插件模板已启用")));

  harness.plugin.onDisable();
  assert.equal(harness.unmountCount, 1);
  assert.equal(harness.timers.size, 0);
});

test("所有可写控件都会更新并持久化设置", () => {
  const harness = createHarness(PLUGIN, { worldReady: true });
  harness.plugin.onLoad();
  harness.plugin.onEnable();
  harness.tick();

  harness.writeValue("overlay", 0);
  harness.writeValue("detailed", 0);
  harness.writeValue("position", 0);
  harness.writeValue("profile", 2);
  harness.writeValue("layers", 5);
  harness.writeValue("accent", 0x112233);
  harness.writeValue("sampleMs", 750);
  harness.writeValue("history", 40);
  harness.writeText("caption", "测试标题");
  harness.writeText("note", "第一行\n第二行");

  assert.deepEqual(harness.settings(), {
    overlay: false,
    detailed: false,
    position: "left",
    profile: 2,
    layers: 5,
    accent: 0x112233,
    sampleMs: 750,
    history: 40,
    caption: "测试标题",
    note: "第一行\n第二行",
  });
  assert.equal(harness.readValue("position"), 0);
  assert.equal(harness.readValue("profile"), 2);
  assert.equal(harness.readValue("layers"), 5);
  assert.equal(harness.readValue("accent"), 0x112233);
  assert.equal(harness.readText("caption"), "测试标题");
  assert.equal(harness.readText("note"), "第一行\n第二行");
  assert.match(
    harness.readText("summary"),
    /位置：左上方 · 模式：激进 · 图层：帧时间、输入状态 · 强调色：#112233 · 历史 40 条/,
  );
});

test("读取游戏快照、帧间隔与按键状态，并刷新运行时统计", () => {
  const harness = createHarness(PLUGIN, { worldReady: true });
  harness.plugin.onLoad();
  harness.plugin.onEnable();
  harness.tick();

  harness.setKeyDown(0x10, true);
  harness.advance(600);
  harness.tick();
  assert.match(harness.readText("keys"), /加速键：按下/);
  assert.ok(harness.readCalls.includes("worldReady"));
  assert.ok(harness.readCalls.includes("frameDelta"));
  assert.ok(harness.snapshotCalls >= 2);

  const statsBefore = harness.runtimeStatsCalls;
  const memoryBefore = harness.memoryBytesCalls;
  harness.advance(1000);
  harness.tick();
  assert.ok(harness.runtimeStatsCalls > statsBefore);
  assert.ok(harness.memoryBytesCalls > memoryBefore);

  assert.match(harness.readText("snapshot"), /生命 100 · 护甲 50 · 金钱 1234/);
  assert.match(harness.readText("snapshot"), /载具编号 42 · 生命 900/);
  assert.match(harness.readText("status"), /内存 \d+\.\d 兆字节/);
});

test("动作覆盖快照刷新、游戏消息、面板开合与恢复默认", () => {
  const harness = createHarness(PLUGIN, { worldReady: true });
  harness.plugin.onLoad();
  harness.plugin.onEnable();
  harness.tick();

  const snapshotBefore = harness.snapshotCalls;
  const statsBefore = harness.runtimeStatsCalls;
  harness.runAction("refresh");
  assert.ok(harness.snapshotCalls > snapshotBefore);
  assert.ok(harness.runtimeStatsCalls > statsBefore);
  assert.ok(harness.messages.includes("插件模板已刷新游戏快照"));

  harness.runAction("message");
  assert.match(harness.invokedMessages.at(-1), /插件模板：帧率 \d+\.\d 帧\/秒/);

  harness.runAction("showPanel");
  harness.runAction("hidePanel");
  assert.equal(harness.showCount, 1);
  assert.equal(harness.hideCount, 1);

  harness.writeValue("overlay", 0);
  harness.writeValue("accent", 0xffffff);
  harness.writeText("note", "临时备注");
  harness.runAction("reset");
  assert.deepEqual(harness.settings(), {
    overlay: true,
    detailed: true,
    position: "right",
    profile: 1,
    layers: 7,
    accent: 0x4fe0b8,
    sampleMs: 500,
    history: 120,
    caption: "插件模板",
    note: "",
  });
  assert.equal(harness.readValue("overlay"), 1);
  assert.ok(harness.messages.includes("插件模板设置已恢复默认"));
});

test("叠加层使用强调色绘制四种图元并遵守位置与开关", () => {
  const harness = createHarness(PLUGIN, { worldReady: true });
  harness.plugin.onLoad();
  harness.plugin.onEnable();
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

  harness.writeValue("accent", 0x112233);
  harness.writeValue("position", 0);
  harness.plugin.onRender();
  const border = harness.overlayCalls.filter((call) => call.name === "rect").at(-1);
  assert.equal(border.args[4], 0xff112233);
  const filled = harness.overlayCalls.filter((call) => call.name === "rectFilled").at(-1);
  assert.equal(filled.args[0], 8);

  const drawCount = harness.overlayCalls.length;
  harness.writeValue("overlay", 0);
  harness.plugin.onRender();
  assert.equal(harness.overlayCalls.length, drawCount);
});

test("定时器发送欢迎提示并刷新统计，停用后清理", () => {
  const harness = createHarness(PLUGIN, { worldReady: true });
  harness.plugin.onLoad();
  harness.plugin.onEnable();
  assert.equal(harness.timers.size, 2);
  assert.deepEqual(harness.timersCreated.map((timer) => timer.repeat), [true, false]);

  const statsBefore = harness.runtimeStatsCalls;
  harness.advance(800);
  assert.ok(harness.messages.includes("插件模板已启用"));
  harness.advance(1000);
  assert.ok(harness.runtimeStatsCalls > statsBefore);

  const messageCount = harness.messages.length;
  harness.plugin.onDisable();
  assert.equal(harness.timers.size, 0);
  harness.advance(5000);
  assert.equal(harness.messages.length, messageCount);
});
