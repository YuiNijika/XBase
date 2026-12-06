import {
  CheckCircle2,
  FolderOpen,
  LoaderCircle,
  Play,
  RefreshCw,
  RotateCcw,
  Save,
  Wrench,
} from "lucide-react"
import { useState } from "react"

import { defaultWorkingDirectory } from "@/lib/games"
import { launcherLabel } from "@/lib/launchers"
import { parentDirectory } from "@/lib/path-utils"
import {
  detectPaths,
  formatError,
  pickDirectory,
  pickExecutable,
  pickGameDirectory,
} from "@/lib/runtime"
import type {
  AppNotice,
  DlssMode,
  GameProfile,
  Gta6RuntimeConfig,
  InspectionState,
  LaunchProfile,
  RuntimeInfo,
  VictorySource,
} from "@/lib/types"

type Notify = (
  tone: AppNotice["tone"],
  title: string,
  message?: string,
) => void

type LaunchViewProps = {
  game: GameProfile | null
  inspection: InspectionState
  inspectionFresh: boolean
  runtime: RuntimeInfo
  dirty: boolean
  saving: boolean
  launching: boolean
  menuLoading: boolean
  menuLoadedPid: number | null
  onLaunch: () => void
  onLoadMenu: () => void
  onInspect: () => void
  onSave: () => void
  onReset: () => void
  onPatchGame: (patch: Partial<GameProfile>) => void
  onPatchGta6: (patch: Partial<Gta6RuntimeConfig>) => void
  onNotify: Notify
}

const DLSS_MODES: Array<{
  value: DlssMode
  label: string
  description: string
}> = [
  { value: "off", label: "关闭", description: "不启用升频" },
  { value: "dlaa", label: "DLAA", description: "原生分辨率抗锯齿" },
  { value: "quality", label: "质量", description: "更细腻的画面" },
  { value: "balanced", label: "均衡", description: "画质与性能平衡" },
  { value: "performance", label: "性能", description: "更高帧率" },
]

const PROFILES: Array<{
  value: LaunchProfile
  label: string
  mono: string
  short: string
  description: string
}> = [
  {
    value: "fsr",
    label: "FSR3 帧生成",
    mono: "FSR",
    short: "固定 2× · 不依赖 HAGS",
    description: "AMD FidelityFX 插帧，固定 2×，不依赖 HAGS",
  },
  {
    value: "dlss",
    label: "DLSS 帧生成",
    mono: "DLSS",
    short: "2×–6× · 需要 HAGS",
    description: "RTX 显卡，支持 2×–6×，需要 HAGS",
  },
]

const LAUNCHER_OPTIONS: Array<{
  value: VictorySource
  label: string
  mono: string
  short: string
}> = [
  { value: "builtin", label: "VIctory", mono: "VI", short: "内置运行时" },
  { value: "darner", label: "Darner", mono: "DN", short: "兼容 VIctory" },
  { value: "foxhound", label: "Foxhound", mono: "FH", short: "自带配置界面" },
  { value: "mandy", label: "Mandy", mono: "MD", short: "终端启动" },
  { value: "larp", label: "larp", mono: "LP", short: "社区增强版" },
  { value: "custom", label: "自定义", mono: "自", short: "选择可执行文件" },
]

const MISSING_LABELS: Record<string, string> = {
  "victory.exe": "内置 VIctory 运行时",
  "builtin victory.exe": "启动器内置 victory.exe",
  "builtin darner.exe": "启动器内置 Darner",
  "builtin Foxhound.exe": "启动器内置 Foxhound",
  "mandy launcher script": "Mandy 终端启动脚本",
  "mandy runtime leonida.exe": "Mandy 运行时 leonida.exe",
  "builtin larp.exe": "启动器内置 larp",
  "launcher executable": "自定义启动器",
  "game_scarlett_master.exe": "GTA6 主程序",
  "game executable": "游戏主程序",
  "working directory": "游戏目录",
  "data directory": "数据目录",
  "cache directory": "缓存目录",
  "victory.exe filename": "内置运行时文件名应为 victory.exe",
  "builtin victory.exe filename": "内置运行时文件名应为 victory.exe",
  "darner.exe filename": "Darner 文件名无效",
  "Foxhound.exe filename": "Foxhound 文件名无效",
  "mandy launcher script filename": "Mandy 启动脚本无效",
  "larp.exe filename": "larp.exe 文件名无效",
  "game_scarlett_master.exe filename":
    "游戏文件名应为 game_scarlett_master.exe",
  "executable filename": "主程序文件名无效",
}

function missingLabel(value: string): string {
  return MISSING_LABELS[value] ?? value
}

function formatCheckedAt(timestamp: number | null): string {
  if (!timestamp) {
    return "尚未检测"
  }
  return new Intl.DateTimeFormat("zh-CN", {
    hour: "2-digit",
    minute: "2-digit",
    second: "2-digit",
  }).format(timestamp)
}

function fileName(value: string): string {
  const trimmed = value.trim()
  if (!trimmed) {
    return ""
  }
  const parts = trimmed.split(/[\\/]/)
  return parts[parts.length - 1] || trimmed
}

function nestedDirectorySelection(value: string, child: string): string {
  const trimmed = value.trim().replace(/[\\/]+$/, "")
  if (!trimmed) {
    return ""
  }
  const parts = trimmed.split(/[\\/]/)
  const last = parts[parts.length - 1]?.toLowerCase()
  return last === child ? trimmed : `${trimmed}\\${child}`
}

function dataDirectorySelection(value: string): string {
  return nestedDirectorySelection(value, "data")
}

function cacheDirectorySelection(value: string): string {
  return nestedDirectorySelection(value, "cache")
}

function isRuntimePending(runtime: RuntimeInfo): boolean {
  return runtime.platform === "检测中"
}

function launcherHint(source: VictorySource): string {
  switch (source) {
    case "builtin":
      return "使用启动器内置的 VIctory 运行时，开箱即用。"
    case "darner":
      return "使用内置 Darner 启动器，兼容 VIctory 的配置与存档。"
    case "foxhound":
      return "Foxhound 会保留自己的配置界面，XMenu 在启动后自动注入。"
    case "mandy":
      return "Mandy 通过终端脚本启动，沿用这里的数据与缓存目录。"
    case "larp":
      return "larp 是社区增强版 VIctory（Rust），需放在 Larp\\bin 内并保留 dlss/fsr/D3D12 目录。"
    case "custom":
      return "选择自定义启动器可执行文件，适合自行替换运行时。"
    default:
      return ""
  }
}

function injectHint(source: VictorySource): string {
  if (source === "foxhound") {
    return "Foxhound 自带配置界面，XMenu 会在启动后自动注入。"
  }
  if (source === "mandy") {
    return "Mandy 通过终端脚本启动，XMenu 会在启动后自动注入。"
  }
  if (source === "larp") {
    return "larp 通过自带运行时启动，XMenu 会在启动后自动注入。"
  }
  return "启动后启动器会自动注入 XMenu。"
}

function PathField({
  id,
  label,
  value,
  placeholder,
  onChange,
  onBrowse,
  onReset,
}: {
  id: string
  label: string
  value: string
  placeholder: string
  onChange: (value: string) => void
  onBrowse: () => void
  onReset?: () => void
}) {
  return (
    <div className="cb-field">
      <span>{label}</span>
      <div className="cb-input-row">
        <input
          id={id}
          type="text"
          value={value}
          placeholder={placeholder}
          title={value}
          onChange={(event) => onChange(event.currentTarget.value)}
          autoComplete="off"
          autoCorrect="off"
          spellCheck={false}
        />
        {onReset ? (
          <button
            type="button"
            className="cb-button cb-button-ghost"
            onClick={onReset}
            title={`恢复默认${label}`}
            aria-label={`恢复默认${label}`}
          >
            <RotateCcw size={14} strokeWidth={1.8} aria-hidden="true" />
          </button>
        ) : null}
        <button
          type="button"
          className="cb-button cb-button-ghost"
          onClick={onBrowse}
          title={`浏览${label}`}
          aria-label={`浏览${label}`}
        >
          <FolderOpen size={14} strokeWidth={1.8} aria-hidden="true" />
        </button>
      </div>
    </div>
  )
}

function hasLaunchPaths(game: GameProfile): boolean {
  return Boolean(
    game.gamePath.trim() &&
      game.gta6 &&
      (game.gta6.victorySource !== "custom" ||
        game.gta6.victoryPath.trim()),
  )
}

function launchStatus(
  runtime: RuntimeInfo,
  inspection: InspectionState,
  inspectionFresh: boolean,
  configured: boolean,
): string {
  const checking = inspection.status === "checking"
  const ready =
    inspectionFresh &&
    inspection.status === "ready" &&
    inspection.data?.ready === true
  if (isRuntimePending(runtime)) {
    return "正在连接宿主"
  }
  if (!runtime.available) {
    return "尚未连接宿主"
  }
  if (checking) {
    return "正在校验"
  }
  if (!configured) {
    return "尚未选择游戏目录"
  }
  return ready ? "可以启动" : "仍有项目未就绪"
}

function launchButtonLabel(
  game: GameProfile,
  runtime: RuntimeInfo,
  inspection: InspectionState,
  inspectionFresh: boolean,
  configured: boolean,
  launching: boolean,
): string {
  const checking = inspection.status === "checking"
  const ready =
    inspectionFresh &&
    inspection.status === "ready" &&
    inspection.data?.ready === true
  const name = game.name.trim() || "GTA6"
  if (isRuntimePending(runtime)) {
    return "正在连接…"
  }
  if (!runtime.available) {
    return "仅宿主可启动"
  }
  if (launching) {
    return "正在启动…"
  }
  if (checking) {
    return "正在校验…"
  }
  if (!configured) {
    return "先选择游戏目录"
  }
  return ready ? `启动 ${name}` : "校验并启动"
}

type CheckTone = "ok" | "warn" | "pending"

type LaunchCheck = {
  label: string
  detail: string
  tone: CheckTone
  state?: string
}

const TONE_TEXT: Record<CheckTone, string> = {
  ok: "就绪",
  warn: "缺失",
  pending: "等待",
}

function buildLaunchChecks(
  game: GameProfile,
  runtime: RuntimeInfo,
  inspection: InspectionState,
  inspectionFresh: boolean,
): LaunchCheck[] {
  const runtimePending = isRuntimePending(runtime)
  const data = inspectionFresh ? inspection.data : null
  const source = game.gta6?.victorySource ?? "builtin"
  const customLauncher = source === "custom"
  const launcherReady = Boolean(
    data?.victoryExists && data?.executableNameValid,
  )
  const gameReady = Boolean(data?.gameExists && data?.gameNameValid)
  const dataDirectoryReady = Boolean(data?.dataDirectory)
  const cacheDirectoryReady = Boolean(data?.cacheDirectory)

  return [
    {
      label: "Kasumi 宿主",
      detail: runtimePending
        ? "正在连接…"
        : runtime.available
          ? `${runtime.platform} · v${runtime.appVersion}`
          : "浏览器预览模式",
      tone: runtime.available ? "ok" : "pending",
      state: runtime.available
        ? "就绪"
        : runtimePending
          ? "连接中"
          : "预览",
    },
    {
      label: launcherLabel(source),
      detail: data
        ? launcherReady
          ? data.victoryPath ||
            (customLauncher ? "已选择启动器" : "启动器内置")
          : customLauncher
            ? "自定义启动器不存在"
            : "启动器目录缺少所选运行时"
        : customLauncher
          ? "等待路径检测"
          : "随启动器一起提供",
      tone: data ? (launcherReady ? "ok" : "warn") : "pending",
    },
    {
      label: "GTA6 主程序",
      detail: data
        ? gameReady
          ? "game_scarlett_master.exe"
          : "未找到主程序"
        : "等待路径检测",
      tone: data ? (gameReady ? "ok" : "warn") : "pending",
    },
    {
      label: "数据目录",
      detail: data
        ? dataDirectoryReady
          ? data.dataDirectoryExists
            ? data.dataDirectory
            : `${data.dataDirectory}（启动时创建）`
          : "没有可用的数据目录"
        : "等待路径检测",
      tone: data ? (dataDirectoryReady ? "ok" : "warn") : "pending",
    },
    {
      label: "缓存目录",
      detail: data
        ? cacheDirectoryReady
          ? data.cacheDirectoryExists
            ? data.cacheDirectory
            : `${data.cacheDirectory}（启动时创建）`
          : "没有可用的缓存目录"
        : "等待路径检测",
      tone: data ? (cacheDirectoryReady ? "ok" : "warn") : "pending",
    },
  ]
}

function Gta6GameView({
  game,
  inspection,
  inspectionFresh,
  runtime,
  dirty,
  saving,
  launching,
  menuLoading,
  menuLoadedPid,
  onLaunch,
  onLoadMenu,
  onInspect,
  onSave,
  onReset,
  onPatchGame,
  onPatchGta6,
  onNotify,
}: LaunchViewProps & { game: GameProfile }) {
  const [detecting, setDetecting] = useState(false)
  const value = game.gta6

  if (!value) {
    return null
  }

  const ready =
    inspectionFresh &&
    inspection.status === "ready" &&
    inspection.data?.ready === true
  const configured = hasLaunchPaths(game)
  const checks = buildLaunchChecks(
    game,
    runtime,
    inspection,
    inspectionFresh,
  )
  const passedChecks = checks.filter((item) => item.tone === "ok").length
  const missing =
    inspectionFresh && inspection.data
      ? inspection.data.missing ?? []
      : []
  const status = launchStatus(
    runtime,
    inspection,
    inspectionFresh,
    configured,
  )
  const launcherSource = value.victorySource
  const customVictory = launcherSource === "custom"
  const resolvedCache =
    inspectionFresh && inspection.data
      ? inspection.data.cacheDirectory
      : ""
  const resolvedData =
    inspectionFresh && inspection.data
      ? inspection.data.dataDirectory
      : ""

  async function browseVictory() {
    if (!runtime.available) {
      onNotify("info", "浏览器预览", "选择文件需要 Kasumi 原生宿主。")
      return
    }
    try {
      const selected = await pickExecutable()
      if (selected) {
        onPatchGta6({
          victorySource: "custom",
          victoryPath: selected,
        })
      }
    } catch (error) {
      onNotify("error", "无法选择运行时", formatError(error))
    }
  }

  async function browseDataDirectory() {
    if (!runtime.available) {
      onNotify("info", "浏览器预览", "选择目录需要 Kasumi 原生宿主。")
      return
    }
    try {
      const selected = await pickDirectory()
      if (selected) {
        onPatchGta6({ dataDirectory: dataDirectorySelection(selected) })
      }
    } catch (error) {
      onNotify("error", "无法选择数据目录", formatError(error))
    }
  }

  async function browseCacheDirectory() {
    if (!runtime.available) {
      onNotify("info", "浏览器预览", "选择目录需要 Kasumi 原生宿主。")
      return
    }
    try {
      const selected = await pickDirectory()
      if (selected) {
        onPatchGta6({ cacheDirectory: cacheDirectorySelection(selected) })
      }
    } catch (error) {
      onNotify("error", "无法选择缓存目录", formatError(error))
    }
  }

  async function detectFromDirectory() {
    if (!runtime.available) {
      onNotify("info", "浏览器预览", "目录识别需要 Kasumi 原生宿主。")
      return
    }
    if (detecting) {
      return
    }
    try {
      const selected = await pickGameDirectory()
      if (!selected) {
        return
      }
      setDetecting(true)
      const result = await detectPaths(selected)
      if (result.gamePath) {
        onPatchGame({
          gamePath: result.gamePath,
          workingDirectory:
            result.workingDirectory ||
            defaultWorkingDirectory(result.gamePath),
        })
      }
      if (result.found) {
        onNotify(
          "success",
          "已识别 GTA6 目录",
          "已回填游戏主程序与工作目录。",
        )
      } else {
        onNotify(
          "error",
          "目录识别未完成",
          `缺少 ${result.missing.map(missingLabel).join("、")}，可手动补全。`,
        )
      }
    } catch (error) {
      onNotify("error", "无法识别游戏目录", formatError(error))
    } finally {
      setDetecting(false)
    }
  }

  return (
    <section className="cb-detail">
      <div className="cb-detail-grid">
        <div className="cb-panel">
          <header className="cb-panel-head">
            <div>
              <h2>启动器与路径</h2>
              <span>只需选择游戏目录，主程序会自动识别。</span>
            </div>
            <button
              type="button"
              className="cb-button cb-button-ghost"
              onClick={() => void detectFromDirectory()}
              disabled={!runtime.available || detecting}
            >
              {detecting ? (
                <LoaderCircle className="spin" size={14} aria-hidden="true" />
              ) : (
                <FolderOpen size={14} aria-hidden="true" />
              )}
              {detecting ? "扫描中" : "选择目录"}
            </button>
          </header>

          <div className="cb-form-stack">
            <div className="cb-field">
              <span>启动器来源</span>
              <div
                className="cb-type-picker cb-picker-3"
                role="radiogroup"
                aria-label="启动器来源"
              >
                {LAUNCHER_OPTIONS.map((option) => (
                  <button
                    key={option.value}
                    type="button"
                    role="radio"
                    aria-checked={launcherSource === option.value}
                    className="cb-type-option"
                    data-active={
                      launcherSource === option.value ? "true" : "false"
                    }
                    onClick={() =>
                      onPatchGta6({ victorySource: option.value })
                    }
                  >
                    <span className="cb-type-option-icon" aria-hidden="true">
                      <span>{option.mono}</span>
                    </span>
                    <span>
                      <strong>{option.label}</strong>
                      <small>{option.short}</small>
                    </span>
                  </button>
                ))}
              </div>
              <p className="cb-field-hint">{launcherHint(launcherSource)}</p>
            </div>

            {customVictory ? (
              <PathField
                id="victory-path"
                label="启动器路径"
                value={value.victoryPath}
                placeholder="未选择 · 可执行程序"
                onBrowse={() => void browseVictory()}
                onChange={(victoryPath) => onPatchGta6({ victoryPath })}
              />
            ) : (
              <label className="cb-field">
                <span>{launcherLabel(launcherSource)}</span>
                <input
                  readOnly
                  value={
                    inspectionFresh && inspection.data
                      ? inspection.data.victoryPath
                      : ""
                  }
                  placeholder="随启动器一起提供"
                  title={
                    inspectionFresh && inspection.data
                      ? inspection.data.victoryPath
                      : ""
                  }
                />
              </label>
            )}

            <label className="cb-field">
              <span>游戏目录</span>
              <input
                readOnly
                value={game.workingDirectory || parentDirectory(game.gamePath)}
                placeholder="未选择 · 点击“选择目录”"
                title={game.workingDirectory || game.gamePath}
              />
            </label>
            <label className="cb-field">
              <span>主程序</span>
              <input
                readOnly
                value={fileName(game.gamePath)}
                placeholder="game_scarlett_master.exe"
                title={game.gamePath}
              />
            </label>

            <PathField
              id="data-directory"
              label="数据目录"
              value={value.dataDirectory}
              placeholder="可选 · 留空使用游戏目录 data"
              onBrowse={() => void browseDataDirectory()}
              onChange={(dataDirectory) => onPatchGta6({ dataDirectory })}
            />
            <PathField
              id="cache-directory"
              label="缓存目录"
              value={value.cacheDirectory}
              placeholder="可选 · 留空使用游戏目录 cache"
              onBrowse={() => void browseCacheDirectory()}
              onChange={(cacheDirectory) => onPatchGta6({ cacheDirectory })}
              onReset={
                value.cacheDirectory
                  ? () => onPatchGta6({ cacheDirectory: "" })
                  : undefined
              }
            />
            {resolvedData || resolvedCache ? (
              <p className="cb-field-hint">
                实际数据：{resolvedData || "游戏目录 data"}
                {inspection.data?.dataDirectoryExists ? "" : "（启动时创建）"}
                <br />
                实际缓存：{resolvedCache || "游戏目录 cache"}
                {inspection.data?.cacheDirectoryExists ? "" : "（启动时创建）"}
              </p>
            ) : null}
          </div>
        </div>

        <div className="cb-panel">
          <header className="cb-panel-head">
            <div>
              <h2>渲染</h2>
              <span>帧生成与升频决定启动参数。</span>
            </div>
          </header>

          <div className="cb-form-stack">
            <div className="cb-field">
              <span>帧生成器</span>
              <div
                className="cb-type-picker cb-picker-2"
                role="radiogroup"
                aria-label="帧生成器"
              >
                {PROFILES.map((option) => (
                  <button
                    key={option.value}
                    type="button"
                    role="radio"
                    aria-checked={value.profile === option.value}
                    className="cb-type-option"
                    data-active={
                      value.profile === option.value ? "true" : "false"
                    }
                    title={option.description}
                    onClick={() => {
                      const nextMode =
                        option.value === "fsr" &&
                        (value.dlssMode === "off" ||
                          value.dlssMode === "dlaa")
                          ? "balanced"
                          : value.dlssMode
                      onPatchGta6({
                        profile: option.value,
                        dlssMode: nextMode,
                        frameGen:
                          option.value === "fsr" ? 2 : value.frameGen,
                      })
                    }}
                  >
                    <span className="cb-type-option-icon" aria-hidden="true">
                      <span>{option.mono}</span>
                    </span>
                    <span>
                      <strong>{option.label}</strong>
                      <small>{option.short}</small>
                    </span>
                  </button>
                ))}
              </div>
            </div>

            <label className="cb-field">
              <span>升频模式</span>
              <select
                value={value.dlssMode}
                onChange={(event) =>
                  onPatchGta6({
                    dlssMode: event.currentTarget.value as DlssMode,
                  })
                }
              >
                {DLSS_MODES.map((mode) => (
                  <option
                    key={mode.value}
                    value={mode.value}
                    disabled={
                      value.profile === "fsr" &&
                      (mode.value === "off" || mode.value === "dlaa")
                    }
                  >
                    {mode.label} · {mode.description}
                  </option>
                ))}
              </select>
            </label>

            <div className="cb-field">
              <span>插帧倍率</span>
              {value.profile === "dlss" ? (
                <select
                  value={value.frameGen}
                  onChange={(event) =>
                    onPatchGta6({
                      frameGen: Number(event.currentTarget.value),
                    })
                  }
                >
                  {[2, 3, 4, 5, 6].map((multiplier) => (
                    <option key={multiplier} value={multiplier}>
                      {multiplier}× 帧生成
                    </option>
                  ))}
                </select>
              ) : (
                <span className="cb-field-static">2× · FSR3 固定倍率</span>
              )}
            </div>

            <div className="cb-field">
              <span>Series S 目标规格</span>
              <label className="cb-switch">
                <input
                  type="checkbox"
                  checked={value.seriesS}
                  onChange={() => onPatchGta6({ seriesS: !value.seriesS })}
                />
                以 720p 渲染再升频
              </label>
            </div>

            <p className="cb-field-hint">
              {value.profile === "fsr"
                ? "FSR3 帧生成要求同时开启 DLSS 升频；建议保持均衡或质量模式。"
                : "DLSS 帧生成只支持 RTX 显卡，且需要 Windows 的硬件加速 GPU 计划。"}
            </p>
          </div>
        </div>
      </div>

      <div className="cb-panel">
        <header className="cb-panel-head">
          <div>
            <h2>启动与检测</h2>
            <span>
              {status} · {passedChecks}/{checks.length} 就绪
              {inspection.checkedAt
                ? ` · 检测于 ${formatCheckedAt(inspection.checkedAt)}`
                : ""}
            </span>
          </div>
          <span className="cb-status" data-ready={ready ? "true" : "false"}>
            <i aria-hidden="true" />
            {ready ? "已就绪" : "未就绪"}
          </span>
        </header>

        <dl className="cb-check-list">
          {checks.map((item) => (
            <div key={item.label}>
              <dt>{item.label}</dt>
              <dd data-tone={item.tone} title={item.detail}>
                <i aria-hidden="true" />
                {item.state ?? TONE_TEXT[item.tone]}
              </dd>
            </div>
          ))}
        </dl>

        {inspection.error ? (
          <p className="cb-form-error" role="alert">
            {inspection.error}
          </p>
        ) : null}
        {missing.length > 0 ? (
          <p className="cb-form-error" role="alert">
            缺少 {missing.map(missingLabel).join("、")}
          </p>
        ) : null}

        <div className="cb-action-row">
          <button
            type="button"
            className="cb-button cb-button-primary"
            disabled={
              isRuntimePending(runtime) ||
              !runtime.available ||
              !configured ||
              launching ||
              inspection.status === "checking"
            }
            onClick={onLaunch}
          >
            {launching ? (
              <LoaderCircle className="spin" size={14} strokeWidth={2.2} />
            ) : (
              <Play size={13} fill="currentColor" strokeWidth={1.6} />
            )}
            {launchButtonLabel(
              game,
              runtime,
              inspection,
              inspectionFresh,
              configured,
              launching,
            )}
          </button>
          <button
            type="button"
            className="cb-button cb-button-ghost"
            disabled={
              isRuntimePending(runtime) ||
              !runtime.available ||
              !configured ||
              launching ||
              menuLoading
            }
            onClick={onLoadMenu}
          >
            {menuLoading ? (
              <LoaderCircle className="spin" size={14} strokeWidth={2.1} />
            ) : menuLoadedPid ? (
              <CheckCircle2 size={14} strokeWidth={2} />
            ) : (
              <Wrench size={14} strokeWidth={1.9} />
            )}
            {menuLoading
              ? "正在加载修改器…"
              : menuLoadedPid
                ? "修改器已加载"
                : "仅加载修改器"}
          </button>
          <button
            type="button"
            className="cb-button cb-button-ghost"
            onClick={onInspect}
            disabled={!runtime.available || inspection.status === "checking"}
          >
            <RefreshCw
              className={inspection.status === "checking" ? "spin" : ""}
              size={14}
              aria-hidden="true"
            />
            {inspection.status === "checking" ? "检测中…" : "重新检测"}
          </button>
        </div>

        <p className="cb-panel-note">
          进入游戏后按 <kbd>M</kbd> 打开 XMenu
          {menuLoadedPid ? " · 修改器已注入" : ""}
          {dirty ? " · 参数将在启动前保存" : ""}。{injectHint(launcherSource)}
        </p>
      </div>

      <footer className="cb-savebar">
        <div>
          <strong>{dirty ? "参数已修改" : "参数已保存"}</strong>
          <span>
            {dirty
              ? "保存后会重新检测路径。"
              : isRuntimePending(runtime)
                ? "等待宿主连接后即可保存并启动。"
                : "下次启动 GTA6 时会使用当前配置。"}
          </span>
        </div>
        <div className="cb-save-actions">
          <button
            type="button"
            className="cb-button cb-button-ghost"
            onClick={onReset}
            disabled={saving}
          >
            <RotateCcw size={14} strokeWidth={1.8} />
            恢复默认
          </button>
          <button
            type="button"
            className="cb-button cb-button-primary"
            onClick={onSave}
            disabled={!dirty || saving}
          >
            <Save size={14} strokeWidth={1.9} />
            {saving ? "保存中…" : "保存配置"}
          </button>
        </div>
      </footer>
    </section>
  )
}

export function LaunchView(props: LaunchViewProps) {
  const { game } = props
  if (!game || !game.gta6) {
    return (
      <section className="cb-detail">
        <div className="cb-panel">
          <header className="cb-panel-head">
            <div>
              <h2>启动配置</h2>
              <span>GTA6 配置未就绪</span>
            </div>
          </header>
          <p className="cb-panel-note">
            启动配置尚未加载，请稍候或重新打开应用。
          </p>
        </div>
      </section>
    )
  }

  return <Gta6GameView {...props} game={game} />
}
