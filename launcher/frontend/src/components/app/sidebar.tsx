import {
  ArrowUpRight,
  Download,
  Gamepad2,
  Hammer,
  Home,
  Library,
  LoaderCircle,
  LogOut,
  Settings,
  UserRound,
  X,
} from "lucide-react"
import { useEffect, useRef, useState } from "react"
import { createPortal } from "react-dom"

import type { AuthUser } from "@/lib/auth"
import { getGameTypeMeta } from "@/lib/game-types"
import type { GameProfile } from "@/lib/types"

export type AppPage =
  | "home"
  | "library"
  | "downloads"
  | "mods"
  | "builder"
  | "game"

type SidebarProps = {
  games: GameProfile[]
  activeGameId: string
  page: AppPage
  user: AuthUser | null
  onSelectPage: (page: AppPage) => void
  onSelectGame: (id: string) => void
  onOpenSettings: () => void
  onStartLogin: () => Promise<void>
  onOpenLoginDialog: () => void
  loginStarting: boolean
  onLogout: () => void
}

const NAV_ITEMS: Array<{
  id: Exclude<AppPage, "game">
  label: string
  icon: typeof Home
}> = [
  { id: "home", label: "主页", icon: Home },
  { id: "library", label: "游戏库", icon: Library },
  { id: "downloads", label: "游戏下载", icon: Gamepad2 },
  { id: "mods", label: "MOD 下载", icon: Download },
  { id: "builder", label: "MOD 构建器", icon: Hammer },
]

export function Sidebar({
  games,
  activeGameId,
  page,
  user,
  onSelectPage,
  onSelectGame,
  onOpenSettings,
  onStartLogin,
  onOpenLoginDialog,
  loginStarting,
  onLogout,
}: SidebarProps) {
  const [loginMenuOpen, setLoginMenuOpen] = useState(false)
  const [loginAnchor, setLoginAnchor] = useState<{
    left: number
    bottom: number
    width: number
  } | null>(null)
  const loginTriggerRef = useRef<HTMLButtonElement | null>(null)
  const loginMenuRef = useRef<HTMLDivElement | null>(null)

  useEffect(() => {
    if (user) {
      setLoginMenuOpen(false)
    }
  }, [user])

  useEffect(() => {
    if (!loginMenuOpen) {
      return
    }
    function updateAnchor() {
      const rect = loginTriggerRef.current?.getBoundingClientRect()
      if (!rect) {
        return
      }
      const width = Math.min(296, window.innerWidth - 24)
      setLoginAnchor({
        left: Math.max(12, Math.min(rect.left, window.innerWidth - width - 12)),
        bottom: window.innerHeight - rect.top + 8,
        width,
      })
    }
    function handlePointerDown(event: MouseEvent) {
      const target = event.target as Node
      if (
        loginMenuRef.current?.contains(target) ||
        loginTriggerRef.current?.contains(target)
      ) {
        return
      }
      setLoginMenuOpen(false)
    }
    function handleKeyDown(event: KeyboardEvent) {
      if (event.key === "Escape") {
        setLoginMenuOpen(false)
      }
    }
    updateAnchor()
    window.addEventListener("resize", updateAnchor)
    document.addEventListener("mousedown", handlePointerDown)
    document.addEventListener("keydown", handleKeyDown)
    return () => {
      window.removeEventListener("resize", updateAnchor)
      document.removeEventListener("mousedown", handlePointerDown)
      document.removeEventListener("keydown", handleKeyDown)
    }
  }, [loginMenuOpen])

  async function beginLogin() {
    try {
      await onStartLogin()
    } catch {
      // App already reports the error and opens the fallback dialog.
    } finally {
      setLoginMenuOpen(false)
    }
  }

  return (
    <>
    <aside className="cb-sidebar" aria-label="应用导航">
      <nav className="cb-nav" aria-label="主导航">
        {NAV_ITEMS.map((item) => {
          const Icon = item.icon
          return (
            <button
              key={item.id}
              type="button"
              className="cb-nav-item"
              data-active={page === item.id ? "true" : "false"}
              aria-current={page === item.id ? "page" : undefined}
              onClick={() => onSelectPage(item.id)}
            >
              <Icon size={15} strokeWidth={1.8} aria-hidden="true" />
              <span>{item.label}</span>
            </button>
          )
        })}
      </nav>

      <div className="cb-nav-section">
        <span>游戏</span>
        <em>{games.length}</em>
      </div>

      <div className="cb-game-list">
        {games.map((game) => {
          const meta = getGameTypeMeta(game.type)
          return (
            <button
              key={game.id}
              type="button"
              className="cb-nav-item cb-game-item"
              data-active={
                page === "game" && activeGameId === game.id ? "true" : "false"
              }
              onClick={() => onSelectGame(game.id)}
              title={`${game.name} · ${meta.label}`}
            >
              {meta.icon ? (
                <img
                  className="cb-game-icon"
                  src={meta.icon}
                  alt=""
                  aria-hidden="true"
                />
              ) : (
                <span
                  className="cb-game-dot"
                  data-type={game.type}
                  aria-hidden="true"
                />
              )}
              <span className="cb-game-item-name">{game.name}</span>
              <span className="cb-game-item-type">{meta.short}</span>
            </button>
          )
        })}
      </div>

      <div className="cb-sidebar-foot">
        {user ? (
          <div className="cb-account" title={user.name || user.id}>
            {user.avatarUrl ? (
              <img src={user.avatarUrl} alt="" />
            ) : (
              <span className="cb-account-avatar" aria-hidden="true">
                <UserRound size={15} strokeWidth={1.8} />
              </span>
            )}
            <span className="cb-account-copy">
              <strong>{user.name || "已登录"}</strong>
              <small>{user.email || user.id}</small>
            </span>
            <button
              type="button"
              className="cb-account-action"
              onClick={onLogout}
              title="退出登录"
              aria-label="退出登录"
            >
              <LogOut size={14} strokeWidth={1.8} />
            </button>
          </div>
        ) : (
          <button
            ref={loginTriggerRef}
            type="button"
            className="cb-login-card"
            aria-expanded={loginMenuOpen}
            aria-controls="xbase-login-menu"
            onClick={() => setLoginMenuOpen((value) => !value)}
          >
            <span className="cb-login-icon" aria-hidden="true">
              <UserRound size={15} strokeWidth={1.8} />
            </span>
            <span>
              <strong>登录 XBase</strong>
              <small>同步账号信息与授权状态</small>
            </span>
          </button>
        )}
        <button
          type="button"
          className="cb-nav-item"
          onClick={onOpenSettings}
        >
          <Settings size={15} strokeWidth={1.8} aria-hidden="true" />
          <span>桌面端设置</span>
        </button>
      </div>
    </aside>

    {!user && loginMenuOpen && loginAnchor
      ? createPortal(
          <div
            ref={loginMenuRef}
            id="xbase-login-menu"
            className="cb-login-menu"
            role="dialog"
            aria-label="登录 XBase"
            style={{
              left: `${loginAnchor.left}px`,
              bottom: `${loginAnchor.bottom}px`,
              width: `${loginAnchor.width}px`,
            }}
          >
            <header className="cb-login-menu-head">
              <span className="cb-login-menu-mark" aria-hidden="true">
                <UserRound size={16} strokeWidth={1.8} />
              </span>
              <div>
                <strong>登录 XBase</strong>
                <small>同步账号信息与授权状态</small>
              </div>
              <button
                type="button"
                className="cb-icon-button"
                aria-label="关闭登录卡片"
                onClick={() => setLoginMenuOpen(false)}
              >
                <X size={15} strokeWidth={1.8} aria-hidden="true" />
              </button>
            </header>
            <p className="cb-login-menu-copy">
              使用系统浏览器完成 OAuth 授权，启动器不会接触你的密码。
            </p>
            <button
              type="button"
              className="cb-button cb-button-primary cb-login-menu-primary"
              onClick={() => void beginLogin()}
              disabled={loginStarting}
            >
              {loginStarting ? (
                <LoaderCircle className="spin" size={15} />
              ) : (
                <ArrowUpRight size={15} strokeWidth={2} />
              )}
              {loginStarting ? "正在打开浏览器…" : "使用浏览器登录"}
            </button>
            <button
              type="button"
              className="cb-login-menu-link"
              onClick={() => {
                setLoginMenuOpen(false)
                onOpenLoginDialog()
              }}
            >
              没有收到回调？手动粘贴地址
            </button>
          </div>,
          document.body,
        )
      : null}
    </>
  )
}
