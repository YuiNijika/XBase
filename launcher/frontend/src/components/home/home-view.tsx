import {
  ArrowRight,
  ChevronLeft,
  ChevronRight,
  Play,
  Plus,
} from "lucide-react"
import { useRef } from "react"

import { GameCover } from "@/components/games/game-cover"
import { getGameTypeMeta, usesVictoryRuntime } from "@/lib/game-types"
import type { GameProfile } from "@/lib/types"

type HomeViewProps = {
  games: GameProfile[]
  activeGameId: string
  onOpenGame: (id: string) => void
  onOpenLibrary: () => void
  onAddGame: () => void
  onLaunch: (game: GameProfile) => void
}

function isReady(game: GameProfile): boolean {
  if (!game.gamePath.trim()) {
    return false
  }
  if (!usesVictoryRuntime(game.type)) {
    return true
  }
  return Boolean(
    game.gta6 &&
      (game.gta6.victorySource !== "custom" || game.gta6.victoryPath.trim()),
  )
}

export function HomeView({
  games,
  activeGameId,
  onOpenGame,
  onOpenLibrary,
  onAddGame,
  onLaunch,
}: HomeViewProps) {
  const trackRef = useRef<HTMLDivElement | null>(null)

  function scroll(direction: -1 | 1) {
    const track = trackRef.current
    if (!track) {
      return
    }
    track.scrollBy({ left: direction * 300, behavior: "smooth" })
  }

  return (
    <div className="cb-home">
      <header className="cb-welcome">
        <h1>XBase Launcher</h1>
        <p>管理已添加的游戏、启动参数与 XMenu 修改器。</p>
      </header>

      {games.length === 0 ? (
        <section className="cb-empty-home" aria-label="开始使用">
          <span className="cb-empty-home-icon" aria-hidden="true">
            <Plus size={22} strokeWidth={1.7} />
          </span>
          <strong>还没有添加游戏</strong>
          <p>
            选择游戏目录即可自动识别 GTA III、罪恶都市、圣安地列斯、
            IV、V 与 VI。GTA6 不会默认创建，选择其目录后会自动识别。
          </p>
          <button
            type="button"
            className="cb-button cb-button-primary"
            onClick={onAddGame}
          >
            <Plus size={14} strokeWidth={2} aria-hidden="true" />
            添加游戏
          </button>
        </section>
      ) : null}

      {games.length > 0 ? (
        <section className="cb-carousel" aria-label="已添加的游戏">
          <button
            type="button"
            className="cb-carousel-arrow"
            aria-label="上一张"
            onClick={() => scroll(-1)}
          >
            <ChevronLeft size={18} strokeWidth={1.8} aria-hidden="true" />
          </button>
          <div className="cb-carousel-track" ref={trackRef}>
            {games.map((game) => {
              const meta = getGameTypeMeta(game.type)
              return (
                <button
                  key={game.id}
                  type="button"
                  className="cb-slide"
                  data-active={game.id === activeGameId ? "true" : "false"}
                  onClick={() => onOpenGame(game.id)}
                >
                  <GameCover game={game} />
                  <span className="cb-slide-tag">{meta.short}</span>
                  <span className="cb-slide-caption">{game.name}</span>
                </button>
              )
            })}
            <button
              type="button"
              className="cb-slide cb-slide-add"
              onClick={onAddGame}
            >
              <span className="cb-slide-add-icon">
                <Plus size={24} strokeWidth={1.7} aria-hidden="true" />
              </span>
              <span className="cb-slide-caption">添加游戏</span>
            </button>
          </div>
          <button
            type="button"
            className="cb-carousel-arrow"
            aria-label="下一张"
            onClick={() => scroll(1)}
          >
            <ChevronRight size={18} strokeWidth={1.8} aria-hidden="true" />
          </button>
        </section>
      ) : null}

      <button type="button" className="cb-link" onClick={onOpenLibrary}>
        查看全部游戏
        <ArrowRight size={14} strokeWidth={1.9} aria-hidden="true" />
      </button>

      <section className="cb-section" aria-labelledby="library-title">
        <header className="cb-section-head">
          <div>
            <h2 id="library-title">游戏库</h2>
            <span>{games.length} 个已添加的游戏</span>
          </div>
          <button
            type="button"
            className="cb-icon-button"
            onClick={onAddGame}
            title="添加游戏"
            aria-label="添加游戏"
          >
            <Plus size={16} strokeWidth={1.9} aria-hidden="true" />
          </button>
        </header>

        <div className="cb-library-row">
          {games.slice(0, 3).map((game) => {
            const ready = isReady(game)
            return (
              <article
                key={game.id}
                className="cb-library-card"
                data-active={game.id === activeGameId ? "true" : "false"}
              >
                <button
                  type="button"
                  className="cb-library-main"
                  onClick={() => onOpenGame(game.id)}
                >
                  <span className="cb-library-thumb">
                    <GameCover game={game} />
                  </span>
                  <span className="cb-library-copy">
                    <span className="cb-status" data-ready={ready ? "true" : "false"}>
                      <i aria-hidden="true" />
                      {ready ? "已就绪" : "未配置"}
                    </span>
                    <strong>{game.name}</strong>
                    <small>{game.version || "未填写版本"}</small>
                  </span>
                </button>
                <button
                  type="button"
                  className="cb-card-launch"
                  onClick={() => onLaunch(game)}
                  title={`启动 ${game.name}`}
                  aria-label={`启动 ${game.name}`}
                >
                  <Play size={13} fill="currentColor" strokeWidth={1.6} />
                </button>
              </article>
            )
          })}

          {games.length < 3 ? (
            <button
              type="button"
              className="cb-library-card cb-library-add"
              onClick={onAddGame}
            >
              <span className="cb-library-add-icon">
                <Plus size={18} strokeWidth={1.8} aria-hidden="true" />
              </span>
              <span>
                <strong>添加游戏</strong>
                <small>选择游戏主程序即可加入库</small>
              </span>
            </button>
          ) : null}
        </div>
      </section>
    </div>
  )
}
