import {
  Download,
  Gamepad2,
  Home,
  Library,
  LogOut,
  Settings,
  UserRound,
} from "lucide-react"

import type { AuthUser } from "@/lib/auth"
import { getGameTypeMeta } from "@/lib/game-types"
import type { GameProfile } from "@/lib/types"

export type AppPage = "home" | "library" | "downloads" | "mods" | "game"

type SidebarProps = {
  games: GameProfile[]
  activeGameId: string
  page: AppPage
  user: AuthUser | null
  onSelectPage: (page: AppPage) => void
  onSelectGame: (id: string) => void
  onOpenSettings: () => void
  onLogin: () => void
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
]

export function Sidebar({
  games,
  activeGameId,
  page,
  user,
  onSelectPage,
  onSelectGame,
  onOpenSettings,
  onLogin,
  onLogout,
}: SidebarProps) {
  return (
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
          <button type="button" className="cb-login-card" onClick={onLogin}>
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
  )
}
