import { Download, ExternalLink, HardDriveDownload, Plus } from "lucide-react"
import { useState } from "react"

import { getGameTypeMeta } from "@/lib/game-types"
import {
  GAME_DOWNLOADS,
  openDownloadSource,
  type GameDownloadItem,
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
  const source = meta.cover || meta.icon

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

export function DownloadsView({ onAddGame, onNotify }: DownloadsViewProps) {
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

  return (
    <div className="view cb-downloads-view">
      <header className="cb-dl-head">
        <div>
          <h1>游戏下载</h1>
          <p>
            选择需要的 GTA 作品，前往下载源获取游戏文件；添加进游戏库后即可统一启动与管理。
          </p>
        </div>
        <button
          type="button"
          className="cb-button cb-button-ghost"
          onClick={onAddGame}
        >
          <Plus size={14} strokeWidth={2} aria-hidden="true" />
          添加本地游戏
        </button>
      </header>

      <div className="cb-dl-meta">
        <span>
          <HardDriveDownload size={14} strokeWidth={1.9} aria-hidden="true" />
          {GAME_DOWNLOADS.length} 个支持的作品
        </span>
        <span className="cb-dl-hint">
          下载完成后点击「添加本地游戏」，选择游戏主程序即可自动识别类型。
        </span>
      </div>

      <div className="cb-dl-grid">
        {GAME_DOWNLOADS.map((item) => (
          <article key={item.id} className="cb-dl-card">
            <div className="cb-dl-thumb">
              <DownloadCover item={item} />
            </div>
            <div className="cb-dl-body">
              <div className="cb-dl-title">
                <h2 title={item.title}>{item.title}</h2>
                <span>{item.sizeLabel}</span>
              </div>
              <p className="cb-dl-subtitle">{item.subtitle}</p>
              <p className="cb-dl-desc">{item.description}</p>
              <div className="cb-dl-tags">
                {item.tags.map((tag) => (
                  <span key={tag}>{tag}</span>
                ))}
              </div>
              <div className="cb-dl-actions">
                {item.sources.map((source) => (
                  <button
                    key={source.url}
                    type="button"
                    className="cb-button cb-button-primary"
                    onClick={() => void handleOpen(source.url)}
                  >
                    <ExternalLink size={13} strokeWidth={2} aria-hidden="true" />
                    {source.label} 下载
                  </button>
                ))}
                <button
                  type="button"
                  className="cb-button cb-button-ghost"
                  onClick={onAddGame}
                >
                  <Download size={13} strokeWidth={2} aria-hidden="true" />
                  已下载 · 加入库
                </button>
              </div>
            </div>
          </article>
        ))}
      </div>
    </div>
  )
}
