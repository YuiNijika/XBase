import { KSM, type KSMJsonValue } from "kasumi-bridge"

import {
  DEFAULT_LAUNCH_CONFIG,
  normalizeFrameGen,
  normalizeLaunchConfig,
  normalizeSeriesS,
} from "@/lib/launch-config"
import { parentDirectory } from "@/lib/path-utils"
import { initializeKasumiBridge } from "@/lib/runtime"
import type {
  DlssMode,
  GameLibrary,
  GameProfile,
  Gta6RuntimeConfig,
  LaunchProfile,
  VictorySource,
} from "@/lib/types"

const STORE_KEY = "xbase-launcher-game-v2"
const LEGACY_STORE_KEY = "g2m-next-game-library-v2"
const LOCAL_KEY = "xbase-launcher-game-v2"
const LEGACY_LOCAL_KEY = "g2m-next-game-library-v2"

const PROFILE_OPTIONS: LaunchProfile[] = ["fsr", "dlss"]
const DLSS_OPTIONS: DlssMode[] = [
  "off",
  "dlaa",
  "quality",
  "balanced",
  "performance",
]

export const DEFAULT_GTA6_RUNTIME: Gta6RuntimeConfig = {
  victorySource: DEFAULT_LAUNCH_CONFIG.victorySource,
  victoryPath: DEFAULT_LAUNCH_CONFIG.victoryPath,
  dataDirectory: DEFAULT_LAUNCH_CONFIG.dataDirectory,
  cacheDirectory: DEFAULT_LAUNCH_CONFIG.cacheDirectory,
  profile: DEFAULT_LAUNCH_CONFIG.profile,
  dlssMode: DEFAULT_LAUNCH_CONFIG.dlssMode,
  frameGen: DEFAULT_LAUNCH_CONFIG.frameGen,
  seriesS: DEFAULT_LAUNCH_CONFIG.seriesS,
}

export const DEFAULT_GTA6_GAME: GameProfile = {
  id: "gta6",
  name: "GTA6",
  version: "VIctory",
  gamePath: DEFAULT_LAUNCH_CONFIG.gamePath,
  workingDirectory: DEFAULT_LAUNCH_CONFIG.workingDirectory,
  gta6: { ...DEFAULT_GTA6_RUNTIME },
}

function cloneGame(game: GameProfile): GameProfile {
  return {
    ...game,
    gta6: game.gta6 ? { ...game.gta6 } : null,
  }
}

export function defaultGameLibrary(): GameLibrary {
  return {
    version: 2,
    games: [cloneGame(DEFAULT_GTA6_GAME)],
  }
}

function text(value: unknown, fallback = ""): string {
  return typeof value === "string" ? value : fallback
}

function isLaunchProfile(value: unknown): value is LaunchProfile {
  return PROFILE_OPTIONS.includes(value as LaunchProfile)
}

function isDlssMode(value: unknown): value is DlssMode {
  return DLSS_OPTIONS.includes(value as DlssMode)
}

function normalizeDlssMode(
  value: unknown,
  profile: LaunchProfile,
): DlssMode {
  const mode = isDlssMode(value)
    ? value
    : DEFAULT_GTA6_RUNTIME.dlssMode
  if (profile === "fsr" && (mode === "off" || mode === "dlaa")) {
    return "balanced"
  }
  return mode
}

function normalizeGta6Runtime(
  value: Record<string, unknown>,
): Gta6RuntimeConfig {
  const selectedProfile = isLaunchProfile(value.profile)
    ? value.profile
    : DEFAULT_GTA6_RUNTIME.profile
  const victoryPath = text(
    value.victoryPath,
    DEFAULT_GTA6_RUNTIME.victoryPath,
  )
  const victorySource: VictorySource =
    value.victorySource === "builtin" || value.victorySource === "custom"
      ? value.victorySource
      : DEFAULT_GTA6_RUNTIME.victorySource
  return {
    victorySource,
    victoryPath,
    dataDirectory: text(value.dataDirectory),
    cacheDirectory: text(value.cacheDirectory, text(value.cacheDir)),
    profile: selectedProfile,
    dlssMode: normalizeDlssMode(value.dlssMode, selectedProfile),
    frameGen: normalizeFrameGen(value.frameGen, selectedProfile),
    seriesS: normalizeSeriesS(value.seriesS),
  }
}

function normalizeGameProfile(value: unknown): GameProfile {
  const source =
    value && typeof value === "object"
      ? (value as Record<string, unknown>)
      : {}
  const legacy = Boolean(source.victoryPath || source.cacheDir || source.dataDir)
  const runtimeSource =
    source.gta6 && typeof source.gta6 === "object"
      ? (source.gta6 as Record<string, unknown>)
      : source
  const gamePath = text(source.gamePath)
  const runtime = normalizeGta6Runtime(
    legacy ? runtimeSource : { ...DEFAULT_GTA6_RUNTIME, ...runtimeSource },
  )
  return {
    id: text(source.id, "gta6"),
    name: text(source.name, "GTA6").trim() || "GTA6",
    version: text(source.version, "VIctory"),
    gamePath,
    workingDirectory:
      defaultWorkingDirectory(gamePath) || text(source.workingDirectory),
    gta6: runtime,
  }
}

export function normalizeGameLibrary(value: unknown): GameLibrary {
  if (!value || typeof value !== "object") {
    return defaultGameLibrary()
  }
  const source = value as Record<string, unknown>
  const rawGames = Array.isArray(source.games) ? source.games : []
  const game = rawGames
    .map(normalizeGameProfile)
    .find((candidate) => candidate.gta6)
  return {
    version: 2,
    games: [game ?? cloneGame(DEFAULT_GTA6_GAME)],
  }
}

export function defaultWorkingDirectory(gamePath: string): string {
  return parentDirectory(gamePath)
}

function readLocal(): GameLibrary {
  try {
    const raw =
      window.localStorage.getItem(LOCAL_KEY) ??
      window.localStorage.getItem(LEGACY_LOCAL_KEY)
    if (raw) {
      return normalizeGameLibrary(JSON.parse(raw))
    }
    const legacyConfig = window.localStorage.getItem(
      "g2m-next-launch-preview-v1",
    )
    if (legacyConfig) {
      const config = normalizeLaunchConfig(JSON.parse(legacyConfig))
      return {
        version: 2,
        games: [
          {
            ...cloneGame(DEFAULT_GTA6_GAME),
            gamePath: config.gamePath,
            workingDirectory: config.workingDirectory,
            gta6: {
              victorySource: config.victorySource,
              victoryPath: config.victoryPath,
              dataDirectory: config.dataDirectory,
              cacheDirectory: config.cacheDirectory,
              profile: config.profile,
              dlssMode: config.dlssMode,
              frameGen: config.frameGen,
              seriesS: config.seriesS,
            },
          },
        ],
      }
    }
  } catch {
    // Fall through to defaults.
  }
  return defaultGameLibrary()
}

function writeLocal(value: GameLibrary): void {
  try {
    window.localStorage.setItem(LOCAL_KEY, JSON.stringify(value))
  } catch {
    // Preview mode still works when localStorage is unavailable.
  }
}

export async function loadGameLibrary(): Promise<GameLibrary> {
  if (!initializeKasumiBridge()) {
    return readLocal()
  }
  for (const key of [STORE_KEY, LEGACY_STORE_KEY]) {
    try {
      const result = await KSM.store.get({ key })
      if (result.found) {
        return normalizeGameLibrary(result.value)
      }
    } catch {
      // Try the next storage source.
    }
  }
  return readLocal()
}

export async function saveGameLibrary(
  value: GameLibrary,
): Promise<GameLibrary> {
  const normalized = normalizeGameLibrary(value)
  writeLocal(normalized)
  if (initializeKasumiBridge()) {
    await KSM.store.set({
      key: STORE_KEY,
      value: normalized as unknown as KSMJsonValue,
    })
  }
  return normalized
}
