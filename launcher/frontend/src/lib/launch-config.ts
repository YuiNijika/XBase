import { KSM, type KSMJsonValue } from "kasumi-bridge"

import type {
  DlssMode,
  Gta6LaunchConfig,
  LaunchProfile,
} from "@/lib/types"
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
  victoryPath: "",
  workingDirectory: "",
  gamePath: "",
  cacheDir: "",
  dataDir: "",
  streamlineDir: "",
  fidelityfxDir: "",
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

function frameGen(value: unknown, selectedProfile: LaunchProfile): number {
  if (selectedProfile === "fsr") {
    return 2
  }
  if (typeof value !== "number" || !Number.isFinite(value)) {
    return 2
  }
  return Math.min(6, Math.max(2, Math.round(value)))
}

export function normalizeLaunchConfig(value: unknown): Gta6LaunchConfig {
  const source =
    value && typeof value === "object"
      ? (value as Record<string, unknown>)
      : {}
  const selectedProfile = profile(source.profile)
  return {
    victoryPath: text(
      source.victoryPath,
      DEFAULT_LAUNCH_CONFIG.victoryPath,
    ),
    workingDirectory: text(
      source.workingDirectory,
      DEFAULT_LAUNCH_CONFIG.workingDirectory,
    ),
    gamePath: text(source.gamePath, DEFAULT_LAUNCH_CONFIG.gamePath),
    cacheDir: text(source.cacheDir, DEFAULT_LAUNCH_CONFIG.cacheDir),
    dataDir: text(source.dataDir, DEFAULT_LAUNCH_CONFIG.dataDir),
    streamlineDir: text(source.streamlineDir, ""),
    fidelityfxDir: text(source.fidelityfxDir, ""),
    profile: selectedProfile,
    dlssMode: dlssMode(source.dlssMode),
    frameGen: frameGen(source.frameGen, selectedProfile),
    seriesS:
      typeof source.seriesS === "boolean"
        ? source.seriesS
        : DEFAULT_LAUNCH_CONFIG.seriesS,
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
