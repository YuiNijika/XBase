import { Palette } from "lucide-react"
import { useEffect, useRef, useState, type PointerEvent } from "react"

import { AppearanceControls } from "@/components/app/appearance-controls"
import { useAppearance } from "@/lib/use-appearance"

export function PaletteMenu() {
  const { palette } = useAppearance()
  const [open, setOpen] = useState(false)
  const rootRef = useRef<HTMLDivElement | null>(null)

  useEffect(() => {
    if (!open) {
      return
    }
    function handlePointerDown(event: globalThis.PointerEvent) {
      if (!rootRef.current?.contains(event.target as Node)) {
        setOpen(false)
      }
    }
    function handleKeyDown(event: KeyboardEvent) {
      if (event.key === "Escape") {
        setOpen(false)
      }
    }
    document.addEventListener("pointerdown", handlePointerDown)
    document.addEventListener("keydown", handleKeyDown)
    return () => {
      document.removeEventListener("pointerdown", handlePointerDown)
      document.removeEventListener("keydown", handleKeyDown)
    }
  }, [open])

  function stopDrag(event: PointerEvent<HTMLDivElement>) {
    event.stopPropagation()
  }

  return (
    <div className="cb-palette-menu" ref={rootRef}>
      <button
        type="button"
        className="cb-palette-trigger"
        aria-label="调色板"
        aria-expanded={open}
        aria-haspopup="dialog"
        title="调色板"
        onClick={() => setOpen((current) => !current)}
      >
        <Palette size={14} strokeWidth={1.9} aria-hidden="true" />
        <span className="cb-palette-swatches" aria-hidden="true">
          <i style={{ background: palette.accent }} />
          <i style={{ background: palette.accentAlt }} />
          <i style={{ background: palette.highlight }} />
        </span>
      </button>

      {open ? (
        <div
          className="cb-palette-pop"
          role="dialog"
          aria-label="调色板"
          onPointerDown={stopDrag}
        >
          <header>
            <strong>调色板</strong>
            <span>实时应用到整个启动器</span>
          </header>
          <AppearanceControls compact />
        </div>
      ) : null}
    </div>
  )
}
