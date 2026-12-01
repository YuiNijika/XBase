import { useCallback, useEffect, useMemo, useRef, useState } from "react"

import { Sidebar, type AppPage } from "@/components/app/sidebar"
import { TitleBar } from "@/components/app/title-bar"
import { LaunchView } from "@/components/launch/launch-view"
import { ModsView } from "@/components/mods/mods-view"
import { Notice } from "@/components/ui/notice"
import {
  DEFAULT_GTA6_GAME,
  DEFAULT_GTA6_RUNTIME,
  defaultGameLibrary,
  loadGameLibrary,
  saveGameLibrary,
} from "@/lib/games"
import {
  confirmAction,
  formatError,
  getRuntimeInfo,
  inspectGame,
  launchGameProfile,
  loadMenu,
} from "@/lib/runtime"
import type {
  AppNotice,
  GameLibrary,
  GameProfile,
  InspectionState,
  RuntimeInfo,
  XBaseInspection,
} from "@/lib/types"

const LOADING_RUNTIME: RuntimeInfo = {
  available: false,
  platform: "检测中",
  appVersion: "—",
  commandCount: 0,
}

const INITIAL_INSPECTION: InspectionState = {
  status: "idle",
  data: null,
  error: null,
  checkedAt: null,
  configKey: "",
}

function selectGta6Game(library: GameLibrary): GameProfile {
  return library.games.find((game) => game.gta6) ?? DEFAULT_GTA6_GAME
}

function gameConfigKey(game: GameProfile | null): string {
  if (!game) {
    return ""
  }
  return JSON.stringify({
    gamePath: game.gamePath,
    workingDirectory: game.workingDirectory,
    gta6: game.gta6,
  })
}

function hasLaunchPaths(game: GameProfile): boolean {
  return Boolean(
    game.gamePath.trim() &&
      game.gta6 &&
      (game.gta6.victorySource !== "custom" ||
        game.gta6.victoryPath.trim()),
  )
}

function noticeId(): string {
  return `${Date.now().toString(36)}-${Math.random().toString(36).slice(2, 8)}`
}

export default function App() {
  const [activePage, setActivePage] = useState<AppPage>("launch")
  const [library, setLibrary] = useState<GameLibrary>(defaultGameLibrary)
  const [savedLibrary, setSavedLibrary] =
    useState<GameLibrary>(defaultGameLibrary)
  const [runtime, setRuntime] = useState<RuntimeInfo>(LOADING_RUNTIME)
  const [inspection, setInspection] =
    useState<InspectionState>(INITIAL_INSPECTION)
  const [saving, setSaving] = useState(false)
  const [launching, setLaunching] = useState(false)
  const [lastLaunchPid, setLastLaunchPid] = useState<number | null>(null)
  const [menuLoading, setMenuLoading] = useState(false)
  const [menuLoadedPid, setMenuLoadedPid] = useState<number | null>(null)
  const [notice, setNotice] = useState<AppNotice | null>(null)
  const mainRef = useRef<HTMLElement | null>(null)

  const activeGame = library.games[0] ?? null

  const dirty = useMemo(
    () => JSON.stringify(library.games) !== JSON.stringify(savedLibrary.games),
    [library.games, savedLibrary.games],
  )
  const inspectionFresh =
    inspection.configKey !== "" &&
    inspection.configKey === gameConfigKey(activeGame)

  const pushNotice = useCallback(
    (tone: AppNotice["tone"], title: string, message?: string) => {
      setNotice({ id: noticeId(), tone, title, message })
    },
    [],
  )

  const dismissNotice = useCallback(() => setNotice(null), [])

  useEffect(() => {
    let active = true

    async function boot() {
      let loaded = defaultGameLibrary()
      try {
        loaded = await loadGameLibrary()
      } catch (error) {
        if (active) {
          pushNotice("error", "读取 GTA6 配置失败", formatError(error))
        }
      }
      if (!active) {
        return
      }
      const single: GameLibrary = {
        version: 2,
        games: [selectGta6Game(loaded)],
      }
      setLibrary(single)
      setSavedLibrary(single)

      let info: RuntimeInfo
      try {
        info = await getRuntimeInfo()
      } catch (error) {
        info = {
          available: false,
          platform: "浏览器预览",
          appVersion: "—",
          commandCount: 0,
        }
        if (active) {
          pushNotice("error", "连接宿主失败", formatError(error))
        }
      }
      if (!active) {
        return
      }
      setRuntime(info)
      if (!info.available) {
        return
      }
    }

    void boot()
    return () => {
      active = false
    }
  }, [pushNotice])

  useEffect(() => {
    mainRef.current?.scrollTo({ top: 0 })
  }, [activePage])

  const inspectTarget = useCallback(
    async (game: GameProfile): Promise<XBaseInspection | null> => {
      const key = gameConfigKey(game)
      if (!hasLaunchPaths(game)) {
        setInspection({
          status: "idle",
          data: null,
          error: null,
          checkedAt: null,
          configKey: key,
        })
        return null
      }
      setInspection({
        status: "checking",
        data: null,
        error: null,
        checkedAt: null,
        configKey: key,
      })
      try {
        const data = await inspectGame(game)
        setInspection({
          status: "ready",
          data,
          error: null,
          checkedAt: Date.now(),
          configKey: key,
        })
        return data
      } catch (error) {
        setInspection({
          status: "error",
          data: null,
          error: formatError(error),
          checkedAt: Date.now(),
          configKey: key,
        })
        return null
      }
    },
    [],
  )

  useEffect(() => {
    if (!runtime.available || !activeGame) {
      if (!runtime.available) {
        setInspection(INITIAL_INSPECTION)
      }
      return
    }
    void inspectTarget(activeGame)
  }, [activeGame?.id, inspectTarget, runtime.available])

  function patchActiveGame(patch: Partial<GameProfile>) {
    setLibrary((current) => ({
      ...current,
      games: current.games.map((game) => ({
        ...game,
        ...patch,
      })),
    }))
  }

  function patchGta6Runtime(
    patch: Partial<NonNullable<GameProfile["gta6"]>>,
  ) {
    setLibrary((current) => ({
      ...current,
      games: current.games.map((game) =>
        game.gta6
          ? { ...game, gta6: { ...game.gta6, ...patch } }
          : game,
      ),
    }))
  }

  async function handleInspect() {
    if (!activeGame) {
      return
    }
    if (!hasLaunchPaths(activeGame)) {
      pushNotice("info", "还没有启动路径", "请先选择游戏根目录自动识别。")
      return
    }
    if (!runtime.available) {
      pushNotice("info", "当前是浏览器预览", "路径检测需要 Kasumi 原生宿主。")
      return
    }
    const data = await inspectTarget(activeGame)
    if (data?.ready) {
      pushNotice("success", "路径检测通过", "游戏主程序与工作目录均已找到。")
    } else if (data) {
      pushNotice("error", "路径尚未就绪", "请按检查结果补全配置。")
    }
  }

  async function handleSave() {
    if (saving || !activeGame) {
      return
    }
    setSaving(true)
    try {
      const saved = await saveGameLibrary(library)
      setLibrary(saved)
      setSavedLibrary(saved)
      const current = saved.games[0]
      if (runtime.available && current) {
        await inspectTarget(current)
      }
      pushNotice("success", "配置已保存", "下次启动 GTA6 时会使用新的参数。")
    } catch (error) {
      pushNotice("error", "保存配置失败", formatError(error))
    } finally {
      setSaving(false)
    }
  }

  async function handleReset() {
    if (!activeGame) {
      return
    }
    const confirmed = await confirmAction(
      "恢复默认配置",
      "将把 GTA6 主程序与渲染档位恢复为默认值，并切换回启动器内置的 VIctory。",
    )
    if (!confirmed) {
      return
    }
    setLibrary((current) => ({
      ...current,
      games: current.games.map((game) => ({
        ...game,
        gamePath: DEFAULT_GTA6_GAME.gamePath,
        workingDirectory: DEFAULT_GTA6_GAME.workingDirectory,
        gta6: { ...DEFAULT_GTA6_RUNTIME },
      })),
    }))
    pushNotice("info", "已恢复默认值", "点击保存配置后才会写入存储。")
  }

  async function handleLaunch() {
    if (!activeGame) {
      return
    }
    if (!hasLaunchPaths(activeGame)) {
      pushNotice("info", "还没有启动路径", "请先选择游戏根目录自动识别。")
      return
    }
    if (!runtime.available) {
      pushNotice("info", "当前是浏览器预览", "请在 Windows 宿主中启动游戏。")
      return
    }
    if (launching) {
      return
    }
    setLaunching(true)
    try {
      const saved = await saveGameLibrary(library)
      setLibrary(saved)
      setSavedLibrary(saved)
      const current = saved.games[0]
      if (!current) {
        throw new Error("GTA6 配置不可用。")
      }
      const data = await inspectTarget(current)
      if (!data?.ready) {
        pushNotice(
          "error",
          "无法启动 GTA6",
          "启动路径未通过校验，请先补全配置。",
        )
        return
      }
      const result = await launchGameProfile(current)
      setLastLaunchPid(result.pid)
      setMenuLoadedPid(null)
      const runtimeConfig = current.gta6
      const frameLabel =
        runtimeConfig?.profile === "fsr"
          ? "FSR3 · 2×"
          : `DLSS · ${runtimeConfig?.frameGen ?? 2}×`
      const upscaleLabel =
        runtimeConfig?.dlssMode === "off"
          ? "关闭升频"
          : `${(runtimeConfig?.dlssMode ?? "balanced").toUpperCase()} 升频`
      pushNotice(
        "success",
        "GTA6 已交给 VIctory",
        `进程 PID ${result.pid} · ${frameLabel} · ${upscaleLabel}`,
      )
    } catch (error) {
      pushNotice("error", "启动 GTA6 失败", formatError(error))
    } finally {
      setLaunching(false)
    }
  }

  async function handleLoadMenu() {
    if (!activeGame) {
      return
    }
    if (!hasLaunchPaths(activeGame)) {
      pushNotice("info", "还没有启动路径", "请先选择游戏根目录自动识别。")
      return
    }
    if (!runtime.available) {
      pushNotice("info", "当前是浏览器预览", "请在 Windows 宿主中加载修改器。")
      return
    }
    if (menuLoading) {
      return
    }
    setMenuLoadedPid(null)
    setMenuLoading(true)
    try {
      const result = await loadMenu(lastLaunchPid ?? undefined, activeGame)
      setMenuLoadedPid(result.pid)
      setLastLaunchPid(result.pid)
      pushNotice(
        "success",
        result.alreadyLoaded ? "XMenu 已在运行" : "XMenu 已加载",
        `PID ${result.pid} · 游戏内按 M 打开，Esc 关闭。`,
      )
    } catch (error) {
      pushNotice("error", "加载修改器失败", formatError(error))
    } finally {
      setMenuLoading(false)
    }
  }

  return (
    <>
      <a className="skip-link" href="#main-content">
        跳到主要内容
      </a>

      <div className="app-shell">
        <TitleBar
          game={activeGame}
          appVersion={runtime.appVersion}
          runtimeAvailable={runtime.available}
          onError={(message) => pushNotice("error", "窗口操作失败", message)}
        />

        <div className="app-body">
          <Sidebar
            game={activeGame}
            runtimeAvailable={runtime.available}
            activePage={activePage}
            onSelect={setActivePage}
          />

          <main
            id="main-content"
            ref={mainRef}
            className="app-main"
            tabIndex={-1}
          >
            <div className="app-content">
              {activePage === "mods" ? (
                <ModsView onNotify={pushNotice} />
              ) : (
                <LaunchView
                  game={activeGame}
                  inspection={inspection}
                  inspectionFresh={inspectionFresh}
                  runtime={runtime}
                  dirty={dirty}
                  saving={saving}
                  launching={launching}
                  menuLoading={menuLoading}
                  menuLoadedPid={menuLoadedPid}
                  onLaunch={() => void handleLaunch()}
                  onLoadMenu={() => void handleLoadMenu()}
                  onInspect={() => void handleInspect()}
                  onSave={() => void handleSave()}
                  onReset={() => void handleReset()}
                  onPatchGame={patchActiveGame}
                  onPatchGta6={patchGta6Runtime}
                  onNotify={pushNotice}
                />
              )}
            </div>
          </main>
        </div>

        {notice ? <Notice notice={notice} onDismiss={dismissNotice} /> : null}
      </div>
    </>
  )
}
