export type ThemeMode = "system" | "light" | "dark"
export type ResolvedThemeMode = "light" | "dark"

export type ThemePalette = {
  accent: string
  accentAlt: string
  highlight: string
  base: string
}

export type PaletteColorKey = keyof ThemePalette

export type PaletteField = {
  key: PaletteColorKey
  label: string
  hint: string
}

export const DEFAULT_PALETTE: ThemePalette = {
  accent: "#ff4f96",
  accentAlt: "#ff8a5c",
  highlight: "#ffd166",
  base: "#080b16",
}

export const PALETTE_FIELDS: PaletteField[] = [
  { key: "accent", label: "主色", hint: "按钮与选中状态" },
  { key: "accentAlt", label: "辅色", hint: "渐变与强调" },
  { key: "highlight", label: "高亮", hint: "标题与光晕" },
  { key: "base", label: "底色", hint: "深浅模式背景基色" },
]

const PALETTE_STORAGE_KEY = "xbase.palette.v2"
const MODE_STORAGE_KEY = "xbase.theme-mode.v2"
const DEFAULT_MODE: ThemeMode = "dark"
const HEX_COLOR = /^#[0-9a-f]{6}$/i

function isHexColor(value: unknown): value is string {
  return typeof value === "string" && HEX_COLOR.test(value)
}

function normalizeColor(value: unknown, fallback: string): string {
  return isHexColor(value) ? value.toLowerCase() : fallback
}

export function normalizePalette(value: unknown): ThemePalette {
  const source =
    value && typeof value === "object" && !Array.isArray(value)
      ? (value as Record<string, unknown>)
      : null
  return {
    accent: normalizeColor(source?.accent, DEFAULT_PALETTE.accent),
    accentAlt: normalizeColor(
      source?.accentAlt,
      DEFAULT_PALETTE.accentAlt,
    ),
    highlight: normalizeColor(
      source?.highlight,
      DEFAULT_PALETTE.highlight,
    ),
    base: normalizeColor(source?.base, DEFAULT_PALETTE.base),
  }
}

export function readStoredPalette(): ThemePalette {
  try {
    const stored = window.localStorage.getItem(PALETTE_STORAGE_KEY)
    if (!stored) {
      return { ...DEFAULT_PALETTE }
    }
    return normalizePalette(JSON.parse(stored) as unknown)
  } catch {
    return { ...DEFAULT_PALETTE }
  }
}

export function isThemeMode(value: unknown): value is ThemeMode {
  return value === "system" || value === "light" || value === "dark"
}

export function readStoredThemeMode(): ThemeMode {
  try {
    const stored = window.localStorage.getItem(MODE_STORAGE_KEY)
    return isThemeMode(stored) ? stored : DEFAULT_MODE
  } catch {
    return DEFAULT_MODE
  }
}

export function systemThemeMode(): ResolvedThemeMode {
  if (typeof window === "undefined") {
    return "dark"
  }
  return window.matchMedia("(prefers-color-scheme: light)").matches
    ? "light"
    : "dark"
}

export function resolveThemeMode(mode: ThemeMode): ResolvedThemeMode {
  return mode === "system" ? systemThemeMode() : mode
}

function channelToLinear(channel: number): number {
  const value = channel / 255
  return value <= 0.04045
    ? value / 12.92
    : ((value + 0.055) / 1.055) ** 2.4
}

function relativeLuminance(hex: string): number {
  const value = hex.replace("#", "")
  const red = Number.parseInt(value.slice(0, 2), 16)
  const green = Number.parseInt(value.slice(2, 4), 16)
  const blue = Number.parseInt(value.slice(4, 6), 16)
  return (
    channelToLinear(red) * 0.2126 +
    channelToLinear(green) * 0.7152 +
    channelToLinear(blue) * 0.0722
  )
}

function contrastRatio(first: number, second: number): number {
  const lighter = Math.max(first, second)
  const darker = Math.min(first, second)
  return (lighter + 0.05) / (darker + 0.05)
}

function contrastInk(hex: string): string {
  const luminance = relativeLuminance(hex)
  const darkInk = "#1a0d16"
  const lightInk = "#fff8fb"
  return contrastRatio(luminance, relativeLuminance(darkInk)) >=
    contrastRatio(luminance, relativeLuminance(lightInk))
    ? darkInk
    : lightInk
}

function mixHex(from: string, to: string, amount: number): string {
  const read = (hex: string) => {
    const value = hex.replace("#", "")
    return [
      Number.parseInt(value.slice(0, 2), 16),
      Number.parseInt(value.slice(2, 4), 16),
      Number.parseInt(value.slice(4, 6), 16),
    ]
  }
  const source = read(from)
  const target = read(to)
  const mixed = source.map((channel, index) =>
    Math.round(channel + (target[index] - channel) * amount),
  )
  return `#${mixed
    .map((channel) => channel.toString(16).padStart(2, "0"))
    .join("")}`
}

export function applyAppearance(
  palette: ThemePalette,
  mode: ThemeMode,
  resolvedMode: ResolvedThemeMode,
  persist = true,
): void {
  if (typeof document === "undefined") {
    return
  }
  const root = document.documentElement
  root.dataset.mode = resolvedMode
  root.style.colorScheme = resolvedMode
  root.style.setProperty("--accent", palette.accent)
  root.style.setProperty("--accent-alt", palette.accentAlt)
  root.style.setProperty("--accent-highlight", palette.highlight)
  root.style.setProperty("--accent-base", palette.base)
  root.style.setProperty("--dark-text", contrastInk(palette.base))
  root.style.setProperty("--on-accent", contrastInk(palette.accent))
  const themeColor =
    resolvedMode === "light"
      ? mixHex(palette.base, "#ffffff", 0.94)
      : palette.base
  document
    .querySelector<HTMLMetaElement>('meta[name="theme-color"]')
    ?.setAttribute("content", themeColor)
  if (!persist) {
    return
  }
  try {
    window.localStorage.setItem(
      PALETTE_STORAGE_KEY,
      JSON.stringify(palette),
    )
    window.localStorage.setItem(MODE_STORAGE_KEY, mode)
  } catch {
    // Appearance still applies when storage is unavailable.
  }
}

export function initializeAppearance(): void {
  const mode = readStoredThemeMode()
  applyAppearance(readStoredPalette(), mode, resolveThemeMode(mode), false)
}
