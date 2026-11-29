import { Minus, X } from "lucide-react"
import {
  useEffect,
  useState,
  type MouseEvent,
  type PointerEvent,
} from "react"

import {
  beginWindowDrag,
  closeWindow,
  formatError,
  minimizeWindow,
  onWindowStateChanged,
  readWindowState,
  toggleMaximize,
} from "@/lib/runtime"
import type { GameProfile } from "@/lib/types"

type TitleBarProps = {
  game: GameProfile | null
  runtimeAvailable: boolean
  onError: (message: string) => void
}

function isInteractiveTarget(target: EventTarget | null): boolean {
  return (
    target instanceof Element &&
    Boolean(target.closest("button, a, input, select, textarea"))
  )
}

export function TitleBar({
  game,
  runtimeAvailable,
  onError,
}: TitleBarProps) {
  const [maximized, setMaximized] = useState(false)
  const title = game?.name.trim() || "GTA6"

  useEffect(() => {
    if (!runtimeAvailable) {
      return
    }
    let active = true
    void readWindowState().then((state) => {
      if (active && state) {
        setMaximized(state.maximized)
      }
    })
    const unsubscribe = onWindowStateChanged((nextMaximized) => {
      setMaximized(nextMaximized)
    })
    return () => {
      active = false
      unsubscribe()
    }
  }, [runtimeAvailable])

  function reportWindowError(error: unknown, action: string) {
    onError(`${action}失败：${formatError(error)}`)
  }

  function handlePointerDown(event: PointerEvent<HTMLDivElement>) {
    if (
      !runtimeAvailable ||
      event.button !== 0 ||
      isInteractiveTarget(event.target)
    ) {
      return
    }
    event.preventDefault()
    void beginWindowDrag().catch((error) => {
      reportWindowError(error, "拖动窗口")
    })
  }

  function handleDoubleClick(event: MouseEvent<HTMLDivElement>) {
    if (!runtimeAvailable || isInteractiveTarget(event.target)) {
      return
    }
    void handleToggleMaximize()
  }

  async function handleToggleMaximize() {
    if (!runtimeAvailable) {
      return
    }
    try {
      const result = await toggleMaximize()
      setMaximized(result.maximized)
    } catch (error) {
      reportWindowError(error, maximized ? "还原窗口" : "最大化窗口")
    }
  }

  async function handleMinimize() {
    if (!runtimeAvailable) {
      return
    }
    try {
      await minimizeWindow()
    } catch (error) {
      reportWindowError(error, "最小化窗口")
    }
  }

  async function handleClose() {
    if (!runtimeAvailable) {
      return
    }
    try {
      await closeWindow()
    } catch (error) {
      reportWindowError(error, "关闭窗口")
    }
  }

  return (
    <header className="title-bar">
      <div className="title-brand">
        <span className="brand-emblem" aria-hidden="true">
          <img src="/xbase.png" alt="" />
        </span>
        <span className="brand-copy">
          <strong>XBase</strong>
          <span>GTA VI LAUNCHER</span>
        </span>
      </div>

      <div
        className="title-drag"
        onPointerDown={handlePointerDown}
        onDoubleClick={handleDoubleClick}
      >
        <span className="title-drag-kicker">VICE CITY</span>
        <span className="title-drag-separator" aria-hidden="true">
          /
        </span>
        <span className="title-drag-name">{title}</span>
      </div>

      <div className="title-actions">
        <button
          type="button"
          className="window-button"
          onClick={() => void handleMinimize()}
          disabled={!runtimeAvailable}
          title="最小化"
          aria-label="最小化窗口"
        >
          <Minus size={16} strokeWidth={1.7} aria-hidden="true" />
        </button>
        <button
          type="button"
          className="window-button"
          onClick={() => void handleToggleMaximize()}
          disabled={!runtimeAvailable}
          title={maximized ? "还原" : "最大化"}
          aria-label={maximized ? "还原窗口" : "最大化窗口"}
        >
          {maximized ? (
            <span className="restore-glyph" aria-hidden="true">
              <span />
              <span />
            </span>
          ) : (
            <span className="maximize-glyph" aria-hidden="true" />
          )}
        </button>
        <button
          type="button"
          className="window-button window-button-close"
          onClick={() => void handleClose()}
          disabled={!runtimeAvailable}
          title="关闭"
          aria-label="关闭窗口"
        >
          <X size={17} strokeWidth={1.7} aria-hidden="true" />
        </button>
      </div>
    </header>
  )
}
