export type LaunchProfile = "fsr" | "dlss"

export type DlssMode =
  | "off"
  | "dlaa"
  | "quality"
  | "balanced"
  | "performance"

export interface Gta6RuntimeConfig {
  victoryPath: string
  cacheDir: string
  dataDir: string
  streamlineDir: string
  fidelityfxDir: string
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
  gamePath: string
  workingDirectory: string
  gta6: Gta6RuntimeConfig | null
}

export interface GameLibrary {
  version: 2
  games: GameProfile[]
}

export interface GpuSchedulingState {
  supported: boolean
  enabled: boolean
  elevated: boolean
  changed: boolean
  cancelled: boolean
  requiresRestart: boolean
  message: string
}

export interface XBaseInspection {
  ready: boolean
  victoryExists: boolean
  gameExists: boolean
  workingDirectoryExists: boolean
  executableNameValid: boolean
  gameNameValid: boolean
  missing: string[]
}

export interface XBaseLaunchResult {
  launched: boolean
  pid: number
}

export interface XBasePathDetection {
  found: boolean
  root: string
  victoryPath: string
  gamePath: string
  workingDirectory: string
  cacheDir: string
  dataDir: string
  missing: string[]
}

export interface XBaseMaximizeResult {
  maximized: boolean
  updated: boolean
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
