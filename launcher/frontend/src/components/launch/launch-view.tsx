import {
  AlertTriangle,
  ArrowUpRight,
  CheckCircle2,
  ChevronDown,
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
  short: string
  description: string
}> = [
  {
    value: "fsr",
    label: "FSR3 帧生成",
    short: "固定 2× · 不依赖 HAGS",
    description: "AMD FidelityFX 插帧，固定 2×，不依赖 HAGS",
  },
  {
    value: "dlss",
    label: "DLSS 帧生成",
    short: "2×–6× · 需要 HAGS",
    description: "RTX 显卡，支持 2×–6×，需要 HAGS",
  },
]

const MISSING_LABELS: Record<string, string> = {
  "victory.exe": "内置 VIctory 运行时",
  "builtin victory.exe": "启动器内置 victory.exe",
  "builtin darner.exe": "启动器内置 Darner",
  "builtin Foxhound.exe": "启动器内置 Foxhound",
  "mandy launcher script": "Mandy 终端启动脚本",
  "mandy runtime leonida.exe": "Mandy 运行时 leonida.exe",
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

function PathRow({
  id,
  label,
  value,
  placeholder,
  onBrowse,
  onChange,
  onReset,
}: {
  id: string
  label: string
  value: string
  placeholder: string
  onBrowse: () => void
  onChange: (value: string) => void
  onReset?: () => void
}) {
  return (
    <div className="lx-path-row" data-reset={onReset ? "true" : undefined}>
      <label className="lx-path-label" htmlFor={id}>
        {label}
      </label>
      <input
        id={id}
        className="lx-path-input"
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
          className="lx-path-browse"
          onClick={onReset}
          title={`恢复默认${label}`}
          aria-label={`恢复默认${label}`}
        >
          <RotateCcw size={13} strokeWidth={1.8} aria-hidden="true" />
        </button>
      ) : null}
      <button
        type="button"
        className="lx-path-browse"
        onClick={onBrowse}
        title={`浏览${label}`}
        aria-label={`浏览${label}`}
      >
        <FolderOpen size={14} strokeWidth={1.8} aria-hidden="true" />
      </button>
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
    return "正在连接"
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
  index: string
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
      index: "01",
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
      index: "02",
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
      index: "03",
      label: "GTA6 主程序",
      detail: data
        ? gameReady
          ? "game_scarlett_master.exe"
          : "未找到主程序"
        : "等待路径检测",
      tone: data ? (gameReady ? "ok" : "warn") : "pending",
    },
    {
      index: "04",
      label: "数据目录",
      detail: data
        ? dataDirectoryReady
          ? data.dataDirectoryExists
            ? data.dataDirectory
            : `${data.dataDirectory}（启动时创建）`
          : "没有可用的数据目录"
        : "等待路径检测",
      tone: data
        ? dataDirectoryReady
          ? "ok"
          : "warn"
        : "pending",
    },
    {
      index: "05",
      label: "缓存目录",
      detail: data
        ? cacheDirectoryReady
          ? data.cacheDirectoryExists
            ? data.cacheDirectory
            : `${data.cacheDirectory}（启动时创建）`
          : "没有可用的缓存目录"
        : "等待路径检测",
      tone: data
        ? cacheDirectoryReady
          ? "ok"
          : "warn"
        : "pending",
    },
  ]
}

function SaveBar({
  dirty,
  saving,
  hint,
  onSave,
  onReset,
}: {
  dirty: boolean
  saving: boolean
  hint: string
  onSave: () => void
  onReset: () => void
}) {
  return (
    <footer className="save-bar">
      <div className="save-bar-copy">
        <strong>{dirty ? "参数已修改" : "参数已保存"}</strong>
        <span>{dirty ? "保存后会重新检测路径。" : hint}</span>
      </div>
      <div className="save-bar-actions">
        <button
          type="button"
          className="button button-ghost"
          onClick={onReset}
          disabled={saving}
        >
          <RotateCcw size={16} aria-hidden="true" />
          恢复默认
        </button>
        <button
          type="button"
          className="button button-primary"
          onClick={onSave}
          disabled={!dirty || saving}
        >
          <Save size={16} aria-hidden="true" />
          {saving ? "保存中…" : "保存配置"}
        </button>
      </div>
    </footer>
  )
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

  const runtimePending = isRuntimePending(runtime)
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
  const frameGen =
    value.profile === "fsr" ? "FSR3 · 2×" : `DLSS · ${value.frameGen}×`
  const upscale =
    value.dlssMode === "off" ? "关闭升频" : `${value.dlssMode.toUpperCase()} 升频`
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
    <div className="view view-launch lx-page">
      <header className="lx-head">
        <div className="lx-head-copy">
          <span className="lx-kicker">GTA VI · 罪恶都市 · 雷奥尼达</span>
          <h1>Grand Theft Auto VI</h1>
          <p>
            {launcherLabel(launcherSource)} · {frameGen} ·{" "}
            {upscale}
          </p>
        </div>
        <div className="lx-host">
          <div className="lx-host-row">
            <span>宿主</span>
            <strong>
              {runtime.available
                ? `${runtime.platform} · v${runtime.appVersion}`
                : runtimePending
                  ? "正在连接"
                  : "浏览器预览"}
            </strong>
          </div>
          <div className="lx-host-row">
            <span>检测</span>
            <strong>{formatCheckedAt(inspection.checkedAt)}</strong>
          </div>
        </div>
      </header>

      <div className="lx-deck">
        <section
          className="lx-action"
          data-ready={ready ? "true" : "false"}
          aria-label="启动操作"
        >
          <div className="lx-action-copy">
            <span className="lx-action-label">启动状态 · {status}</span>
            <h2>启动 {game.name.trim() || "GTA6"}</h2>
            <code title={game.gamePath}>
              {game.gamePath || "尚未选择 game_scarlett_master.exe"}
            </code>
            <p>
              进入游戏后按 <kbd>M</kbd> 打开 XMenu
              {menuLoadedPid ? " · 修改器已注入" : ""}
              {dirty ? " · 参数将在启动前保存" : ""}
            </p>
          </div>
          <div className="lx-action-buttons">
            <button
              type="button"
              className="lx-launch"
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
                <LoaderCircle className="spin" size={16} strokeWidth={2.2} />
              ) : (
                <Play size={14} fill="currentColor" strokeWidth={1.6} />
              )}
              <span>
                {launchButtonLabel(
                  game,
                  runtime,
                  inspection,
                  inspectionFresh,
                  configured,
                  launching,
                )}
              </span>
              <ArrowUpRight size={15} strokeWidth={2} aria-hidden="true" />
            </button>
            <button
              type="button"
              className="lx-inject"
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
                <LoaderCircle className="spin" size={15} strokeWidth={2.1} />
              ) : menuLoadedPid ? (
                <CheckCircle2 size={15} strokeWidth={2} />
              ) : (
                <Wrench size={15} strokeWidth={1.9} />
              )}
              <span>
                {menuLoading
                  ? "正在加载修改器…"
                  : menuLoadedPid
                    ? "修改器已加载"
                    : "仅加载修改器"}
              </span>
            </button>
          </div>
        </section>

        <section className="lx-chain" aria-labelledby="chain-title">
          <header className="lx-section-head">
            <div>
              <h2 id="chain-title">启动链路</h2>
              <span>
                {passedChecks} / {checks.length} 就绪
              </span>
            </div>
            <button
              type="button"
              className="lx-text-button"
              onClick={onInspect}
              disabled={!runtime.available || inspection.status === "checking"}
            >
              <RefreshCw
                className={inspection.status === "checking" ? "spin" : ""}
                size={14}
                aria-hidden="true"
              />
              {inspection.status === "checking" ? "检测中" : "重新检测"}
            </button>
          </header>

          <ol className="lx-chain-list">
            {checks.map((item) => (
              <li
                key={item.index}
                className="lx-chain-item"
                data-tone={item.tone}
              >
                <span className="lx-chain-index">{item.index}</span>
                <div className="lx-chain-copy">
                  <strong>{item.label}</strong>
                  <span title={item.detail}>{item.detail}</span>
                </div>
                <span className="lx-chain-state">
                  <i aria-hidden="true" />
                  {item.state ?? TONE_TEXT[item.tone]}
                </span>
              </li>
            ))}
          </ol>

          {inspection.error ? (
            <div className="lx-alert" role="alert">
              <AlertTriangle size={15} aria-hidden="true" />
              <span>{inspection.error}</span>
            </div>
          ) : null}
          {missing.length > 0 ? (
            <div className="lx-alert" role="alert">
              <AlertTriangle size={15} aria-hidden="true" />
              <span>缺少 {missing.map(missingLabel).join("、")}</span>
            </div>
          ) : null}
        </section>
      </div>

      <section className="lx-config" aria-label="启动配置">
        <div className="lx-config-grid">
        <div className="lx-column">
          <header className="lx-col-head">
            <div>
              <h2 id="paths-title">路径</h2>
              <span>只需选择游戏目录，主程序会自动识别。</span>
            </div>
            <button
              type="button"
              className="lx-text-button"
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

          <div className="lx-path-list">
            <div className="lx-path-row">
              <span className="lx-path-label">游戏目录</span>
              <span
                className="lx-path-readonly"
                title={game.workingDirectory || game.gamePath}
              >
                {game.workingDirectory ||
                  parentDirectory(game.gamePath) ||
                  "未选择 · 点击“选择目录”"}
              </span>
              <span className="lx-path-tag">
                {game.gamePath ? "已识别" : "待选择"}
              </span>
            </div>
            <div className="lx-path-row">
              <span className="lx-path-label">主程序</span>
              <span className="lx-path-readonly" title={game.gamePath}>
                {fileName(game.gamePath) || "game_scarlett_master.exe"}
              </span>
              <span className="lx-path-tag">自动</span>
            </div>
            <div className="lx-path-row">
              <span className="lx-path-label">运行时来源</span>
              <div
                className="lx-source-toggle"
                role="group"
                aria-label="启动器来源"
              >
                <button
                  type="button"
                  data-active={launcherSource === "builtin" ? "true" : "false"}
                  onClick={() => onPatchGta6({ victorySource: "builtin" })}
                >
                  VIctory
                </button>
                <button
                  type="button"
                  data-active={launcherSource === "darner" ? "true" : "false"}
                  onClick={() => onPatchGta6({ victorySource: "darner" })}
                >
                  Darner
                </button>
                <button
                  type="button"
                  data-active={launcherSource === "foxhound" ? "true" : "false"}
                  onClick={() => onPatchGta6({ victorySource: "foxhound" })}
                >
                  Foxhound
                </button>
                <button
                  type="button"
                  data-active={launcherSource === "mandy" ? "true" : "false"}
                  onClick={() => onPatchGta6({ victorySource: "mandy" })}
                >
                  Mandy
                </button>
                <button
                  type="button"
                  data-active={customVictory ? "true" : "false"}
                  onClick={() => onPatchGta6({ victorySource: "custom" })}
                >
                  自定义
                </button>
              </div>
              <span className="lx-path-tag">
                {launcherLabel(launcherSource)}
              </span>
            </div>
            {customVictory ? (
              <PathRow
                id="victory-path"
                label="启动器"
                value={value.victoryPath}
                placeholder="未选择 · 可执行程序"
                onBrowse={() => void browseVictory()}
                onChange={(victoryPath) => onPatchGta6({ victoryPath })}
              />
            ) : (
              <div className="lx-path-row">
                <span className="lx-path-label">
                  {launcherLabel(launcherSource)}
                </span>
                <span
                  className="lx-path-readonly"
                  title={
                    inspectionFresh && inspection.data
                      ? inspection.data.victoryPath
                      : ""
                  }
                >
                  {inspectionFresh && inspection.data?.victoryPath
                    ? inspection.data.victoryPath
                    : "随启动器一起提供"}
                </span>
                <span className="lx-path-tag">
                  内置
                </span>
              </div>
            )}
            <PathRow
              id="data-directory"
              label="数据目录"
              value={value.dataDirectory}
              placeholder="可选 · 留空使用游戏目录 data"
              onBrowse={() => void browseDataDirectory()}
              onChange={(dataDirectory) => onPatchGta6({ dataDirectory })}
            />
            {resolvedData ? (
              <p className="lx-path-note" title={resolvedData}>
                实际数据：{resolvedData}
                {inspection.data?.dataDirectoryExists
                  ? ""
                  : "（启动时创建）"}
              </p>
            ) : null}
            <PathRow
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
            {resolvedCache ? (
              <p className="lx-path-note" title={resolvedCache}>
                实际缓存：{resolvedCache}
                {inspection.data?.cacheDirectoryExists
                  ? ""
                  : "（启动时创建）"}
              </p>
            ) : null}
          </div>
          <p className="lx-column-note">
            当前使用 {launcherLabel(launcherSource)}。数据目录留空时使用游戏目录下的
            data，也可以选择旧的 victory-fg\data 或其它目录，选择 victory-fg
            会自动匹配其中的 data 子目录。缓存目录留空时使用游戏目录下的
            cache，也可以选择其它目录，选择 victory-fg 会自动匹配其中的
            cache 子目录。Foxhound 会保留自己的配置界面；Mandy
            使用终端脚本启动并沿用这里的数据与缓存目录。
          </p>
        </div>

        <div className="lx-column">
          <header className="lx-col-head">
            <div>
              <h2 id="render-title">渲染</h2>
              <span>帧生成与升频决定启动参数。</span>
            </div>
          </header>

          <div className="lx-segments" role="group" aria-label="帧生成器">
            {PROFILES.map((option) => (
              <label
                key={option.value}
                className="lx-segment"
                data-active={
                  value.profile === option.value ? "true" : "false"
                }
                title={option.description}
              >
                <input
                  type="radio"
                  name="gta6-launch-profile"
                  value={option.value}
                  checked={value.profile === option.value}
                  onChange={() => {
                    const nextMode =
                      option.value === "fsr" &&
                      (value.dlssMode === "off" ||
                        value.dlssMode === "dlaa")
                        ? "balanced"
                        : value.dlssMode
                    onPatchGta6({
                      profile: option.value,
                      dlssMode: nextMode,
                      frameGen: option.value === "fsr" ? 2 : value.frameGen,
                    })
                  }}
                />
                <span className="lx-segment-body">
                  <strong>{option.label}</strong>
                  <small>{option.short}</small>
                </span>
              </label>
            ))}
          </div>

          <div className="lx-render-fields">
            <label className="lx-field" htmlFor="upscale-mode">
              <span className="lx-field-label">升频模式</span>
              <span className="lx-select-shell">
                <select
                  id="upscale-mode"
                  className="lx-select"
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
                <ChevronDown size={14} aria-hidden="true" />
              </span>
            </label>

            <label className="lx-field" htmlFor="frame-generation">
              <span className="lx-field-label">插帧倍率</span>
              {value.profile === "dlss" ? (
                <span className="lx-select-shell">
                  <select
                    id="frame-generation"
                    className="lx-select"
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
                  <ChevronDown size={14} aria-hidden="true" />
                </span>
              ) : (
                <span className="lx-readonly">2× · FSR3 固定倍率</span>
              )}
            </label>
          </div>

          <div className="lx-toggle-row">
            <div>
              <strong>Series S 目标规格</strong>
              <span>以 720p 渲染再升频，降低显存与带宽占用。</span>
            </div>
            <button
              type="button"
              role="switch"
              aria-checked={value.seriesS}
              aria-label="Series S 目标规格"
              className="switch"
              onClick={() => onPatchGta6({ seriesS: !value.seriesS })}
            >
              <span className="switch-thumb" aria-hidden="true" />
            </button>
          </div>

          <p className="lx-column-note">
            {value.profile === "fsr"
              ? "FSR3 帧生成要求同时开启 DLSS 升频；建议保持均衡或质量模式。"
              : "DLSS 帧生成只支持 RTX 显卡，且需要 Windows 的硬件加速 GPU 计划。"}
          </p>
        </div>
        </div>

        <SaveBar
          dirty={dirty}
          saving={saving}
          hint={
            runtimePending
              ? "等待宿主连接后即可保存并启动。"
              : "下次启动 GTA6 时会使用当前配置。"
          }
          onSave={onSave}
          onReset={onReset}
        />
      </section>
    </div>
  )
}

export function LaunchView(props: LaunchViewProps) {
  const { game } = props
  if (!game || !game.gta6) {
    return (
      <div className="view view-launch lx-page">
        <header className="lx-head">
          <div className="lx-head-copy">
            <span className="lx-kicker">GTA VI · 罪恶都市 · 雷奥尼达</span>
            <h1>Grand Theft Auto VI</h1>
            <p>启动器运行时</p>
          </div>
        </header>
        <div className="lx-empty">
          <strong>GTA6 配置未就绪</strong>
          <p>启动配置尚未加载，请稍候或重新打开应用。</p>
        </div>
      </div>
    )
  }

  return <Gta6GameView {...props} game={game} />
}
