import type { GameType } from "@/lib/game-types"

export type LaunchProfile = "fsr" | "dlss"

export type VictorySource = "builtin" | "custom"

export type { GameType } from "@/lib/game-types"

export type DlssMode =
  | "off"
  | "dlaa"
  | "quality"
  | "balanced"
  | "performance"

export interface Gta6RuntimeConfig {
  victorySource: VictorySource
  victoryPath: string
  dataDirectory: string
  cacheDirectory: string
  profile: LaunchProfile
  dlssMode: DlssMode
  frameGen: number
  seriesS: boolean
}

export interface Gta6LaunchConfig extends Gta6RuntimeConfig {
  gamePath: string
  workingDirectory: string
}

export interface GameProfile {
  id: string
  name: string
  version: string
  type: GameType
  gamePath: string
  workingDirectory: string
  arguments: string
  coverImage: string | null
  createdAt: number
  updatedAt: number
  sortOrder: number
  gta6: Gta6RuntimeConfig | null
}

export interface GameLibrary {
  version: 4
  activeGameId: string
  games: GameProfile[]
}

export interface XBaseInspection {
  ready: boolean
  victoryExists: boolean
  gameExists: boolean
  workingDirectoryExists: boolean
  executableNameValid: boolean
  gameNameValid: boolean
  victoryPath: string
  workingDirectory: string
  dataDirectory: string
  dataDirectoryExists: boolean
  cacheDirectory: string
  cacheDirectoryExists: boolean
  builtinVictory: boolean
  missing: string[]
}

export interface XBaseLaunchResult {
  launched: boolean
  pid: number
}

export interface XBaseMenuLaunchResult {
  loaded: boolean
  pid: number
  dllPath: string
  output: string
  alreadyLoaded: boolean
  discovered: boolean
}

export interface XBasePathDetection {
  found: boolean
  root: string
  gamePath: string
  workingDirectory: string
  missing: string[]
}

export interface XBaseGameDetection {
  path: string
  executable: string
  executables: string[]
  name: string
  workingDirectory: string
  suggestedType: GameType
  suggestedKind?: string
}

export interface XBaseImageResult {
  dataUrl: string
}

export interface XBaseMaximizeResult {
  maximized: boolean
  updated: boolean
}

export interface GameModEntry {
  id: string
  name: string
  version: string
  author: string
  description: string
  path: string
  hasManifest: boolean
  type?: string
  enabled?: boolean
  fileCount?: number
  origin?: "launcher" | "package"
  recordPath?: string
}

export interface GamePluginEntry {
  id: string
  name: string
  version: string
  description: string
  path: string
  hasManifest: boolean
  enabled: boolean
}

export interface GameModsSnapshot {
  gameRoot: string
  xbaseDirectory: string
  xbaseExists: boolean
  modsDirectory: string
  pluginsDirectory: string
  pluginsConfigPath: string
  launcherModsDirectory?: string
  modLoaderInstalled?: boolean
  mods: GameModEntry[]
  plugins: GamePluginEntry[]
}

export interface ModImportResult {
  id: string
  name: string
  type: string
  fileCount: number
  conflicts?: number
  requiresModLoader: boolean
  modLoaderInstalled: boolean
  recordPath: string
  warnings: string[]
}

export interface RuntimeInfo {
  available: boolean
  platform: string
  appVersion: string
  commandCount: number
}

export type InspectionStatus = "idle" | "checking" | "ready" | "error"

export interface InspectionState {
  status: InspectionStatus
  data: XBaseInspection | null
  error: string | null
  checkedAt: number | null
  configKey: string
}

export type NoticeTone = "success" | "error" | "info"

export interface AppNotice {
  id: string
  tone: NoticeTone
  title: string
  message?: string
}
