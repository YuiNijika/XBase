import {
  AlertTriangle,
  ArrowLeft,
  ArrowRight,
  Download,
  ExternalLink,
  Eye,
  Heart,
  ImageOff,
  LoaderCircle,
  MessageCircle,
  RefreshCw,
} from "lucide-react"
import { useCallback, useEffect, useRef, useState } from "react"

import {
  fetchModCatalog,
  MOD_CATEGORIES,
  MOD_GAMES,
  MOD_PAGE_SIZES,
  modPageUrl,
  openModLibrary,
  openModPage,
  type ModCatalogItem,
  type ModCatalogPage,
} from "@/lib/mods"
import type { AppNotice } from "@/lib/types"

type ModsViewProps = {
  onNotify: (
    tone: AppNotice["tone"],
    title: string,
    message?: string,
  ) => void
}

const numberFormat = new Intl.NumberFormat("zh-CN")

function formatCount(value: number): string {
  return numberFormat.format(value)
}

function safeCover(value: string | null): string | null {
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

function ModCover({ item }: { item: ModCatalogItem }) {
  const [failed, setFailed] = useState(false)
  const cover = safeCover(item.coverImage)

  return (
    <div className="mod-cover">
      {cover && !failed ? (
        <img
          src={cover}
          alt={item.title}
          loading="lazy"
          referrerPolicy="no-referrer"
          onError={() => setFailed(true)}
        />
      ) : (
        <ImageOff size={26} strokeWidth={1.5} aria-hidden="true" />
      )}
      <div className="mod-cover-badges">
        <span>{item.category?.name || "未分类"}</span>
        {item.game ? <span className="mod-cover-game">{item.game}</span> : null}
      </div>
    </div>
  )
}

function ModCard({
  item,
  onOpen,
}: {
  item: ModCatalogItem
  onOpen: (item: ModCatalogItem) => void
}) {
  const author =
    (item.reposted ? item.originalAuthor : item.author?.name) || "未知作者"
  const canOpen = Boolean(modPageUrl(item))

  return (
    <article className="mod-card">
      <ModCover item={item} />
      <div className="mod-card-body">
        <div className="mod-card-meta">
          <span>{item.category?.name || "未分类"}</span>
          {item.reposted ? <span>转载</span> : null}
        </div>
        <h2>{item.title}</h2>
        <p className="mod-card-summary">{item.summary || "暂无简介"}</p>
        <p className="mod-card-author">{author}</p>
        <dl className="mod-stats">
          <div aria-label={`下载 ${formatCount(item.downloads)}`}>
            <dt>
              <Download size={13} aria-hidden="true" />
            </dt>
            <dd>{formatCount(item.downloads)}</dd>
          </div>
          <div aria-label={`浏览 ${formatCount(item.views)}`}>
            <dt>
              <Eye size={13} aria-hidden="true" />
            </dt>
            <dd>{formatCount(item.views)}</dd>
          </div>
          <div aria-label={`点赞 ${formatCount(item.likes)}`}>
            <dt>
              <Heart size={13} aria-hidden="true" />
            </dt>
            <dd>{formatCount(item.likes)}</dd>
          </div>
          <div aria-label={`评论 ${formatCount(item.comments)}`}>
            <dt>
              <MessageCircle size={13} aria-hidden="true" />
            </dt>
            <dd>{formatCount(item.comments)}</dd>
          </div>
        </dl>
        <button
          type="button"
          className="button mod-open-button"
          onClick={() => onOpen(item)}
          disabled={!canOpen}
        >
          <Download size={14} aria-hidden="true" />
          查看下载
          <ExternalLink size={13} aria-hidden="true" />
        </button>
      </div>
    </article>
  )
}

function ModSkeleton() {
  return (
    <article className="mod-card mod-card-skeleton" aria-hidden="true">
      <div className="mod-cover" />
      <div className="mod-card-body">
        <span />
        <span />
        <span />
        <span />
      </div>
    </article>
  )
}

export function ModsView({ onNotify }: ModsViewProps) {
  const [catalog, setCatalog] = useState<ModCatalogPage | null>(null)
  const [category, setCategory] = useState("")
  const [game, setGame] = useState("")
  const [limit, setLimit] = useState(12)
  const [loading, setLoading] = useState(true)
  const [error, setError] = useState("")
  const requestSequence = useRef(0)

  const requestCatalog = useCallback(
    async (
      page: number,
      nextLimit: number,
      nextCategory: string,
      nextGame: string,
    ) => {
      const sequence = ++requestSequence.current
      setLoading(true)
      setError("")
      try {
        const next = await fetchModCatalog({
          page,
          limit: nextLimit,
          category: nextCategory,
          game: nextGame,
        })
        if (sequence === requestSequence.current) {
          setCatalog(next)
        }
      } catch (loadError) {
        if (sequence === requestSequence.current) {
          setError(
            loadError instanceof Error ? loadError.message : String(loadError),
          )
        }
      } finally {
        if (sequence === requestSequence.current) {
          setLoading(false)
        }
      }
    },
    [],
  )

  useEffect(() => {
    void requestCatalog(1, 12, "", "")
  }, [requestCatalog])

  function applyFilters(nextCategory: string, nextGame: string): void {
    setCategory(nextCategory)
    setGame(nextGame)
    void requestCatalog(1, limit, nextCategory, nextGame)
  }

  function changePageSize(nextLimit: number): void {
    setLimit(nextLimit)
    void requestCatalog(1, nextLimit, category, game)
  }

  async function handleOpen(item: ModCatalogItem): Promise<void> {
    try {
      await openModPage(item)
    } catch (openError) {
      onNotify(
        "error",
        "无法打开 MOD 页面",
        openError instanceof Error ? openError.message : String(openError),
      )
    }
  }

  async function handleOpenLibrary(): Promise<void> {
    try {
      await openModLibrary()
    } catch (openError) {
      onNotify(
        "error",
        "无法打开 GTA ModX",
        openError instanceof Error ? openError.message : String(openError),
      )
    }
  }

  const pagination = catalog?.pagination
  const currentPage = pagination?.page ?? 1
  const totalPages = pagination?.totalPages ?? 0
  const total = pagination?.total ?? 0
  const hasItems = Boolean(catalog?.items.length)

  return (
    <div className="view mods-view">
      <header className="view-header">
        <div>
          <p className="eyebrow">
            <span>XBASE LAUNCHER</span>
            <span className="eyebrow-slash" aria-hidden="true">
              /
            </span>
            <span>MOD LIBRARY</span>
          </p>
          <h1>MOD 下载</h1>
          <p className="view-lede">
            从 GTA ModX 读取社区资源，下载前会跳转到作品详情页。
          </p>
        </div>
        <div
          className="header-status"
          data-state={error ? "idle" : loading ? "idle" : "ready"}
        >
          <span className="status-pulse" aria-hidden="true" />
          <span>{error ? "资源库离线" : loading ? "正在同步" : "资源库在线"}</span>
        </div>
      </header>

      <form
        className="mods-toolbar"
        onSubmit={(event) => {
          event.preventDefault()
          void requestCatalog(1, limit, category, game)
        }}
      >
        <label className="field mods-filter">
          <span className="field-label">分类</span>
          <span className="select-shell">
            <select
              className="select-input"
              value={category}
              disabled={loading}
              onChange={(event) =>
                applyFilters(event.currentTarget.value, game)
              }
            >
              {MOD_CATEGORIES.map((option) => (
                <option key={option.value} value={option.value}>
                  {option.label}
                </option>
              ))}
            </select>
          </span>
        </label>

        <label className="field mods-filter">
          <span className="field-label">作品</span>
          <span className="select-shell">
            <select
              className="select-input"
              value={game}
              disabled={loading}
              onChange={(event) =>
                applyFilters(category, event.currentTarget.value)
              }
            >
              {MOD_GAMES.map((option) => (
                <option key={option.value} value={option.value}>
                  {option.label}
                </option>
              ))}
            </select>
          </span>
        </label>

        <label className="field mods-filter mods-filter-small">
          <span className="field-label">每页</span>
          <span className="select-shell">
            <select
              className="select-input"
              value={limit}
              disabled={loading}
              onChange={(event) =>
                changePageSize(Number(event.currentTarget.value))
              }
            >
              {MOD_PAGE_SIZES.map((size) => (
                <option key={size} value={size}>
                  {size}
                </option>
              ))}
            </select>
          </span>
        </label>

        <div className="mods-toolbar-actions">
          <button
            type="submit"
            className="button button-secondary"
            disabled={loading}
          >
            <RefreshCw
              className={loading ? "spin" : ""}
              size={15}
              aria-hidden="true"
            />
            刷新列表
          </button>
          <button
            type="button"
            className="button button-ghost"
            onClick={() => void handleOpenLibrary()}
          >
            <ExternalLink size={15} aria-hidden="true" />
            GTA ModX
          </button>
        </div>
      </form>

      <div className="mods-summary">
        <span role="status" aria-live="polite">
          {loading ? (
            <>
              <LoaderCircle
                className="spin"
                size={15}
                aria-hidden="true"
              />
              正在读取 MOD 列表
            </>
          ) : (
            `${formatCount(total)} 个 MOD`
          )}
        </span>
        {totalPages > 0 ? (
          <nav className="mods-pagination" aria-label="MOD 列表分页">
            <button
              type="button"
              className="button button-ghost mods-page-button"
              disabled={loading || currentPage <= 1}
              title="上一页"
              aria-label="上一页"
              onClick={() =>
                void requestCatalog(currentPage - 1, limit, category, game)
              }
            >
              <ArrowLeft size={15} aria-hidden="true" />
            </button>
            <span>
              {currentPage} / {totalPages}
            </span>
            <button
              type="button"
              className="button button-ghost mods-page-button"
              disabled={loading || currentPage >= totalPages}
              title="下一页"
              aria-label="下一页"
              onClick={() =>
                void requestCatalog(currentPage + 1, limit, category, game)
              }
            >
              <ArrowRight size={15} aria-hidden="true" />
            </button>
          </nav>
        ) : null}
      </div>

      {error ? (
        <div className="inline-alert mods-error" role="alert">
          <AlertTriangle size={16} aria-hidden="true" />
          <span>{error}</span>
          <button
            type="button"
            className="button button-ghost"
            disabled={loading}
            onClick={() =>
              void requestCatalog(currentPage, limit, category, game)
            }
          >
            重试
          </button>
        </div>
      ) : null}

      {!loading && !error && !hasItems ? (
        <div className="empty-state mods-empty">
          <span className="empty-icon" aria-hidden="true">
            <Download size={20} strokeWidth={1.7} />
          </span>
          <strong>没有匹配的 MOD</strong>
          <span>试试切换分类或作品筛选。</span>
        </div>
      ) : null}

      <div className="mods-grid" aria-busy={loading}>
        {loading && !hasItems
          ? Array.from({ length: 8 }, (_, index) => (
              <ModSkeleton key={index} />
            ))
          : (catalog?.items ?? []).map((item) => (
              <ModCard key={item.id} item={item} onOpen={handleOpen} />
            ))}
      </div>
    </div>
  )
}
