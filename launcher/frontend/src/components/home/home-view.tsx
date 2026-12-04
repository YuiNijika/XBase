import {
  AlertTriangle,
  ArrowRight,
  ChevronLeft,
  ChevronRight,
  Download,
  ImageOff,
  Play,
  Plus,
  RefreshCw,
  Sparkles,
} from "lucide-react"
import { useCallback, useEffect, useRef, useState } from "react"

import { GameCover } from "@/components/games/game-cover"
import { getGameTypeMeta, usesVictoryRuntime } from "@/lib/game-types"
import {
  fetchModCatalog,
  openModPage,
  type ModCatalogItem,
} from "@/lib/mods"
import type { AppNotice, GameProfile } from "@/lib/types"

type HomeViewProps = {
  games: GameProfile[]
  activeGameId: string
  onOpenGame: (id: string) => void
  onOpenLibrary: () => void
  onOpenMods: () => void
  onAddGame: () => void
  onLaunch: (game: GameProfile) => void
  onNotify: (tone: AppNotice["tone"], title: string, message?: string) => void
}

const modNumberFormat = new Intl.NumberFormat("zh-CN")

function formatModCount(value: number): string {
  return modNumberFormat.format(value)
}

function safeModCover(value: string | null): string | null {
  if (!value) {
    return null
  }
  try {
    const url = new URL(value)
    return url.protocol === "https:" ? url.href : null
  } catch {
    return null
  }
}

function gameShort(game: string | null): string | null {
  if (!game) {
    return null
  }
  if (/Vice-City/i.test(game)) {
    return "VC"
  }
  if (/San-Andreas/i.test(game)) {
    return "SA"
  }
  if (/Liberty-City/i.test(game)) {
    return "LCS"
  }
  if (/III/i.test(game)) {
    return "III"
  }
  return null
}

function shuffle<T>(items: T[]): T[] {
  const copy = items.slice()
  for (let index = copy.length - 1; index > 0; index -= 1) {
    const target = Math.floor(Math.random() * (index + 1))
    ;[copy[index], copy[target]] = [copy[target], copy[index]]
  }
  return copy
}

function ModCover({ item }: { item: ModCatalogItem }) {
  const [failed, setFailed] = useState(false)
  const cover = safeModCover(item.coverImage)
  const short = gameShort(item.game)
  return (
    <span className="cb-mod-cover">
      {cover && !failed ? (
        <img
          src={cover}
          alt=""
          loading="lazy"
          draggable={false}
          onError={() => setFailed(true)}
        />
      ) : (
        <span className="cb-mod-cover-fallback">
          <ImageOff size={18} strokeWidth={1.6} aria-hidden="true" />
        </span>
      )}
      {short ? <span className="cb-mod-game">{short}</span> : null}
    </span>
  )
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
  onOpenMods,
  onAddGame,
  onLaunch,
  onNotify,
}: HomeViewProps) {
  const trackRef = useRef<HTMLDivElement | null>(null)
  const [recommendations, setRecommendations] = useState<ModCatalogItem[]>([])
  const [modLoading, setModLoading] = useState(true)
  const [modError, setModError] = useState<string | null>(null)
  const requestRef = useRef(0)
  const loadedRef = useRef(false)

  const loadRecommendations = useCallback(async () => {
    requestRef.current += 1
    const token = requestRef.current
    setModLoading(true)
    setModError(null)
    try {
      const first = await fetchModCatalog({
        page: 1,
        limit: 12,
        category: "",
        game: "",
      })
      let pool = first.items
      const totalPages = first.pagination.totalPages
      if (totalPages > 1) {
        const page = 1 + Math.floor(Math.random() * totalPages)
        if (page !== 1) {
          try {
            const extra = await fetchModCatalog({
              page,
              limit: 12,
              category: "",
              game: "",
            })
            pool = [...pool, ...extra.items]
          } catch {
            /* 随机页失败时退回首页数据 */
          }
        }
      }
      if (token !== requestRef.current) {
        return
      }
      setRecommendations(shuffle(pool).slice(0, 4))
    } catch (error) {
      if (token !== requestRef.current) {
        return
      }
      setModError(error instanceof Error ? error.message : String(error))
    } finally {
      if (token === requestRef.current) {
        setModLoading(false)
      }
    }
  }, [])

  useEffect(() => {
    if (loadedRef.current) {
      return
    }
    loadedRef.current = true
    void loadRecommendations()
  }, [loadRecommendations])

  async function handleOpenMod(item: ModCatalogItem) {
    try {
      await openModPage(item)
    } catch (error) {
      onNotify(
        "error",
        "无法打开 MOD",
        error instanceof Error ? error.message : String(error),
      )
    }
  }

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
        <p>启动、管理、构建、MOD，就这么简单。</p>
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

      <section className="cb-mod-reco" aria-labelledby="mod-reco-title">
        <header className="cb-mod-reco-head">
          <div>
            <div className="cb-mod-reco-title">
              <h2 id="mod-reco-title">MOD 推荐</h2>
              <span className="cb-mod-reco-tag">
                <Sparkles size={10} strokeWidth={2} aria-hidden="true" />
                GTA ModX
              </span>
            </div>
            <p>从 GTA ModX 社区随机挑选，点开即可查看详情。</p>
          </div>
          <div className="cb-mod-reco-actions">
            <button
              type="button"
              className="cb-icon-button"
              title="换一批"
              aria-label="换一批"
              disabled={modLoading}
              onClick={() => void loadRecommendations()}
            >
              <RefreshCw
                size={15}
                strokeWidth={1.9}
                className={modLoading ? "cb-spin" : undefined}
                aria-hidden="true"
              />
            </button>
            <button
              type="button"
              className="cb-button cb-button-ghost"
              onClick={onOpenMods}
            >
              浏览全部
              <ArrowRight size={13} strokeWidth={1.9} aria-hidden="true" />
            </button>
          </div>
        </header>

        {modLoading && recommendations.length === 0 ? (
          <div className="cb-mod-grid" aria-hidden="true">
            {[0, 1, 2, 3].map((index) => (
              <div key={index} className="cb-mod-card cb-mod-skeleton">
                <span className="cb-mod-cover cb-skel" />
                <span className="cb-mod-body">
                  <span className="cb-skel cb-skel-line" />
                  <span className="cb-skel cb-skel-line short" />
                </span>
              </div>
            ))}
          </div>
        ) : modError ? (
          <div className="cb-mod-reco-empty">
            <AlertTriangle size={18} strokeWidth={1.8} aria-hidden="true" />
            <span className="cb-mod-reco-empty-copy">
              <strong>暂时无法获取 MOD 推荐</strong>
              <small>{modError}</small>
            </span>
            <button
              type="button"
              className="cb-button cb-button-ghost"
              onClick={() => void loadRecommendations()}
            >
              重试
            </button>
          </div>
        ) : recommendations.length === 0 ? (
          <div className="cb-mod-reco-empty">
            <ImageOff size={18} strokeWidth={1.8} aria-hidden="true" />
            <span className="cb-mod-reco-empty-copy">
              <strong>暂时没有可推荐的 MOD</strong>
              <small>稍后再试，或前往 MOD 下载页浏览。</small>
            </span>
          </div>
        ) : (
          <div className="cb-mod-grid">
            {recommendations.map((item) => {
              const meta = [
                item.author?.name || item.originalAuthor || "GTA ModX",
                item.category?.name,
              ]
                .filter(Boolean)
                .join(" · ")
              return (
                <button
                  key={item.id}
                  type="button"
                  className="cb-mod-card"
                  title={item.title}
                  onClick={() => void handleOpenMod(item)}
                >
                  <ModCover item={item} />
                  <span className="cb-mod-body">
                    <strong>{item.title}</strong>
                    <span className="cb-mod-meta">{meta}</span>
                    <span className="cb-mod-downloads">
                      <Download size={11} strokeWidth={1.9} aria-hidden="true" />
                      {formatModCount(item.downloads)}
                    </span>
                  </span>
                </button>
              )
            })}
          </div>
        )}
      </section>
    </div>
  )
}
