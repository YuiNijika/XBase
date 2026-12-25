import {
  KSM,
  window as kasumiWindow,
  type KSMExtensionContract,
  type KSMJsonValue,
} from "kasumi-bridge"

import { inferGameType, isGta6Type } from "@/lib/game-types"
import { parentDirectory } from "@/lib/path-utils"
import type {
  GameModsSnapshot,
  GameProfile,
  Gta6LaunchConfig,
  ModImportResult,
  ModBuilderManifest,
  ModManifestWriteResult,
  ModPackageResult,
  ModSourceScan,
  PrerequisiteInstallResult,
  GameProcessInfo,
  TerminateGameResult,
  CrashLogResult,
  EnsureDirectoryResult,
  RuntimeConfigResult,
  WriteRuntimeConfigResult,
  RuntimeInfo,
  XBaseGameDetection,
  XBaseImageResult,
  XBaseInspection,
  XBaseLaunchResult,
  XBaseMenuLaunchResult,
  XBaseMaximizeResult,
  XBasePathDetection,
} from "@/lib/types"

const XBASE_CONTRACT: KSMExtensionContract = {
  id: "xbase",
  commands: [
    {
      name: "app.xbase.gameProcessInfo",
      platforms: ["windows"],
      permissions: ["app.xbase"],
      args: {
        type: "object",
        properties: { pid: { type: "integer" } },
        required: ["pid"],
        additionalProperties: false,
      },
      result: { type: "object", additionalProperties: true },
    },
    {
      name: "app.xbase.terminateGame",
      platforms: ["windows"],
      permissions: ["app.xbase"],
      args: {
        type: "object",
        properties: { pid: { type: "integer" } },
        required: ["pid"],
        additionalProperties: false,
      },
      result: { type: "object", additionalProperties: true },
    },
    {
      name: "app.xbase.collectCrashLog",
      platforms: ["windows"],
      permissions: ["app.xbase"],
      args: {
        type: "object",
        properties: {
          gamePath: { type: "string" },
          workingDirectory: { type: "string" },
          gameType: { type: "string" },
          pid: { type: "integer" },
        },
        required: ["gamePath", "pid"],
        additionalProperties: false,
      },
      result: { type: "object", additionalProperties: true },
    },
    {
      name: "app.xbase.ensureDirectory",
      platforms: ["windows"],
      permissions: ["app.xbase"],
      args: {
        type: "object",
        properties: { path: { type: "string" } },
        required: ["path"],
        additionalProperties: false,
      },
      result: { type: "object", additionalProperties: true },
    },
    {
      name: "app.xbase.readRuntimeConfig",
      platforms: ["windows"],
      permissions: ["app.xbase"],
      args: {
        type: "object",
        properties: {
          gamePath: { type: "string" },
          workingDirectory: { type: "string" },
          gameType: { type: "string" },
        },
        additionalProperties: false,
      },
      result: { type: "object", additionalProperties: true },
    },
    {
      name: "app.xbase.writeRuntimeConfig",
      platforms: ["windows"],
      permissions: ["app.xbase"],
      args: {
        type: "object",
        properties: {
          gamePath: { type: "string" },
          workingDirectory: { type: "string" },
          gameType: { type: "string" },
          config: { type: "object" },
        },
        required: ["config"],
        additionalProperties: false,
      },
      result: { type: "object", additionalProperties: true },
    },
    {
      name: "app.xbase.installPrerequisites",
      platforms: ["windows"],
      permissions: ["app.xbase"],
      args: {
        type: "object",
        properties: {
          gamePath: { type: "string" },
          workingDirectory: { type: "string" },
          gameType: { type: "string" },
          mode: { type: "string" },
          keys: { type: "array", items: { type: "string" } },
        },
        required: ["gamePath", "keys"],
        additionalProperties: false,
      },
      result: { type: "object", additionalProperties: true },
    },
    {
      name: "app.xbase.inspectGta6",
      platforms: ["windows"],
      permissions: ["app.xbase"],
      args: {
        type: "object",
        properties: {
          victorySource: { type: "string" },
          victoryPath: { type: "string" },
          dataDirectory: { type: "string" },
          cacheDirectory: { type: "string" },
          workingDirectory: { type: "string" },
          gamePath: { type: "string" },
        },
        required: ["gamePath"],
        additionalProperties: false,
      },
      result: {
        type: "object",
        additionalProperties: true,
      },
    },
    {
      name: "app.xbase.launchGta6",
      platforms: ["windows"],
      permissions: ["app.xbase"],
      args: {
        type: "object",
        properties: {
          victorySource: { type: "string" },
          victoryPath: { type: "string" },
          dataDirectory: { type: "string" },
          cacheDirectory: { type: "string" },
          workingDirectory: { type: "string" },
          gamePath: { type: "string" },
          profile: { type: "string" },
          dlssMode: { type: "string" },
          frameGen: { type: "integer" },
          seriesS: { type: "boolean" },
        },
        required: ["gamePath"],
        additionalProperties: false,
      },
      result: {
        type: "object",
        additionalProperties: true,
      },
    },
    {
      name: "app.xbase.launchGame",
      platforms: ["windows"],
      permissions: ["app.xbase"],
      args: {
        type: "object",
        properties: {
          gamePath: { type: "string" },
          workingDirectory: { type: "string" },
          arguments: { type: "string" },
        },
        required: ["gamePath"],
        additionalProperties: false,
      },
      result: {
        type: "object",
        additionalProperties: true,
      },
    },
    {
      name: "app.xbase.detectPaths",
      platforms: ["windows"],
      permissions: ["app.xbase"],
      args: {
        type: "object",
        properties: {
          directory: { type: "string" },
        },
        required: ["directory"],
        additionalProperties: false,
      },
      result: {
        type: "object",
        additionalProperties: true,
      },
    },
    {
      name: "app.xbase.detectGame",
      platforms: ["windows"],
      permissions: ["app.xbase"],
      args: {
        type: "object",
        properties: {
          directory: { type: "string" },
        },
        required: ["directory"],
        additionalProperties: false,
      },
      result: {
        type: "object",
        additionalProperties: true,
      },
    },
    {
      name: "app.xbase.readImage",
      platforms: ["windows"],
      permissions: ["app.xbase"],
      args: {
        type: "object",
        properties: {
          path: { type: "string" },
        },
        required: ["path"],
        additionalProperties: false,
      },
      result: {
        type: "object",
        additionalProperties: true,
      },
    },
    {
      name: "app.xbase.pickFile",
      platforms: ["windows"],
      permissions: ["app.xbase"],
      args: {
        type: "object",
        properties: {},
        additionalProperties: false,
      },
      result: {
        type: "object",
        additionalProperties: true,
      },
    },
    {
      name: "app.xbase.pickFolder",
      platforms: ["windows"],
      permissions: ["app.xbase"],
      args: {
        type: "object",
        properties: {},
        additionalProperties: false,
      },
      result: {
        type: "object",
        additionalProperties: true,
      },
    },
    {
      name: "app.xbase.loadMenu",
      platforms: ["windows"],
      permissions: ["app.xbase"],
      args: {
        type: "object",
        properties: {
          pid: { type: "integer" },
          gamePath: { type: "string" },
          victoryPath: { type: "string" },
          workingDirectory: { type: "string" },
          dllPath: { type: "string" },
          timeoutMs: { type: "integer" },
        },
        additionalProperties: false,
      },
      result: {
        type: "object",
        additionalProperties: true,
      },
    },
    {
      name: "app.xbase.listMods",
      platforms: ["windows"],
      permissions: ["app.xbase"],
      args: {
        type: "object",
        properties: {
          gamePath: { type: "string" },
          workingDirectory: { type: "string" },
          gameType: { type: "string" },
        },
        additionalProperties: false,
      },
      result: {
        type: "object",
        additionalProperties: true,
      },
    },
    {
      name: "app.xbase.setPluginEnabled",
      platforms: ["windows"],
      permissions: ["app.xbase"],
      args: {
        type: "object",
        properties: {
          gamePath: { type: "string" },
          workingDirectory: { type: "string" },
          id: { type: "string" },
          enabled: { type: "boolean" },
        },
        required: ["id"],
        additionalProperties: false,
      },
      result: {
        type: "object",
        additionalProperties: true,
      },
    },
    {
      name: "app.xbase.revealPath",
      platforms: ["windows"],
      permissions: ["app.xbase"],
      args: {
        type: "object",
        properties: {
          path: { type: "string" },
        },
        required: ["path"],
        additionalProperties: false,
      },
      result: {
        type: "object",
        additionalProperties: true,
      },
    },
    {
      name: "app.xbase.pickModArchive",
      platforms: ["windows"],
      permissions: ["app.xbase"],
      args: {
        type: "object",
        properties: {},
        additionalProperties: false,
      },
      result: {
        type: "object",
        additionalProperties: true,
      },
    },
    {
      name: "app.xbase.pickModFile",
      platforms: ["windows"],
      permissions: ["app.xbase"],
      args: {
        type: "object",
        properties: {},
        additionalProperties: false,
      },
      result: {
        type: "object",
        additionalProperties: true,
      },
    },
    {
      name: "app.xbase.importMod",
      platforms: ["windows"],
      permissions: ["app.xbase"],
      args: {
        type: "object",
        properties: {
          gamePath: { type: "string" },
          workingDirectory: { type: "string" },
          sourcePath: { type: "string" },
          gameType: { type: "string" },
          name: { type: "string" },
        },
        required: ["sourcePath"],
        additionalProperties: false,
      },
      result: {
        type: "object",
        additionalProperties: true,
      },
    },
    {
      name: "app.xbase.removeMod",
      platforms: ["windows"],
      permissions: ["app.xbase"],
      args: {
        type: "object",
        properties: {
          gamePath: { type: "string" },
          workingDirectory: { type: "string" },
          id: { type: "string" },
          gameType: { type: "string" },
        },
        required: ["id"],
        additionalProperties: false,
      },
      result: {
        type: "object",
        additionalProperties: true,
      },
    },
    {
      name: "app.xbase.scanModSource",
      platforms: ["windows"],
      permissions: ["app.xbase"],
      args: {
        type: "object",
        properties: {
          sourcePath: { type: "string" },
          gameType: { type: "string" },
        },
        required: ["sourcePath"],
        additionalProperties: false,
      },
      result: {
        type: "object",
        additionalProperties: true,
      },
    },
    {
      name: "app.xbase.writeModManifest",
      platforms: ["windows"],
      permissions: ["app.xbase"],
      args: {
        type: "object",
        properties: {
          sourcePath: { type: "string" },
          outputPath: { type: "string" },
          manifest: { type: "object" },
        },
        required: ["sourcePath", "manifest"],
        additionalProperties: false,
      },
      result: {
        type: "object",
        additionalProperties: true,
      },
    },
    {
      name: "app.xbase.packageMod",
      platforms: ["windows"],
      permissions: ["app.xbase"],
      args: {
        type: "object",
        properties: {
          sourcePath: { type: "string" },
          outputPath: { type: "string" },
        },
        required: ["sourcePath"],
        additionalProperties: false,
      },
      result: {
        type: "object",
        additionalProperties: true,
      },
    },
    {
      name: "app.xbase.toggleMaximize",
      platforms: ["windows"],
      permissions: ["app.xbase"],
      args: {
        type: "object",
        properties: {},
        additionalProperties: false,
      },
      result: {
        type: "object",
        additionalProperties: true,
      },
    },
  ],
  events: [],
}

let initialized = false
let available = false
let initError: string | null = null

function hasKasumiTransport(): boolean {
  if (typeof window === "undefined") {
    return false
  }
  return Boolean(
    (window.chrome?.webview &&
      typeof window.chrome.webview.postMessage === "function") ||
      (window.ksm && typeof window.ksm.postMessage === "function"),
  )
}

function exposeBridgeDiagnostics(): void {
  if (typeof window === "undefined") {
    return
  }
  ;(window as unknown as Record<string, unknown>).__XBASE_BRIDGE__ = {
    transport: hasKasumiTransport(),
    ready: available,
    error: initError,
  }
}

export function initializeKasumiBridge(): boolean {
  if (initialized) {
    return available
  }
  initialized = true
  if (!hasKasumiTransport()) {
    initError = "no-transport"
    exposeBridgeDiagnostics()
    return false
  }
  try {
    KSM.init()
    KSM.extensions.configure(XBASE_CONTRACT)
    available = true
    initError = null
  } catch (error) {
    initError = error instanceof Error ? error.message : String(error)
    console.warn("[xbase] Kasumi bridge initialization failed", error)
    available = false
  }
  exposeBridgeDiagnostics()
  return available
}

export function isKasumiRuntime(): boolean {
  return initializeKasumiBridge()
}

async function invokeXBase<TResult>(
  command: string,
  args: Record<string, unknown>,
  timeoutMs = 10000,
): Promise<TResult> {
  if (!initializeKasumiBridge()) {
    throw new Error("Kasumi 宿主不可用，当前处于浏览器预览模式。")
  }
  return KSM.extensions.invoke<Record<string, KSMJsonValue>>(
    command,
    args as unknown as KSMJsonValue,
    timeoutMs,
  ) as Promise<TResult>
}

export async function inspectGta6(
  config: Gta6LaunchConfig,
): Promise<XBaseInspection> {
  return invokeXBase<XBaseInspection>("app.xbase.inspectGta6", {
    victorySource: config.victorySource,
    victoryPath: config.victoryPath,
    dataDirectory: config.dataDirectory,
    cacheDirectory: config.cacheDirectory,
    workingDirectory: config.workingDirectory,
    gamePath: config.gamePath,
  })
}

export async function launchGta6(
  config: Gta6LaunchConfig,
): Promise<XBaseLaunchResult> {
  return invokeXBase<XBaseLaunchResult>("app.xbase.launchGta6", {
    victorySource: config.victorySource,
    victoryPath: config.victoryPath,
    dataDirectory: config.dataDirectory,
    cacheDirectory: config.cacheDirectory,
    workingDirectory: config.workingDirectory,
    gamePath: config.gamePath,
    profile: config.profile,
    dlssMode: config.dlssMode,
    frameGen: config.frameGen,
    seriesS: config.seriesS,
  })
}

export async function launchExecutable(
  game: GameProfile,
): Promise<XBaseLaunchResult> {
  return invokeXBase<XBaseLaunchResult>(
    "app.xbase.launchGame",
    {
      gamePath: game.gamePath,
      ...(game.workingDirectory.trim()
        ? { workingDirectory: game.workingDirectory.trim() }
        : {}),
      ...(game.arguments.trim() ? { arguments: game.arguments.trim() } : {}),
    },
    30000,
  )
}

export async function detectPaths(
  directory: string,
): Promise<XBasePathDetection> {
  return invokeXBase<XBasePathDetection>("app.xbase.detectPaths", {
    directory,
  })
}

export async function detectGame(
  directory: string,
): Promise<XBaseGameDetection> {
  const result = await invokeXBase<XBaseGameDetection>(
    "app.xbase.detectGame",
    {
      directory,
    },
  )
  const inferred = inferGameType(
    result.path || directory,
    result.executable,
  )
  return {
    ...result,
    suggestedType:
      inferred !== "custom" ? inferred : (result.suggestedType ?? "custom"),
  }
}

export async function readImage(path: string): Promise<string> {
  const result = await invokeXBase<XBaseImageResult>(
    "app.xbase.readImage",
    { path },
    30000,
  )
  if (!result.dataUrl) {
    throw new Error("图片读取失败。")
  }
  return result.dataUrl
}

function gta6ConfigForGame(game: GameProfile): Gta6LaunchConfig {
  if (!game.gta6) {
    throw new Error("GTA6 启动配置未加载。")
  }
  const victoryPath = game.gta6.victoryPath.trim()
  const builtin = game.gta6.victorySource !== "custom"
  return {
    ...game.gta6,
    victoryPath,
    dataDirectory: game.gta6.dataDirectory.trim(),
    cacheDirectory: game.gta6.cacheDirectory.trim(),
    gamePath: game.gamePath,
    workingDirectory: builtin
      ? ""
      : parentDirectory(victoryPath) || parentDirectory(game.gamePath),
  }
}

export async function inspectGame(
  game: GameProfile,
): Promise<XBaseInspection> {
  return inspectGta6(gta6ConfigForGame(game))
}

export async function launchGameProfile(
  game: GameProfile,
): Promise<XBaseLaunchResult> {
  if (!isGta6Type(game.type) || !game.gta6) {
    return launchExecutable(game)
  }
  return launchGta6(gta6ConfigForGame(game))
}

export async function loadMenu(
  pid?: number,
  game?: GameProfile,
): Promise<XBaseMenuLaunchResult> {
  if (game && !isGta6Type(game.type)) {
    throw new Error("当前游戏不支持从启动器加载菜单。")
  }
  return invokeXBase<XBaseMenuLaunchResult>(
    "app.xbase.loadMenu",
    {
      ...(pid && pid > 0 ? { pid } : {}),
      ...(game?.gamePath ? { gamePath: game.gamePath } : {}),
      ...(game?.gta6?.victorySource === "custom" &&
      game.gta6.victoryPath.trim()
        ? { victoryPath: game.gta6.victoryPath.trim() }
        : {}),
      ...(game?.workingDirectory
        ? { workingDirectory: game.workingDirectory }
        : {}),
    },
    60000,
  )
}

export async function toggleMaximize(): Promise<XBaseMaximizeResult> {
  return invokeXBase<XBaseMaximizeResult>("app.xbase.toggleMaximize", {})
}

export async function openExternalUrl(url: string): Promise<void> {
  if (!initializeKasumiBridge()) {
    window.open(url, "_blank", "noopener,noreferrer")
    return
  }
  const result = await KSM.shell.openExternal({ url })
  if (!result.opened) {
    throw new Error("系统浏览器没有接受这个链接。")
  }
}

export async function listGameMods(
  game: GameProfile,
): Promise<GameModsSnapshot> {
  return invokeXBase<GameModsSnapshot>("app.xbase.listMods", {
    ...(game.gamePath.trim() ? { gamePath: game.gamePath.trim() } : {}),
    ...(game.workingDirectory.trim()
      ? { workingDirectory: game.workingDirectory.trim() }
      : {}),
    gameType: game.type,
  })
}

export async function installPrerequisites(
  game: GameProfile,
  mode: "xbase" | "custom",
  keys: string[],
): Promise<PrerequisiteInstallResult> {
  return invokeXBase<PrerequisiteInstallResult>(
    "app.xbase.installPrerequisites",
    {
      ...(game.gamePath.trim() ? { gamePath: game.gamePath.trim() } : {}),
      ...(game.workingDirectory.trim()
        ? { workingDirectory: game.workingDirectory.trim() }
        : {}),
      gameType: game.type,
      mode,
      keys,
    },
    120000,
  )
}

export async function gameProcessInfo(pid: number): Promise<GameProcessInfo> {
  return invokeXBase<GameProcessInfo>(
    "app.xbase.gameProcessInfo",
    { pid },
    15000,
  )
}

export async function terminateGame(pid: number): Promise<TerminateGameResult> {
  return invokeXBase<TerminateGameResult>(
    "app.xbase.terminateGame",
    { pid },
    15000,
  )
}

export async function collectCrashLog(
  game: GameProfile,
  pid: number,
): Promise<CrashLogResult> {
  return invokeXBase<CrashLogResult>(
    "app.xbase.collectCrashLog",
    {
      ...(game.gamePath.trim() ? { gamePath: game.gamePath.trim() } : {}),
      ...(game.workingDirectory.trim()
        ? { workingDirectory: game.workingDirectory.trim() }
        : {}),
      gameType: game.type,
      pid,
    },
    30000,
  )
}

export async function ensureDirectory(
  path: string,
): Promise<EnsureDirectoryResult> {
  return invokeXBase<EnsureDirectoryResult>(
    "app.xbase.ensureDirectory",
    { path },
    15000,
  )
}

export async function readRuntimeConfig(
  game: GameProfile,
): Promise<RuntimeConfigResult> {
  return invokeXBase<RuntimeConfigResult>("app.xbase.readRuntimeConfig", {
    ...(game.gamePath.trim() ? { gamePath: game.gamePath.trim() } : {}),
    ...(game.workingDirectory.trim()
      ? { workingDirectory: game.workingDirectory.trim() }
      : {}),
    gameType: game.type,
  })
}

export async function writeRuntimeConfig(
  game: GameProfile,
  config: Record<string, unknown>,
): Promise<WriteRuntimeConfigResult> {
  return invokeXBase<WriteRuntimeConfigResult>("app.xbase.writeRuntimeConfig", {
    ...(game.gamePath.trim() ? { gamePath: game.gamePath.trim() } : {}),
    ...(game.workingDirectory.trim()
      ? { workingDirectory: game.workingDirectory.trim() }
      : {}),
    gameType: game.type,
    config,
  })
}

export async function setGamePluginEnabled(
  game: GameProfile,
  id: string,
  enabled: boolean,
): Promise<{ id: string; enabled: boolean }> {
  return invokeXBase<{ id: string; enabled: boolean }>(
    "app.xbase.setPluginEnabled",
    {
      ...(game.gamePath.trim() ? { gamePath: game.gamePath.trim() } : {}),
      ...(game.workingDirectory.trim()
        ? { workingDirectory: game.workingDirectory.trim() }
        : {}),
      id,
      enabled,
    },
  )
}

export async function revealPath(path: string): Promise<void> {
  if (!initializeKasumiBridge()) {
    return
  }
  await invokeXBase<{ ok: boolean }>("app.xbase.revealPath", { path })
}

export async function pickModArchive(): Promise<string | null> {
  const result = await invokeXBase<{ path: string | null }>(
    "app.xbase.pickModArchive",
    {},
    600000,
  )
  const path = result.path?.trim()
  return path ? path : null
}

export async function pickModFile(): Promise<string | null> {
  const result = await invokeXBase<{ path: string | null }>(
    "app.xbase.pickModFile",
    {},
    600000,
  )
  const path = result.path?.trim()
  return path ? path : null
}

export async function importGameMod(
  game: GameProfile,
  sourcePath: string,
  options: { gameType?: string; name?: string } = {},
): Promise<ModImportResult> {
  return invokeXBase<ModImportResult>(
    "app.xbase.importMod",
    {
      ...(game.gamePath.trim() ? { gamePath: game.gamePath.trim() } : {}),
      ...(game.workingDirectory.trim()
        ? { workingDirectory: game.workingDirectory.trim() }
        : {}),
      sourcePath,
      ...(options.gameType ? { gameType: options.gameType } : {}),
      ...(options.name ? { name: options.name } : {}),
    },
    600000,
  )
}

export async function removeGameMod(
  game: GameProfile,
  id: string,
): Promise<{ removed: boolean; fileCount: number }> {
  return invokeXBase<{ removed: boolean; fileCount: number }>(
    "app.xbase.removeMod",
    {
      ...(game.gamePath.trim() ? { gamePath: game.gamePath.trim() } : {}),
      ...(game.workingDirectory.trim()
        ? { workingDirectory: game.workingDirectory.trim() }
        : {}),
      id,
      gameType: game.type,
    },
    600000,
  )
}

export async function scanModSource(
  sourcePath: string,
  gameType?: string,
): Promise<ModSourceScan> {
  return invokeXBase<ModSourceScan>(
    "app.xbase.scanModSource",
    {
      sourcePath,
      ...(gameType ? { gameType } : {}),
    },
    120000,
  )
}

export async function writeModManifest(
  sourcePath: string,
  manifest: ModBuilderManifest,
  outputPath?: string,
): Promise<ModManifestWriteResult> {
  return invokeXBase<ModManifestWriteResult>(
    "app.xbase.writeModManifest",
    {
      sourcePath,
      manifest,
      ...(outputPath?.trim() ? { outputPath: outputPath.trim() } : {}),
    },
    60000,
  )
}

export async function packageMod(
  sourcePath: string,
  outputPath?: string,
): Promise<ModPackageResult> {
  return invokeXBase<ModPackageResult>(
    "app.xbase.packageMod",
    {
      sourcePath,
      ...(outputPath?.trim() ? { outputPath: outputPath.trim() } : {}),
    },
    600000,
  )
}

export async function pickDirectory(): Promise<string | null> {
  const result = await invokeXBase<{ path: string | null }>(
    "app.xbase.pickFolder",
    {},
    600000,
  )
  const path = result.path?.trim()
  return path ? path : null
}

export async function pickGameDirectory(): Promise<string | null> {
  return pickDirectory()
}

export async function pickExecutable(): Promise<string | null> {
  const result = await invokeXBase<{ path: string | null }>(
    "app.xbase.pickFile",
    {},
    600000,
  )
  return result.path?.trim() || null
}

export async function confirmAction(
  title: string,
  message: string,
): Promise<boolean> {
  if (!initializeKasumiBridge()) {
    return window.confirm(`${title}\n\n${message}`)
  }
  try {
    const result = await KSM.dialog.confirm({ title, message })
    return result.confirmed
  } catch {
    return window.confirm(`${title}\n\n${message}`)
  }
}

export async function beginWindowDrag(): Promise<void> {
  if (!initializeKasumiBridge()) {
    return
  }
  await KSM.window.startDragging()
}

export async function minimizeWindow(): Promise<void> {
  if (!initializeKasumiBridge()) {
    return
  }
  await KSM.window.minimize()
}

export async function closeWindow(): Promise<void> {
  if (!initializeKasumiBridge()) {
    return
  }
  await KSM.window.close()
}

export async function readWindowState(): Promise<{
  maximized: boolean
} | null> {
  if (!initializeKasumiBridge()) {
    return null
  }
  try {
    const state = await KSM.window.getState()
    return { maximized: state.maximized }
  } catch {
    return null
  }
}

export function onWindowStateChanged(
  listener: (maximized: boolean) => void,
): () => void {
  if (!initializeKasumiBridge()) {
    return () => undefined
  }
  return kasumiWindow.onStateChanged((payload) => {
    listener(payload.state.maximized)
  })
}

export async function getPendingDeepLink(): Promise<string | null> {
  if (!initializeKasumiBridge()) {
    return null
  }
  const result = await KSM.deepLinks.getPending()
  const url = result.url?.trim() ?? ""
  return url || null
}

export function onDeepLinkReceived(
  listener: (url: string) => void,
): () => void {
  if (!initializeKasumiBridge()) {
    return () => undefined
  }
  return KSM.deepLinks.onReceived((payload) => {
    const url = payload.url?.trim() ?? ""
    if (url) {
      listener(url)
    }
  })
}

export async function getRuntimeInfo(): Promise<RuntimeInfo> {
  const record = (value: Record<string, unknown>) => {
    if (typeof window !== "undefined") {
      ;(window as unknown as Record<string, unknown>).__XBASE_RUNTIME__ = value
    }
  }
  if (!initializeKasumiBridge()) {
    const fallback: RuntimeInfo = {
      available: false,
      platform: "浏览器预览",
      appVersion: "—",
      commandCount: 0,
    }
    record({ ...fallback, reason: "bridge-unavailable" })
    return fallback
  }
  try {
    const [capabilities, info] = await Promise.all([
      KSM.get(),
      KSM.app.getInfo(),
    ])
    const result: RuntimeInfo = {
      available: true,
      platform: capabilities.platform,
      appVersion: info.version,
      commandCount: capabilities.commands.length,
    }
    record({ ...result, reason: "ok" })
    return result
  } catch (error) {
    record({
      available: false,
      reason: "error",
      error: error instanceof Error ? error.message : String(error),
    })
    throw error
  }
}

export function formatError(error: unknown): string {
  if (error instanceof Error) {
    const code =
      "code" in error && typeof error.code === "string" ? error.code : ""
    return code ? `${code}: ${error.message}` : error.message
  }
  return String(error)
}
