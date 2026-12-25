import {
  ArrowLeft,
  CheckCircle2,
  FolderOpen,
  ImagePlus,
  LoaderCircle,
  Play,
  RefreshCw,
  Save,
  Wrench,
  Copy,
  Square,
} from "lucide-react"
import { useEffect, useState } from "react"

import { GameCover } from "@/components/games/game-cover"
import { GameModsPanel } from "@/components/game/game-mods-panel"
import { LaunchView } from "@/components/launch/launch-view"
import { defaultWorkingDirectory } from "@/lib/games"
import { launcherLabel } from "@/lib/launchers"
import {
  getGameTypeMeta,
  isGta5Type,
  isGta6Type,
  isUnrealDefinitiveType,
  usesVictoryRuntime,
} from "@/lib/game-types"
import {
  formatError,
  ensureDirectory,
  listGameMods,
  pickDirectory,
  pickExecutable,
  readImage,
  readRuntimeConfig,
  revealPath,
  writeRuntimeConfig,
} from "@/lib/runtime"
import type {
  AppNotice,
  GameModsSnapshot,
  GameProfile,
  Gta6RuntimeConfig,
  InspectionState,
  RuntimeInfo,
} from "@/lib/types"

type Notify = (
  tone: AppNotice["tone"],
  title: string,
  message?: string,
) => void

type GameViewProps = {
  game: GameProfile
  inspection: InspectionState
  inspectionFresh: boolean
  runtime: RuntimeInfo
  dirty: boolean
  saving: boolean
  launching: boolean
  menuLoading: boolean
  menuLoadedPid: number | null
  onBack: () => void
  onLaunch: () => void
  onLoadMenu: () => void
  onInspect: () => void
  onSave: () => void
  onReset: () => void
  onPatchGame: (patch: Partial<GameProfile>) => void
  onPatchGta6: (patch: Partial<Gta6RuntimeConfig>) => void
  onNotify: Notify
  runningPid?: number | null
  onTerminateGame?: () => void
}

type DetailTab = "overview" | "config" | "mods" | "files" | "runtime"

function CustomGamePanel({
  game,
  runtime,
  dirty,
  saving,
  launching,
  onLaunch,
  onSave,
  onPatchGame,
  onNotify,
}: Pick<
  GameViewProps,
  | "game"
  | "runtime"
  | "dirty"
  | "saving"
  | "launching"
  | "onLaunch"
  | "onSave"
  | "onPatchGame"
  | "onNotify"
>) {
  const [busy, setBusy] = useState<"exe" | "cover" | "dir" | null>(null)
  const ready = Boolean(game.gamePath.trim())

  async function chooseExecutable() {
    if (!runtime.available) {
      onNotify("info", "浏览器预览", "选择主程序需要 Kasumi 原生宿主。")
      return
    }
    try {
      const selected = await pickExecutable()
      if (!selected) {
        return
      }
      setBusy("exe")
      onPatchGame({
        gamePath: selected,
        workingDirectory:
          game.workingDirectory || defaultWorkingDirectory(selected),
      })
    } catch (error) {
      onNotify("error", "无法选择主程序", formatError(error))
    } finally {
      setBusy(null)
    }
  }

  async function chooseDirectory() {
    if (!runtime.available) {
      onNotify("info", "浏览器预览", "选择目录需要 Kasumi 原生宿主。")
      return
    }
    try {
      const selected = await pickDirectory()
      if (selected) {
        setBusy("dir")
        onPatchGame({ workingDirectory: selected })
      }
    } catch (error) {
      onNotify("error", "无法选择游戏目录", formatError(error))
    } finally {
      setBusy(null)
    }
  }

  async function chooseCover() {
    if (!runtime.available) {
      onNotify("info", "浏览器预览", "选择封面需要 Kasumi 原生宿主。")
      return
    }
    try {
      const selected = await pickExecutable()
      if (!selected) {
        return
      }
      setBusy("cover")
      const dataUrl = await readImage(selected)
      onPatchGame({ coverImage: dataUrl })
    } catch (error) {
      onNotify("error", "无法读取封面", formatError(error))
    } finally {
      setBusy(null)
    }
  }

  return (
    <section className="cb-detail">
      <div className="cb-detail-grid">
        <div className="cb-panel">
          <header className="cb-panel-head">
            <div>
              <h2>启动配置</h2>
              <span>直接调用主程序，不经过启动器运行时。</span>
            </div>
            <button
              type="button"
              className="cb-button cb-button-primary"
              onClick={onLaunch}
              disabled={!ready || launching || !runtime.available}
            >
              {launching ? (
                <LoaderCircle className="spin" size={14} />
              ) : (
                <Play size={13} fill="currentColor" strokeWidth={1.6} />
              )}
              {launching ? "正在启动…" : "启动游戏"}
            </button>
          </header>

          <div className="cb-form-stack">
            <label className="cb-field">
              <span>游戏名称</span>
              <input
                value={game.name}
                onChange={(event) =>
                  onPatchGame({ name: event.currentTarget.value })
                }
              />
            </label>
            <label className="cb-field">
              <span>版本</span>
              <input
                value={game.version}
                placeholder="可选"
                onChange={(event) =>
                  onPatchGame({ version: event.currentTarget.value })
                }
              />
            </label>
            <div className="cb-field">
              <span>主程序</span>
              <div className="cb-input-row">
                <input
                  value={game.gamePath}
                  placeholder="尚未选择"
                  onChange={(event) =>
                    onPatchGame({ gamePath: event.currentTarget.value })
                  }
                />
                <button
                  type="button"
                  className="cb-button cb-button-ghost"
                  onClick={() => void chooseExecutable()}
                >
                  {busy === "exe" ? (
                    <LoaderCircle className="spin" size={14} />
                  ) : (
                    <FolderOpen size={14} strokeWidth={1.8} />
                  )}
                  选择
                </button>
              </div>
            </div>
            <div className="cb-field">
              <span>工作目录</span>
              <div className="cb-input-row">
                <input
                  value={game.workingDirectory}
                  placeholder="留空时使用主程序所在目录"
                  onChange={(event) =>
                    onPatchGame({ workingDirectory: event.currentTarget.value })
                  }
                />
                <button
                  type="button"
                  className="cb-button cb-button-ghost"
                  onClick={() => void chooseDirectory()}
                >
                  {busy === "dir" ? (
                    <LoaderCircle className="spin" size={14} />
                  ) : (
                    <FolderOpen size={14} strokeWidth={1.8} />
                  )}
                  浏览
                </button>
              </div>
            </div>
            <label className="cb-field">
              <span>启动参数</span>
              <input
                value={game.arguments}
                placeholder="可选，例如 -windowed -novsync"
                onChange={(event) =>
                  onPatchGame({ arguments: event.currentTarget.value })
                }
              />
            </label>
          </div>
        </div>

        <div className="cb-panel">
          <header className="cb-panel-head">
            <div>
              <h2>封面</h2>
              <span>支持 PNG、JPEG、WebP 与 GIF。</span>
            </div>
          </header>
          <div className="cb-cover-editor">
            <GameCover game={game} className="cb-cover-editor-image" />
            <button
              type="button"
              className="cb-button cb-button-ghost"
              onClick={() => void chooseCover()}
              disabled={busy !== null}
            >
              {busy === "cover" ? (
                <LoaderCircle className="spin" size={14} />
              ) : (
                <ImagePlus size={14} strokeWidth={1.8} />
              )}
              更换封面
            </button>
          </div>
          <p className="cb-panel-note">
            封面会显示在游戏库与详情页中，支持 PNG、JPEG、WebP 与 GIF。
          </p>
        </div>
      </div>

      <footer className="cb-savebar">
        <div>
          <strong>{dirty ? "有未保存的修改" : "配置已保存"}</strong>
          <span>{dirty ? "保存后会写入游戏库。" : "下次启动会使用当前配置。"}</span>
        </div>
        <button
          type="button"
          className="cb-button cb-button-primary"
          onClick={onSave}
          disabled={!dirty || saving}
        >
          <Save size={14} strokeWidth={1.9} />
          {saving ? "保存中…" : "保存配置"}
        </button>
      </footer>
    </section>
  )
}

function isGameReady(
  game: GameProfile,
  inspection: InspectionState,
  inspectionFresh: boolean,
): boolean {
  if (!game.gamePath.trim()) {
    return false
  }
  if (!usesVictoryRuntime(game.type)) {
    return true
  }
  if (!game.gta6) {
    return false
  }
  if (game.gta6.victorySource === "custom" && !game.gta6.victoryPath.trim()) {
    return false
  }
  return (
    inspectionFresh &&
    inspection.status === "ready" &&
    inspection.data?.ready === true
  )
}

function OverviewPanel({
  game,
  inspection,
  inspectionFresh,
  runtime,
  launching,
  menuLoading,
  menuLoadedPid,
  runningPid,
  onTerminateGame,
  onLaunch,
  onLoadMenu,
  onInspect,
}: Pick<
  GameViewProps,
  | "game"
  | "inspection"
  | "inspectionFresh"
  | "runtime"
  | "launching"
  | "menuLoading"
  | "menuLoadedPid"
  | "runningPid"
  | "onTerminateGame"
  | "onLaunch"
  | "onLoadMenu"
  | "onInspect"
>) {
  const meta = getGameTypeMeta(game.type)
  const ready = isGameReady(game, inspection, inspectionFresh)
  const vi = isGta6Type(game.type)
  const data = inspectionFresh ? inspection.data : null
  const checks = vi
    ? [
        { label: "Kasumi 宿主", value: runtime.available ? "已连接" : "预览模式" },
        {
          label: `${launcherLabel(game.gta6?.victorySource)} 运行时`,
          value: data
            ? data.victoryExists
              ? "已找到"
              : "缺失"
            : "等待检测",
        },
        {
          label: "游戏主程序",
          value: data
            ? data.gameExists
              ? "已找到"
              : "缺失"
            : "等待检测",
        },
        {
          label: "数据与缓存",
          value: data
            ? data.dataDirectory && data.cacheDirectory
              ? "已解析"
              : "缺失"
            : "等待检测",
        },
      ]
    : [
        { label: "Kasumi 宿主", value: runtime.available ? "已连接" : "预览模式" },
        {
          label: "游戏主程序",
          value: game.gamePath.trim() ? "已配置" : "未选择",
        },
        {
          label: "工作目录",
          value: game.workingDirectory.trim() ? "已配置" : "使用主程序目录",
        },
        {
          label: "XMenu",
          value: vi ? (menuLoadedPid ? "已加载" : "未加载") : "ASI 菜单",
        },
      ]

  return (
    <div className="cb-overview">
      <section className="cb-overview-main">
        <header className="cb-overview-head">
          <div>
            <h2>运行状态</h2>
            <span>{meta.label} · {meta.description}</span>
          </div>
          <span className="cb-status" data-ready={ready ? "true" : "false"}>
            <i aria-hidden="true" />
            {ready ? "已就绪" : "未就绪"}
          </span>
        </header>

        <dl className="cb-overview-checks">
          {checks.map((item) => (
            <div key={item.label}>
              <dt>{item.label}</dt>
              <dd>{item.value}</dd>
            </div>
          ))}
        </dl>

        {vi && inspection.error ? (
          <p className="cb-form-error" role="alert">
            {inspection.error}
          </p>
        ) : null}
      </section>

      <aside className="cb-overview-side">
        <h2>快速操作</h2>
        <button
          type="button"
          className="cb-button cb-button-primary cb-overview-action"
          onClick={onLaunch}
          disabled={!ready || launching || !runtime.available}
        >
          {launching ? (
            <LoaderCircle className="spin" size={15} />
          ) : (
            <Play size={14} fill="currentColor" strokeWidth={1.6} />
          )}
          {launching ? "正在启动…" : "启动游戏"}
        </button>
        {vi ? (
          <button
            type="button"
            className="cb-button cb-button-ghost cb-overview-action"
            onClick={onLoadMenu}
            disabled={!game.gamePath.trim() || menuLoading || !runtime.available}
          >
            {menuLoading ? (
              <LoaderCircle className="spin" size={15} />
            ) : menuLoadedPid ? (
              <CheckCircle2 size={15} strokeWidth={2} />
            ) : (
              <Wrench size={15} strokeWidth={1.9} />
            )}
            {menuLoadedPid ? "XMenu 已加载" : "加载 XMenu"}
          </button>
        ) : null}
        {vi ? (
          <button
            type="button"
            className="cb-button cb-button-ghost cb-overview-action"
            onClick={onInspect}
            disabled={inspection.status === "checking" || !runtime.available}
          >
            <RefreshCw
              className={inspection.status === "checking" ? "spin" : ""}
              size={15}
              strokeWidth={1.9}
            />
            {inspection.status === "checking" ? "检测中…" : "重新检测路径"}
          </button>
        ) : null}
        {runningPid ? (
          <button
            type="button"
            className="cb-button cb-button-ghost cb-overview-action cb-overview-terminate"
            onClick={onTerminateGame}
            disabled={!runtime.available}
          >
            <Square size={14} strokeWidth={1.9} />
            结束游戏进程 · PID {runningPid}
          </button>
        ) : null}
        <p className="cb-overview-note">
          进入游戏后按 <kbd>M</kbd> 打开 XMenu，<kbd>Esc</kbd> 关闭。
        </p>
      </aside>
    </div>
  )
}

function RuntimeConfigPanel({
  game,
  runtime,
  onNotify,
}: {
  game: GameProfile
  runtime: RuntimeInfo
  onNotify: Notify
}) {
  const hasPath =
    Boolean(game.gamePath.trim()) || Boolean(game.workingDirectory.trim())
  const [config, setConfig] = useState<Record<string, any> | null>(null)
  const [path, setPath] = useState("")
  const [loading, setLoading] = useState(false)
  const [saving, setSaving] = useState(false)
  const [error, setError] = useState("")
  const [reloadKey, setReloadKey] = useState(0)

  useEffect(() => {
    let active = true
    if (!hasPath || !runtime.available) {
      setConfig(null)
      setError(hasPath ? "" : "请先在「启动配置」中选择游戏主程序或目录。")
      return
    }
    setLoading(true)
    void (async () => {
      try {
        const result = await readRuntimeConfig(game)
        if (!active) return
        setConfig(result.config ?? {})
        setPath(result.path)
        setError("")
      } catch (reason) {
        if (active) setError(formatError(reason))
      } finally {
        if (active) setLoading(false)
      }
    })()
    return () => {
      active = false
    }
  }, [game, hasPath, runtime.available, reloadKey])

  function patch(mutate: (draft: Record<string, any>) => void) {
    setConfig((current) => {
      const draft: Record<string, any> = JSON.parse(JSON.stringify(current ?? {}))
      draft.asiLoader = draft.asiLoader ?? {}
      draft.modloader = draft.modloader ?? {}
      draft.modloader.plugins = draft.modloader.plugins ?? {}
      if (!Array.isArray(draft.asiLoader.extraSearchPaths))
        draft.asiLoader.extraSearchPaths = []
      if (!Array.isArray(draft.modloader.ignoreMods))
        draft.modloader.ignoreMods = []
      if (!Array.isArray(draft.modloader.includeMods))
        draft.modloader.includeMods = []
      mutate(draft)
      return draft
    })
  }

  async function save() {
    if (!config) {
      return
    }
    setSaving(true)
    try {
      const result = await writeRuntimeConfig(game, config)
      onNotify("success", "XBase 运行配置已保存", result.path)
    } catch (reason) {
      onNotify("error", "保存失败", formatError(reason))
    } finally {
      setSaving(false)
    }
  }

  const pluginKeys = ["std.asi", "std.data", "std.stream", "std.text", "std.txd"]
  const plugins = (config?.modloader?.plugins ?? {}) as Record<string, boolean>
  const listText = (value: unknown) =>
    Array.isArray(value) ? value.join(", ") : String(value ?? "")
  const parseList = (value: string) =>
    value
      .split(",")
      .map((item) => item.trim())
      .filter(Boolean)

  return (
    <section className="cb-panel cb-runtime-panel">
      <header className="cb-panel-head">
        <div>
          <h2>XBase 运行时配置</h2>
          <span>{path || "XBase/Library/config.json"} · 保存后下次启动生效。</span>
        </div>
        <div className="cb-prereq-head-actions">
          <button
            type="button"
            className="cb-button cb-button-ghost"
            onClick={() => setReloadKey((value) => value + 1)}
            disabled={loading || !runtime.available}
          >
            重新读取
          </button>
          <button
            type="button"
            className="cb-button cb-button-primary"
            onClick={() => void save()}
            disabled={!config || saving}
          >
            {saving ? "保存中…" : "保存"}
          </button>
        </div>
      </header>

      {!runtime.available ? (
        <p className="cb-panel-note">
          浏览器预览模式无法读写 XBase 配置，请在 Windows 宿主中操作。
        </p>
      ) : error ? (
        <p className="cb-form-error" role="alert">
          {error}
        </p>
      ) : loading && !config ? (
        <p className="cb-panel-note">
          <LoaderCircle className="spin" size={14} /> 正在读取配置…
        </p>
      ) : config ? (
        <div className="cb-runtime-form">
          <label className="cb-switch">
            <input
              type="checkbox"
              checked={Boolean(config.modloader?.enabled)}
              onChange={(event) =>
                patch((draft) => {
                  draft.modloader.enabled = event.currentTarget.checked
                })
              }
            />
            <span>启用 ModLoader</span>
          </label>
          <label className="cb-switch">
            <input
              type="checkbox"
              checked={Boolean(config.asiLoader?.loadLibraryAsis)}
              onChange={(event) =>
                patch((draft) => {
                  draft.asiLoader.loadLibraryAsis = event.currentTarget.checked
                })
              }
            />
            <span>加载 Library 内 ASI</span>
          </label>
          {pluginKeys.map((key) => (
            <label key={key} className="cb-switch">
              <input
                type="checkbox"
                checked={Boolean(plugins[key])}
                onChange={(event) =>
                  patch((draft) => {
                    draft.modloader.plugins[key] = event.currentTarget.checked
                  })
                }
              />
              <span>插件 {key}</span>
            </label>
          ))}
          <label className="cb-runtime-field">
            <span>优先级上限</span>
            <input
              type="number"
              value={Number(config.modloader?.priorityLimit ?? 100)}
              onChange={(event) =>
                patch((draft) => {
                  draft.modloader.priorityLimit = Number(event.currentTarget.value)
                })
              }
            />
          </label>
          <label className="cb-runtime-field">
            <span>Profile</span>
            <input
              type="text"
              value={String(config.modloader?.profile ?? "Default")}
              onChange={(event) =>
                patch((draft) => {
                  draft.modloader.profile = event.currentTarget.value
                })
              }
            />
          </label>
          <label className="cb-runtime-field">
            <span>额外 ASI 搜索路径（逗号分隔）</span>
            <input
              type="text"
              value={listText(config.asiLoader?.extraSearchPaths)}
              onChange={(event) =>
                patch((draft) => {
                  draft.asiLoader.extraSearchPaths = parseList(
                    event.currentTarget.value,
                  )
                })
              }
            />
          </label>
          <label className="cb-runtime-field">
            <span>忽略 MOD（逗号分隔）</span>
            <input
              type="text"
              value={listText(config.modloader?.ignoreMods)}
              onChange={(event) =>
                patch((draft) => {
                  draft.modloader.ignoreMods = parseList(event.currentTarget.value)
                })
              }
            />
          </label>
          <label className="cb-runtime-field">
            <span>仅包含 MOD（逗号分隔）</span>
            <input
              type="text"
              value={listText(config.modloader?.includeMods)}
              onChange={(event) =>
                patch((draft) => {
                  draft.modloader.includeMods = parseList(event.currentTarget.value)
                })
              }
            />
          </label>
        </div>
      ) : null}
    </section>
  )
}

function FilesPanel({
  game,
  runtime,
  onNotify,
}: {
  game: GameProfile
  runtime: RuntimeInfo
  onNotify: Notify
}) {
  const meta = getGameTypeMeta(game.type)
  const hasPath =
    Boolean(game.gamePath.trim()) || Boolean(game.workingDirectory.trim())
  const [snapshot, setSnapshot] = useState<GameModsSnapshot | null>(null)
  const [loading, setLoading] = useState(false)
  const [error, setError] = useState("")
  const [reloadKey, setReloadKey] = useState(0)

  useEffect(() => {
    let active = true
    if (!hasPath) {
      setSnapshot(null)
      setError("请先在「启动配置」中选择游戏主程序或目录。")
      return
    }
    if (!runtime.available) {
      setSnapshot(null)
      setError("")
      return
    }
    setLoading(true)
    setError("")
    listGameMods(game)
      .then((value) => {
        if (active) {
          setSnapshot(value)
        }
      })
      .catch((reason) => {
        if (active) {
          setSnapshot(null)
          setError(formatError(reason))
        }
      })
      .finally(() => {
        if (active) {
          setLoading(false)
        }
      })
    return () => {
      active = false
    }
  }, [game, hasPath, runtime.available, reloadKey])

  async function openOrCreate(path: string) {
    try {
      await ensureDirectory(path)
      await revealPath(path)
    } catch (reason) {
      onNotify("error", "无法打开目录", formatError(reason))
    }
  }

  async function copyPath(path: string) {
    try {
      await navigator.clipboard.writeText(path)
      onNotify("success", "已复制路径", path)
    } catch {
      onNotify("error", "复制失败", "当前环境不支持剪贴板。")
    }
  }

  const directories = (snapshot?.modDirectories ?? []).filter(
    (directory) =>
      !isGta6Type(game.type) ||
      [
        "gameRoot",
        "xbaseMods",
        "xbasePlugins",
        "launcherMods",
        "launcherRecords",
      ].includes(directory.id),
  )
  const filesHint = isGta5Type(game.type)
    ? "GTA V 的 ASI、scripts、mods、lml 与 DLC 安装位置。"
    : isUnrealDefinitiveType(game.type)
      ? "最终版的 Paks/~mods、LogicMods、Binaries/Win64 与 UE4SS 位置。"
      : "ModLoader、Ultimate ASI Loader、CLEO 与 XBase 的安装位置。"
  const legacyFiles =
    !isGta5Type(game.type) &&
    !isGta6Type(game.type) &&
    !isUnrealDefinitiveType(game.type)

  const rows = [
    { label: "游戏类型", value: meta.label },
    { label: "主程序", value: game.gamePath || "尚未选择" },
    { label: "工作目录", value: game.workingDirectory || "使用主程序所在目录" },
    { label: "启动参数", value: game.arguments || "无" },
    ...(isGta6Type(game.type) && game.gta6
      ? [
          {
            label: "数据目录",
            value: game.gta6.dataDirectory || "游戏目录\\data",
          },
          {
            label: "缓存目录",
            value: game.gta6.cacheDirectory || "游戏目录\\cache",
          },
          {
            label: "启动器来源",
            value:
              game.gta6.victorySource === "custom"
                ? game.gta6.victoryPath || "未选择自定义启动器"
                : launcherLabel(game.gta6.victorySource),
          },
        ]
      : []),
  ]

  return (
    <section className="cb-panel cb-files-panel">
      <header className="cb-panel-head">
        <div>
          <h2>文件位置</h2>
          <span>这些路径会用于启动游戏与加载修改器。</span>
        </div>
      </header>
      <dl className="cb-files-list">
        {rows.map((row) => (
          <div key={row.label}>
            <dt>{row.label}</dt>
            <dd title={row.value}>{row.value}</dd>
          </div>
        ))}
      </dl>

      {snapshot?.prerequisites && snapshot.prerequisites.length ? (
        <div className="cb-files-prereq">
          <div className="cb-files-mods-head">
            <div>
              <h3>前置组件位置</h3>
              <span>按当前检测到的前置展示其安装位置；缺失项显示应放置目录。</span>
            </div>
          </div>
          <ul className="cb-files-moddirs">
            {snapshot.prerequisites.map((item) => {
              const shortPath = item.detectedPath
                ? item.detectedPath.split(/[\\/]/).slice(-2).join("\\")
                : ""
              const expected =
                item.scanScope === "scriptsPlugins"
                  ? "scripts / plugins"
                  : "游戏根目录"
              return (
                <li
                  key={item.key}
                  className="cb-files-moddir"
                  data-exists={item.detected ? "true" : "false"}
                >
                  <div className="cb-files-moddir-main">
                    <strong>{item.label}</strong>
                    <small>
                      {item.hint ||
                        (item.detected ? "已检测到" : `缺失，应放在 ${expected}`)}
                    </small>
                    <code title={item.detectedPath ?? undefined}>
                      {item.detected ? shortPath || "已检测到" : expected}
                    </code>
                  </div>
                  <span className="cb-files-modstate">
                    {item.detected ? "已检测" : "缺失"}
                  </span>
                </li>
              )
            })}
          </ul>
        </div>
      ) : null}

      {legacyFiles ? (
        <div className="cb-files-prereq">
          <div className="cb-files-mods-head">
            <div>
              <h3>传统 / XBase 前置放置</h3>
              <span>传统前置与 XBase 前置的落地位置参考；装错位置会导致不加载。</span>
            </div>
          </div>
          <div className="cb-files-prereq-group">
            <h4>传统前置</h4>
            <ul>
              <li>
                <strong>ASI Loader</strong>
                <code>dinput8.dll / d3d8.dll</code>
                <small>放在游戏根目录（代理 DLL）</small>
              </li>
              <li>
                <strong>ModLoader</strong>
                <code>modloader.asi → scripts\ 或根目录；资源 → modloader\</code>
                <small>thelink ModLoader，按 modloader\ 目录加载资源</small>
              </li>
              <li>
                <strong>CLEO</strong>
                <code>III.CLEO.asi / VC.CLEO.asi / CLEO.asi</code>
                <small>放在游戏根目录</small>
              </li>
              <li>
                <strong>SilentPatch</strong>
                <code>SilentPatchIII/VC/SA.asi</code>
                <small>放在 scripts\</small>
              </li>
              <li>
                <strong>D3D8to9</strong>
                <code>d3d8.dll</code>
                <small>放在游戏根目录</small>
              </li>
            </ul>
          </div>
          <div className="cb-files-prereq-group">
            <h4>XBase 前置</h4>
            <ul>
              <li>
                <strong>XBase 加载桩</strong>
                <code>dinput8.dll / vorbisFile.dll</code>
                <small>放在游戏根目录，负责注入 XBase.dll</small>
              </li>
              <li>
                <strong>共享运行时</strong>
                <code>XBase.dll</code>
                <small>放在游戏根目录</small>
              </li>
              <li>
                <strong>内置 ModLoader</strong>
                <code>XBase\Asis\XBaseModLoader.asi</code>
                <small>随 XBase 提供，负责加载 XBase\Mods</small>
              </li>
              <li>
                <strong>MOD 与数据</strong>
                <code>XBase\Mods\&lt;模组&gt;\</code>
                <small>MOD 载荷、配置与日志</small>
              </li>
            </ul>
          </div>
        </div>
      ) : null}

      <div className="cb-files-mods">
        <div className="cb-files-mods-head">
          <div>
            <h3>MOD 目录</h3>
            <span>{filesHint}</span>
          </div>
          <button
            type="button"
            className="cb-icon-button"
            title="刷新 MOD 目录"
            aria-label="刷新 MOD 目录"
            disabled={loading || !runtime.available || !hasPath}
            onClick={() => setReloadKey((value) => value + 1)}
          >
            <RefreshCw
              className={loading ? "spin" : ""}
              size={14}
              strokeWidth={1.9}
              aria-hidden="true"
            />
          </button>
        </div>

        {!runtime.available ? (
          <p className="cb-panel-note">
            浏览器预览模式无法读取本地目录，请在 Windows 宿主中查看。
          </p>
        ) : error ? (
          <p className="cb-form-error" role="alert">
            {error}
          </p>
        ) : loading && !snapshot ? (
          <p className="cb-panel-note">
            <LoaderCircle className="spin" size={14} /> 正在读取目录…
          </p>
        ) : directories.length ? (
          <ul className="cb-files-moddirs">
            {directories.map((directory) => (
              <li
                key={directory.id}
                className="cb-files-moddir"
                data-exists={directory.exists ? "true" : "false"}
              >
                <div className="cb-files-moddir-main">
                  <strong>{directory.label}</strong>
                  <small>{directory.hint}</small>
                  <code title={directory.path}>{directory.path}</code>
                </div>
                <span className="cb-files-modstate">
                  {directory.exists ? "已创建" : "未创建"}
                </span>
                <button
                  type="button"
                  className="cb-icon-button"
                  title="复制路径"
                  aria-label={`复制 ${directory.label} 路径`}
                  onClick={() => void copyPath(directory.path)}
                >
                  <Copy size={14} strokeWidth={1.8} />
                </button>
                <button
                  type="button"
                  className="cb-icon-button"
                  title={directory.exists ? "在资源管理器中打开" : "创建并打开"}
                  aria-label={`${directory.exists ? "打开" : "创建并打开"} ${directory.label}`}
                  onClick={() => void openOrCreate(directory.path)}
                >
                  <FolderOpen size={14} strokeWidth={1.8} />
                </button>
              </li>
            ))}
          </ul>
        ) : (
          <p className="cb-panel-note">
            还没有可读取的 MOD 目录。启动一次游戏或安装 XBase 后再刷新。
          </p>
        )}
      </div>
    </section>
  )
}

export function GameView(props: GameViewProps) {
  const { game, onBack, inspection, inspectionFresh } = props
  const [tab, setTab] = useState<DetailTab>("overview")
  const meta = getGameTypeMeta(game.type)
  const vi = isGta6Type(game.type)
  const ready = isGameReady(game, inspection, inspectionFresh)
  const runtimeLabel = vi
    ? launcherLabel(game.gta6?.victorySource)
    : "直接启动"

  return (
    <div className="cb-game-page">
      <button type="button" className="cb-back" onClick={onBack}>
        <ArrowLeft size={15} strokeWidth={1.9} aria-hidden="true" />
        返回游戏库
      </button>

      <header className="cb-detail-hero">
        <span className="cb-detail-cover">
          <GameCover game={game} />
        </span>
        <div className="cb-detail-title">
          <div className="cb-detail-kicker">
            <span className="cb-type-chip">{meta.short}</span>
            <span className="cb-status" data-ready={ready ? "true" : "false"}>
              <i aria-hidden="true" />
              {ready ? "已就绪" : "未就绪"}
            </span>
          </div>
          <h1>{game.name}</h1>
          <p>
            {meta.label}
            {game.version ? ` · ${game.version}` : ""}
          </p>
        </div>
        <div className="cb-detail-actions">
          <button
            type="button"
            className="cb-button cb-button-primary"
            onClick={props.onLaunch}
            disabled={!ready || props.launching || !props.runtime.available}
          >
            {props.launching ? (
              <LoaderCircle className="spin" size={14} />
            ) : (
              <Play size={13} fill="currentColor" strokeWidth={1.6} />
            )}
            {props.launching ? "正在启动…" : "启动"}
          </button>
          {vi ? (
            <button
              type="button"
              className="cb-button cb-button-ghost"
              onClick={props.onLoadMenu}
              disabled={
                !game.gamePath.trim() ||
                props.menuLoading ||
                !props.runtime.available
              }
            >
              {props.menuLoading ? (
                <LoaderCircle className="spin" size={14} />
              ) : props.menuLoadedPid ? (
                <CheckCircle2 size={14} strokeWidth={2} />
              ) : (
                <Wrench size={14} strokeWidth={1.9} />
              )}
              {props.menuLoadedPid ? "XMenu 已加载" : "加载 XMenu"}
            </button>
          ) : null}
        </div>
      </header>

      <nav className="cb-detail-tabs" aria-label="游戏详情">
        {(
          [
            ["overview", "概览"],
            ["config", "启动配置"],
            ["mods", "MOD 管理"],
            ["files", "文件位置"],
            ["runtime", "运行时配置"],
          ] as Array<[DetailTab, string]>
        ).map(([id, label]) => (
          <button
            key={id}
            type="button"
            data-active={tab === id ? "true" : "false"}
            aria-current={tab === id ? "page" : undefined}
            onClick={() => setTab(id)}
          >
            {label}
          </button>
        ))}
      </nav>

      <div className="cb-detail-stats">
        <div>
          <span>游戏类型</span>
          <strong>{meta.label}</strong>
        </div>
        <div>
          <span>版本</span>
          <strong>{game.version || "未填写"}</strong>
        </div>
        <div>
          <span>运行方式</span>
          <strong>{runtimeLabel}</strong>
        </div>
        <div>
          <span>XMenu</span>
          <strong>
            {!vi
              ? "ASI 菜单"
              : props.menuLoadedPid
              ? `已加载 · PID ${props.menuLoadedPid}`
              : "未加载"}
          </strong>
        </div>
      </div>

      {tab === "overview" ? <OverviewPanel {...props} /> : null}

      {tab === "config" ? (
        vi && game.gta6 ? (
          <LaunchView {...props} />
        ) : (
          <CustomGamePanel {...props} />
        )
      ) : null}

      {tab === "mods" ? (
        <GameModsPanel
          game={game}
          runtime={props.runtime}
          onNotify={props.onNotify}
        />
      ) : null}

      {tab === "files" ? (
        <FilesPanel
          game={game}
          runtime={props.runtime}
          onNotify={props.onNotify}
        />
      ) : null}

      {tab === "runtime" ? (
        <RuntimeConfigPanel
          game={game}
          runtime={props.runtime}
          onNotify={props.onNotify}
        />
      ) : null}
    </div>
  )
}
