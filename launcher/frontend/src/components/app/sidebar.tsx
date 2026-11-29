import { Cpu, Download, Gamepad2, HardDrive } from "lucide-react"

import type { GameProfile } from "@/lib/types"

export type AppPage = "launch" | "mods"

type SidebarProps = {
  game: GameProfile | null
  runtimeAvailable: boolean
  activePage: AppPage
  onSelect: (page: AppPage) => void
}

function gameLabel(game: GameProfile | null): string {
  return game?.name.trim() || "GTA6"
}

export function Sidebar({
  game,
  runtimeAvailable,
  activePage,
  onSelect,
}: SidebarProps) {
  return (
    <aside className="rail" aria-label="应用导航">
      <div className="rail-top">
        <span className="rail-label">CURRENT GAME</span>
      </div>

      <nav className="rail-nav" aria-label="当前页面">
        <button
          type="button"
          className="rail-item"
          data-active={activePage === "launch" ? "true" : "false"}
          aria-current={activePage === "launch" ? "page" : undefined}
          onClick={() => onSelect("launch")}
        >
          <span className="rail-icon" aria-hidden="true">
            <Gamepad2 size={20} strokeWidth={2} />
          </span>
          <span className="rail-copy">
            <strong>{gameLabel(game)}</strong>
            <small>启动与配置</small>
          </span>
        </button>

        <button
          type="button"
          className="rail-item"
          data-active={activePage === "mods" ? "true" : "false"}
          aria-current={activePage === "mods" ? "page" : undefined}
          onClick={() => onSelect("mods")}
        >
          <span className="rail-icon" aria-hidden="true">
            <Download size={19} strokeWidth={1.9} />
          </span>
          <span className="rail-copy">
            <strong>MOD 下载</strong>
            <small>GTA ModX 资源库</small>
          </span>
        </button>
      </nav>

      <div className="rail-divider" aria-hidden="true" />

      <dl className="rail-meta">
        <div>
          <dt>
            <Cpu size={14} strokeWidth={1.8} aria-hidden="true" />
            运行时
          </dt>
          <dd>VIctory</dd>
        </div>
        <div>
          <dt>
            <HardDrive size={14} strokeWidth={1.8} aria-hidden="true" />
            平台
          </dt>
          <dd>Windows PC</dd>
        </div>
      </dl>

      <div className="rail-footer">
        <span
          className="runtime-dot"
          data-online={runtimeAvailable ? "true" : "false"}
          aria-hidden="true"
        />
        <span className="rail-host">
          <strong>{runtimeAvailable ? "宿主已连接" : "浏览器预览"}</strong>
          <small>Kasumi Runtime</small>
        </span>
      </div>
    </aside>
  )
}
