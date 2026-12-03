import { ImageOff } from "lucide-react"
import { useEffect, useState } from "react"

import { getGameTypeMeta } from "@/lib/game-types"
import type { GameProfile } from "@/lib/types"

function initials(name: string): string {
  const trimmed = name.trim()
  if (!trimmed) {
    return "XB"
  }
  const words = trimmed.split(/\s+/).filter(Boolean)
  if (words.length > 1) {
    return `${words[0][0] ?? ""}${words[1][0] ?? ""}`.toUpperCase()
  }
  return trimmed.slice(0, 2).toUpperCase()
}

function hue(name: string): number {
  let value = 0
  for (let index = 0; index < name.length; index += 1) {
    value = (value * 31 + name.charCodeAt(index)) % 360
  }
  return value
}

type GameCoverProps = {
  game: GameProfile
  className?: string
  showFallbackIcon?: boolean
}

export function GameCover({
  game,
  className,
  showFallbackIcon = false,
}: GameCoverProps) {
  const [coverFailed, setCoverFailed] = useState(false)
  const [thumbnailFailed, setThumbnailFailed] = useState(false)
  const meta = getGameTypeMeta(game.type)
  const source = game.coverImage || meta.cover
  const cover = source || "/thumbnail.svg"
  const icon = meta.icon
  const angle = hue(game.name)

  useEffect(() => {
    setCoverFailed(false)
    setThumbnailFailed(false)
  }, [cover])

  return (
    <div
      className={`cb-cover${className ? ` ${className}` : ""}`}
      style={{
        background: `linear-gradient(150deg, hsl(${angle} 46% 26%), hsl(${
          (angle + 52) % 360
        } 38% 12%) 68%, #0b0b0d)`,
      }}
      data-type={game.type}
    >
      {source && !coverFailed ? (
        <img
          src={source}
          alt={game.name}
          loading="lazy"
          onError={() => setCoverFailed(true)}
        />
      ) : !thumbnailFailed ? (
        <img
          className="cb-cover-placeholder"
          src="/thumbnail.svg"
          alt=""
          aria-hidden="true"
          onError={() => setThumbnailFailed(true)}
        />
      ) : (
        <div className="cb-cover-fallback" aria-hidden="true">
          {icon ? (
            <img className="cb-cover-icon" src={icon} alt="" />
          ) : showFallbackIcon ? (
            <ImageOff size={22} strokeWidth={1.5} />
          ) : (
            <span>{initials(game.name)}</span>
          )}
        </div>
      )}
      <div className="cb-cover-shade" aria-hidden="true" />
    </div>
  )
}
