import {
  AlertTriangle,
  ChevronDown,
  Download,
  FileArchive,
  FileCode2,
  FolderOpen,
  FolderPlus,
  LoaderCircle,
  Package,
  Puzzle,
  RefreshCw,
  Trash2,
} from "lucide-react"
import { useCallback, useEffect, useRef, useState } from "react"

import { openModLibrary } from "@/lib/mods"
import {
  isGta5Type,
  isGta6Type,
  isUnrealDefinitiveType,
} from "@/lib/game-types"
import {
  formatError,
  importGameMod,
  listGameMods,
  pickDirectory,
  pickModArchive,
  pickModFile,
  removeGameMod,
  revealPath,
  setGamePluginEnabled,
} from "@/lib/runtime"
import type {
  AppNotice,
  GameModEntry,
  GameModsSnapshot,
  GameProfile,
  RuntimeInfo,
} from "@/lib/types"

type GameModsPanelProps = {
  game: GameProfile
  runtime: RuntimeInfo
  onNotify: (
    tone: AppNotice["tone"],
    title: string,
    message?: string,
  ) => void
}

export function GameModsPanel({
  game,
  runtime,
  onNotify,
}: GameModsPanelProps) {
  const [snapshot, setSnapshot] = useState<GameModsSnapshot | null>(null)
  const [loading, setLoading] = useState(false)
  const [error, setError] = useState("")
  const [toggling, setToggling] = useState<string | null>(null)
  const [importing, setImporting] = useState(false)
  const [removing, setRemoving] = useState<string | null>(null)
  const [importOpen, setImportOpen] = useState(false)
  const importMenuRef = useRef<HTMLDivElement | null>(null)
  const importTriggerRef = useRef<HTMLButtonElement | null>(null)

  const hasPath =
    Boolean(game.gamePath.trim()) || Boolean(game.workingDirectory.trim())

  useEffect(() => {
    if (!importOpen) {
      return
    }
    function handlePointerDown(event: globalThis.PointerEvent) {
      if (
        event.target instanceof Node &&
        !importMenuRef.current?.contains(event.target)
      ) {
        setImportOpen(false)
      }
    }
    function handleKeyDown(event: globalThis.KeyboardEvent) {
      if (event.key === "Escape") {
        setImportOpen(false)
        window.requestAnimationFrame(() => importTriggerRef.current?.focus())
      }
    }
    document.addEventListener("pointerdown", handlePointerDown)
    document.addEventListener("keydown", handleKeyDown)
    return () => {
      document.removeEventListener("pointerdown", handlePointerDown)
      document.removeEventListener("keydown", handleKeyDown)
    }
  }, [importOpen])

  const refresh = useCallback(async () => {
    if (!hasPath) {
      setSnapshot(null)
      setError("请先在「启动配置」中选择游戏主程序或目录。")
      return
    }
    if (!runtime.available) {
      setSnapshot(null)
      setError("浏览器预览模式无法读取本地 MOD，请在 Windows 宿主中查看。")
      return
    }
    setLoading(true)
    setError("")
    try {
      setSnapshot(await listGameMods(game))
    } catch (reason) {
      setSnapshot(null)
      setError(formatError(reason))
    } finally {
      setLoading(false)
    }
  }, [game, runtime.available, hasPath])

  useEffect(() => {
    void refresh()
  }, [refresh])

  async function handleImport(sourcePath: string) {
    setImporting(true)
    try {
      const result = await importGameMod(game, sourcePath, {
        gameType: game.type,
      })
      const warning = result.warnings?.length
        ? ` ${result.warnings.join(" ")}`
        : ""
      const modeLabel: Record<string, string> = {
        symlink: "软链接",
        hardlink: "硬链接",
        copy: "复制",
        mixed: "混合链接",
      }
      const linkInfo = result.linkMode
        ? ` 挂载方式：${modeLabel[result.linkMode] ?? result.linkMode}。`
        : ""
      const storageInfo = result.storagePath
        ? ` 原始文件：${result.storagePath}。`
        : ""
      onNotify(
        result.warnings?.length ? "info" : "success",
        `已导入 ${result.name}`,
        `共 ${result.fileCount} 个文件（${result.type}）。${linkInfo}${storageInfo}${warning}`.trim(),
      )
      await refresh()
    } catch (reason) {
      onNotify("error", "导入 MOD 失败", formatError(reason))
    } finally {
      setImporting(false)
    }
  }

  async function importFolder() {
    const path = await pickDirectory()
    if (path) {
      await handleImport(path)
    }
  }

  async function importArchive() {
    const path = await pickModArchive()
    if (path) {
      await handleImport(path)
    }
  }

  async function importModFile() {
    const path = await pickModFile()
    if (path) {
      await handleImport(path)
    }
  }

  function chooseImport(action: () => Promise<void>) {
    setImportOpen(false)
    void action()
  }

  async function togglePlugin(id: string, enabled: boolean, name: string) {
    setToggling(id)
    try {
      await setGamePluginEnabled(game, id, enabled)
      setSnapshot((current) =>
        current
          ? {
              ...current,
              plugins: current.plugins.map((plugin) =>
                plugin.id === id ? { ...plugin, enabled } : plugin,
              ),
            }
          : current,
      )
      onNotify("success", enabled ? "插件已启用" : "插件已停用", name)
    } catch (reason) {
      onNotify("error", "切换插件失败", formatError(reason))
    } finally {
      setToggling(null)
    }
  }

  async function removeMod(mod: GameModEntry) {
    if (!window.confirm(`确定卸载「${mod.name}」并删除其安装的文件？`)) {
      return
    }
    setRemoving(mod.id)
    try {
      const result = await removeGameMod(game, mod.id)
      onNotify(
        "success",
        `已卸载 ${mod.name}`,
        `删除了 ${result.fileCount} 个文件。`,
      )
      await refresh()
    } catch (reason) {
      onNotify("error", "卸载 MOD 失败", formatError(reason))
    } finally {
      setRemoving(null)
    }
  }

  async function openFolder(path: string) {
    try {
      await revealPath(path)
    } catch (reason) {
      onNotify("error", "无法打开目录", formatError(reason))
    }
  }

  const mods = snapshot?.mods ?? []
  const plugins = snapshot?.plugins ?? []
  const gta5 = isGta5Type(game.type)
  const unreal = isUnrealDefinitiveType(game.type)
  const legacy = !gta5 && !unreal && !isGta6Type(game.type)
  const directories = snapshot?.modDirectories ?? []
  const primaryModsDirectory =
    (gta5
      ? directories.find((directory) => directory.id === "mods" && directory.exists)
      : unreal
        ? directories.find(
            (directory) => directory.id === "paks" && directory.exists,
          )
        : directories.find(
            (directory) =>
              directory.id === "modloader" && directory.exists,
          )
    )?.path ??
    snapshot?.gameRoot ??
    snapshot?.modsDirectory ??
    ""
  const supportText = gta5
    ? "支持 ASI、ScriptHookVDotNet、LML 与完整 DLC 文件夹；OIV / RPF 资源请用 OpenIV 安装。"
    : unreal
      ? "支持 .pak / .utoc / .ucas、LogicMods、UE4SS 与 Lua 脚本，安装到 Gameface。"
      : "原始文件存于 XBase/Launcher/Mods，游戏目录使用软链接挂载；冲突文件自动备份并在卸载时恢复。"
  const needsModLoader =
    legacy &&
    Boolean(snapshot?.xbaseExists) &&
    snapshot?.modLoaderInstalled === false &&
    mods.some((mod) => mod.origin === "launcher")

  return (
    <section className="cb-panel cb-mods-panel">
      <header className="cb-panel-head">
        <div>
          <h2>MOD 管理</h2>
          <span>{supportText}</span>
        </div>
        <div className="cb-mods-toolbar">
          <div className="cb-mods-import" ref={importMenuRef}>
            <button
              ref={importTriggerRef}
              type="button"
              className="cb-button cb-button-ghost"
              onClick={() => setImportOpen((value) => !value)}
              disabled={!runtime.available || importing || !hasPath}
              aria-expanded={importOpen}
              aria-haspopup="menu"
              aria-controls="xbase-mods-import-menu"
            >
              <FolderPlus size={14} strokeWidth={1.9} />
              导入 MOD
              <ChevronDown
                className="cb-mods-import-chevron"
                data-open={importOpen ? "true" : "false"}
                size={13}
                strokeWidth={1.9}
              />
            </button>
            {importOpen ? (
              <div
                id="xbase-mods-import-menu"
                className="cb-mods-import-menu"
                role="menu"
                aria-label="导入 MOD"
              >
                <button
                  type="button"
                  role="menuitem"
                  onClick={() => chooseImport(importFolder)}
                >
                  <FolderPlus size={14} strokeWidth={1.9} />
                  <span>
                    <strong>导入文件夹</strong>
                    <small>选择已解压的 MOD 目录</small>
                  </span>
                </button>
                <button
                  type="button"
                  role="menuitem"
                  onClick={() => chooseImport(importArchive)}
                >
                  <FileArchive size={14} strokeWidth={1.9} />
                  <span>
                    <strong>导入压缩包</strong>
                    <small>支持 .zip 压缩包</small>
                  </span>
                </button>
                <button
                  type="button"
                  role="menuitem"
                  onClick={() => chooseImport(importModFile)}
                >
                  <FileCode2 size={14} strokeWidth={1.9} />
                  <span>
                    <strong>导入 MOD 文件</strong>
                    <small>
                      选择 .asi、.dll、.cs、.pak、.lua 等单文件
                    </small>
                  </span>
                </button>
              </div>
            ) : null}
          </div>
          <button
            type="button"
            className="cb-button cb-button-ghost"
            onClick={() => void refresh()}
            disabled={loading}
          >
            <RefreshCw
              className={loading ? "spin" : ""}
              size={14}
              strokeWidth={1.9}
            />
            刷新
          </button>
          <button
            type="button"
            className="cb-button cb-button-ghost"
            onClick={() => void openModLibrary()}
          >
            <Download size={14} strokeWidth={1.9} />
            在线 MOD 库
          </button>
        </div>
      </header>

      {importing ? (
        <p className="cb-panel-note">
          <LoaderCircle className="spin" size={14} /> 正在导入…
        </p>
      ) : null}

      {loading ? (
        <p className="cb-panel-note">
          <LoaderCircle className="spin" size={14} /> 正在读取…
        </p>
      ) : null}

      {error ? (
        <p className="cb-form-error" role="alert">
          {error}
        </p>
      ) : null}

      {needsModLoader ? (
        <p className="cb-mod-warning" role="alert">
          <AlertTriangle size={14} strokeWidth={1.9} />
          未检测到 ModLoader（scripts/modloader.asi）。依赖 modloader
          的模型、纹理等资源可能不会加载，请先安装 ModLoader。
        </p>
      ) : null}

      {gta5 && snapshot && !snapshot.scriptHookInstalled ? (
        <p className="cb-panel-note">
          未检测到 ScriptHookV.dll。ASI、ScriptHookVDotNet 与 DLC 需要先安装 ScriptHookV
          和 ASI Loader。
        </p>
      ) : null}

      {unreal && snapshot && !snapshot.ue4ssInstalled ? (
        <p className="cb-panel-note">
          未检测到 UE4SS。UE4SS Lua / 蓝图模组需要先安装 UE4SS；纯 .pak 模组不受影响。
        </p>
      ) : null}

      {snapshot && !snapshot.xbaseExists ? (
        <p className="cb-panel-note">
          该游戏目录还没有 XBase。启动一次游戏或安装 XBase 后即可在这里管理 MOD 与插件。
        </p>
      ) : null}

      {snapshot && snapshot.xbaseExists ? (
        <>
          <div className="cb-mods-section">
            <div className="cb-mods-head">
              <h3>
                <Package size={14} strokeWidth={1.9} /> 已安装 MOD
                <span>{mods.length}</span>
              </h3>
              <button
                type="button"
                className="cb-button cb-button-ghost"
                onClick={() =>
                  void openFolder(
                    primaryModsDirectory || snapshot.modsDirectory,
                  )
                }
              >
                <FolderOpen size={13} strokeWidth={1.8} />
                打开 Mods
              </button>
            </div>
            {mods.length === 0 ? (
              <p className="cb-panel-note">
                {gta5
                  ? "暂未发现 MOD。可导入 ASI、ScriptHookVDotNet 脚本、LML 文件夹或 DLC。"
                  : unreal
                    ? "暂未发现 MOD。可导入 .pak / .utoc / .ucas、UE4SS 或 Lua 脚本。"
                    : "暂未发现 MOD，点击「导入 MOD」选择文件夹、压缩包或单文件安装。"}
              </p>
            ) : (
              <ul className="cb-mod-list">
                {mods.map((mod) => (
                  <li key={`${mod.origin ?? "pkg"}:${mod.id}`} className="cb-mod-row">
                    <div>
                      <strong>{mod.name}</strong>
                      <span>
                        {[
                          mod.version && `v${mod.version}`,
                          mod.author,
                          mod.type,
                          typeof mod.fileCount === "number"
                            ? `${mod.fileCount} 个文件`
                            : "",
                        ]
                          .filter(Boolean)
                          .join(" · ") || mod.id}
                      </span>
                      {mod.description ? <p>{mod.description}</p> : null}
                    </div>
                    <div className="cb-mod-actions">
                      {mod.origin === "launcher" ? (
                        <button
                          type="button"
                          className="cb-icon-button cb-icon-danger"
                          onClick={() => void removeMod(mod)}
                          disabled={removing === mod.id}
                          title="卸载并删除文件"
                          aria-label={`卸载 ${mod.name}`}
                        >
                          <Trash2 size={14} strokeWidth={1.8} />
                        </button>
                      ) : null}
                      <button
                        type="button"
                        className="cb-icon-button"
                        onClick={() => void openFolder(mod.path)}
                        aria-label={`打开 ${mod.name}`}
                      >
                        <FolderOpen size={14} strokeWidth={1.8} />
                      </button>
                    </div>
                  </li>
                ))}
              </ul>
            )}
          </div>

          <div className="cb-mods-section">
            <div className="cb-mods-head">
              <h3>
                <Puzzle size={14} strokeWidth={1.9} /> XPlugins
                <span>{plugins.length}</span>
              </h3>
              <button
                type="button"
                className="cb-button cb-button-ghost"
                onClick={() => void openFolder(snapshot.pluginsDirectory)}
              >
                <FolderOpen size={13} strokeWidth={1.8} />
                打开 Plugins
              </button>
            </div>
            {plugins.length === 0 ? (
              <p className="cb-panel-note">暂未发现 XPlugins 插件。</p>
            ) : (
              <ul className="cb-mod-list">
                {plugins.map((plugin) => (
                  <li key={plugin.id} className="cb-plugin-row">
                    <div>
                      <strong>{plugin.name}</strong>
                      <span>
                        {[plugin.version && `v${plugin.version}`, plugin.id]
                          .filter(Boolean)
                          .join(" · ")}
                      </span>
                      {plugin.description ? (
                        <p>{plugin.description}</p>
                      ) : null}
                    </div>
                    <label className="cb-switch">
                      <input
                        type="checkbox"
                        checked={plugin.enabled}
                        disabled={toggling === plugin.id}
                        onChange={(event) =>
                          void togglePlugin(
                            plugin.id,
                            event.currentTarget.checked,
                            plugin.name,
                          )
                        }
                      />
                      <span>{plugin.enabled ? "已启用" : "已停用"}</span>
                    </label>
                  </li>
                ))}
              </ul>
            )}
          </div>
        </>
      ) : null}
    </section>
  )
}
