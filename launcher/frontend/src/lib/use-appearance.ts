import { useSyncExternalStore } from "react"

import {
  applyAppearance,
  DEFAULT_PALETTE,
  readStoredPalette,
  readStoredThemeMode,
  resolveThemeMode,
  type ResolvedThemeMode,
  type ThemeMode,
  type ThemePalette,
} from "@/lib/palette"

type AppearanceState = {
  palette: ThemePalette
  mode: ThemeMode
}

let state: AppearanceState = {
  palette: readStoredPalette(),
  mode: readStoredThemeMode(),
}
let revision = 0
const listeners = new Set<() => void>()
let mediaBound = false

function emit(): void {
  revision += 1
  for (const listener of listeners) {
    listener()
  }
}

function apply(): void {
  applyAppearance(
    state.palette,
    state.mode,
    resolveThemeMode(state.mode),
  )
}

function bindMedia(): void {
  if (mediaBound || typeof window === "undefined") {
    return
  }
  mediaBound = true
  window
    .matchMedia("(prefers-color-scheme: light)")
    .addEventListener("change", () => {
      if (state.mode !== "system") {
        return
      }
      apply()
      emit()
    })
}

function subscribe(listener: () => void): () => void {
  bindMedia()
  listeners.add(listener)
  return () => listeners.delete(listener)
}

function getSnapshot(): number {
  return revision
}

export type AppearanceController = {
  palette: ThemePalette
  themeMode: ThemeMode
  resolvedMode: ResolvedThemeMode
  setPalette: (palette: ThemePalette) => void
  setThemeMode: (mode: ThemeMode) => void
  resetPalette: () => void
}

export function useAppearance(): AppearanceController {
  useSyncExternalStore(subscribe, getSnapshot, getSnapshot)
  bindMedia()

  return {
    palette: state.palette,
    themeMode: state.mode,
    resolvedMode: resolveThemeMode(state.mode),
    setPalette(next) {
      state = { ...state, palette: next }
      apply()
      emit()
    },
    setThemeMode(next) {
      state = { ...state, mode: next }
      apply()
      emit()
    },
    resetPalette() {
      state = { ...state, palette: { ...DEFAULT_PALETTE } }
      apply()
      emit()
    },
  }
}
