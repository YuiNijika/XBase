"use strict";
/// <reference path="../../../sdk/plugins/src/index.d.ts" />
const SETTINGS_KEY = "settings";
const FRAME_WINDOW = 600;
const PANEL_INTERVAL_MS = 300;
const SAMPLE_INTERVAL_MS = 250;
const STATS_INTERVAL_MS = 1000;
const READY_INTERVAL_MS = 500;
const WELCOME_DELAY_MS = 1200;
const VK_SHIFT = 0x10;
const MEGABYTE = 1024 * 1024;
const COLOR_BG = 0xc00e1114;
const COLOR_BORDER = 0x8046e0c8;
const COLOR_TEXT = 0xffe8f2ef;
const COLOR_DIM = 0xff9db3ac;
const COLOR_ACCENT = 0xff4fe0b8;
const PRESET_LABELS = {
    balanced: "均衡",
    performance: "性能",
    custom: "自定义"
};
let active = false;
let worldReady = false;
let tuningApplied = false;
let tuningAvailable = null;
let originalsCaptured = false;
let originalTrafficDensity;
let originalDisableParticles;
let originalSkidMarks;
let originalNoWaterPhysics;
let fps = 0;
let averageFrameMs = 0;
let lowFps = 0;
let shiftDown = false;
let uptimeSeconds = 0;
let enabledAt = 0;
let lastSampleAt = 0;
let lastPanelAt = 0;
let lastStatsAt = 0;
let lastReadyAt = 0;
let runtimeTimer = 0;
let welcomeTimer = 0;
let latestSnapshot;
let stats = {
    memoryBytes: 0,
    lastCallbackMs: 0,
    overBudgetCount: 0,
    state: "loading"
};
const frameTimes = [];
const settings = {
    overlay: true,
    detailed: true,
    position: "right",
    preset: "custom"
};
function loadSettings() {
    const stored = xbase.storage.get(SETTINGS_KEY);
    settings.overlay = stored?.overlay !== false;
    settings.detailed = stored?.detailed !== false;
    settings.position = stored?.position === "left" ? "left" : "right";
    settings.preset = stored?.preset === "balanced" || stored?.preset === "performance"
        ? stored.preset
        : "custom";
}
function saveSettings() {
    xbase.storage.set(SETTINGS_KEY, {
        overlay: settings.overlay,
        detailed: settings.detailed,
        position: settings.position,
        preset: settings.preset
    });
}
function invoke(command, args) {
    try {
        return xbase.game.invoke(command, args);
    }
    catch (error) {
        xbase.log.warn(`调用 ${command} 失败：${String(error)}`);
        return undefined;
    }
}
function captureOriginals() {
    if (originalsCaptured)
        return;
    originalsCaptured = true;
    const traffic = invoke("vehicle.getTrafficDensity")?.value;
    const particles = invoke("vehicle.getDisableParticles")?.value;
    const skidMarks = invoke("vehicle.getAlwaysSkidMarks")?.value;
    const water = invoke("world.getNoWaterPhysics")?.value;
    originalTrafficDensity = typeof traffic === "number" ? traffic : undefined;
    originalDisableParticles = typeof particles === "boolean" ? particles : undefined;
    originalSkidMarks = typeof skidMarks === "boolean" ? skidMarks : undefined;
    originalNoWaterPhysics = typeof water === "boolean" ? water : undefined;
    tuningAvailable = originalTrafficDensity !== undefined
        || originalDisableParticles !== undefined
        || originalSkidMarks !== undefined
        || originalNoWaterPhysics !== undefined;
    if (!tuningAvailable) {
        xbase.log.info("当前游戏版本未提供性能调优能力，仅启用帧率监视");
    }
}
function applyTuning(traffic, disableParticles, skidMarks, noWaterPhysics) {
    if (originalTrafficDensity !== undefined) {
        invoke("vehicle.setTrafficDensity", { value: traffic });
    }
    if (originalDisableParticles !== undefined) {
        invoke("vehicle.setDisableParticles", { enabled: disableParticles });
    }
    if (originalSkidMarks !== undefined) {
        invoke("vehicle.setAlwaysSkidMarks", { enabled: skidMarks });
    }
    if (originalNoWaterPhysics !== undefined) {
        invoke("world.setNoWaterPhysics", { enabled: noWaterPhysics });
    }
}
function restoreOriginals(commit = true) {
    if (worldReady || originalsCaptured) {
        captureOriginals();
    }
    if (originalTrafficDensity !== undefined) {
        invoke("vehicle.setTrafficDensity", { value: originalTrafficDensity });
    }
    if (originalDisableParticles !== undefined) {
        invoke("vehicle.setDisableParticles", { enabled: originalDisableParticles });
    }
    if (originalSkidMarks !== undefined) {
        invoke("vehicle.setAlwaysSkidMarks", { enabled: originalSkidMarks });
    }
    if (originalNoWaterPhysics !== undefined) {
        invoke("world.setNoWaterPhysics", { enabled: originalNoWaterPhysics });
    }
    settings.preset = "custom";
    tuningApplied = false;
    originalsCaptured = false;
    originalTrafficDensity = undefined;
    originalDisableParticles = undefined;
    originalSkidMarks = undefined;
    originalNoWaterPhysics = undefined;
    tuningAvailable = null;
    if (commit)
        saveSettings();
}
function applyPreset(next) {
    if (next === "custom") {
        restoreOriginals();
        return;
    }
    settings.preset = next;
    saveSettings();
    if (!worldReady) {
        tuningApplied = false;
        return;
    }
    captureOriginals();
    if (tuningAvailable === false) {
        tuningApplied = false;
        return;
    }
    if (next === "balanced") {
        applyTuning(0.8, false, true, false);
    }
    else {
        applyTuning(0.4, true, false, true);
    }
    tuningApplied = true;
}
function recordFrame(deltaSeconds) {
    if (deltaSeconds <= 0 || deltaSeconds > 1)
        return;
    const frameMs = deltaSeconds * 1000;
    frameTimes.push(frameMs);
    if (frameTimes.length > FRAME_WINDOW)
        frameTimes.shift();
    const instantFps = 1000 / frameMs;
    fps = fps <= 0 ? instantFps : fps * 0.9 + instantFps * 0.1;
    const sampleCount = Math.min(frameTimes.length, 120);
    let total = 0;
    for (let index = frameTimes.length - sampleCount; index < frameTimes.length; index += 1) {
        total += frameTimes[index];
    }
    averageFrameMs = total / sampleCount;
    const now = Date.now();
    if (now - lastSampleAt < SAMPLE_INTERVAL_MS)
        return;
    lastSampleAt = now;
    const sorted = [...frameTimes].sort((left, right) => right - left);
    const worstCount = Math.max(1, Math.floor(sorted.length * 0.01));
    let worstTotal = 0;
    for (let index = 0; index < worstCount; index += 1) {
        worstTotal += sorted[index];
    }
    lowFps = 1000 / Math.max(0.001, worstTotal / worstCount);
}
function refreshRuntime() {
    stats = xbase.runtime.stats();
    const memoryBytes = xbase.runtime.memoryBytes();
    if (memoryBytes > 0) {
        stats = { ...stats, memoryBytes };
    }
    if (enabledAt > 0) {
        uptimeSeconds = Math.max(uptimeSeconds, Math.floor((Date.now() - enabledAt) / 1000));
    }
}
function refreshWorld(now) {
    if (now - lastReadyAt < READY_INTERVAL_MS)
        return;
    lastReadyAt = now;
    latestSnapshot = xbase.game.snapshot();
    const ready = xbase.game.read("worldReady");
    worldReady = typeof ready === "boolean" ? ready : latestSnapshot.worldReady === true;
    shiftDown = xbase.input.isDown(VK_SHIFT);
    if (!worldReady || originalsCaptured)
        return;
    captureOriginals();
    if (settings.preset !== "custom" && !tuningApplied) {
        applyPreset(settings.preset);
    }
}
function statsText() {
    const memoryMb = stats.memoryBytes / MEGABYTE;
    return `脚本内存 ${memoryMb.toFixed(1)} 兆字节 · 回调 ${stats.lastCallbackMs.toFixed(1)} 毫秒`
        + ` · 超预算 ${stats.overBudgetCount} 次 · 运行 ${uptimeSeconds} 秒`;
}
function gameText() {
    if (!worldReady || !latestSnapshot) {
        return "世界尚未就绪，等待游戏场景加载";
    }
    const player = latestSnapshot.player;
    const vehicle = latestSnapshot.vehicle;
    const world = latestSnapshot.world;
    const playerText = player?.valid
        ? `生命 ${Math.round(player.health)} · 护甲 ${Math.round(player.armour)} · 金钱 ${player.money}`
        : "玩家数据不可用";
    const vehicleText = vehicle && vehicle.id > 0
        ? `载具编号 ${vehicle.id} · 型号 ${vehicle.modelId} · 生命 ${Math.round(vehicle.health)}`
        : "当前未驾驶载具";
    const worldText = world
        ? `世界时间 ${String(world.hour).padStart(2, "0")}:${String(world.minute).padStart(2, "0")}`
            + ` · 天气 ${world.weather}`
        : "世界数据不可用";
    return `${playerText}\n${vehicleText}\n${worldText}`;
}
function inputText() {
    return `加速键：${shiftDown ? "按下" : "松开"}`;
}
function tuningText() {
    if (!worldReady)
        return "世界尚未就绪";
    if (tuningAvailable === null)
        return "正在检测当前版本能力";
    if (tuningAvailable === false)
        return "当前版本未提供性能调优能力，仅显示帧率监视";
    if (tuningApplied)
        return `已应用${PRESET_LABELS[settings.preset]}预设`;
    return "可调整交通密度、载具粒子、胎痕与水面物理";
}
function reportText() {
    return `性能监视：帧率 ${fps.toFixed(1)} 帧/秒，帧时间 ${averageFrameMs.toFixed(1)} 毫秒，`
        + `脚本内存 ${(stats.memoryBytes / MEGABYTE).toFixed(1)} 兆字节`;
}
function drawOverlay() {
    if (!settings.overlay || !worldReady)
        return;
    const display = xbase.overlay.displaySize();
    const screenWidth = Math.max(1, Math.floor(display.width));
    const screenHeight = Math.max(1, Math.floor(display.height));
    const panelWidth = Math.max(1, Math.min(300, screenWidth - 16));
    const x = settings.position === "left"
        ? 8
        : Math.max(8, screenWidth - panelWidth - 8);
    const y = 8;
    const right = x + panelWidth;
    const lines = [
        `帧率 ${fps.toFixed(1)} 帧/秒`,
        `帧时间 ${averageFrameMs.toFixed(1)} 毫秒`,
        `百分之一低帧 ${lowFps.toFixed(1)}`,
        `脚本内存 ${(stats.memoryBytes / MEGABYTE).toFixed(1)} 兆字节`,
        inputText()
    ];
    if (settings.detailed) {
        const player = latestSnapshot?.player;
        const vehicle = latestSnapshot?.vehicle;
        const world = latestSnapshot?.world;
        if (player?.valid)
            lines.push(`玩家生命 ${Math.round(player.health)} 护甲 ${Math.round(player.armour)}`);
        if (vehicle && vehicle.id > 0)
            lines.push(`载具编号 ${vehicle.id} 生命 ${Math.round(vehicle.health)}`);
        if (world) {
            lines.push(`世界 ${String(world.hour).padStart(2, "0")}:${String(world.minute).padStart(2, "0")}`
                + ` 天气 ${world.weather}`);
        }
        lines.push(`回调 ${stats.lastCallbackMs.toFixed(1)} 毫秒`);
    }
    const headerHeight = 34;
    const lineHeight = 16;
    const panelHeight = Math.min(screenHeight - 16, headerHeight + lines.length * lineHeight + 8);
    const bottom = y + panelHeight;
    xbase.overlay.rectFilled(x, y, right, bottom, COLOR_BG);
    xbase.overlay.rect(x, y, right, bottom, COLOR_BORDER, 1);
    xbase.overlay.text(x + 10, y + 8, COLOR_ACCENT, "性能监视");
    xbase.overlay.text(Math.max(x + 10, x + panelWidth - 52), y + 8, COLOR_DIM, PRESET_LABELS[settings.preset]);
    xbase.overlay.line(x + 8, y + 26, right - 8, y + 26, COLOR_BORDER, 1);
    for (let index = 0; index < lines.length; index += 1) {
        const lineY = y + headerHeight + index * lineHeight;
        if (lineY + 10 > bottom)
            break;
        xbase.overlay.text(x + 10, lineY, index < 4 ? COLOR_TEXT : COLOR_DIM, lines[index]);
    }
}
function pushPanel(now) {
    if (now - lastPanelAt < PANEL_INTERVAL_MS)
        return;
    lastPanelAt = now;
    xbase.panel.notify("fps", Math.max(0, Math.min(144, fps)));
    xbase.panel.notifyText("stats", statsText());
    xbase.panel.notifyText("game", gameText());
    xbase.panel.notifyText("input", inputText());
    xbase.panel.notifyText("tuning", tuningText());
}
function mountPanel() {
    xbase.panel.mount({
        title: "性能监视",
        subtitle: "帧时间监测与安全运行时调优",
        pages: [
            {
                id: "monitor",
                label: "监控",
                sections: [
                    {
                        id: "metrics",
                        label: "运行指标",
                        controls: [
                            { kind: "heading", id: "title", label: "实时性能概览" },
                            { kind: "progress", id: "fps", label: "帧率", min: 0, max: 144, readOnly: true },
                            { kind: "separator", id: "metrics-separator" },
                            { kind: "text", id: "stats", label: "脚本运行时", readOnly: true },
                            { kind: "text", id: "game", label: "游戏快照", readOnly: true },
                            { kind: "text", id: "input", label: "输入状态", readOnly: true },
                            { kind: "text", id: "tuning", label: "调优状态", readOnly: true }
                        ]
                    }
                ]
            },
            {
                id: "overlay",
                label: "叠加层",
                sections: [
                    {
                        id: "display",
                        label: "显示设置",
                        controls: [
                            { kind: "heading", id: "overlay-title", label: "叠加层显示" },
                            {
                                kind: "toggle",
                                id: "overlay",
                                label: "显示叠加层",
                                hint: "关闭后不再绘制屏幕信息"
                            },
                            {
                                kind: "toggle",
                                id: "detailed",
                                label: "显示详细数据",
                                hint: "补充玩家、载具、世界与回调耗时"
                            },
                            {
                                kind: "select",
                                id: "position",
                                label: "叠加层位置",
                                options: [
                                    { value: "left", label: "左上方" },
                                    { value: "right", label: "右上方" }
                                ]
                            }
                        ]
                    }
                ]
            },
            {
                id: "presets",
                label: "预设与动作",
                sections: [
                    {
                        id: "tuning",
                        label: "调优预设",
                        hint: "只调整交通密度、载具粒子、胎痕与水面物理；恢复会写回首次读取的值",
                        inlineLayout: true,
                        controls: [
                            { kind: "heading", id: "preset-title", label: "快速调优" },
                            { kind: "action", id: "balanced", label: "均衡" },
                            { kind: "action", id: "performance", label: "性能" },
                            { kind: "action", id: "restore", label: "恢复原始" },
                            { kind: "action", id: "report", label: "发送状态提示" },
                            { kind: "action", id: "showPanel", label: "显示面板" },
                            { kind: "action", id: "hidePanel", label: "隐藏面板" }
                        ]
                    }
                ]
            }
        ]
    });
    xbase.panel.bindValue("fps", () => fps);
    xbase.panel.bindText("stats", () => statsText());
    xbase.panel.bindText("game", () => gameText());
    xbase.panel.bindText("input", () => inputText());
    xbase.panel.bindText("tuning", () => tuningText());
    xbase.panel.bindValue("overlay", () => (settings.overlay ? 1 : 0), (value) => {
        settings.overlay = value >= 0.5;
        saveSettings();
    });
    xbase.panel.bindValue("detailed", () => (settings.detailed ? 1 : 0), (value) => {
        settings.detailed = value >= 0.5;
        saveSettings();
    });
    xbase.panel.bindValue("position", () => (settings.position === "right" ? 1 : 0), (value) => {
        settings.position = value >= 0.5 ? "right" : "left";
        saveSettings();
    });
    xbase.panel.bindAction("balanced", () => applyPreset("balanced"));
    xbase.panel.bindAction("performance", () => applyPreset("performance"));
    xbase.panel.bindAction("restore", () => restoreOriginals());
    xbase.panel.bindAction("report", () => {
        invoke("host.message", { text: reportText() });
    });
    xbase.panel.bindAction("showPanel", () => xbase.panel.show());
    xbase.panel.bindAction("hidePanel", () => xbase.panel.hide());
}
function startTimers() {
    stopTimers();
    refreshRuntime();
    runtimeTimer = xbase.timers.setInterval(refreshRuntime, STATS_INTERVAL_MS);
    welcomeTimer = xbase.timers.setTimeout(() => {
        welcomeTimer = 0;
        xbase.host.message("性能监视已启用");
    }, WELCOME_DELAY_MS);
}
function stopTimers() {
    if (runtimeTimer > 0) {
        xbase.timers.clearInterval(runtimeTimer);
        runtimeTimer = 0;
    }
    if (welcomeTimer > 0) {
        xbase.timers.clearTimeout(welcomeTimer);
        welcomeTimer = 0;
    }
}
const plugin = {
    onLoad() {
        loadSettings();
        xbase.log.info(`性能监视插件已加载，运行时版本 ${xbase.version}`);
    },
    onEnable() {
        active = true;
        enabledAt = Date.now();
        uptimeSeconds = 0;
        latestSnapshot = xbase.game.snapshot();
        worldReady = latestSnapshot.worldReady === true;
        shiftDown = xbase.input.isDown(VK_SHIFT);
        mountPanel();
        startTimers();
    },
    onFrame(deltaSeconds) {
        if (!active)
            return;
        const now = Date.now();
        refreshWorld(now);
        if (!worldReady)
            return;
        recordFrame(deltaSeconds);
        if (now - lastStatsAt >= STATS_INTERVAL_MS) {
            lastStatsAt = now;
            refreshRuntime();
        }
        pushPanel(now);
    },
    onRender() {
        if (!active)
            return;
        drawOverlay();
    },
    onDisable() {
        active = false;
        stopTimers();
        const desired = settings.preset;
        restoreOriginals(false);
        settings.preset = desired;
        xbase.panel.unmount();
        xbase.log.info("性能监视插件已停用");
    }
};
globalThis.XBasePlugin = plugin;
