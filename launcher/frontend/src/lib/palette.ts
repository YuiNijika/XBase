export type PaletteId = "miami" | "sunset" | "ocean" | "nord" | "forest"
export type ThemeMode = "system" | "light" | "dark"
export type ResolvedThemeMode = "light" | "dark"

export interface PaletteOption {
  id: PaletteId
  label: string
  description: string
  swatches: [string, string, string, string]
  themeColor: Record<ResolvedThemeMode, string>
}

export const PALETTE_OPTIONS: PaletteOption[] = [
  {
    id: "miami",
    label: "迈阿密",
    description: "霓虹粉、珊瑚橙与海盐青",
    swatches: ["#ff4f96", "#ff8a5c", "#ffd166", "#61e6d2"],
    themeColor: { light: "#f7f1f5", dark: "#080b16" },
  },
  {
    id: "sunset",
    label: "日落",
    description: "暖橙余晖与低饱和海蓝",
    swatches: ["#f0a07b", "#67bcc8", "#f3c565", "#b59cff"],
    themeColor: { light: "#f7f0e9", dark: "#171218" },
  },
  {
    id: "ocean",
    label: "海风",
    description: "晴空蓝、浪花青与沙滩金",
    swatches: ["#4fd8e8", "#78b7ff", "#ffd27a", "#ff8da1"],
    themeColor: { light: "#edf7fa", dark: "#07141c" },
  },
  {
    id: "nord",
    label: "北境",
    description: "冷静蓝灰与轻盈晨雾",
    swatches: ["#88c0d0", "#8fbcbb", "#d08770", "#b48ead"],
    themeColor: { light: "#eef2f6", dark: "#202631" },
  },
  {
    id: "forest",
    label: "森林",
    description: "苔绿、湖水与暖金",
    swatches: ["#9cc78a", "#73c4c7", "#d5a04d", "#f09a91"],
    themeColor: { light: "#f0f5ec", dark: "#101912" },
  },
]

const PALETTE_STORAGE_KEY = "xbase.palette"
const MODE_STORAGE_KEY = "xbase.theme-mode"
const DEFAULT_PALETTE: PaletteId = "miami"
const DEFAULT_MODE: ThemeMode = "system"

export function isPaletteId(value: unknown): value is PaletteId {
  return PALETTE_OPTIONS.some((option) => option.id === value)
}

export function paletteOption(id: PaletteId): PaletteOption {
  return (
    PALETTE_OPTIONS.find((option) => option.id === id) ?? PALETTE_OPTIONS[0]
  )
}

export function readStoredPalette(): PaletteId {
  try {
    const stored = window.localStorage.getItem(PALETTE_STORAGE_KEY)
    return isPaletteId(stored) ? stored : DEFAULT_PALETTE
  } catch {
    return DEFAULT_PALETTE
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

export function applyAppearance(
  id: PaletteId,
  mode: ThemeMode,
  resolvedMode: ResolvedThemeMode,
  persist = true,
): void {
  if (typeof document === "undefined") {
    return
  }
  const root = document.documentElement
  root.dataset.palette = id
  root.dataset.mode = resolvedMode
  root.style.colorScheme = resolvedMode
  const option = paletteOption(id)
  document
    .querySelector<HTMLMetaElement>('meta[name="theme-color"]')
    ?.setAttribute("content", option.themeColor[resolvedMode])
  if (!persist) {
    return
  }
  try {
    window.localStorage.setItem(PALETTE_STORAGE_KEY, id)
    window.localStorage.setItem(MODE_STORAGE_KEY, mode)
  } catch {
    // Appearance still applies when storage is unavailable.
  }
}

export function initializeAppearance(): void {
  const mode = readStoredThemeMode()
  applyAppearance(
    readStoredPalette(),
    mode,
    resolveThemeMode(mode),
    false,
  )
}
