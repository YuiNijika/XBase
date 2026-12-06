import { KSM, type KSMJsonValue } from "kasumi-bridge"

import {
  DEFAULT_LAUNCH_CONFIG,
  normalizeFrameGen,
  normalizeLaunchConfig,
  normalizeSeriesS,
} from "@/lib/launch-config"
import {
  inferGameType,
  isGameType,
  type GameType,
} from "@/lib/game-types"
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
  name: "GTA VI",
  version: "VIctory",
  type: "gtavi_pc_for_xbox",
  gamePath: DEFAULT_LAUNCH_CONFIG.gamePath,
  workingDirectory: DEFAULT_LAUNCH_CONFIG.workingDirectory,
  arguments: "",
  coverImage: null,
  createdAt: 0,
  updatedAt: 0,
  sortOrder: 0,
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
    version: 4,
    activeGameId: "",
    games: [],
  }
}

function text(value: unknown, fallback = ""): string {
  return typeof value === "string" ? value : fallback
}

function finiteNumber(value: unknown, fallback: number): number {
  return typeof value === "number" && Number.isFinite(value) ? value : fallback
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
    value.victorySource === "builtin" ||
    value.victorySource === "darner" ||
    value.victorySource === "foxhound" ||
    value.victorySource === "mandy" ||
    value.victorySource === "larp" ||
    value.victorySource === "custom"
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

function normalizeGameType(
  value: unknown,
  gamePath: string,
  gta6: Gta6RuntimeConfig | null,
): GameType {
  if (value === "gta6") {
    return "gtavi_pc_for_xbox"
  }
  if (isGameType(value)) {
    return value
  }
  if (gta6) {
    return "gtavi_pc_for_xbox"
  }
  return inferGameType(gamePath)
}

function normalizeGameProfile(value: unknown): GameProfile {
  const source =
    value && typeof value === "object"
      ? (value as Record<string, unknown>)
      : {}
  const legacy = Boolean(source.victoryPath || source.cacheDir || source.dataDir)
  const hasGta6 = Boolean(source.gta6)
  const runtimeSource =
    source.gta6 && typeof source.gta6 === "object"
      ? (source.gta6 as Record<string, unknown>)
      : source
  const gamePath = text(source.gamePath)
  const runtime = normalizeGta6Runtime(
    legacy ? runtimeSource : { ...DEFAULT_GTA6_RUNTIME, ...runtimeSource },
  )
  const type = normalizeGameType(
    source.type ?? source.kind,
    gamePath,
    hasGta6 || legacy ? runtime : null,
  )
  const gta6 = type === "gtavi_pc_for_xbox" ? runtime : null
  const now = Date.now()
  return {
    id: text(
      source.id,
      type === "gtavi_pc_for_xbox" ? "gta6" : `game-${now.toString(36)}`,
    ),
    name:
      text(
        source.name,
        type === "gtavi_pc_for_xbox" ? "GTA6" : "未命名游戏",
      ).trim() ||
      (type === "gtavi_pc_for_xbox" ? "GTA6" : "未命名游戏"),
    version: text(
      source.version,
      type === "gtavi_pc_for_xbox" ? "VIctory" : "",
    ),
    type,
    gamePath,
    workingDirectory:
      text(source.workingDirectory) || defaultWorkingDirectory(gamePath),
    arguments: text(source.arguments),
    coverImage:
      typeof source.coverImage === "string" && source.coverImage.trim()
        ? source.coverImage
        : null,
    createdAt: finiteNumber(source.createdAt, now),
    updatedAt: finiteNumber(source.updatedAt, now),
    sortOrder: finiteNumber(source.sortOrder, 0),
    gta6,
  }
}

export function normalizeGameLibrary(value: unknown): GameLibrary {
  if (!value || typeof value !== "object") {
    return defaultGameLibrary()
  }
  const source = value as Record<string, unknown>
  const rawGames = Array.isArray(source.games) ? source.games : []
  const seen = new Set<string>()
  const games = rawGames
    .map(normalizeGameProfile)
    .filter((game) => {
      if (seen.has(game.id)) {
        return false
      }
      seen.add(game.id)
      return true
    })
    .sort((left, right) => left.sortOrder - right.sortOrder)
  const requested = text(source.activeGameId)
  const activeGameId = games.some((game) => game.id === requested)
    ? requested
    : (games[0]?.id ?? "")
  return {
    version: 4,
    activeGameId,
    games,
  }
}

export function defaultWorkingDirectory(gamePath: string): string {
  return parentDirectory(gamePath)
}

export function createGameId(): string {
  return `game-${Date.now().toString(36)}-${Math.random()
    .toString(36)
    .slice(2, 7)}`
}

export function createCustomGame(
  input: Pick<
    GameProfile,
    "name" | "version" | "gamePath" | "workingDirectory"
  > &
    Partial<Pick<GameProfile, "arguments" | "coverImage">> & {
      type?: GameType
    },
): GameProfile {
  const now = Date.now()
  const type =
    input.type ??
    inferGameType(input.gamePath)
  return {
    id: createGameId(),
    name: input.name.trim() || "未命名游戏",
    version: input.version.trim(),
    type,
    gamePath: input.gamePath.trim(),
    workingDirectory:
      input.workingDirectory.trim() || defaultWorkingDirectory(input.gamePath),
    arguments: input.arguments?.trim() ?? "",
    coverImage: input.coverImage?.trim() || null,
    createdAt: now,
    updatedAt: now,
    sortOrder: now,
    gta6:
      type === "gtavi_pc_for_xbox"
        ? { ...DEFAULT_GTA6_RUNTIME }
        : null,
  }
}

export function updateGame(
  library: GameLibrary,
  id: string,
  patch: Partial<GameProfile>,
): GameLibrary {
  return {
    ...library,
    games: library.games.map((game) =>
      game.id === id
        ? { ...game, ...patch, id: game.id, updatedAt: Date.now() }
        : game,
    ),
  }
}

export function addGame(
  library: GameLibrary,
  game: GameProfile,
): GameLibrary {
  return {
    ...library,
    activeGameId: game.id,
    games: [...library.games, game],
  }
}

export function removeGame(
  library: GameLibrary,
  id: string,
): GameLibrary {
  const games = library.games.filter((game) => game.id !== id)
  if (games.length === 0) {
    return {
      version: 4,
      activeGameId: "",
      games: [],
    }
  }
  return {
    ...library,
    activeGameId:
      library.activeGameId === id ? games[0].id : library.activeGameId,
    games,
  }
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
      return normalizeGameLibrary({
        version: 4,
        activeGameId: "gta6",
        games: [
          {
            ...cloneGame(DEFAULT_GTA6_GAME),
            type: "gtavi_pc_for_xbox",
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
      })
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
