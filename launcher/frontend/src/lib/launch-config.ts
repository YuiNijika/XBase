import { KSM, type KSMJsonValue } from "kasumi-bridge"

import type {
  DlssMode,
  Gta6LaunchConfig,
  LaunchProfile,
  VictorySource,
} from "@/lib/types"
import { parentDirectory } from "@/lib/path-utils"
import { initializeKasumiBridge } from "@/lib/runtime"

const STORE_KEY = "xbase-launcher-config-v1"
const LEGACY_STORE_KEY = "g2m-next-launch-config-v1"
const LOCAL_KEY = "xbase-launcher-config-v1"
const LEGACY_LOCAL_KEY = "g2m-next-launch-preview-v1"

const PROFILE_OPTIONS: LaunchProfile[] = ["fsr", "dlss"]
const DLSS_OPTIONS: DlssMode[] = [
  "off",
  "dlaa",
  "quality",
  "balanced",
  "performance",
]

export const DEFAULT_LAUNCH_CONFIG: Gta6LaunchConfig = {
  victorySource: "builtin",
  victoryPath: "",
  dataDirectory: "",
  cacheDirectory: "",
  workingDirectory: "",
  gamePath: "",
  profile: "fsr",
  dlssMode: "balanced",
  frameGen: 2,
  seriesS: true,
}

function text(value: unknown, fallback: string): string {
  return typeof value === "string" ? value : fallback
}

function profile(value: unknown): LaunchProfile {
  return PROFILE_OPTIONS.includes(value as LaunchProfile)
    ? (value as LaunchProfile)
    : DEFAULT_LAUNCH_CONFIG.profile
}

function dlssMode(value: unknown): DlssMode {
  return DLSS_OPTIONS.includes(value as DlssMode)
    ? (value as DlssMode)
    : DEFAULT_LAUNCH_CONFIG.dlssMode
}

function victorySource(
  value: unknown,
): VictorySource {
  if (
    value === "builtin" ||
    value === "darner" ||
    value === "foxhound" ||
    value === "mandy" ||
    value === "larp" ||
    value === "custom"
  ) {
    return value
  }
  return DEFAULT_LAUNCH_CONFIG.victorySource
}

function normalizeDlssMode(
  value: unknown,
  selectedProfile: LaunchProfile,
): DlssMode {
  const mode = dlssMode(value)
  if (selectedProfile === "fsr" && (mode === "off" || mode === "dlaa")) {
    return "balanced"
  }
  return mode
}

export function normalizeFrameGen(
  value: unknown,
  selectedProfile: LaunchProfile,
): number {
  if (selectedProfile === "fsr") {
    return 2
  }
  const numeric =
    typeof value === "number"
      ? value
      : typeof value === "string"
        ? Number(value)
        : Number.NaN
  if (!Number.isFinite(numeric)) {
    return DEFAULT_LAUNCH_CONFIG.frameGen
  }
  const multiplier = Math.trunc(numeric)
  return multiplier >= 2 && multiplier <= 6
    ? multiplier
    : DEFAULT_LAUNCH_CONFIG.frameGen
}

export function normalizeSeriesS(value: unknown): boolean {
  return typeof value === "boolean"
    ? value
    : DEFAULT_LAUNCH_CONFIG.seriesS
}

export function normalizeLaunchConfig(value: unknown): Gta6LaunchConfig {
  const source =
    value && typeof value === "object"
      ? (value as Record<string, unknown>)
      : {}
  const selectedProfile = profile(source.profile)
  const victoryPath = text(
    source.victoryPath,
    DEFAULT_LAUNCH_CONFIG.victoryPath,
  )
  const gamePath = text(source.gamePath, DEFAULT_LAUNCH_CONFIG.gamePath)
  return {
    victorySource: victorySource(source.victorySource),
    victoryPath,
    dataDirectory: text(
      source.dataDirectory,
      DEFAULT_LAUNCH_CONFIG.dataDirectory,
    ),
    cacheDirectory: text(
      source.cacheDirectory,
      text(source.cacheDir, DEFAULT_LAUNCH_CONFIG.cacheDirectory),
    ),
    workingDirectory:
      parentDirectory(gamePath) ||
      text(
        source.workingDirectory,
        DEFAULT_LAUNCH_CONFIG.workingDirectory,
      ),
    gamePath,
    profile: selectedProfile,
    dlssMode: normalizeDlssMode(source.dlssMode, selectedProfile),
    frameGen: normalizeFrameGen(source.frameGen, selectedProfile),
    seriesS: normalizeSeriesS(source.seriesS),
  }
}

function readLocal(): Gta6LaunchConfig {
  try {
    const raw =
      window.localStorage.getItem(LOCAL_KEY) ??
      window.localStorage.getItem(LEGACY_LOCAL_KEY)
    if (!raw) {
      return { ...DEFAULT_LAUNCH_CONFIG }
    }
    return normalizeLaunchConfig(JSON.parse(raw))
  } catch {
    return { ...DEFAULT_LAUNCH_CONFIG }
  }
}

function writeLocal(value: Gta6LaunchConfig): void {
  try {
    window.localStorage.setItem(LOCAL_KEY, JSON.stringify(value))
  } catch {
    // Browser preview still works when localStorage is unavailable.
  }
}

export async function loadLaunchConfig(): Promise<Gta6LaunchConfig> {
  if (!initializeKasumiBridge()) {
    return readLocal()
  }
  for (const key of [STORE_KEY, LEGACY_STORE_KEY]) {
    try {
      const result = await KSM.store.get({ key })
      if (result.found) {
        return normalizeLaunchConfig(result.value)
      }
    } catch {
      // Try the next storage source.
    }
  }
  return readLocal()
}

export async function saveLaunchConfig(
  value: Gta6LaunchConfig,
): Promise<Gta6LaunchConfig> {
  const normalized = normalizeLaunchConfig(value)
  writeLocal(normalized)
  if (initializeKasumiBridge()) {
    await KSM.store.set({
      key: STORE_KEY,
      value: normalized as unknown as KSMJsonValue,
    })
  }
  return normalized
}
