import {
  AlertTriangle,
  ChevronDown,
  Download,
  ExternalLink,
  HardDriveDownload,
  Loader2,
  Plus,
  RefreshCw,
} from "lucide-react"
import { useCallback, useEffect, useRef, useState } from "react"

import { BrandIcon, isBrandKind } from "@/components/ui/brand-icon"
import { getGameTypeMeta } from "@/lib/game-types"
import {
  fetchGameDownloads,
  openDownloadSource,
  type GameDownloadItem,
  type GameDownloadResult,
} from "@/lib/game-downloads"
import type { AppNotice } from "@/lib/types"

type DownloadsViewProps = {
  onAddGame: () => void
  onNotify: (
    tone: AppNotice["tone"],
    title: string,
    message?: string,
  ) => void
}

function DownloadCover({ item }: { item: GameDownloadItem }) {
  const meta = getGameTypeMeta(item.type)
  const [failed, setFailed] = useState(false)
  const source = item.cover || item.icon || meta.cover || meta.icon

  return (
    <div className="cb-dl-cover" data-type={item.type}>
      {source && !failed ? (
        <img
          src={source}
          alt={item.title}
          loading="lazy"
          onError={() => setFailed(true)}
        />
      ) : (
        <img
          className="cb-dl-cover-fallback"
          src="/thumbnail.svg"
          alt=""
          aria-hidden="true"
        />
      )}
      <div className="cb-dl-cover-shade" aria-hidden="true" />
      <span className="cb-dl-cover-tag">{meta.short}</span>
    </div>
  )
}

function SourceMenu({
  item,
  onOpen,
}: {
  item: GameDownloadItem
  onOpen: (url: string) => void
}) {
  const [open, setOpen] = useState(false)
  const ref = useRef<HTMLDivElement | null>(null)
  const count = item.sources.length

  useEffect(() => {
    if (!open) {
      return
    }
    function handle(event: MouseEvent) {
      if (ref.current && !ref.current.contains(event.target as Node)) {
        setOpen(false)
      }
    }
    document.addEventListener("mousedown", handle)
    return () => document.removeEventListener("mousedown", handle)
  }, [open])

  return (
    <div className="cb-dl-dlwrap" ref={ref}>
      <button
        type="button"
        className="cb-button cb-button-primary cb-dl-download"
        disabled={count === 0}
        onClick={() => setOpen((value) => !value)}
        aria-haspopup="menu"
        aria-expanded={open}
      >
        <Download size={14} strokeWidth={2} aria-hidden="true" />
        {count === 0 ? "暂无下载源" : count > 1 ? `下载 · ${count} 个来源` : "下载"}
        {count > 0 ? (
          <ChevronDown
            size={13}
            strokeWidth={2}
            aria-hidden="true"
            className={open ? "is-open" : undefined}
          />
        ) : null}
      </button>
      {open && count > 0 ? (
        <div className="cb-dl-popover" role="menu">
          {item.sources.map((source) => (
            <button
              key={`${source.kind}-${source.url}`}
              type="button"
              role="menuitem"
              className={`cb-dl-src-row cb-dl-src-${source.kind}`}
              onClick={() => {
                onOpen(source.url)
                setOpen(false)
              }}
            >
              {isBrandKind(source.kind) ? (
                <BrandIcon kind={source.kind} size={14} />
              ) : (
                <ExternalLink size={13} strokeWidth={2} aria-hidden="true" />
              )}
              <span>{source.label}</span>
            </button>
          ))}
        </div>
      ) : null}
    </div>
  )
}

function DownloadCard({
  item,
  feature,
  onOpen,
}: {
  item: GameDownloadItem
  feature: boolean
  onOpen: (url: string) => void
}) {
  return (
    <article className={`cb-dl-card${feature ? " cb-dl-card-feature" : ""}`}>
      <div className="cb-dl-thumb">
        <DownloadCover item={item} />
      </div>
      <div className="cb-dl-body">
        <div className="cb-dl-title">
          <h2 title={item.title}>{item.title}</h2>
          <span>{item.sizeLabel}</span>
        </div>
        {item.subtitle ? (
          <p className="cb-dl-subtitle">{item.subtitle}</p>
        ) : null}
        <p className="cb-dl-desc">{item.description}</p>
        {item.tags.length ? (
          <div className="cb-dl-tags">
            {item.tags.map((tag) => (
              <span key={tag}>{tag}</span>
            ))}
          </div>
        ) : null}
        <div className="cb-dl-footer">
          <SourceMenu item={item} onOpen={onOpen} />
        </div>
      </div>
    </article>
  )
}

export function DownloadsView({ onAddGame, onNotify }: DownloadsViewProps) {
  const [loading, setLoading] = useState(true)
  const [data, setData] = useState<GameDownloadResult | null>(null)

  const load = useCallback(async () => {
    setLoading(true)
    try {
      const result = await fetchGameDownloads()
      setData(result)
      if (result.degraded) {
        onNotify(
          "info",
          "已切换到离线列表",
          result.message ?? "下载接口暂不可用，请稍后刷新重试。",
        )
      }
    } catch (error) {
      onNotify(
        "error",
        "加载游戏下载失败",
        error instanceof Error ? error.message : String(error),
      )
    } finally {
      setLoading(false)
    }
  }, [onNotify])

  useEffect(() => {
    void load()
  }, [load])

  async function handleOpen(url: string) {
    try {
      await openDownloadSource(url)
    } catch (error) {
      onNotify(
        "error",
        "无法打开下载源",
        error instanceof Error ? error.message : String(error),
      )
    }
  }

  const categories = data?.categories ?? []

  return (
    <div className="view cb-downloads-view">
      <header className="cb-dl-head">
        <div>
          <h1>游戏下载</h1>
          <p>
            选择需要的 GTA 作品，展开下载来源获取游戏文件；添加进游戏库后即可统一启动与管理。
          </p>
        </div>
        <div className="cb-dl-head-actions">
          <button
            type="button"
            className="cb-button cb-button-ghost"
            onClick={() => void load()}
            disabled={loading}
          >
            {loading ? (
              <Loader2 size={14} className="cb-spin" aria-hidden="true" />
            ) : (
              <RefreshCw size={14} strokeWidth={2} aria-hidden="true" />
            )}
            刷新
          </button>
          <button
            type="button"
            className="cb-button cb-button-ghost"
            onClick={onAddGame}
          >
            <Plus size={14} strokeWidth={2} aria-hidden="true" />
            添加本地游戏
          </button>
        </div>
      </header>

      <div className="cb-dl-meta">
        <span>
          <HardDriveDownload size={14} strokeWidth={1.9} aria-hidden="true" />
          {loading && !data
            ? "正在获取下载列表…"
            : `${data?.totalGames ?? 0} 个可下载的作品 · ${categories.length} 个分类`}
        </span>
        <span className="cb-dl-hint">
          下载完成后点击「添加本地游戏」，选择游戏主程序即可自动识别类型。
        </span>
      </div>

      {data?.degraded ? (
        <div className="cb-dl-banner">
          <AlertTriangle size={14} strokeWidth={2} aria-hidden="true" />
          <span>
            下载接口暂不可用，当前展示离线备用列表。稍后点击「刷新」可重试。
          </span>
        </div>
      ) : null}

      {loading && !data ? (
        <div className="cb-dl-empty">
          <Loader2 size={22} className="cb-spin" aria-hidden="true" />
          <span>正在加载下载列表…</span>
        </div>
      ) : categories.length === 0 ? (
        <div className="cb-dl-empty">
          <AlertTriangle size={20} aria-hidden="true" />
          <span>暂无下载数据，请点击「刷新」重试。</span>
        </div>
      ) : (
        categories.map((category) => {
          const single = category.games.length === 1
          return (
            <section key={category.id} className="cb-dl-section">
              <div className="cb-dl-section-head">
                <div className="cb-dl-section-title">
                  <h2>{category.name}</h2>
                  <span className="cb-dl-count">{category.games.length}</span>
                </div>
                {category.description ? <p>{category.description}</p> : null}
              </div>
              {single ? (
                <DownloadCard
                  item={category.games[0]}
                  feature
                  onOpen={(url) => void handleOpen(url)}
                />
              ) : (
                <div className="cb-dl-grid">
                  {category.games.map((item) => (
                    <DownloadCard
                      key={item.id}
                      item={item}
                      feature={false}
                      onOpen={(url) => void handleOpen(url)}
                    />
                  ))}
                </div>
              )}
            </section>
          )
        })
      )}
    </div>
  )
}
