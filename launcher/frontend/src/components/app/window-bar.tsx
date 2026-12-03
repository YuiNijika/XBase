import { Minus, X } from "lucide-react"
import { useEffect, useState, type MouseEvent, type PointerEvent } from "react"

import { PaletteMenu } from "@/components/app/palette-menu"
import { UpdateMenu } from "@/components/app/update-menu"
import {
  beginWindowDrag,
  closeWindow,
  formatError,
  minimizeWindow,
  onWindowStateChanged,
  readWindowState,
  toggleMaximize,
} from "@/lib/runtime"

type WindowBarProps = {
  appVersion: string
  runtimeAvailable: boolean
  onError: (message: string) => void
}

function isInteractiveTarget(target: EventTarget | null): boolean {
  return (
    target instanceof Element &&
    Boolean(target.closest("button, a, input, select, textarea"))
  )
}

export function WindowBar({
  appVersion,
  runtimeAvailable,
  onError,
}: WindowBarProps) {
  const [maximized, setMaximized] = useState(false)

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

  function report(error: unknown, action: string) {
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
    void beginWindowDrag().catch((error) => report(error, "拖动窗口"))
  }

  function handleDoubleClick(event: MouseEvent<HTMLDivElement>) {
    if (!runtimeAvailable || isInteractiveTarget(event.target)) {
      return
    }
    void toggleMaximize()
      .then((result) => setMaximized(result.maximized))
      .catch((error) => report(error, "最大化窗口"))
  }

  return (
    <div
      className="cb-windowbar"
      onPointerDown={handlePointerDown}
      onDoubleClick={handleDoubleClick}
    >
      <div className="cb-windowbar-brand">
        <span className="cb-brand-mark" aria-hidden="true">
          <img src="/icons/xbase.png" alt="" />
        </span>
        <span className="cb-brand-name">XBase Launcher</span>
      </div>
      <div className="cb-windowbar-spacer" aria-hidden="true" />
      <div className="cb-windowbar-status" title="Kasumi Runtime">
        <span
          className="cb-host-dot"
          data-online={runtimeAvailable ? "true" : "false"}
          aria-hidden="true"
        />
        <span className="cb-windowbar-status-label">
          {runtimeAvailable ? "宿主已连接" : "浏览器预览"}
        </span>
        <span className="cb-windowbar-status-runtime">Kasumi Runtime</span>
      </div>
      <div className="cb-windowbar-actions">
        <PaletteMenu />
        <UpdateMenu appVersion={appVersion} onError={onError} />
        <button
          type="button"
          className="cb-window-button"
          onClick={() => void minimizeWindow().catch((error) => report(error, "最小化窗口"))}
          disabled={!runtimeAvailable}
          title="最小化"
          aria-label="最小化窗口"
        >
          <Minus size={15} strokeWidth={1.7} aria-hidden="true" />
        </button>
        <button
          type="button"
          className="cb-window-button"
          onClick={() =>
            void toggleMaximize()
              .then((result) => setMaximized(result.maximized))
              .catch((error) => report(error, "切换窗口"))
          }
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
          className="cb-window-button cb-window-button-close"
          onClick={() => void closeWindow().catch((error) => report(error, "关闭窗口"))}
          disabled={!runtimeAvailable}
          title="关闭"
          aria-label="关闭窗口"
        >
          <X size={16} strokeWidth={1.7} aria-hidden="true" />
        </button>
      </div>
    </div>
  )
}
