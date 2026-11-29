"use strict";
/// <reference path="../../src/index.d.ts" />
const SETTINGS_KEY = "settings";
const MEGABYTE = 1024 * 1024;
const PANEL_INTERVAL_MS = 300;
const STATS_INTERVAL_MS = 1000;
const WELCOME_DELAY_MS = 800;
const VK_SHIFT = 0x10;
const COLOR_BG = 0xc00e1114;
const COLOR_TEXT = 0xffe8f2ef;
const COLOR_DIM = 0xff9db3ac;
const STATE_LABELS = {
    loading: "加载中",
    loaded: "已加载",
    reloading: "重载中",
    error: "错误",
    disabled: "已停用"
};
const DEFAULT_SETTINGS = {
    overlay: true,
    detailed: true,
    position: "right",
    profile: 1,
    layers: 7,
    accent: 0x4fe0b8,
    sampleMs: 500,
    history: 120,
    caption: "插件模板",
    note: ""
};
const settings = { ...DEFAULT_SETTINGS };
const frameHistory = [];
let active = false;
let worldReady = false;
let shiftDown = false;
let fps = 0;
let uptimeSeconds = 0;
let enabledAt = 0;
let lastSnapshotAt = 0;
let lastPanelAt = 0;
let lastStatsAt = 0;
let runtimeTimer = 0;
let welcomeTimer = 0;
let snapshot;
let stats = {
    memoryBytes: 0,
    lastCallbackMs: 0,
    overBudgetCount: 0,
    state: "loading"
};
function clampNumber(value, fallback, min, max) {
    if (typeof value !== "number" || !Number.isFinite(value))
        return fallback;
    return Math.min(max, Math.max(min, value));
}
function loadSettings() {
    const stored = xbase.storage.get(SETTINGS_KEY);
    settings.overlay = stored?.overlay !== false;
    settings.detailed = stored?.detailed !== false;
    settings.position = stored?.position === "left" ? "left" : "right";
    settings.profile = Math.round(clampNumber(stored?.profile, DEFAULT_SETTINGS.profile, 0, 2));
    settings.layers = Math.round(clampNumber(stored?.layers, DEFAULT_SETTINGS.layers, 0, 7));
    settings.accent = Math.round(clampNumber(stored?.accent, DEFAULT_SETTINGS.accent, 0, 0xffffff));
    settings.sampleMs = clampNumber(stored?.sampleMs, DEFAULT_SETTINGS.sampleMs, 100, 5000);
    settings.history = Math.round(clampNumber(stored?.history, DEFAULT_SETTINGS.history, 10, 600));
    settings.caption = typeof stored?.caption === "string" && stored.caption.trim()
        ? stored.caption
        : DEFAULT_SETTINGS.caption;
    settings.note = typeof stored?.note === "string" ? stored.note : DEFAULT_SETTINGS.note;
    trimHistory();
}
function saveSettings() {
    xbase.storage.set(SETTINGS_KEY, {
        overlay: settings.overlay,
        detailed: settings.detailed,
        position: settings.position,
        profile: settings.profile,
        layers: settings.layers,
        accent: settings.accent,
        sampleMs: settings.sampleMs,
        history: settings.history,
        caption: settings.caption,
        note: settings.note
    });
}
function trimHistory() {
    while (frameHistory.length > settings.history) {
        frameHistory.shift();
    }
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
function refreshSnapshot(force = false) {
    const now = Date.now();
    const interval = clampNumber(settings.sampleMs, DEFAULT_SETTINGS.sampleMs, 100, 5000);
    if (!force && now - lastSnapshotAt < interval)
        return;
    lastSnapshotAt = now;
    snapshot = xbase.game.snapshot();
    const ready = xbase.game.read("worldReady");
    worldReady = typeof ready === "boolean" ? ready : snapshot.worldReady === true;
    const frameDelta = xbase.game.read("frameDelta");
    const delta = typeof frameDelta === "number" && frameDelta > 0
        ? frameDelta
        : snapshot.frameDelta;
    if (delta > 0) {
        fps = 1 / delta;
    }
    shiftDown = xbase.input.isDown(VK_SHIFT);
}
function recordFrame(deltaSeconds) {
    if (deltaSeconds <= 0 || deltaSeconds > 1)
        return;
    const instant = 1 / deltaSeconds;
    fps = fps <= 0 ? instant : fps * 0.9 + instant * 0.1;
    frameHistory.push(instant);
    trimHistory();
}
function positionLabel() {
    return settings.position === "left" ? "左上方" : "右上方";
}
function profileLabel() {
    return ["安全", "平衡", "激进"][settings.profile] ?? "平衡";
}
function layerLabel() {
    const names = [];
    if ((settings.layers & 1) !== 0)
        names.push("帧时间");
    if ((settings.layers & 2) !== 0)
        names.push("游戏快照");
    if ((settings.layers & 4) !== 0)
        names.push("输入状态");
    return names.length > 0 ? names.join("、") : "无";
}
function accentHex() {
    return settings.accent.toString(16).toUpperCase().padStart(6, "0");
}
function statusText() {
    const memoryMb = stats.memoryBytes / MEGABYTE;
    return `运行 ${uptimeSeconds} 秒 · 状态 ${STATE_LABELS[stats.state]}`
        + ` · 回调 ${stats.lastCallbackMs.toFixed(1)} 毫秒`
        + ` · 超预算 ${stats.overBudgetCount} 次 · 内存 ${memoryMb.toFixed(1)} 兆字节`;
}
function snapshotText() {
    if (!worldReady || !snapshot)
        return "世界尚未就绪，等待游戏场景加载";
    const player = snapshot.player;
    const vehicle = snapshot.vehicle;
    const world = snapshot.world;
    const playerText = player?.valid
        ? `生命 ${Math.round(player.health)} · 护甲 ${Math.round(player.armour)} · 金钱 ${player.money}`
        : "玩家数据不可用";
    const vehicleText = vehicle && vehicle.id > 0
        ? `载具编号 ${vehicle.id} · 生命 ${Math.round(vehicle.health)}`
        : "当前未驾驶载具";
    const worldText = world
        ? `世界时间 ${String(world.hour).padStart(2, "0")}:${String(world.minute).padStart(2, "0")}`
        : "世界数据不可用";
    return `${playerText}\n${vehicleText}\n${worldText}`;
}
function keysText() {
    return `加速键：${shiftDown ? "按下" : "松开"} · 采样间隔：${Math.round(settings.sampleMs)} 毫秒`;
}
function settingsSummary() {
    return `位置：${positionLabel()} · 模式：${profileLabel()} · 图层：${layerLabel()}`
        + ` · 强调色：#${accentHex()} · 历史 ${settings.history} 条`;
}
function messageText() {
    return `插件模板：帧率 ${fps.toFixed(1)} 帧/秒，`
        + `脚本内存 ${(stats.memoryBytes / MEGABYTE).toFixed(1)} 兆字节，`
        + `模式 ${profileLabel()}`;
}
function pushPanel(now, force = false) {
    if (!force && now - lastPanelAt < PANEL_INTERVAL_MS)
        return;
    lastPanelAt = now;
    xbase.panel.notify("fps", Math.max(0, Math.min(144, fps)));
    xbase.panel.notifyText("status", statusText());
    xbase.panel.notifyText("snapshot", snapshotText());
    xbase.panel.notifyText("keys", keysText());
    xbase.panel.notifyText("summary", settingsSummary());
}
function drawOverlay() {
    if (!settings.overlay || !worldReady)
        return;
    const display = xbase.overlay.displaySize();
    const screenWidth = Math.max(1, Math.floor(display.width));
    const screenHeight = Math.max(1, Math.floor(display.height));
    const panelWidth = Math.max(1, Math.min(320, screenWidth - 16));
    const x = settings.position === "left"
        ? 8
        : Math.max(8, screenWidth - panelWidth - 8);
    const y = 8;
    const right = x + panelWidth;
    const accent = (settings.accent | 0xff000000) >>> 0;
    const caption = settings.caption.trim() || DEFAULT_SETTINGS.caption;
    const lines = [
        `帧率 ${fps.toFixed(1)} 帧/秒`,
        `帧时间 ${(1000 / Math.max(1, fps)).toFixed(1)} 毫秒`,
        `脚本内存 ${(stats.memoryBytes / MEGABYTE).toFixed(1)} 兆字节`
    ];
    if (settings.detailed && (settings.layers & 1) !== 0 && frameHistory.length > 0) {
        const lowest = Math.max(1, Math.min(...frameHistory));
        lines.push(`历史 ${frameHistory.length} 帧 · 最低 ${lowest.toFixed(1)} 帧/秒`);
    }
    if (settings.detailed && (settings.layers & 2) !== 0 && snapshot?.player?.valid) {
        lines.push(`玩家生命 ${Math.round(snapshot.player.health)} 金钱 ${snapshot.player.money}`);
    }
    if (settings.detailed && (settings.layers & 2) !== 0 && snapshot?.vehicle && snapshot.vehicle.id > 0) {
        lines.push(`载具编号 ${snapshot.vehicle.id} 生命 ${Math.round(snapshot.vehicle.health)}`);
    }
    if (settings.detailed && (settings.layers & 2) !== 0 && snapshot?.world) {
        lines.push(`世界 ${String(snapshot.world.hour).padStart(2, "0")}:`
            + `${String(snapshot.world.minute).padStart(2, "0")} 天气 ${snapshot.world.weather}`);
    }
    if (settings.detailed && (settings.layers & 4) !== 0) {
        lines.push(`加速键 ${shiftDown ? "按下" : "松开"} · 模式 ${profileLabel()}`);
    }
    const headerHeight = 34;
    const lineHeight = 16;
    const panelHeight = Math.min(screenHeight - 16, headerHeight + lines.length * lineHeight + 8);
    const bottom = y + panelHeight;
    xbase.overlay.rectFilled(x, y, right, bottom, COLOR_BG);
    xbase.overlay.rect(x, y, right, bottom, accent, 1);
    xbase.overlay.text(x + 10, y + 8, accent, caption.slice(0, 18));
    xbase.overlay.text(Math.max(x + 10, x + panelWidth - 52), y + 8, COLOR_DIM, positionLabel());
    xbase.overlay.line(x + 8, y + 26, right - 8, y + 26, accent, 1);
    for (let index = 0; index < lines.length; index += 1) {
        const lineY = y + headerHeight + index * lineHeight;
        if (lineY + 10 > bottom)
            break;
        xbase.overlay.text(x + 10, lineY, index < 3 ? COLOR_TEXT : COLOR_DIM, lines[index]);
    }
}
function mountPanel() {
    xbase.panel.mount({
        title: "插件模板",
        subtitle: "覆盖全部插件接口与面板控件的中文示例",
        pages: [
            {
                id: "overview",
                label: "概览",
                sections: [
                    {
                        id: "runtime",
                        label: "运行状态",
                        controls: [
                            { kind: "heading", id: "overview-title", label: "插件模板" },
                            { kind: "progress", id: "fps", label: "帧率", min: 0, max: 144, readOnly: true },
                            { kind: "text", id: "status", label: "脚本运行时", readOnly: true },
                            { kind: "text", id: "snapshot", label: "游戏快照", readOnly: true },
                            { kind: "text", id: "keys", label: "按键状态", readOnly: true },
                            { kind: "separator", id: "overview-separator" },
                            { kind: "text", id: "summary", label: "当前设置", readOnly: true }
                        ]
                    }
                ]
            },
            {
                id: "controls",
                label: "控件",
                sections: [
                    {
                        id: "switches",
                        label: "开关与布局",
                        controls: [
                            { kind: "heading", id: "controls-title", label: "全部控件类型" },
                            {
                                kind: "toggle",
                                id: "overlay",
                                label: "显示叠加层",
                                hint: "关闭后不绘制任何叠加内容"
                            },
                            {
                                kind: "toggle",
                                id: "detailed",
                                label: "显示详细数据",
                                hint: "在叠加层中补充历史、快照与输入信息"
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
                    },
                    {
                        id: "choices",
                        label: "选项与颜色",
                        controls: [
                            {
                                kind: "radio",
                                id: "profile",
                                label: "调优模式",
                                options: [
                                    { value: "safe", label: "安全" },
                                    { value: "balanced", label: "平衡" },
                                    { value: "aggressive", label: "激进" }
                                ]
                            },
                            {
                                kind: "multiselect",
                                id: "layers",
                                label: "叠加信息",
                                hint: "可同时选择多项叠加显示",
                                options: [
                                    { value: "frame", label: "帧时间" },
                                    { value: "game", label: "游戏快照" },
                                    { value: "input", label: "输入状态" }
                                ]
                            },
                            {
                                kind: "color",
                                id: "accent",
                                label: "强调色",
                                hint: "叠加层标题、边框与强调文字使用此颜色"
                            }
                        ]
                    },
                    {
                        id: "values",
                        label: "数值与文本",
                        controls: [
                            {
                                kind: "float",
                                id: "sampleMs",
                                label: "采样间隔",
                                bounded: true,
                                min: 100,
                                max: 5000,
                                step: 50,
                                format: "%.0f 毫秒"
                            },
                            {
                                kind: "int",
                                id: "history",
                                label: "历史长度",
                                bounded: true,
                                min: 10,
                                max: 600,
                                step: 10,
                                format: "%.0f 条"
                            },
                            {
                                kind: "text",
                                id: "caption",
                                label: "叠加层标题",
                                placeholder: "输入叠加层标题"
                            },
                            {
                                kind: "textarea",
                                id: "note",
                                label: "备注",
                                placeholder: "输入多行备注，用于验证文本读写",
                                hint: "失焦后保存"
                            }
                        ]
                    }
                ]
            },
            {
                id: "actions",
                label: "动作",
                sections: [
                    {
                        id: "shortcuts",
                        label: "动作与消息",
                        inlineLayout: true,
                        controls: [
                            { kind: "heading", id: "actions-title", label: "可执行动作" },
                            { kind: "action", id: "refresh", label: "刷新快照" },
                            { kind: "action", id: "message", label: "发送提示" },
                            { kind: "action", id: "showPanel", label: "显示面板" },
                            { kind: "action", id: "hidePanel", label: "隐藏面板" },
                            { kind: "action", id: "reset", label: "恢复默认" }
                        ]
                    }
                ]
            }
        ]
    });
    xbase.panel.bindValue("fps", () => fps);
    xbase.panel.bindText("status", () => statusText());
    xbase.panel.bindText("snapshot", () => snapshotText());
    xbase.panel.bindText("keys", () => keysText());
    xbase.panel.bindText("summary", () => settingsSummary());
    xbase.panel.bindText("caption", () => settings.caption, (value) => {
        settings.caption = value.trim() || DEFAULT_SETTINGS.caption;
        saveSettings();
        pushPanel(Date.now(), true);
    });
    xbase.panel.bindText("note", () => settings.note, (value) => {
        settings.note = value;
        saveSettings();
    });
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
        pushPanel(Date.now(), true);
    });
    xbase.panel.bindValue("profile", () => settings.profile, (value) => {
        settings.profile = Math.round(clampNumber(value, DEFAULT_SETTINGS.profile, 0, 2));
        saveSettings();
        pushPanel(Date.now(), true);
    });
    xbase.panel.bindValue("layers", () => settings.layers, (value) => {
        settings.layers = Math.round(clampNumber(value, DEFAULT_SETTINGS.layers, 0, 7));
        saveSettings();
        pushPanel(Date.now(), true);
    });
    xbase.panel.bindValue("accent", () => settings.accent, (value) => {
        settings.accent = Math.round(clampNumber(value, DEFAULT_SETTINGS.accent, 0, 0xffffff));
        saveSettings();
        pushPanel(Date.now(), true);
    });
    xbase.panel.bindValue("sampleMs", () => settings.sampleMs, (value) => {
        settings.sampleMs = clampNumber(value, DEFAULT_SETTINGS.sampleMs, 100, 5000);
        saveSettings();
        pushPanel(Date.now(), true);
    });
    xbase.panel.bindValue("history", () => settings.history, (value) => {
        settings.history = Math.round(clampNumber(value, DEFAULT_SETTINGS.history, 10, 600));
        trimHistory();
        saveSettings();
        pushPanel(Date.now(), true);
    });
    xbase.panel.bindAction("refresh", () => {
        refreshSnapshot(true);
        refreshRuntime();
        pushPanel(Date.now(), true);
        xbase.host.message("插件模板已刷新游戏快照");
    });
    xbase.panel.bindAction("message", () => {
        invoke("host.message", { text: messageText() });
    });
    xbase.panel.bindAction("showPanel", () => xbase.panel.show());
    xbase.panel.bindAction("hidePanel", () => xbase.panel.hide());
    xbase.panel.bindAction("reset", () => {
        Object.assign(settings, DEFAULT_SETTINGS);
        trimHistory();
        saveSettings();
        pushPanel(Date.now(), true);
        xbase.host.message("插件模板设置已恢复默认");
    });
}
function startTimers() {
    stopTimers();
    runtimeTimer = xbase.timers.setInterval(refreshRuntime, STATS_INTERVAL_MS);
    welcomeTimer = xbase.timers.setTimeout(() => {
        welcomeTimer = 0;
        xbase.host.message("插件模板已启用");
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
        xbase.log.info(`插件模板已加载，运行时版本 ${xbase.version}`);
    },
    onEnable() {
        active = true;
        enabledAt = Date.now();
        uptimeSeconds = 0;
        refreshRuntime();
        refreshSnapshot(true);
        mountPanel();
        startTimers();
        xbase.log.info("插件模板已启用，全部接口可用");
    },
    onFrame(deltaSeconds) {
        if (!active)
            return;
        recordFrame(deltaSeconds);
        refreshSnapshot(false);
        const now = Date.now();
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
        xbase.panel.unmount();
        xbase.log.info("插件模板已停用");
    }
};
globalThis.XBasePlugin = plugin;
