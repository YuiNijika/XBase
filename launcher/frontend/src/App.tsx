import { useCallback, useEffect, useMemo, useRef, useState } from "react"

import { Sidebar, type AppPage } from "@/components/app/sidebar"
import { WindowBar } from "@/components/app/window-bar"
import { AddGameDialog } from "@/components/dialogs/add-game-dialog"
import { LoginDialog } from "@/components/dialogs/login-dialog"
import { SettingsDialog } from "@/components/dialogs/settings-dialog"
import { GameView } from "@/components/game/game-view"
import { HomeView } from "@/components/home/home-view"
import { LibraryView } from "@/components/library/library-view"
import { DownloadsView } from "@/components/downloads/downloads-view"
import { BuilderView } from "@/components/builder/builder-view"
import { ModsView } from "@/components/mods/mods-view"
import { Notice } from "@/components/ui/notice"
import {
  addGame,
  DEFAULT_GTA6_GAME,
  DEFAULT_GTA6_RUNTIME,
  defaultGameLibrary,
  loadGameLibrary,
  removeGame,
  saveGameLibrary,
  updateGame,
} from "@/lib/games"
import {
  isGta6Type,
  usesVictoryRuntime,
} from "@/lib/game-types"
import { launcherLabel } from "@/lib/launchers"
import {
  clearAuthSession,
  completeOAuthLogin,
  isOAuthCallbackUrl,
  loadAuthSession,
  refreshAuthSessionUser,
  startOAuthLogin,
  type AuthSession,
} from "@/lib/auth"
import {
  confirmAction,
  formatError,
  getPendingDeepLink,
  getRuntimeInfo,
  inspectGame,
  gameProcessInfo,
  terminateGame,
  collectCrashLog,
  isKasumiRuntime,
  launchGameProfile,
  loadMenu,
  onDeepLinkReceived,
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

function gameConfigKey(game: GameProfile | null): string {
  if (!game) {
    return ""
  }
  return JSON.stringify({
    type: game.type,
    gamePath: game.gamePath,
    workingDirectory: game.workingDirectory,
    victorySource: game.gta6?.victorySource ?? "",
    victoryPath: game.gta6?.victoryPath ?? "",
    dataDirectory: game.gta6?.dataDirectory ?? "",
    cacheDirectory: game.gta6?.cacheDirectory ?? "",
  })
}

function hasLaunchPaths(game: GameProfile): boolean {
  if (!game.gamePath.trim()) {
    return false
  }
  if (!usesVictoryRuntime(game.type)) {
    return true
  }
  return Boolean(
    game.gta6 &&
      (game.gta6.victorySource !== "custom" ||
        game.gta6.victoryPath.trim()),
  )
}

function noticeId(): string {
  return `${Date.now().toString(36)}-${Math.random().toString(36).slice(2, 8)}`
}

export default function App() {
  const [page, setPage] = useState<AppPage>("home")
  const [library, setLibrary] = useState<GameLibrary>(defaultGameLibrary)
  const [savedLibrary, setSavedLibrary] =
    useState<GameLibrary>(defaultGameLibrary)
  const [runtime, setRuntime] = useState<RuntimeInfo>(LOADING_RUNTIME)
  const [inspection, setInspection] =
    useState<InspectionState>(INITIAL_INSPECTION)
  const [saving, setSaving] = useState(false)
  const [launching, setLaunching] = useState(false)
  const [lastLaunchPid, setLastLaunchPid] = useState<number | null>(null)
  const [lastLaunchGameId, setLastLaunchGameId] = useState<string | null>(null)
  const [runningPid, setRunningPid] = useState<number | null>(null)
  const launchWatchRef = useRef<number | null>(null)
  const [menuLoading, setMenuLoading] = useState(false)
  const [menuLoadedPid, setMenuLoadedPid] = useState<number | null>(null)
  const [notice, setNotice] = useState<AppNotice | null>(null)
  const [modQuery, setModQuery] = useState("")
  const [modSearch, setModSearch] = useState({ query: "", token: 0 })
  const [addGameOpen, setAddGameOpen] = useState(false)
  const [loginOpen, setLoginOpen] = useState(false)
  const [loginStarting, setLoginStarting] = useState(false)
  const [settingsOpen, setSettingsOpen] = useState(false)
  const [session, setSession] = useState<AuthSession | null>(loadAuthSession)
  const mainRef = useRef<HTMLElement | null>(null)
  const handledDeepLinks = useRef<Set<string>>(new Set())
  const oauthFallbackTimer = useRef<number | null>(null)

  const activeGame =
    library.games.find((game) => game.id === library.activeGameId) ??
    library.games[0] ??
    null

  const dirty = useMemo(
    () =>
      JSON.stringify(library.games) !== JSON.stringify(savedLibrary.games),
    [library.games, savedLibrary.games],
  )
  const inspectionFresh =
    inspection.configKey !== "" &&
    inspection.configKey === gameConfigKey(activeGame)
  const activeGameConfigKey = gameConfigKey(activeGame)

  const pushNotice = useCallback(
    (tone: AppNotice["tone"], title: string, message?: string) => {
      setNotice({ id: noticeId(), tone, title, message })
    },
    [],
  )

  const dismissNotice = useCallback(() => setNotice(null), [])

  const clearOAuthFallback = useCallback(() => {
    if (oauthFallbackTimer.current !== null) {
      window.clearTimeout(oauthFallbackTimer.current)
      oauthFallbackTimer.current = null
    }
  }, [])

  const scheduleOAuthFallback = useCallback(() => {
    clearOAuthFallback()
    oauthFallbackTimer.current = window.setTimeout(() => {
      oauthFallbackTimer.current = null
      if (!loadAuthSession()) {
        setLoginOpen(true)
        pushNotice(
          "info",
          "没有收到登录回调",
          "可以重新打开授权页，或把浏览器回调地址粘贴到登录窗口。",
        )
      }
    }, 30000)
  }, [clearOAuthFallback, pushNotice])

  const handleStartOAuth = useCallback(async () => {
    setLoginStarting(true)
    try {
      await startOAuthLogin()
      scheduleOAuthFallback()
      pushNotice(
        "info",
        "已在浏览器中打开授权页",
        "完成授权后会自动返回启动器；若没有返回，稍后会弹出手动登录窗口。",
      )
    } catch (error) {
      pushNotice("error", "无法打开授权页", formatError(error))
      setLoginOpen(true)
      throw error
    } finally {
      setLoginStarting(false)
    }
  }, [pushNotice, scheduleOAuthFallback])

  const handleSession = useCallback(
    (next: AuthSession) => {
      clearOAuthFallback()
      setSession(next)
      setLoginOpen(false)
    },
    [clearOAuthFallback],
  )

  function handleSearchMods(value: string) {
    const query = value.trim()
    setModQuery(value)
    setModSearch({ query, token: Date.now() })
    if (query || page === "mods") {
      setPage("mods")
    }
  }

  function clearModSearch() {
    setModQuery("")
    setModSearch({ query: "", token: Date.now() })
  }

  useEffect(() => {
    let active = true

    async function boot() {
      let loaded = defaultGameLibrary()
      try {
        loaded = await loadGameLibrary()
      } catch (error) {
        if (active) {
          pushNotice("error", "读取游戏库失败", formatError(error))
        }
      }
      if (!active) {
        return
      }
      setLibrary(loaded)
      setSavedLibrary(loaded)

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
    }

    void boot()
    return () => {
      active = false
    }
  }, [pushNotice])

  useEffect(() => {
    if (!isKasumiRuntime()) {
      return
    }
    let active = true
    let busy = false

    async function completeFromUrl(url: string, silent = false) {
      if (!active || busy || !isOAuthCallbackUrl(url)) {
        return
      }
      if (handledDeepLinks.current.has(url)) {
        return
      }
      handledDeepLinks.current.add(url)
      busy = true
      if (!silent) {
        setLoginOpen(true)
      }
      try {
        const next = await completeOAuthLogin(url)
        if (!active) {
          return
        }
        handleSession(next)
        pushNotice("success", "登录成功", next.user.name || next.user.id)
      } catch (error) {
        handledDeepLinks.current.delete(url)
        if (!active) {
          return
        }
        if (silent) {
          return
        }
        pushNotice("error", "登录未完成", formatError(error))
        setLoginOpen(true)
      } finally {
        busy = false
      }
    }

    void getPendingDeepLink()
      .then((url) => {
        if (url) {
          void completeFromUrl(url, true)
        }
      })
      .catch(() => undefined)
    const unsubscribe = onDeepLinkReceived((url) => {
      void completeFromUrl(url)
    })
    return () => {
      active = false
      unsubscribe()
    }
  }, [handleSession, pushNotice])

  useEffect(() => {
    mainRef.current?.scrollTo({ top: 0 })
  }, [page, library.activeGameId])

  useEffect(() => () => clearOAuthFallback(), [clearOAuthFallback])

  useEffect(() => {
    if (!session) {
      return
    }
    let active = true
    void refreshAuthSessionUser(session).then((next) => {
      if (!active) {
        return
      }
      if (
        next.user.name !== session.user.name ||
        next.user.avatarUrl !== session.user.avatarUrl
      ) {
        setSession(next)
      }
    })
    return () => {
      active = false
    }
  }, [session?.accessToken])

  useEffect(() => {
    if (page === "game" && !activeGame) {
      setPage("library")
    }
  }, [activeGame, page])

  const inspectTarget = useCallback(
    async (game: GameProfile): Promise<XBaseInspection | null> => {
      const key = gameConfigKey(game)
      if (!isGta6Type(game.type) || !hasLaunchPaths(game)) {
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
    if (!isGta6Type(activeGame.type)) {
      return
    }
    void inspectTarget(activeGame)
  }, [activeGame?.id, activeGameConfigKey, inspectTarget, runtime.available])

  function patchGame(id: string, patch: Partial<GameProfile>) {
    setLibrary((current) => updateGame(current, id, patch))
  }

  function patchActiveGame(patch: Partial<GameProfile>) {
    if (activeGame) {
      patchGame(activeGame.id, patch)
    }
  }

  function patchGta6Runtime(
    patch: Partial<NonNullable<GameProfile["gta6"]>>,
  ) {
    if (!activeGame) {
      return
    }
    setLibrary((current) => ({
      ...current,
      games: current.games.map((game) =>
        game.id === activeGame.id && game.gta6
          ? { ...game, gta6: { ...game.gta6, ...patch }, updatedAt: Date.now() }
          : game,
      ),
    }))
  }

  function openGame(id: string) {
    setLibrary((current) => ({ ...current, activeGameId: id }))
    setPage("game")
  }

  function selectPage(next: AppPage) {
    setPage(next)
  }

  function handleLogout() {
    clearOAuthFallback()
    clearAuthSession()
    setSession(null)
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
      const current =
        saved.games.find((game) => game.id === saved.activeGameId) ??
        saved.games[0]
      if (runtime.available && current && isGta6Type(current.type)) {
        await inspectTarget(current)
      }
      pushNotice("success", "配置已保存", "下次启动会使用新的参数。")
    } catch (error) {
      pushNotice("error", "保存配置失败", formatError(error))
    } finally {
      setSaving(false)
    }
  }

  async function handleReset() {
    if (!activeGame || !isGta6Type(activeGame.type)) {
      return
    }
    const confirmed = await confirmAction(
      "恢复默认配置",
      `将把 ${activeGame.name} 的主程序与渲染档位恢复为默认值，并切换回启动器内置的 VIctory。`,
    )
    if (!confirmed) {
      return
    }
    setLibrary((current) => ({
      ...current,
      games: current.games.map((game) =>
        game.id === activeGame.id
          ? {
              ...game,
              gamePath: DEFAULT_GTA6_GAME.gamePath,
              workingDirectory: DEFAULT_GTA6_GAME.workingDirectory,
              gta6: { ...DEFAULT_GTA6_RUNTIME },
              updatedAt: Date.now(),
            }
          : game,
      ),
    }))
    pushNotice("info", "已恢复默认值", "点击保存配置后才会写入存储。")
  }

  async function handleLaunch(target?: GameProfile) {
    const game =
      target ??
      library.games.find((item) => item.id === library.activeGameId) ??
      library.games[0]
    if (!game) {
      return
    }
    if (!hasLaunchPaths(game)) {
      pushNotice("info", "还没有启动路径", "请先选择游戏主程序。")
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
    setLibrary((current) => ({ ...current, activeGameId: game.id }))
    try {
      const saved = await saveGameLibrary({
        ...library,
        activeGameId: game.id,
      })
      setLibrary(saved)
      setSavedLibrary(saved)
      const current =
        saved.games.find((item) => item.id === game.id) ?? game

      if (isGta6Type(current.type)) {
        const data = await inspectTarget(current)
        if (!data?.ready) {
          pushNotice(
            "error",
            "无法启动 GTA6",
            "启动路径未通过校验，请先补全配置。",
          )
          return
        }
      }

      const result = await launchGameProfile(current)
      setLastLaunchPid(result.pid)
      setLastLaunchGameId(current.id)
      setRunningPid(result.pid)
      startLaunchWatch(result.pid, current)
      setMenuLoadedPid(null)
      if (isGta6Type(current.type)) {
        const runtimeConfig = current.gta6
        const frameLabel =
          runtimeConfig?.profile === "fsr"
            ? "FSR3 · 2×"
            : `DLSS · ${runtimeConfig?.frameGen ?? 2}×`
        pushNotice(
          "success",
          `GTA6 已交给 ${launcherLabel(runtimeConfig?.victorySource)}`,
          `进程 PID ${result.pid} · ${frameLabel}`,
        )
      } else {
        pushNotice(
          "success",
          `${current.name} 已启动`,
          `进程 PID ${result.pid}`,
        )
      }
    } catch (error) {
      pushNotice("error", `启动 ${game.name} 失败`, formatError(error))
    } finally {
      setLaunching(false)
    }
  }

  function startLaunchWatch(pid: number, target: GameProfile) {
    if (launchWatchRef.current) {
      window.clearInterval(launchWatchRef.current)
      launchWatchRef.current = null
    }
    let unknownTicks = 0
    launchWatchRef.current = window.setInterval(() => {
      void (async () => {
        try {
          const info = await gameProcessInfo(pid)
          if (info.alive) {
            unknownTicks = 0
            return
          }
          if (!info.known) {
            // 进程已不存在且拿不到退出码：给几次容错后按退出处理
            unknownTicks += 1
            if (unknownTicks < 3) {
              return
            }
          }
          if (launchWatchRef.current) {
            window.clearInterval(launchWatchRef.current)
            launchWatchRef.current = null
          }
          setRunningPid((current) => (current === pid ? null : current))
          if (info.crashed) {
            try {
              const crash = await collectCrashLog(target, pid)
              pushNotice(
                "error",
                `${target.name} 崩溃退出`,
                `退出码 ${info.exitCode} · 崩溃日志：${crash.path}`,
              )
            } catch (error) {
              pushNotice(
                "error",
                `${target.name} 异常退出`,
                `退出码 ${info.exitCode}（崩溃日志收集失败：${formatError(error)}）`,
              )
            }
          } else {
            pushNotice("info", `${target.name} 已退出`, "游戏正常退出。")
          }
        } catch {
          // 轮询期间目标可能已关闭，忽略瞬时错误
        }
      })()
    }, 3000)
  }

  async function handleTerminateGame() {
    if (!runningPid) {
      return
    }
    try {
      await terminateGame(runningPid)
      pushNotice("success", "已结束游戏进程", `PID ${runningPid}`)
    } catch (error) {
      pushNotice("error", "结束进程失败", formatError(error))
    } finally {
      if (launchWatchRef.current) {
        window.clearInterval(launchWatchRef.current)
        launchWatchRef.current = null
      }
      setRunningPid(null)
    }
  }

  useEffect(() => {
    return () => {
      if (launchWatchRef.current) {
        window.clearInterval(launchWatchRef.current)
        launchWatchRef.current = null
      }
    }
  }, [])

  async function handleLoadMenu() {
    if (!activeGame || !isGta6Type(activeGame.type)) {
      return
    }
    if (!hasLaunchPaths(activeGame)) {
      pushNotice("info", "还没有启动路径", "请先选择游戏主程序。")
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
      const pid =
        lastLaunchGameId === activeGame.id && lastLaunchPid
          ? lastLaunchPid
          : undefined
      const result = await loadMenu(pid, activeGame)
      setMenuLoadedPid(result.pid)
      setLastLaunchPid(result.pid)
      setLastLaunchGameId(activeGame.id)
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

  async function handleInspect() {
    if (!activeGame || !isGta6Type(activeGame.type)) {
      return
    }
    if (!hasLaunchPaths(activeGame)) {
      pushNotice("info", "还没有启动路径", "请先选择游戏目录自动识别。")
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

  async function handleAddGame(game: GameProfile) {
    const next = addGame(library, game)
    setAddGameOpen(false)
    setLibrary(next)
    setPage("game")
    try {
      const saved = await saveGameLibrary(next)
      setLibrary(saved)
      setSavedLibrary(saved)
      pushNotice("success", "已添加游戏", `${game.name} 已加入游戏库。`)
    } catch (error) {
      pushNotice("error", "保存游戏库失败", formatError(error))
    }
  }

  async function handleRemoveGame(game: GameProfile) {
    const confirmed = await confirmAction(
      "移除游戏",
      `将从游戏库移除 ${game.name}，不会删除游戏文件。`,
    )
    if (!confirmed) {
      return
    }
    const next = removeGame(library, game.id)
    setLibrary(next)
    try {
      const saved = await saveGameLibrary(next)
      setLibrary(saved)
      setSavedLibrary(saved)
      if (page === "game") {
        setPage("library")
      }
      pushNotice("info", "已移除游戏", `${game.name} 已从游戏库移除。`)
    } catch (error) {
      pushNotice("error", "保存游戏库失败", formatError(error))
    }
  }

  return (
    <>
      <a className="skip-link" href="#main-content">
        跳到主要内容
      </a>

      <div className="cb-app">
        <WindowBar
          appVersion={runtime.appVersion}
          runtimeAvailable={runtime.available}
          onError={(message) => pushNotice("error", "窗口操作失败", message)}
        />

        <div className="cb-shell">
          <Sidebar
            games={library.games}
            activeGameId={library.activeGameId}
            page={page}
            user={session?.user ?? null}
            onSelectPage={selectPage}
            onSelectGame={openGame}
            onOpenSettings={() => setSettingsOpen(true)}
            onStartLogin={handleStartOAuth}
            onOpenLoginDialog={() => setLoginOpen(true)}
            loginStarting={loginStarting}
            onLogout={handleLogout}
          />

          <div className="cb-stage">
            <main id="main-content" ref={mainRef} className="cb-main" tabIndex={-1}>
              <div className="cb-main-inner">
                {page === "home" ? (
                  <HomeView
                    games={library.games}
                    activeGameId={library.activeGameId}
                    onOpenGame={openGame}
                    onOpenLibrary={() => setPage("library")}
                    onOpenMods={() => setPage("mods")}
                    onAddGame={() => setAddGameOpen(true)}
                    onLaunch={(game) => void handleLaunch(game)}
                    onNotify={pushNotice}
                  />
                ) : null}

                {page === "library" ? (
                  <LibraryView
                    games={library.games}
                    activeGameId={library.activeGameId}
                    onOpenGame={openGame}
                    onAddGame={() => setAddGameOpen(true)}
                    onLaunch={(game) => void handleLaunch(game)}
                    onRemove={(game) => void handleRemoveGame(game)}
                  />
                ) : null}

                {page === "downloads" ? (
                  <DownloadsView
                    onAddGame={() => setAddGameOpen(true)}
                    onNotify={pushNotice}
                  />
                ) : null}

                {page === "builder" ? (
                  <BuilderView
                    activeGame={activeGame}
                    runtimeAvailable={runtime.available}
                    onNotify={pushNotice}
                  />
                ) : null}

                {page === "mods" ? (
                  <ModsView
                    search={modSearch}
                    onClearSearch={clearModSearch}
                    onNotify={pushNotice}
                    onSearch={handleSearchMods}
                    searchValue={modQuery}
                  />
                ) : null}

                {page === "game" && activeGame ? (
                  <GameView
                    game={activeGame}
                    inspection={inspection}
                    inspectionFresh={inspectionFresh}
                    runtime={runtime}
                    dirty={dirty}
                    saving={saving}
                    launching={launching}
                    menuLoading={menuLoading}
                    menuLoadedPid={menuLoadedPid}
                    runningPid={runningPid}
                    onTerminateGame={() => void handleTerminateGame()}
                    onBack={() => setPage("library")}
                    onLaunch={() => void handleLaunch()}
                    onLoadMenu={() => void handleLoadMenu()}
                    onInspect={() => void handleInspect()}
                    onSave={() => void handleSave()}
                    onReset={() => void handleReset()}
                    onPatchGame={patchActiveGame}
                    onPatchGta6={patchGta6Runtime}
                    onNotify={pushNotice}
                  />
                ) : null}
              </div>
            </main>
          </div>
        </div>

        <AddGameDialog
          open={addGameOpen}
          runtimeAvailable={runtime.available}
          onClose={() => setAddGameOpen(false)}
          onAdd={(game) => void handleAddGame(game)}
          onNotify={pushNotice}
        />

        <LoginDialog
          open={loginOpen}
          session={session}
          onClose={() => setLoginOpen(false)}
          onLogin={handleSession}
          onStartOAuth={handleStartOAuth}
          onLogout={handleLogout}
          onNotify={pushNotice}
        />

        <SettingsDialog
          open={settingsOpen}
          appVersion={runtime.appVersion}
          runtime={runtime}
          runtimeAvailable={runtime.available}
          onClose={() => setSettingsOpen(false)}
        />

        {notice ? <Notice notice={notice} onDismiss={dismissNotice} /> : null}
      </div>
    </>
  )
}
