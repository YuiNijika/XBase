import assert from "node:assert/strict";
import { existsSync, readFileSync } from "node:fs";
import { dirname, join } from "node:path";
import test from "node:test";
import { fileURLToPath } from "node:url";
import vm from "node:vm";
import { uiStrings } from "./harness.mjs";

const testDirectory = dirname(fileURLToPath(import.meta.url));
const repoRoot = join(testDirectory, "..", "..");
const CHINESE = /[\u4e00-\u9fff]/;

const ALL_PANEL_KINDS = [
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

function read(relativePath) {
  return readFileSync(join(repoRoot, relativePath), "utf8");
}

function quotedLiterals(source) {
  return [...source.matchAll(/"((?:[^"\\]|\\.)*)"/g)].map((match) => match[1]);
}

function assertChineseUi(source, label) {
  const values = uiStrings(source);
  assert.ok(values.length > 0, `${label} 没有可检查的中文界面文本`);
  for (const value of values) {
    assert.match(value, CHINESE, `${label} 的界面文本必须使用中文：${value}`);
  }
}

function assertUiInSync(tsSource, jsSource, label) {
  assert.deepEqual(
    uiStrings(tsSource),
    uiStrings(jsSource),
    `${label} 的 TypeScript 与编译产物界面文本不一致，请重新运行 tsc`,
  );

  const jsLiterals = new Set(quotedLiterals(jsSource));
  const chineseLiterals = new Set(
    quotedLiterals(tsSource).filter((value) => CHINESE.test(value)),
  );
  for (const value of chineseLiterals) {
    assert.ok(
      jsLiterals.has(value),
      `${label} 的 TypeScript 中文字面量未出现在 main.js：${value}`,
    );
  }
}

function assertNoOldEnglishUi(source, label) {
  const banned = [
    "Performance Monitor",
    "Plugin Template",
    "Show overlay",
    "PERFORMANCE",
    "FRAME",
    "1% LOW",
    "callback",
    "budget",
    "plugin loaded",
    "Balanced",
    "Restore",
    "Tuning",
    "Overview",
    "FPS",
  ];
  for (const value of uiStrings(source)) {
    for (const phrase of banned) {
      assert.ok(
        !value.includes(phrase),
        `${label} 仍残留旧英文界面短语：${phrase}`,
      );
    }
  }
}

test("ABI v5 声明宿主服务与插件段", () => {
  const abi = read("include/XBase/Abi.h");
  assert.ok(abi.includes("#define XBASE_ABI_VERSION 5u"));
  assert.ok(abi.includes("#define XBASE_ABI_PLUGINS_OFFSET offsetof(XBaseRuntime, setHostServices)"));
  for (const field of [
    "panelMount",
    "panelUnmount",
    "panelBindValue",
    "panelBindText",
    "panelBindAction",
    "panelNotifyChanged",
    "panelNotifyTextChanged",
    "panelAvailable",
    "panelShow",
    "panelHide",
    "gameSnapshot",
    "gameInvoke",
    "isKeyDown",
    "frameDelta",
    "worldReady",
    "menuVisible",
    "queueMessage",
    "drawText",
    "drawRectFilled",
    "drawRect",
    "drawLine",
    "getDisplaySize",
  ]) {
    assert.ok(abi.includes(field), `XBaseHostServices.${field} 缺失`);
  }
  for (const functionName of [
    "pluginsDirectory",
    "setHostServices",
    "clearHostServices",
    "pluginsRender",
    "pluginsListJson",
    "pluginsStatusJson",
    "pluginsReload",
    "pluginsSetEnabled",
    "pluginsOpenLog",
  ]) {
    assert.ok(abi.includes(functionName), `XBaseRuntime.${functionName} 缺失`);
  }
});

test("插件引擎限制与公开契约保持一致", () => {
  const engine = read("src/plugins/PluginEngine.cpp");
  for (const statement of [
    "constexpr std::size_t kMemoryLimit = 32u * 1024u * 1024u;",
    "constexpr std::size_t kStackLimit = 1024u * 1024u;",
    "constexpr double kInitBudgetMs = 250.0;",
    "constexpr double kFrameBudgetMs = 8.0;",
    "constexpr double kRenderBudgetMs = 8.0;",
    "constexpr double kTimerBudgetMs = 5.0;",
    "constexpr std::uint32_t kApiVersion = 1;",
    "constexpr std::uint64_t kWatchIntervalMs = 500;",
    "constexpr std::uint64_t kDebounceMs = 300;",
    "constexpr std::size_t kMaxTimersPerPlugin = 256;",
    "if (depth > 16) return Json::Value();",
    "instance->storage.Serialize(false).size() > 256u * 1024u",
  ]) {
    assert.ok(engine.includes(statement), `缺少契约：${statement}`);
  }
  assert.ok(engine.includes("void QueueReload(const std::string& pluginId)"));
  assert.ok(engine.includes("void QueueSetEnabled(const std::string& pluginId, bool enabled)"));
  assert.ok(engine.includes("*target = std::move(previous);"));
  assert.ok(engine.includes("if (seedOnly) continue;"));
  assert.ok(engine.includes('"disabled after repeated callback errors"'));
  assert.ok(engine.includes('"disabled after repeated onRender errors"'));
  assert.ok(engine.includes('"disabled after repeated timer errors"'));
  assert.ok(engine.includes('"reload failed; previous instance kept: "'));
});

test("插件运行时状态在脚本、管理页与 JSON 中共用五态映射", () => {
  const engine = read("src/plugins/PluginEngine.cpp");
  assert.ok(engine.includes("const char* RuntimeStateName(Instance::State state)"));
  for (const state of ["loading", "loaded", "reloading", "error", "disabled"]) {
    assert.ok(
      engine.includes(`return "${state}";`),
      `RuntimeStateName 缺少状态：${state}`,
    );
  }
  assert.ok(
    engine.includes('JS_SetPropertyStr(ctx, object, "state", JsString(ctx, RuntimeStateName(instance->state)));'),
    "runtime.stats() 未使用统一状态映射",
  );
  assert.ok(
    engine.includes("const char* state = RuntimeStateName(instance.state);"),
    "管理页状态未使用统一状态映射",
  );
  assert.ok(
    engine.includes('value.Set("state", Json::Value(RuntimeStateName(instance.state)));'),
    "状态 JSON 未使用统一状态映射",
  );
});

test("ABI 重载与启用请求在游戏线程排队执行", () => {
  const runtime = read("src/controllers/RuntimeExport.cpp");
  assert.ok(runtime.includes("XBase::Plugins::QueueReload(pluginId);"));
  assert.ok(runtime.includes("XBase::Plugins::QueueSetEnabled(pluginId, enabled != 0);"));
  assert.ok(!runtime.includes("XBase::Plugins::Reload(pluginId)"));
  assert.ok(!runtime.includes("XBase::Plugins::SetEnabled(pluginId, enabled != 0)"));
});

test("Panel 同时接受 inline 与 inlineLayout 分区字段", () => {
  const panel = read("src/controllers/Panel.cpp");
  assert.ok(panel.includes('value["inline"].AsBool(value["inlineLayout"].AsBool(false))'));
});

test("TypeScript SDK 暴露全部生命周期、命令与插件状态", () => {
  const sdk = read("sdk/plugins/src/index.d.ts");
  assert.ok(sdk.includes('state: "loading" | "loaded" | "reloading" | "error" | "disabled";'));
  assert.ok(sdk.includes("show(): void;"));
  assert.ok(sdk.includes("hide(): void;"));
  assert.ok(sdk.includes("displaySize(): { width: number; height: number };"));
  for (const command of [
    "player.heal",
    "player.setMoney",
    "vehicle.setTrafficDensity",
    "vehicle.getTrafficDensity",
    "vehicle.getDisableParticles",
    "vehicle.getAlwaysSkidMarks",
    "world.setNoWaterPhysics",
    "world.getNoWaterPhysics",
    "teleport.to",
    "host.message",
  ]) {
    assert.ok(sdk.includes(`"${command}"`), `GameCommand.${command} 缺失`);
  }
  for (const callback of ["onLoad", "onEnable", "onDisable", "onFrame", "onRender"]) {
    assert.ok(
      sdk.includes(`${callback}?(): void;`)
      || sdk.includes(`${callback}?(deltaSeconds: number): void;`),
      `生命周期 ${callback} 缺失`,
    );
  }
});

test("性能监视与插件模板清单可加载且权限完整", () => {
  const performanceDirectory = join(repoRoot, "plugins", "performance");
  const performanceManifest = JSON.parse(read("plugins/performance/plugin.json"));
  assert.match(performanceManifest.id, /^[A-Za-z0-9][A-Za-z0-9._-]{0,63}$/);
  assert.equal(performanceManifest.id, "performance");
  assert.equal(performanceManifest.name, "性能监视");
  assert.equal(performanceManifest.version, "1.1.0");
  assert.equal(performanceManifest.apiVersion, 1);
  assert.equal(performanceManifest.hotReload, true);
  assert.equal(performanceManifest.entry, "main.js");
  assert.ok(existsSync(join(performanceDirectory, performanceManifest.entry)));
  assert.deepEqual([...performanceManifest.permissions].sort(), [
    "game:read",
    "game:write",
    "input",
    "overlay",
    "panel",
    "storage",
  ]);
  assert.ok(Array.isArray(performanceManifest.watch));

  const performanceConfig = JSON.parse(read("plugins/performance/config.json"));
  assert.deepEqual(performanceConfig.settings, {
    overlay: true,
    detailed: true,
    position: "right",
    preset: "custom",
  });

  const templateDirectory = join(repoRoot, "sdk", "plugins", "template");
  const templateManifest = JSON.parse(read("sdk/plugins/template/plugin.json"));
  assert.equal(templateManifest.id, "template");
  assert.equal(templateManifest.name, "插件模板");
  assert.equal(templateManifest.version, "1.1.0");
  assert.equal(templateManifest.apiVersion, 1);
  assert.equal(templateManifest.hotReload, true);
  assert.equal(templateManifest.entry, "main.js");
  assert.ok(existsSync(join(templateDirectory, templateManifest.entry)));
  assert.deepEqual([...templateManifest.permissions].sort(), [
    "game:read",
    "game:write",
    "input",
    "overlay",
    "panel",
    "storage",
  ]);

  const templateConfig = JSON.parse(read("sdk/plugins/template/config.json"));
  assert.deepEqual(templateConfig.settings, {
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
});

test("两个入口都是经典脚本且控件 id 使用短名", () => {
  for (const [id, relativePath] of [
    ["performance", "plugins/performance/main.js"],
    ["template", "sdk/plugins/template/main.js"],
  ]) {
    const source = read(relativePath);
    const sdk = read("sdk/plugins/src/index.d.ts");
    new vm.Script(source, { filename: relativePath });
    assert.ok(source.includes("globalThis.XBasePlugin = plugin;"));
    assert.ok(!/^\s*(?:import|export)\s/m.test(source), `${id} 入口不得使用 ES 模块语法`);

    for (const match of source.matchAll(/\bid:\s*"([^"]+)"/g)) {
      assert.ok(
        !match[1].startsWith(`${id}.`),
        `${id} 控件 id 重复了插件命名空间：${match[1]}`,
      );
    }
    for (const match of source.matchAll(/invoke\("([^"]+)"/g)) {
      assert.ok(sdk.includes(`"${match[1]}"`), `SDK 缺少游戏命令：${match[1]}`);
    }
  }
});

test("示例界面全中文且 TypeScript 与 main.js 同步", () => {
  for (const [id, tsPath, jsPath] of [
    ["性能监视", "plugins/performance/src/main.ts", "plugins/performance/main.js"],
    ["插件模板", "sdk/plugins/template/src/main.ts", "sdk/plugins/template/main.js"],
  ]) {
    const tsSource = read(tsPath);
    const jsSource = read(jsPath);
    assertChineseUi(jsSource, id);
    assertChineseUi(tsSource, id);
    assertNoOldEnglishUi(jsSource, id);
    assertUiInSync(tsSource, jsSource, id);
  }
});

test("插件模板覆盖全部面板控件与 API 分组", () => {
  const source = read("sdk/plugins/template/main.js");
  for (const kind of ALL_PANEL_KINDS) {
    assert.ok(source.includes(`kind: "${kind}"`), `模板缺少控件类型：${kind}`);
  }
  for (const call of [
    "xbase.log.info",
    "xbase.log.warn",
    "xbase.storage.get",
    "xbase.storage.set",
    "xbase.timers.setTimeout",
    "xbase.timers.setInterval",
    "xbase.timers.clearTimeout",
    "xbase.timers.clearInterval",
    "xbase.runtime.stats()",
    "xbase.runtime.memoryBytes()",
    "xbase.game.snapshot()",
    "xbase.game.read",
    "xbase.game.invoke",
    "xbase.input.isDown",
    "xbase.panel.mount",
    "xbase.panel.unmount",
    "xbase.panel.bindValue",
    "xbase.panel.bindText",
    "xbase.panel.bindAction",
    "xbase.panel.notify",
    "xbase.panel.notifyText",
    "xbase.panel.show()",
    "xbase.panel.hide()",
    "xbase.overlay.text",
    "xbase.overlay.rectFilled",
    "xbase.overlay.rect(",
    "xbase.overlay.line",
    "xbase.overlay.displaySize",
    "xbase.host.message",
  ]) {
    assert.ok(source.includes(call), `模板缺少接口示例：${call}`);
  }
});

test("性能监视覆盖监控、快照、输入、定时器与四种 Overlay 图元", () => {
  const source = read("plugins/performance/main.js");
  for (const call of [
    "xbase.runtime.stats()",
    "xbase.runtime.memoryBytes()",
    "xbase.game.snapshot()",
    "xbase.game.read",
    "xbase.game.invoke",
    "xbase.input.isDown",
    "xbase.panel.show()",
    "xbase.panel.hide()",
    "xbase.timers.setInterval",
    "xbase.timers.setTimeout",
    "xbase.timers.clearInterval",
    "xbase.timers.clearTimeout",
    "xbase.overlay.text",
    "xbase.overlay.rectFilled",
    "xbase.overlay.rect(",
    "xbase.overlay.line",
    "xbase.overlay.displaySize",
    "xbase.host.message",
  ]) {
    assert.ok(source.includes(call), `性能监视缺少接口示例：${call}`);
  }
});
