import {
  Download,
  FolderOpen,
  LoaderCircle,
  Package,
  Puzzle,
  RefreshCw,
} from "lucide-react"
import { useCallback, useEffect, useState } from "react"

import { openModLibrary } from "@/lib/mods"
import {
  formatError,
  listGameMods,
  revealPath,
  setGamePluginEnabled,
} from "@/lib/runtime"
import type {
  AppNotice,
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

  const refresh = useCallback(async () => {
    if (!game.gamePath.trim() && !game.workingDirectory.trim()) {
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
  }, [game, runtime.available])

  useEffect(() => {
    void refresh()
  }, [refresh])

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

  async function openFolder(path: string) {
    try {
      await revealPath(path)
    } catch (reason) {
      onNotify("error", "无法打开目录", formatError(reason))
    }
  }

  const mods = snapshot?.mods ?? []
  const plugins = snapshot?.plugins ?? []

  return (
    <section className="cb-panel cb-mods-panel">
      <header className="cb-panel-head">
        <div>
          <h2>MOD 管理</h2>
          <span>读取该游戏目录下 XBase/Mods 与 XBase/Plugins。</span>
        </div>
        <div className="cb-mods-toolbar">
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

      {snapshot ? (
        <div className="cb-path-bar">
          <span>XBase 目录</span>
          <code title={snapshot.xbaseDirectory}>
            {snapshot.xbaseDirectory}
          </code>
          <button
            type="button"
            className="cb-icon-button"
            onClick={() => void openFolder(snapshot.xbaseDirectory)}
            title="在资源管理器中打开"
            aria-label="打开 XBase 目录"
          >
            <FolderOpen size={14} strokeWidth={1.8} />
          </button>
        </div>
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
                onClick={() => void openFolder(snapshot.modsDirectory)}
              >
                <FolderOpen size={13} strokeWidth={1.8} />
                打开 Mods
              </button>
            </div>
            {mods.length === 0 ? (
              <p className="cb-panel-note">暂未发现 MOD 包。</p>
            ) : (
              <ul className="cb-mod-list">
                {mods.map((mod) => (
                  <li key={mod.id} className="cb-mod-row">
                    <div>
                      <strong>{mod.name}</strong>
                      <span>
                        {[mod.version && `v${mod.version}`, mod.author]
                          .filter(Boolean)
                          .join(" · ") || mod.id}
                      </span>
                      {mod.description ? <p>{mod.description}</p> : null}
                    </div>
                    <button
                      type="button"
                      className="cb-icon-button"
                      onClick={() => void openFolder(mod.path)}
                      aria-label={`打开 ${mod.name}`}
                    >
                      <FolderOpen size={14} strokeWidth={1.8} />
                    </button>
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
