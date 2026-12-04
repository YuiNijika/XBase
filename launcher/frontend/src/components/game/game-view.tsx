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
  listGameMods,
  pickDirectory,
  pickExecutable,
  readImage,
  revealPath,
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
}

type DetailTab = "overview" | "config" | "mods" | "files"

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

        <div className="cb-path-bar">
          <span>游戏目录</span>
          <code title={game.workingDirectory || game.gamePath}>
            {game.workingDirectory || game.gamePath || "尚未选择游戏目录"}
          </code>
        </div>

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
        <p className="cb-overview-note">
          进入游戏后按 <kbd>M</kbd> 打开 XMenu，<kbd>Esc</kbd> 关闭。
        </p>
      </aside>
    </div>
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

  async function openFolder(path: string) {
    try {
      await revealPath(path)
    } catch (reason) {
      onNotify("error", "无法打开目录", formatError(reason))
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
                  title={
                    directory.exists ? "在资源管理器中打开" : "目录尚未创建"
                  }
                  aria-label={`打开 ${directory.label}`}
                  disabled={!directory.exists}
                  onClick={() => void openFolder(directory.path)}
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
    </div>
  )
}
