import {
  AlertTriangle,
  CheckCircle2,
  ChevronDown,
  ChevronRight,
  Circle,
  FolderOpen,
  LoaderCircle,
  Play,
  RefreshCw,
  RotateCcw,
  Save,
  Wrench,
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
  icon: typeof Play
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
    <li className="launch-check" data-tone={tone}>
      <span className="launch-check-icon" aria-hidden="true">
        <Icon size={15} strokeWidth={1.8} />
      </span>
      <span className="launch-check-copy">
        <strong>{label}</strong>
        <span>{detail}</span>
      </span>
      <Mark className="launch-check-mark" size={15} strokeWidth={2} aria-hidden="true" />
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
    <aside className="panel launch-check-panel" aria-labelledby="check-title">
      <div className="launch-check-head">
        <h2 id="check-title">启动检查</h2>
        <span className="launch-check-count">
          {hasData ? `${passedChecks} / ${totalChecks}` : `0 / ${totalChecks}`}
        </span>
      </div>

      <ul className="launch-check-list">
        <CheckRow
          icon={RefreshCw}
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
            icon={Play}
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
          icon={Play}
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
        <div className="launch-alert" role="alert">
          <AlertTriangle size={16} aria-hidden="true" />
          <span>{inspection.error}</span>
        </div>
      ) : null}

      {missing.length > 0 ? (
        <div className="launch-alert" role="alert">
          <AlertTriangle size={16} aria-hidden="true" />
          <span>缺少 {missing.map(missingLabel).join("、")}</span>
        </div>
      ) : null}

      {!configured ? (
        <p className="launch-hint">
          先选择游戏根目录，启动器会自动查找运行库与游戏主程序。
        </p>
      ) : null}

      <div className="launch-check-foot">
        <button
          type="button"
          className="button"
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
  menuLoading,
  menuLoadedPid,
  onLaunch,
  onLoadMenu,
}: {
  game: GameProfile
  runtime: RuntimeInfo
  inspection: InspectionState
  inspectionFresh: boolean
  dirty: boolean
  launching: boolean
  menuLoading: boolean
  menuLoadedPid: number | null
  onLaunch: () => void
  onLoadMenu: () => void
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
    <section className="panel launch-summary" aria-labelledby="stage-title">
      <div className="launch-summary-head">
        <div>
          <h2 id="stage-title">启动游戏</h2>
          <p>Vice City · Leonida</p>
        </div>
        <span className="launch-state" data-ready={ready ? "true" : "false"}>
          <span aria-hidden="true" />
          {status}
        </span>
      </div>

      <dl className="launch-facts">
        <div>
          <dt>游戏主程序</dt>
          <dd title={game.gamePath}>{game.gamePath || "尚未选择"}</dd>
        </div>
        <div>
          <dt>VIctory 运行时</dt>
          <dd title={value?.victoryPath}>{value?.victoryPath || "尚未选择"}</dd>
        </div>
        <div>
          <dt>工作目录</dt>
          <dd title={game.workingDirectory}>{game.workingDirectory || "按运行时自动推导"}</dd>
        </div>
        <div>
          <dt>渲染档位</dt>
          <dd>
            {frameGen} · {upscale} 升频
          </dd>
        </div>
      </dl>

      <p className="launch-hint">
        启动时会先保存当前参数，再由 VIctory 拉起游戏。进入游戏后按 M
        打开菜单；也可以在游戏运行后点“加载修改器”单独注入。
      </p>

      <div className="launch-actions">
        <button
          type="button"
          className="launch-primary"
          disabled={
            isRuntimePending(runtime) ||
            !runtime.available ||
            !configured ||
            launching ||
            checking
          }
          onClick={onLaunch}
        >
          {launching ? (
            <LoaderCircle className="spin" size={16} strokeWidth={2.2} />
          ) : (
            <Play size={15} fill="currentColor" strokeWidth={1.6} />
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
          <ChevronRight size={15} strokeWidth={2} aria-hidden="true" />
        </button>
        <button
          type="button"
          className="launch-secondary"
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
              ? "正在加载…"
              : menuLoadedPid
                ? "修改器已加载"
                : "加载修改器"}
          </span>
        </button>
      </div>

      <p className="launch-meta">
        检测于 {formatCheckedAt(inspection.checkedAt)}
        {ready ? " · 启动链路已就绪" : ""}
        {menuLoadedPid ? " · XMenu 已加载，游戏内按 M" : ""}
        {dirty ? " · 参数有改动，启动前会自动保存" : ""}
      </p>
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
  const [settingsReached, setSettingsReached] = useState(false)
  const settingsRef = useRef<HTMLDivElement | null>(null)
  const value = game.gta6
  const hasValue = Boolean(value)

  useEffect(() => {
    const node = settingsRef.current
    if (!node) {
      return
    }
    const scrollRoot = node.closest<HTMLElement>(".app-main")
    const observer = new IntersectionObserver(
      ([entry]) => {
        setSettingsReached(entry.isIntersecting)
      },
      {
        root: scrollRoot,
        threshold: 0,
        rootMargin: "-38% 0px -38% 0px",
      },
    )
    observer.observe(node)
    return () => observer.disconnect()
  }, [hasValue])

  if (!value) {
    return null
  }

  const runtimePending = isRuntimePending(runtime)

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
        onPatchGta6({ victoryPath: result.victoryPath })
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
          "已回填 VIctory 运行时与游戏主程序路径。",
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
      <header className="launch-head">
        <div>
          <span className="launch-tag">GTA6 · VIctory</span>
          <h1>{game.name.trim() || "GTA6"}</h1>
          <p>Grand Theft Auto VI · Vice City</p>
        </div>
        <span className="launch-runtime">
          {runtime.available
            ? `${runtime.platform} · v${runtime.appVersion}`
            : "未连接原生宿主"}
        </span>
      </header>

      <div className="launch-top">
        <LaunchStage
          game={game}
          runtime={runtime}
          inspection={inspection}
          inspectionFresh={inspectionFresh}
          dirty={dirty}
          launching={launching}
          menuLoading={menuLoading}
          menuLoadedPid={menuLoadedPid}
          onLaunch={onLaunch}
          onLoadMenu={onLoadMenu}
        />
        <CheckPanel
          game={game}
          inspection={inspection}
          inspectionFresh={inspectionFresh}
          runtime={runtime}
          onInspect={onInspect}
        />
      </div>

      <div className="launch-config" ref={settingsRef}>
        <section className="panel launch-block" aria-labelledby="paths-title">
          <div className="launch-block-head">
            <h2 id="paths-title">游戏路径</h2>
            <span>选择目录后自动回填</span>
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
            <PathField
              id="game-path"
              label="GTA6 主程序"
              description="game_scarlett_master.exe 的完整路径。"
              value={game.gamePath}
              placeholder="选择或自动识别 game_scarlett_master.exe"
              onBrowse={() =>
                void browseFile((gamePath) => {
                  onPatchGame({
                    gamePath,
                    workingDirectory:
                      defaultWorkingDirectory(value.victoryPath.trim()) ||
                      defaultWorkingDirectory(gamePath),
                  })
                })
              }
              onChange={(gamePath) =>
                onPatchGame({
                  gamePath,
                  workingDirectory:
                    defaultWorkingDirectory(value.victoryPath.trim()) ||
                    defaultWorkingDirectory(gamePath),
                })
              }
            />
            <PathField
              id="victory-path"
              label="VIctory 运行时"
              description="包含帧生成能力的 victory.exe。"
              value={value.victoryPath}
              placeholder="选择或自动识别 victory.exe"
              onBrowse={() =>
                void browseFile((victoryPath) => {
                  onPatchGta6({ victoryPath })
                  onPatchGame({
                    workingDirectory: defaultWorkingDirectory(victoryPath),
                  })
                })
              }
              onChange={(victoryPath) => {
                onPatchGta6({ victoryPath })
                onPatchGame({
                  workingDirectory: defaultWorkingDirectory(victoryPath),
                })
              }}
            />
          </div>

          <div className="field-note">
            <AlertTriangle size={15} aria-hidden="true" />
            <span>
              工作目录按 VIctory 所在目录自动推导；配置只保存到应用私有存储。
            </span>
          </div>
        </section>

        <section className="panel launch-block" aria-labelledby="render-title">
          <div className="launch-block-head">
            <h2 id="render-title">渲染档位</h2>
            <span>帧生成与升频</span>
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
        <header className="launch-head">
          <div>
            <span className="launch-tag">GTA6 · VIctory</span>
            <h1>GTA6</h1>
            <p>Grand Theft Auto VI · Vice City</p>
          </div>
        </header>
        <section className="panel">
          <div className="empty-state">
            <strong>GTA6 配置未就绪</strong>
            <p>启动配置尚未加载，请稍候或重新打开应用。</p>
          </div>
        </section>
      </div>
    )
  }

  return <Gta6GameView {...props} game={game} />
}
