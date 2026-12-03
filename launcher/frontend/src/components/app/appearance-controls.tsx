import { Monitor, Moon, RotateCcw, Sun } from "lucide-react"

import { PALETTE_FIELDS, type ThemeMode } from "@/lib/palette"
import { useAppearance } from "@/lib/use-appearance"

const THEME_MODES: Array<{
  id: ThemeMode
  label: string
  icon: typeof Monitor
}> = [
  { id: "system", label: "跟随系统", icon: Monitor },
  { id: "light", label: "浅色", icon: Sun },
  { id: "dark", label: "深色", icon: Moon },
]

type AppearanceControlsProps = {
  compact?: boolean
}

export function AppearanceControls({ compact = false }: AppearanceControlsProps) {
  const { palette, themeMode, setPalette, setThemeMode, resetPalette } =
    useAppearance()

  return (
    <div className="cb-appearance" data-compact={compact ? "true" : "false"}>
      <div className="cb-appearance-head">
        <span>主题</span>
      </div>
      <div className="cb-theme-switch" role="group" aria-label="日间模式">
        {THEME_MODES.map((mode) => {
          const Icon = mode.icon
          const active = mode.id === themeMode
          return (
            <button
              key={mode.id}
              type="button"
              className="cb-theme-button"
              data-active={active ? "true" : "false"}
              aria-pressed={active}
              onClick={() => setThemeMode(mode.id)}
            >
              <Icon size={14} strokeWidth={1.9} aria-hidden="true" />
              {mode.label}
            </button>
          )
        })}
      </div>

      <div className="cb-appearance-head">
        <span>调色板</span>
        <button type="button" className="cb-text-button" onClick={resetPalette}>
          <RotateCcw size={12} strokeWidth={1.9} aria-hidden="true" />
          恢复默认
        </button>
      </div>

      <div className="cb-palette-grid">
        {PALETTE_FIELDS.map((field) => {
          const value = palette[field.key]
          return (
            <label className="cb-palette-field" key={field.key}>
              <input
                type="color"
                value={value}
                aria-label={`${field.label}颜色`}
                onChange={(event) => {
                  const next = event.currentTarget.value
                  setPalette({ ...palette, [field.key]: next })
                }}
              />
              <span>
                <strong>{field.label}</strong>
                <small>{field.hint}</small>
              </span>
              <code>{value.toUpperCase()}</code>
            </label>
          )
        })}
      </div>
    </div>
  )
}
