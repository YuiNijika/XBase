import { FolderOpen, Play, Plus, Trash2 } from "lucide-react"
import { useEffect, useState } from "react"

import { GameCover } from "@/components/games/game-cover"
import {
  getGameTypeMeta,
  usesVictoryRuntime,
  type GameType,
} from "@/lib/game-types"
import type { GameProfile } from "@/lib/types"

type LibraryViewProps = {
  games: GameProfile[]
  activeGameId: string
  onOpenGame: (id: string) => void
  onAddGame: () => void
  onLaunch: (game: GameProfile) => void
  onRemove: (game: GameProfile) => void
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

export function LibraryView({
  games,
  activeGameId,
  onOpenGame,
  onAddGame,
  onLaunch,
  onRemove,
}: LibraryViewProps) {
  const [filter, setFilter] = useState<GameType | "all">("all")
  const types = Array.from(new Set(games.map((game) => game.type)))
  const visibleGames =
    filter === "all"
      ? games
      : games.filter((game) => game.type === filter)

  useEffect(() => {
    if (filter !== "all" && !types.includes(filter)) {
      setFilter("all")
    }
  }, [filter, types])

  return (
    <div className="cb-page">
      <header className="cb-page-head">
        <div>
          <h1>游戏库</h1>
          <p>管理已添加的游戏、启动参数与修改器。</p>
        </div>
        <button type="button" className="cb-button" onClick={onAddGame}>
          <Plus size={15} strokeWidth={2} aria-hidden="true" />
          添加游戏
        </button>
      </header>

      {types.length > 1 ? (
        <div className="cb-filter-row" role="group" aria-label="按游戏类型筛选">
          <button
            type="button"
            className="cb-filter-chip"
            data-active={filter === "all" ? "true" : "false"}
            onClick={() => setFilter("all")}
          >
            全部
            <em>{games.length}</em>
          </button>
          {types.map((type) => {
            const meta = getGameTypeMeta(type)
            const count = games.filter((game) => game.type === type).length
            return (
              <button
                key={type}
                type="button"
                className="cb-filter-chip"
                data-active={filter === type ? "true" : "false"}
                onClick={() => setFilter(type)}
                title={meta.label}
              >
                {meta.short}
                <em>{count}</em>
              </button>
            )
          })}
        </div>
      ) : null}

      <div className="cb-games-grid">
        {visibleGames.map((game) => {
          const ready = isReady(game)
          const meta = getGameTypeMeta(game.type)
          return (
            <article
              key={game.id}
              className="cb-game-card"
              data-active={game.id === activeGameId ? "true" : "false"}
            >
              <button
                type="button"
                className="cb-game-card-cover"
                onClick={() => onOpenGame(game.id)}
                aria-label={`打开 ${game.name}`}
              >
                <GameCover game={game} />
                <span className="cb-game-kind">{meta.short}</span>
              </button>
              <div className="cb-game-card-body">
                <div className="cb-game-card-title">
                  <div>
                    <h2>{game.name}</h2>
                    <span>
                      {meta.label}
                      {game.version ? ` · ${game.version}` : ""}
                    </span>
                  </div>
                  <span className="cb-status" data-ready={ready ? "true" : "false"}>
                    <i aria-hidden="true" />
                    {ready ? "已就绪" : "未配置"}
                  </span>
                </div>
                <code title={game.gamePath}>
                  {game.gamePath || "尚未选择主程序"}
                </code>
                <div className="cb-game-card-actions">
                  <button
                    type="button"
                    className="cb-button cb-button-primary"
                    onClick={() => onLaunch(game)}
                    disabled={!ready}
                  >
                    <Play size={13} fill="currentColor" strokeWidth={1.6} />
                    启动
                  </button>
                  <button
                    type="button"
                    className="cb-button cb-button-ghost"
                    onClick={() => onOpenGame(game.id)}
                  >
                    <FolderOpen size={13} strokeWidth={1.8} />
                    管理
                  </button>
                  <button
                    type="button"
                    className="cb-icon-button cb-icon-danger"
                    onClick={() => onRemove(game)}
                    title="移除游戏"
                    aria-label={`移除 ${game.name}`}
                  >
                    <Trash2 size={14} strokeWidth={1.8} />
                  </button>
                </div>
              </div>
            </article>
          )
        })}

        <button type="button" className="cb-game-card cb-game-add" onClick={onAddGame}>
          <span className="cb-game-add-icon">
            <Plus size={22} strokeWidth={1.7} aria-hidden="true" />
          </span>
          <strong>添加游戏</strong>
          <small>选择主程序后自动识别名称与目录</small>
        </button>
      </div>

      {games.length === 0 ? (
        <div className="cb-library-empty">
          <strong>游戏库是空的</strong>
          <span>添加第一个游戏后，这里会显示封面、类型与启动状态。</span>
        </div>
      ) : null}
    </div>
  )
}
