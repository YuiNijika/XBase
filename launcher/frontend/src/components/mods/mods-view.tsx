import {
  AlertTriangle,
  ArrowLeft,
  ArrowRight,
  Download,
  Eye,
  Heart,
  ImageOff,
  LoaderCircle,
  MessageCircle,
  RefreshCw,
  Search,
} from "lucide-react"
import { useCallback, useEffect, useRef, useState } from "react"

import { BrandIcon } from "@/components/ui/brand-icon"
import {
  fetchModCatalog,
  MOD_CATEGORIES,
  MOD_GAMES,
  MOD_PAGE_SIZES,
  modPageUrl,
  openModLibrary,
  openModPage,
  openModSearchResult,
  searchMods,
  type ModCatalogItem,
  type ModCatalogPage,
  type ModSearchResult,
} from "@/lib/mods"
import type { AppNotice } from "@/lib/types"

type ModsViewProps = {
  search: { query: string; token: number }
  onClearSearch: () => void
  searchValue: string
  onSearch: (value: string) => void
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
      <button
        type="button"
        className="mod-card-cover"
        onClick={() => onOpen(item)}
        disabled={!canOpen}
        aria-label={`查看 ${item.title}`}
      >
        <ModCover item={item} />
      </button>
      <div className="mod-card-body">
        <div className="mod-card-title">
          <h2 title={item.title}>{item.title}</h2>
          {item.reposted ? <span>转载</span> : null}
        </div>
        <p className="mod-card-author" title={item.summary || author}>
          {author}
        </p>
        <div className="mod-card-foot">
          <span aria-label={`下载 ${formatCount(item.downloads)}`}>
            <Download size={12} aria-hidden="true" />
            {formatCount(item.downloads)}
          </span>
          <span aria-label={`浏览 ${formatCount(item.views)}`}>
            <Eye size={12} aria-hidden="true" />
            {formatCount(item.views)}
          </span>
          <span aria-label={`点赞 ${formatCount(item.likes)}`}>
            <Heart size={12} aria-hidden="true" />
            {formatCount(item.likes)}
          </span>
          <span aria-label={`评论 ${formatCount(item.comments)}`}>
            <MessageCircle size={12} aria-hidden="true" />
            {formatCount(item.comments)}
          </span>
        </div>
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

function ModSearchCard({
  item,
  onOpen,
}: {
  item: ModSearchResult
  onOpen: (item: ModSearchResult) => void
}) {
  const [failed, setFailed] = useState(false)

  return (
    <article className="mod-card">
      <button
        type="button"
        className="mod-card-cover"
        onClick={() => onOpen(item)}
        aria-label={`查看 ${item.title}`}
      >
        <div className="mod-cover">
        {item.coverImage && !failed ? (
          <img
            src={item.coverImage}
            alt={item.title}
            loading="lazy"
            referrerPolicy="no-referrer"
            onError={() => setFailed(true)}
          />
        ) : (
          <ImageOff size={26} strokeWidth={1.5} aria-hidden="true" />
        )}
        <div className="mod-cover-badges">
          <span>{item.game || "GTA MOD"}</span>
          <span className="mod-cover-game">GTA ModX</span>
        </div>
        </div>
      </button>
      <div className="mod-card-body">
        <div className="mod-card-title">
          <h2 title={item.title}>{item.title}</h2>
          <span>搜索</span>
        </div>
        <p className="mod-card-author" title={item.summary}>
          {item.summary || item.slug}
        </p>
      </div>
    </article>
  )
}

export function ModsView({
  search,
  onClearSearch,
  searchValue,
  onSearch,
  onNotify,
}: ModsViewProps) {
  const [catalog, setCatalog] = useState<ModCatalogPage | null>(null)
  const [category, setCategory] = useState("")
  const [game, setGame] = useState("")
  const [limit, setLimit] = useState(12)
  const [loading, setLoading] = useState(true)
  const [error, setError] = useState("")
  const [searchResults, setSearchResults] = useState<ModSearchResult[]>([])
  const [searchLoading, setSearchLoading] = useState(false)
  const [searchError, setSearchError] = useState("")
  const [searchRetry, setSearchRetry] = useState(0)
  const [searchInput, setSearchInput] = useState(searchValue)
  const requestSequence = useRef(0)
  const searchSequence = useRef(0)
  const activeQuery = search.query.trim()

  useEffect(() => {
    setSearchInput(searchValue)
  }, [searchValue])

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

  useEffect(() => {
    if (!activeQuery) {
      setSearchResults([])
      setSearchError("")
      setSearchLoading(false)
      return
    }
    const sequence = ++searchSequence.current
    setSearchLoading(true)
    setSearchError("")
    void searchMods(activeQuery)
      .then((items) => {
        if (sequence === searchSequence.current) {
          setSearchResults(items)
        }
      })
      .catch((searchFailure: unknown) => {
        if (sequence === searchSequence.current) {
          setSearchError(
            searchFailure instanceof Error
              ? searchFailure.message
              : String(searchFailure),
          )
        }
      })
      .finally(() => {
        if (sequence === searchSequence.current) {
          setSearchLoading(false)
        }
      })
  }, [activeQuery, search.token, searchRetry])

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

  async function handleOpenSearchResult(
    item: ModSearchResult,
  ): Promise<void> {
    try {
      await openModSearchResult(item)
    } catch (openError) {
      onNotify(
        "error",
        "无法打开 MOD 页面",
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
      <header className="mods-head">
        <div>
          <h1>{activeQuery ? "搜索 MOD" : "MOD"}</h1>
          <p>
            {activeQuery
              ? `“${activeQuery}” 的搜索结果`
              : "浏览 GTA ModX 社区资源"}
          </p>
        </div>
        <form
          className="cb-modsearch"
          role="search"
          onSubmit={(event) => {
            event.preventDefault()
            onSearch(searchInput)
          }}
        >
          <Search size={15} strokeWidth={1.9} aria-hidden="true" />
          <input
            type="search"
            value={searchInput}
            placeholder="搜索 MOD"
            aria-label="搜索 MOD"
            onChange={(event) => setSearchInput(event.currentTarget.value)}
          />
        </form>
      </header>

      {!activeQuery ? (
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
            <BrandIcon kind="gtamodx" size={15} />
            GTA ModX
          </button>
        </div>
        </form>
      ) : (
        <div className="mods-search-bar">
          <span>
            <Search size={15} aria-hidden="true" />
            搜索结果：{activeQuery}
          </span>
          <button
            type="button"
            className="button button-ghost"
            onClick={() => {
              setSearchInput("")
              onClearSearch()
            }}
          >
            返回 MOD 列表
          </button>
        </div>
      )}

      <div className="mods-summary">
        <span role="status" aria-live="polite">
          {activeQuery
            ? searchLoading
              ? (
                  <>
                    <LoaderCircle
                      className="spin"
                      size={15}
                      aria-hidden="true"
                    />
                    正在搜索 GTA ModX
                  </>
                )
              : `${formatCount(searchResults.length)} 个搜索结果`
            : loading
              ? (
                  <>
                    <LoaderCircle
                      className="spin"
                      size={15}
                      aria-hidden="true"
                    />
                    正在读取 MOD 列表
                  </>
                )
              : `${formatCount(total)} 个 MOD`}
        </span>
        {!activeQuery && totalPages > 0 ? (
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

      {!activeQuery && error ? (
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

      {activeQuery && searchError ? (
        <div className="inline-alert mods-error" role="alert">
          <AlertTriangle size={16} aria-hidden="true" />
          <span>{searchError}</span>
          <button
            type="button"
            className="button button-ghost"
            disabled={searchLoading}
            onClick={() => setSearchRetry((value) => value + 1)}
          >
            重试
          </button>
        </div>
      ) : null}

      {!activeQuery && !loading && !error && !hasItems ? (
        <div className="empty-state mods-empty">
          <span className="empty-icon" aria-hidden="true">
            <Download size={20} strokeWidth={1.7} />
          </span>
          <strong>没有匹配的 MOD</strong>
          <span>试试切换分类或作品筛选。</span>
        </div>
      ) : null}

      {activeQuery &&
      !searchLoading &&
      !searchError &&
      searchResults.length === 0 ? (
        <div className="empty-state mods-empty">
          <span className="empty-icon" aria-hidden="true">
            <Search size={20} strokeWidth={1.7} />
          </span>
          <strong>没有搜索到 MOD</strong>
          <span>换一个关键词，或直接打开 GTA ModX 搜索。</span>
        </div>
      ) : null}

      <div
        className="mods-grid"
        aria-busy={activeQuery ? searchLoading : loading}
      >
        {activeQuery
          ? searchLoading
            ? Array.from({ length: 8 }, (_, index) => (
                <ModSkeleton key={index} />
              ))
            : searchResults.map((item) => (
                <ModSearchCard
                  key={item.url}
                  item={item}
                  onOpen={handleOpenSearchResult}
                />
              ))
          : loading && !hasItems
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
