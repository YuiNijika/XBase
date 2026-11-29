import {
  Check,
  ChevronDown,
  Minus,
  Monitor,
  Moon,
  Palette as PaletteIcon,
  Sun,
  X,
} from "lucide-react"
import {
  useEffect,
  useRef,
  useState,
  type MouseEvent,
  type PointerEvent,
} from "react"

import { UpdateMenu } from "@/components/app/update-menu"
import {
  applyAppearance,
  paletteOption,
  PALETTE_OPTIONS,
  readStoredThemeMode,
  readStoredPalette,
  systemThemeMode,
  type PaletteId,
  type ResolvedThemeMode,
  type ThemeMode,
} from "@/lib/palette"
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
  appVersion: string
  runtimeAvailable: boolean
  onError: (message: string) => void
}

const THEME_MODES: Array<{
  id: ThemeMode
  label: string
  icon: typeof Monitor
}> = [
  { id: "system", label: "跟随系统", icon: Monitor },
  { id: "light", label: "浅色", icon: Sun },
  { id: "dark", label: "深色", icon: Moon },
]

function isInteractiveTarget(target: EventTarget | null): boolean {
  return (
    target instanceof Element &&
    Boolean(target.closest("button, a, input, select, textarea"))
  )
}

export function TitleBar({
  game,
  appVersion,
  runtimeAvailable,
  onError,
}: TitleBarProps) {
  const [maximized, setMaximized] = useState(false)
  const [paletteId, setPaletteId] = useState<PaletteId>(readStoredPalette)
  const [themeMode, setThemeMode] = useState<ThemeMode>(readStoredThemeMode)
  const [systemMode, setSystemMode] =
    useState<ResolvedThemeMode>(systemThemeMode)
  const [paletteOpen, setPaletteOpen] = useState(false)
  const paletteMenuRef = useRef<HTMLDivElement | null>(null)
  const paletteTriggerRef = useRef<HTMLButtonElement | null>(null)
  const title = game?.name.trim() || "GTA6"
  const activePalette = paletteOption(paletteId)
  const resolvedMode: ResolvedThemeMode =
    themeMode === "system" ? systemMode : themeMode
  const activeMode =
    THEME_MODES.find((mode) => mode.id === themeMode) ?? THEME_MODES[0]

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

  useEffect(() => {
    const media = window.matchMedia("(prefers-color-scheme: light)")
    function handleChange() {
      setSystemMode(media.matches ? "light" : "dark")
    }
    media.addEventListener("change", handleChange)
    return () => media.removeEventListener("change", handleChange)
  }, [])

  useEffect(() => {
    applyAppearance(paletteId, themeMode, resolvedMode)
  }, [paletteId, resolvedMode, themeMode])

  useEffect(() => {
    if (!paletteOpen) {
      return
    }
    function handlePointerDown(event: globalThis.PointerEvent) {
      if (
        event.target instanceof Node &&
        !paletteMenuRef.current?.contains(event.target)
      ) {
        setPaletteOpen(false)
      }
    }
    function handleKeyDown(event: globalThis.KeyboardEvent) {
      if (event.key === "Escape") {
        setPaletteOpen(false)
        window.requestAnimationFrame(() => paletteTriggerRef.current?.focus())
      }
    }
    document.addEventListener("pointerdown", handlePointerDown)
    document.addEventListener("keydown", handleKeyDown)
    return () => {
      document.removeEventListener("pointerdown", handlePointerDown)
      document.removeEventListener("keydown", handleKeyDown)
    }
  }, [paletteOpen])

  function closePalette(restoreFocus = false) {
    setPaletteOpen(false)
    if (restoreFocus) {
      window.requestAnimationFrame(() => paletteTriggerRef.current?.focus())
    }
  }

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
        <UpdateMenu appVersion={appVersion} onError={onError} />
        <div className="palette-menu" ref={paletteMenuRef}>
          <button
            ref={paletteTriggerRef}
            type="button"
            className="palette-trigger"
            aria-expanded={paletteOpen}
            aria-controls="xbase-palette-picker"
            aria-label={`界面外观：${activePalette.label}，${activeMode.label}`}
            title="切换界面外观"
            onClick={() => setPaletteOpen((open) => !open)}
          >
            <PaletteIcon size={15} strokeWidth={1.8} aria-hidden="true" />
            <span className="palette-trigger-label">{activePalette.label}</span>
            <ChevronDown
              className="palette-trigger-chevron"
              size={14}
              strokeWidth={1.8}
              aria-hidden="true"
            />
          </button>
          {paletteOpen ? (
            <div
              id="xbase-palette-picker"
              className="palette-popover"
              role="group"
              aria-label="界面外观"
            >
              <div className="palette-popover-head">
                <strong>界面外观</strong>
                <span>MusicStorm 色板</span>
              </div>
              <div
                className="theme-mode-switch"
                role="group"
                aria-label="日间模式"
              >
                {THEME_MODES.map((mode) => {
                  const Icon = mode.icon
                  const active = mode.id === themeMode
                  return (
                    <button
                      key={mode.id}
                      type="button"
                      className="theme-mode-button"
                      data-active={active ? "true" : "false"}
                      aria-pressed={active}
                      onClick={() => setThemeMode(mode.id)}
                    >
                      <Icon size={13} strokeWidth={1.9} aria-hidden="true" />
                      <span>{mode.label}</span>
                    </button>
                  )
                })}
              </div>
              <p className="palette-section-label">强调色</p>
              <div className="palette-options">
                {PALETTE_OPTIONS.map((option) => {
                  const active = option.id === paletteId
                  return (
                    <button
                      key={option.id}
                      type="button"
                      className="palette-option"
                      data-active={active ? "true" : "false"}
                      aria-pressed={active}
                      onClick={() => {
                        setPaletteId(option.id)
                        closePalette(true)
                      }}
                    >
                      <span className="palette-swatches" aria-hidden="true">
                        {option.swatches.map((color) => (
                          <span
                            key={color}
                            style={{ backgroundColor: color }}
                          />
                        ))}
                      </span>
                      <span className="palette-option-copy">
                        <strong>{option.label}</strong>
                        <small>{option.description}</small>
                      </span>
                      {active ? (
                        <Check
                          className="palette-check"
                          size={15}
                          strokeWidth={2.2}
                          aria-hidden="true"
                        />
                      ) : null}
                    </button>
                  )
                })}
              </div>
            </div>
          ) : null}
        </div>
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
