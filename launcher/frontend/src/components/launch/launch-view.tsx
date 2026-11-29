import {
  AlertTriangle,
  CheckCircle2,
  ChevronDown,
  ChevronRight,
  Circle,
  Cpu,
  FolderOpen,
  Gauge,
  Gamepad2,
  HardDrive,
  LoaderCircle,
  Monitor,
  Play,
  RefreshCw,
  RotateCcw,
  Save,
  ShieldCheck,
  Sparkles,
  Zap,
} from "lucide-react"
import { useEffect, useRef, useState } from "react"

import { defaultWorkingDirectory } from "@/lib/games"
import {
  detectPaths,
  formatError,
  pickExecutable,
  pickGameDirectory,
} from "@/lib/runtime"
import type {
  AppNotice,
  DlssMode,
  GameProfile,
  GpuSchedulingState,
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
  gpuScheduling: GpuSchedulingState | null
  gpuBusy: boolean
  onLaunch: () => void
  onInspect: () => void
  onSave: () => void
  onReset: () => void
  onPatchGame: (patch: Partial<GameProfile>) => void
  onPatchGta6: (patch: Partial<Gta6RuntimeConfig>) => void
  onToggleGpu: (enabled: boolean) => void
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
  description: string
}> = [
  {
    value: "fsr",
    label: "FSR3 帧生成",
    description: "AMD FidelityFX 插帧，固定 2×，不依赖 HAGS",
  },
  {
    value: "dlss",
    label: "DLSS 帧生成",
    description: "RTX 显卡，支持 2×–6×，需要 HAGS",
  },
]

const MISSING_LABELS: Record<string, string> = {
  "victory.exe": "VIctory 启动器",
  "game_scarlett_master.exe": "GTA6 主程序",
  "game executable": "游戏主程序",
  "working directory": "工作目录",
  "victory.exe filename": "VIctory 文件名应为 victory.exe",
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


function isRuntimePending(runtime: RuntimeInfo): boolean {
  return runtime.platform === "检测中"
}

function hasLaunchPaths(game: GameProfile): boolean {
  return Boolean(
    game.gamePath.trim() &&
      game.workingDirectory.trim() &&
      game.gta6?.victoryPath.trim(),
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
    return "浏览器预览"
  }
  if (checking) {
    return "正在校验"
  }
  if (!configured) {
    return "选择游戏目录"
  }
  return ready ? "可以启动" : "需要配置"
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

function CheckRow({
  icon: Icon,
  label,
  detail,
  tone,
}: {
  icon: typeof Cpu
  label: string
  detail: string
  tone: CheckTone
}) {
  const Mark =
    tone === "ok"
      ? CheckCircle2
      : tone === "warn"
        ? AlertTriangle
        : Circle

  return (
    <li className="check-row" data-tone={tone}>
      <span className="check-glyph" aria-hidden="true">
        <Icon size={18} strokeWidth={1.9} />
      </span>
      <span className="check-copy">
        <strong>{label}</strong>
        <span>{detail}</span>
      </span>
      <Mark
        className="check-mark"
        size={17}
        strokeWidth={2}
        aria-hidden="true"
      />
    </li>
  )
}

function CheckPanel({
  game,
  inspection,
  inspectionFresh,
  runtime,
  onInspect,
}: {
  game: GameProfile
  inspection: InspectionState
  inspectionFresh: boolean
  runtime: RuntimeInfo
  onInspect: () => void
}) {
  const checking = inspection.status === "checking"
  const runtimePending = isRuntimePending(runtime)
  const hasData = inspectionFresh && inspection.data !== null
  const data = hasData ? inspection.data : null
  const isGta6 = Boolean(game.gta6)
  const configured = hasLaunchPaths(game)

  const checks = isGta6
    ? [
        runtime.available,
        Boolean(data?.victoryExists && data?.executableNameValid),
        Boolean(data?.gameExists && data?.gameNameValid),
        Boolean(data?.workingDirectoryExists),
      ]
    : [
        runtime.available,
        Boolean(data?.gameExists),
        Boolean(data?.workingDirectoryExists),
      ]
  const passedChecks = hasData ? checks.filter(Boolean).length : 0
  const totalChecks = checks.length
  const missing = hasData ? inspection.data?.missing ?? [] : []

  return (
    <aside className="panel check-panel" aria-labelledby="check-title">
      <div className="panel-heading">
        <div>
          <p className="panel-kicker">LAUNCH CHAIN</p>
          <h2 id="check-title">启动前检查</h2>
        </div>
        <span className="panel-counter">
          {hasData ? `${passedChecks}/${totalChecks}` : `0/${totalChecks}`}
        </span>
      </div>

      <ul className="check-list">
        <CheckRow
          icon={ShieldCheck}
          label="Kasumi 宿主"
          detail={
            runtimePending
              ? "正在连接 Kasumi 宿主"
              : runtime.available
                ? `${runtime.platform} · v${runtime.appVersion}`
                : "浏览器预览模式"
          }
          tone={
            runtime.available ? "ok" : runtimePending ? "pending" : "warn"
          }
        />
        {isGta6 ? (
          <CheckRow
            icon={Cpu}
            label="VIctory 运行时"
            detail={
              data
                ? data.victoryExists
                  ? game.gta6?.victoryPath ?? ""
                  : "未找到 victory.exe"
                : "等待路径检测"
            }
            tone={
              data ? (data.victoryExists ? "ok" : "warn") : "pending"
            }
          />
        ) : null}
        <CheckRow
          icon={Gamepad2}
          label={isGta6 ? "GTA6 主程序" : "游戏主程序"}
          detail={
            data
              ? data.gameExists
                ? game.gamePath
                : isGta6
                  ? "未找到 game_scarlett_master.exe"
                  : "未找到主程序"
              : "等待路径检测"
          }
          tone={data ? (data.gameExists ? "ok" : "warn") : "pending"}
        />
        <CheckRow
          icon={FolderOpen}
          label="运行时工作目录"
          detail={
            data
              ? data.workingDirectoryExists
                ? game.workingDirectory
                : "工作目录不存在"
              : "等待路径检测"
          }
          tone={
            data
              ? data.workingDirectoryExists
                ? "ok"
                : "warn"
              : "pending"
          }
        />
      </ul>

      {inspection.error ? (
        <div className="inline-alert" role="alert">
          <AlertTriangle size={16} aria-hidden="true" />
          <span>{inspection.error}</span>
        </div>
      ) : null}

      {missing.length > 0 ? (
        <div className="inline-alert" role="alert">
          <AlertTriangle size={16} aria-hidden="true" />
          <span>缺少 {missing.map(missingLabel).join("、")}</span>
        </div>
      ) : null}

      {!configured ? (
        <div className="inline-note">
          先选择游戏根目录，启动器会自动查找运行库与游戏主程序。
        </div>
      ) : null}

      <div className="panel-note">
        {game.gta6?.profile === "fsr"
          ? "FSR3 插帧依赖 DLSS 升频，请保持升频模式开启。"
          : "DLSS 帧生成需要开启 Windows 硬件加速 GPU 计划。"}
      </div>

      <div className="panel-actions">
        <button
          type="button"
          className="button button-secondary"
          onClick={onInspect}
          disabled={!runtime.available || checking}
        >
          <RefreshCw
            className={checking ? "spin" : ""}
            size={16}
            aria-hidden="true"
          />
          {checking ? "检测中" : "重新检测"}
        </button>
      </div>
    </aside>
  )
}

function TextField({
  id,
  label,
  description,
  icon: Icon = Gamepad2,
  value,
  placeholder,
  mono = false,
  onChange,
}: {
  id: string
  label: string
  description?: string
  icon?: typeof Cpu
  value: string
  placeholder?: string
  mono?: boolean
  onChange: (value: string) => void
}) {
  return (
    <label className="field" htmlFor={id}>
      <span className="field-label">{label}</span>
      <span className="field-control">
        <Icon size={16} strokeWidth={1.8} aria-hidden="true" />
        <input
          id={id}
          className={mono ? "text-input" : "text-input text-input-sans"}
          type="text"
          value={value}
          placeholder={placeholder}
          onChange={(event) => onChange(event.currentTarget.value)}
          spellCheck={false}
          autoComplete="off"
        />
      </span>
      {description ? <span className="field-hint">{description}</span> : null}
    </label>
  )
}

function PathField({
  id,
  label,
  description,
  value,
  placeholder,
  onBrowse,
  onChange,
}: {
  id: string
  label: string
  description?: string
  value: string
  placeholder?: string
  onBrowse: () => void
  onChange: (value: string) => void
}) {
  return (
    <label className="field" htmlFor={id}>
      <span className="field-label">{label}</span>
      <span className="field-control">
        <FolderOpen size={16} strokeWidth={1.8} aria-hidden="true" />
        <input
          id={id}
          className="text-input"
          type="text"
          value={value}
          placeholder={placeholder}
          onChange={(event) => onChange(event.currentTarget.value)}
          autoComplete="off"
          autoCorrect="off"
          spellCheck={false}
        />
        <button type="button" className="field-action" onClick={onBrowse}>
          浏览
        </button>
      </span>
      {description ? <span className="field-hint">{description}</span> : null}
    </label>
  )
}

function GpuCard({
  runtime,
  state,
  busy,
  onToggle,
}: {
  runtime: RuntimeInfo
  state: GpuSchedulingState | null
  busy: boolean
  onToggle: (enabled: boolean) => void
}) {
  const enabled = state?.enabled === true
  const supported = state?.supported === true
  const unavailable = !runtime.available || !state || !supported
  const tone = !state
    ? "pending"
    : !supported
      ? "warn"
      : enabled
        ? "ok"
        : "warn"

  return (
    <section className="panel config-card gpu-card" aria-labelledby="gpu-title">
      <div className="panel-heading">
        <div>
          <p className="panel-kicker">HARDWARE GPU SCHEDULING</p>
          <h2 id="gpu-title">硬件加速 GPU 计划</h2>
        </div>
        <span className="panel-icon" aria-hidden="true">
          <Zap size={18} strokeWidth={1.9} />
        </span>
      </div>

      <div className="gpu-status" data-tone={tone}>
        <span className="gpu-status-icon" aria-hidden="true">
          <Cpu size={18} strokeWidth={1.9} />
        </span>
        <span className="gpu-status-copy">
          <strong>
            {!runtime.available
              ? "需要 Kasumi 原生宿主"
              : !state
                ? "正在读取系统状态"
                : !supported
                  ? "当前系统不支持"
                  : enabled
                    ? "已开启"
                    : "未开启"}
          </strong>
          <span>
            {state?.message ||
              (runtime.available
                ? "读取 HKLM\\SYSTEM\\CurrentControlSet\\Control\\GraphicsDrivers"
                : "浏览器预览无法读取或修改系统设置。")}
          </span>
        </span>
        <button
          type="button"
          role="switch"
          aria-checked={enabled}
          aria-label="硬件加速 GPU 计划"
          className="switch"
          disabled={unavailable || busy}
          onClick={() => onToggle(!enabled)}
        >
          <span className="switch-thumb" aria-hidden="true" />
        </button>
      </div>

      <div className="gpu-meta">
        <span className="chip chip-quiet">
          {state?.elevated ? "宿主已提权" : "修改时按需 UAC"}
        </span>
        {state?.requiresRestart ? (
          <span className="chip chip-warn">需要重启 Windows</span>
        ) : null}
        {state?.cancelled ? (
          <span className="chip">上次授权已取消</span>
        ) : null}
      </div>

      <p className="field-hint">
        硬件加速 GPU 计划会影响 DLSS 帧生成与部分 DirectX 调度行为。
        修改系统级设置需要管理员权限，并在重启 Windows 后生效。
      </p>
    </section>
  )
}

function SaveBar({
  dirty,
  saving,
  hint,
  stuck,
  onSave,
  onReset,
}: {
  dirty: boolean
  saving: boolean
  hint: string
  stuck: boolean
  onSave: () => void
  onReset: () => void
}) {
  return (
    <footer className="save-bar" data-stuck={stuck ? "true" : "false"}>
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


function LaunchStage({
  game,
  runtime,
  inspection,
  inspectionFresh,
  dirty,
  launching,
  onLaunch,
}: {
  game: GameProfile
  runtime: RuntimeInfo
  inspection: InspectionState
  inspectionFresh: boolean
  dirty: boolean
  launching: boolean
  onLaunch: () => void
}) {
  const value = game.gta6
  const frameGen =
    value?.profile === "fsr" ? "FSR3 · 2×" : `DLSS · ${value?.frameGen ?? 2}×`
  const upscale =
    value?.dlssMode === "off"
      ? "关闭"
      : (value?.dlssMode ?? "balanced").toUpperCase()
  const ready =
    inspectionFresh &&
    inspection.status === "ready" &&
    inspection.data?.ready === true
  const checking = inspection.status === "checking"
  const configured = hasLaunchPaths(game)
  const status = launchStatus(
    runtime,
    inspection,
    inspectionFresh,
    configured,
  )

  return (
    <section className="game-stage" aria-labelledby="stage-title">
      <div className="stage-sun" aria-hidden="true" />
      <div className="stage-glow" aria-hidden="true" />
      <div className="stage-grid" aria-hidden="true" />
      <div className="stage-palms" aria-hidden="true">
        <span />
        <span />
      </div>
      <span className="stage-vi" aria-hidden="true">
        VI
      </span>

      <div className="stage-topline">
        <span className="stage-badge">
          PC · VIctory
          {value?.seriesS ? " · Series S" : " · Native"}
        </span>
        <span className="stage-badge stage-badge-quiet">{status}</span>
      </div>

      <div className="stage-content">
        <div className="stage-titleblock">
          <p className="stage-eyebrow">VICE CITY · LEONIDA</p>
          <h2 id="stage-title">
            Grand Theft Auto
            <span>VI</span>
          </h2>
          <p>
            {frameGen} 帧生成 · {upscale} 升频
          </p>
        </div>

        <div className="stage-actions">
          <span className="stage-check-time">
            检测于 {formatCheckedAt(inspection.checkedAt)}
          </span>
          <button
            type="button"
            className="launch-button"
            disabled={
              isRuntimePending(runtime) ||
              !runtime.available ||
              !configured ||
              launching ||
              checking
            }
            onClick={onLaunch}
          >
            <span className="launch-button-icon" aria-hidden="true">
              {launching ? (
                <LoaderCircle className="spin" size={19} strokeWidth={2.2} />
              ) : (
                <Play size={18} fill="currentColor" strokeWidth={1.6} />
              )}
            </span>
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
            <ChevronRight size={17} strokeWidth={2} aria-hidden="true" />
          </button>
          {dirty ? (
            <span className="stage-dirty-hint">
              当前参数有改动，启动时会先保存并重新校验
            </span>
          ) : null}
          {ready ? (
            <span className="stage-check-time">启动链路已就绪</span>
          ) : null}
        </div>
      </div>
    </section>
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
  gpuScheduling,
  gpuBusy,
  onLaunch,
  onInspect,
  onSave,
  onReset,
  onPatchGame,
  onPatchGta6,
  onToggleGpu,
  onNotify,
}: LaunchViewProps & { game: GameProfile }) {
  const [detecting, setDetecting] = useState(false)
  const [settingsReached, setSettingsReached] = useState(false)
  const settingsRef = useRef<HTMLDivElement | null>(null)
  const value = game.gta6
  const hasValue = Boolean(value)

  useEffect(() => {
    const node = settingsRef.current
    if (!node) {
      return
    }
    const observer = new IntersectionObserver(
      ([entry]) => {
        setSettingsReached(entry.isIntersecting)
      },
      {
        root: null,
        threshold: 0.05,
        rootMargin: "0px 0px -96px 0px",
      },
    )
    observer.observe(node)
    return () => observer.disconnect()
  }, [hasValue])

  if (!value) {
    return null
  }

  const configured = hasLaunchPaths(game)
  const ready =
    inspectionFresh &&
    inspection.status === "ready" &&
    inspection.data?.ready === true
  const runtimePending = isRuntimePending(runtime)
  const frameGen =
    value.profile === "fsr" ? "FSR3 · 2×" : `DLSS · ${value.frameGen}×`
  const upscale =
    value.dlssMode === "off" ? "关闭" : value.dlssMode.toUpperCase()

  async function browseFile(apply: (path: string) => void) {
    if (!runtime.available) {
      onNotify("info", "浏览器预览", "选择文件需要 Kasumi 原生宿主。")
      return
    }
    try {
      const selected = await pickExecutable()
      if (selected) {
        apply(selected)
      }
    } catch (error) {
      onNotify("error", "无法选择文件", formatError(error))
    }
  }

  async function browseFolder(apply: (path: string) => void) {
    if (!runtime.available) {
      onNotify("info", "浏览器预览", "选择目录需要 Kasumi 原生宿主。")
      return
    }
    try {
      const selected = await pickGameDirectory()
      if (selected) {
        apply(selected)
      }
    } catch (error) {
      onNotify("error", "无法选择目录", formatError(error))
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
      if (result.victoryPath) {
        onPatchGta6({
          victoryPath: result.victoryPath,
          cacheDir: result.cacheDir,
          dataDir: result.dataDir,
        })
      }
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
          "已回填 VIctory、游戏主程序、工作目录与缓存路径。",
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
    <div className="view view-launch">
      <header className="view-header">
        <div>
          <p className="eyebrow">
            <span>XBASE LAUNCHER</span>
            <span className="eyebrow-slash" aria-hidden="true">
              /
            </span>
            <span>VICE CITY</span>
          </p>
          <h1>{game.name.trim() || "GTA6"}</h1>
          <p className="view-lede">
            只保留启动所需的事：游戏路径、VIctory 运行时与渲染档位。
            一次配置，直接驶入雷奥尼达。
          </p>
        </div>
        <div className="header-status" data-state={ready ? "ready" : "idle"}>
          <span className="status-pulse" aria-hidden="true" />
          <span>
            {launchStatus(runtime, inspection, inspectionFresh, configured)}
          </span>
        </div>
      </header>

      <div className="launch-grid">
        <LaunchStage
          game={game}
          runtime={runtime}
          inspection={inspection}
          inspectionFresh={inspectionFresh}
          dirty={dirty}
          launching={launching}
          onLaunch={onLaunch}
        />
        <CheckPanel
          game={game}
          inspection={inspection}
          inspectionFresh={inspectionFresh}
          runtime={runtime}
          onInspect={onInspect}
        />
      </div>

      <section className="quick-facts" aria-label="当前启动参数">
        <div className="fact">
          <span className="fact-icon" aria-hidden="true">
            <Gauge size={18} strokeWidth={1.9} />
          </span>
          <span className="fact-copy">
            <span>帧生成</span>
            <strong>{frameGen}</strong>
          </span>
        </div>
        <div className="fact">
          <span className="fact-icon" aria-hidden="true">
            <Sparkles size={18} strokeWidth={1.9} />
          </span>
          <span className="fact-copy">
            <span>升频模式</span>
            <strong>{upscale}</strong>
          </span>
        </div>
        <div className="fact">
          <span className="fact-icon" aria-hidden="true">
            <Monitor size={18} strokeWidth={1.9} />
          </span>
          <span className="fact-copy">
            <span>目标规格</span>
            <strong>{value.seriesS ? "Series S" : "标准"}</strong>
          </span>
        </div>
        <div className="fact fact-path">
          <span className="fact-icon" aria-hidden="true">
            <HardDrive size={18} strokeWidth={1.9} />
          </span>
          <span className="fact-copy">
            <span>缓存目录</span>
            <strong title={value.cacheDir}>
              {value.cacheDir || "未设置"}
            </strong>
          </span>
        </div>
      </section>

      <div className="game-config-grid" ref={settingsRef}>
        <section className="panel config-card" aria-labelledby="paths-title">
          <div className="panel-heading">
            <div>
              <p className="panel-kicker">FILES & FOLDERS</p>
              <h2 id="paths-title">启动路径</h2>
            </div>
            <span className="panel-icon" aria-hidden="true">
              <FolderOpen size={18} strokeWidth={1.9} />
            </span>
          </div>

          <div className="path-scan">
            <div className="path-scan-copy">
              <strong>从游戏目录自动识别</strong>
              <span>
                选择一个包含 victory.exe 与 game_scarlett_master.exe
                的文件夹，路径会自动回填。
              </span>
            </div>
            <button
              type="button"
              className="button button-secondary"
              onClick={() => void detectFromDirectory()}
              disabled={!runtime.available || detecting}
            >
              {detecting ? (
                <LoaderCircle
                  className="spin"
                  size={16}
                  aria-hidden="true"
                />
              ) : (
                <FolderOpen size={16} aria-hidden="true" />
              )}
              {detecting ? "扫描中…" : "选择目录"}
            </button>
          </div>

          <div className="field-stack">
            <div className="field-grid">
              <TextField
                id="gta6-name"
                label="游戏名称"
                icon={Gamepad2}
                value={game.name}
                placeholder="GTA6"
                onChange={(name) => onPatchGame({ name })}
              />
              <TextField
                id="gta6-version"
                label="版本标签"
                icon={HardDrive}
                value={game.version}
                placeholder="VIctory"
                onChange={(version) => onPatchGame({ version })}
              />
            </div>

            <PathField
              id="victory-path"
              label="VIctory 启动器"
              description="包含帧生成能力的 victory.exe。"
              value={value.victoryPath}
              placeholder="选择或自动识别 victory.exe"
              onBrowse={() =>
                void browseFile((victoryPath) =>
                  onPatchGta6({ victoryPath }),
                )
              }
              onChange={(victoryPath) => onPatchGta6({ victoryPath })}
            />
            <PathField
              id="game-path"
              label="GTA6 主程序"
              description="game_scarlett_master.exe 的完整路径。"
              value={game.gamePath}
              placeholder="选择或自动识别 game_scarlett_master.exe"
              onBrowse={() =>
                void browseFile((gamePath) =>
                  onPatchGame({
                    gamePath,
                    workingDirectory:
                      game.workingDirectory.trim() ||
                      defaultWorkingDirectory(gamePath),
                  }),
                )
              }
              onChange={(gamePath) =>
                onPatchGame({
                  gamePath,
                  workingDirectory:
                    game.workingDirectory.trim() ||
                    defaultWorkingDirectory(gamePath),
                })
              }
            />
            <PathField
              id="working-directory"
              label="VIctory 工作目录"
              description="通常与 victory.exe 同级。"
              value={game.workingDirectory}
              placeholder="选择或自动识别工作目录"
              onBrowse={() =>
                void browseFolder((workingDirectory) =>
                  onPatchGame({ workingDirectory }),
                )
              }
              onChange={(workingDirectory) =>
                onPatchGame({ workingDirectory })
              }
            />
          </div>

          <details className="advanced-block">
            <summary>
              <span>
                <Cpu size={16} strokeWidth={1.9} aria-hidden="true" />
                高级运行时目录
              </span>
              <ChevronDown size={16} aria-hidden="true" />
            </summary>
            <div className="field-stack advanced-fields">
              <PathField
                id="cache-directory"
                label="缓存目录"
                description="留空时使用工作目录下的 cache。"
                value={value.cacheDir}
                placeholder="自动"
                onBrowse={() =>
                  void browseFolder((cacheDir) =>
                    onPatchGta6({ cacheDir }),
                  )
                }
                onChange={(cacheDir) => onPatchGta6({ cacheDir })}
              />
              <PathField
                id="data-directory"
                label="数据目录"
                description="留空时使用工作目录下的 data。"
                value={value.dataDir}
                placeholder="自动"
                onBrowse={() =>
                  void browseFolder((dataDir) => onPatchGta6({ dataDir }))
                }
                onChange={(dataDir) => onPatchGta6({ dataDir })}
              />
              <PathField
                id="streamline-directory"
                label="NVIDIA Streamline"
                description="留空时使用 LOCALAPPDATA 下的默认目录。"
                value={value.streamlineDir}
                placeholder="自动"
                onBrowse={() =>
                  void browseFolder((streamlineDir) =>
                    onPatchGta6({ streamlineDir }),
                  )
                }
                onChange={(streamlineDir) =>
                  onPatchGta6({ streamlineDir })
                }
              />
              <PathField
                id="fidelityfx-directory"
                label="AMD FidelityFX"
                description="留空时使用 LOCALAPPDATA 下的默认目录。"
                value={value.fidelityfxDir}
                placeholder="自动"
                onBrowse={() =>
                  void browseFolder((fidelityfxDir) =>
                    onPatchGta6({ fidelityfxDir }),
                  )
                }
                onChange={(fidelityfxDir) =>
                  onPatchGta6({ fidelityfxDir })
                }
              />
            </div>
          </details>

          <div className="field-note">
            <AlertTriangle size={15} aria-hidden="true" />
            <span>
              配置保存到应用私有存储，不写入游戏目录；浏览器预览时仅保存在本机。
            </span>
          </div>
        </section>

        <div className="config-column">
          <section
            className="panel config-card"
            aria-labelledby="render-title"
          >
            <div className="panel-heading">
              <div>
                <p className="panel-kicker">RENDER STACK</p>
                <h2 id="render-title">渲染链</h2>
              </div>
              <span className="panel-icon" aria-hidden="true">
                <Sparkles size={18} strokeWidth={1.9} />
              </span>
            </div>

            <fieldset className="field">
              <legend className="field-label">帧生成器</legend>
              <div className="choice-grid">
                {PROFILES.map((option) => (
                  <label key={option.value} className="choice">
                    <input
                      className="choice-input"
                      type="radio"
                      name="gta6-launch-profile"
                      value={option.value}
                      checked={value.profile === option.value}
                      onChange={() =>
                        onPatchGta6({
                          profile: option.value,
                          frameGen:
                            option.value === "fsr" ? 2 : value.frameGen,
                        })
                      }
                    />
                    <span className="choice-card">
                      <strong>{option.label}</strong>
                      <span>{option.description}</span>
                    </span>
                  </label>
                ))}
              </div>
            </fieldset>

            <div className="field-grid">
              <label className="field" htmlFor="upscale-mode">
                <span className="field-label">升频模式</span>
                <span className="select-shell">
                  <select
                    id="upscale-mode"
                    className="select-input"
                    value={value.dlssMode}
                    onChange={(event) =>
                      onPatchGta6({
                        dlssMode: event.currentTarget.value as DlssMode,
                      })
                    }
                  >
                    {DLSS_MODES.map((mode) => (
                      <option key={mode.value} value={mode.value}>
                        {mode.label} · {mode.description}
                      </option>
                    ))}
                  </select>
                  <ChevronDown size={15} aria-hidden="true" />
                </span>
              </label>

              <label className="field" htmlFor="frame-generation">
                <span className="field-label">插帧倍率</span>
                {value.profile === "dlss" ? (
                  <span className="select-shell">
                    <select
                      id="frame-generation"
                      className="select-input"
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
                    <ChevronDown size={15} aria-hidden="true" />
                  </span>
                ) : (
                  <span className="readonly-value">2× · FSR3 固定倍率</span>
                )}
              </label>
            </div>

            <div className="toggle-row">
              <div>
                <strong>Series S 目标规格</strong>
                <span>以 720p 渲染再升频，更省显存与带宽。</span>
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

            <div className="inline-note">
              {value.profile === "fsr"
                ? "FSR3 帧生成要求同时开启 DLSS 升频；建议保持均衡或质量模式。"
                : "DLSS 帧生成只支持 RTX 显卡，且需要 Windows 的硬件加速 GPU 计划。"}
            </div>
          </section>

          <GpuCard
            runtime={runtime}
            state={gpuScheduling}
            busy={gpuBusy}
            onToggle={onToggleGpu}
          />
        </div>
      </div>

      <SaveBar
        dirty={dirty}
        saving={saving}
        stuck={settingsReached}
        hint={
          runtimePending
            ? "等待宿主连接后即可保存并启动。"
            : "下次启动 GTA6 时会使用当前配置。"
        }
        onSave={onSave}
        onReset={onReset}
      />
    </div>
  )
}


export function LaunchView(props: LaunchViewProps) {
  const { game } = props
  if (!game || !game.gta6) {
    return (
      <div className="view view-launch">
        <header className="view-header">
          <div>
            <p className="eyebrow">
              <span>XBASE LAUNCHER</span>
              <span className="eyebrow-slash" aria-hidden="true">
                /
              </span>
              <span>VICE CITY</span>
            </p>
            <h1>GTA6</h1>
            <p className="view-lede">
              GTA6 启动配置尚未加载，请稍候或重新打开应用。
            </p>
          </div>
        </header>
        <section className="panel">
          <div className="empty-state">
            <span className="empty-icon" aria-hidden="true">
              <Gamepad2 size={26} strokeWidth={1.7} />
            </span>
            <strong>GTA6 配置未就绪</strong>
            <p>当前没有可用的 GTA6 启动配置。</p>
          </div>
        </section>
      </div>
    )
  }

  return <Gta6GameView {...props} game={game} />
}
