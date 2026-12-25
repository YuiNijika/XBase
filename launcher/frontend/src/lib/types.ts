import type { GameType } from "@/lib/game-types"

export type LaunchProfile = "fsr" | "dlss"

export type VictorySource =
  | "builtin"
  | "darner"
  | "foxhound"
  | "mandy"
  | "larp"
  | "custom"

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
  launcherKind?:
    | "victory"
    | "darner"
    | "foxhound"
    | "mandy"
    | "larp"
    | "custom"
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
  storagePath?: string
  sourcePath?: string
  installedAt?: number
  linkMode?: "symlink" | "hardlink" | "copy" | "mixed" | string
  linkFallbacks?: number
  conflicts?: number
  missingLinks?: number
  linkHealth?: "ok" | "broken"
  prerequisites?: string[]
  update?: {
    version?: string
    url?: string
    notes?: string
  }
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

export interface GameModDirectory {
  id: string
  label: string
  path: string
  exists: boolean
  hint: string
}

export interface GamePrerequisiteEntry {
  key: string
  label: string
  detected: boolean
  detectedPath: string | null
  scanScope: "root" | "scriptsPlugins" | string
  hint?: string
  required?: boolean
}

export interface PrerequisiteInstallResult {
  installed: string[]
  missing: string[]
  copiedFiles: number
  prerequisiteRoot?: string
  gameRoot?: string
}

export interface GameProcessInfo {
  pid: number
  known: boolean
  alive: boolean
  exited: boolean
  crashed: boolean
  exitCode: number
}

export interface TerminateGameResult {
  pid: number
  terminated: boolean
  alive: boolean
}

export interface CrashLogResult {
  path: string
  exitCode: number
  dumps: string[]
}

export interface EnsureDirectoryResult {
  path: string
  created: boolean
}

export interface RuntimeConfigResult {
  path: string
  exists: boolean
  config: Record<string, unknown>
}

export interface WriteRuntimeConfigResult {
  path: string
  ok: boolean
}

export interface GameModsSnapshot {
  gameRoot: string
  gameType?: string
  xbaseDirectory: string
  xbaseExists: boolean
  modsDirectory: string
  pluginsDirectory: string
  pluginsConfigPath: string
  launcherModsDirectory?: string
  launcherRecordsDirectory?: string
  modLoaderInstalled?: boolean
  scriptHookInstalled?: boolean
  asiLoaderInstalled?: boolean
  ue4ssInstalled?: boolean
  modDirectories?: GameModDirectory[]
  prerequisites?: GamePrerequisiteEntry[]
  mods: GameModEntry[]
  plugins: GamePluginEntry[]
}

export interface ModImportResult {
  id: string
  name: string
  type: string
  gameType?: string
  openPath?: string
  fileCount: number
  conflicts?: number
  requiresModLoader: boolean
  modLoaderInstalled: boolean
  recordPath: string
  storagePath?: string
  linkMode?: "symlink" | "hardlink" | "copy" | "mixed"
  copyFallbacks?: number
  warnings: string[]
}

export interface ModSourceFile {
  relativePath: string
  extension: string
  size: number
  suggestedInstallTo: string
  targetFolder: string
}

export type ModBuilderLinkKind = "gtamodx" | "github" | "external"

export interface ModBuilderLink {
  kind: ModBuilderLinkKind
  label: string
  url: string
}

export interface ModBuilderFileEntry {
  path: string
  installTo: string
  games: string[]
}

export interface ModBuilderManifest {
  name: string
  version: string
  author: string
  description: string
  type: string
  xbase?: {
    baseName: string
    engines?: string
  }
  iconBase64?: string
  links?: ModBuilderLink[]
  readmePath?: string
  files: ModBuilderFileEntry[]
}

export interface ModSourceXbaseManifest {
  name?: string
  version?: string
  author?: string
  description?: string
  engines?: {
    xbase?: string
  }
  xbase?: {
    baseName?: string
  }
}

export interface ModSourceScan {
  root: string
  name: string
  files: ModSourceFile[]
  fileCount: number
  warnings?: string[]
  readmePath: string
  hasManifest: boolean
  hasXbaseManifest?: boolean
  xbaseManifest?: ModSourceXbaseManifest | null
  manifest: ModBuilderManifest | null
}

export interface ModManifestWriteResult {
  path: string
  manifest: ModBuilderManifest
  content: string
}

export interface ModPackageResult {
  path: string
  size: number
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
