export const GAME_TYPES = [
  "gtaiii",
  "gtaiii_de",
  "gtavc",
  "gtavc_de",
  "gtasa",
  "gtasa_de",
  "gtaiv",
  "gtav",
  "gtav_de",
  "gtalcs",
  "gtavcs",
  "gtacw",
  "gtaadvance",
  "gtavi_pc_for_xbox",
  "custom",
] as const

export type GameType = (typeof GAME_TYPES)[number]

export type GameFamily =
  | "III"
  | "VC"
  | "SA"
  | "IV"
  | "V"
  | "LCS"
  | "VCS"
  | "CW"
  | "ADVANCE"
  | "VI"
  | "CUSTOM"

export interface GameTypeMeta {
  type: GameType
  label: string
  short: string
  family: GameFamily
  description: string
  cover: string | null
  icon: string | null
  executableNames: string[]
  executableLabel: string
  directoryHints: string[]
  usesVictory: boolean
}

const COVER_ROOT = "/games/cover"
const ICON_ROOT = "/games/icon"

export const GAME_TYPE_META: Record<GameType, GameTypeMeta> = {
  gtaiii: {
    type: "gtaiii",
    label: "GTA III",
    short: "III",
    family: "III",
    description: "自由城 · 2001",
    cover: `${COVER_ROOT}/gtaiii_de.webp`,
    icon: `${ICON_ROOT}/gta3.ico`,
    executableNames: ["gta3.exe"],
    executableLabel: "gta3.exe",
    directoryHints: ["gta iii", "gta 3", "grand theft auto iii", "grand theft auto 3"],
    usesVictory: false,
  },
  gtaiii_de: {
    type: "gtaiii_de",
    label: "GTA III（重置版）",
    short: "III 重置",
    family: "III",
    description: "自由城 · 2001",
    cover: `${COVER_ROOT}/gtaiii_de.webp`,
    icon: `${ICON_ROOT}/gta3.ico`,
    executableNames: ["gta3.exe"],
    executableLabel: "gta3.exe",
    directoryHints: [
      "gta iii de",
      "gta 3 de",
      "gta iii definitive",
      "gta iii remastered",
      "gta trilogy",
    ],
    usesVictory: false,
  },
  gtavc: {
    type: "gtavc",
    label: "GTA Vice City",
    short: "VC",
    family: "VC",
    description: "罪恶都市 · 1986",
    cover: `${COVER_ROOT}/gtavc.webp`,
    icon: `${ICON_ROOT}/gtavc.ico`,
    executableNames: ["gta-vc.exe", "gta_vc.exe"],
    executableLabel: "gta-vc.exe",
    directoryHints: ["vice city", "gtavc", "gta vc"],
    usesVictory: false,
  },
  gtavc_de: {
    type: "gtavc_de",
    label: "GTA Vice City（重置版）",
    short: "VC 重置",
    family: "VC",
    description: "罪恶都市 · 1986",
    cover: `${COVER_ROOT}/gtavc_de.webp`,
    icon: `${ICON_ROOT}/gtavc.ico`,
    executableNames: ["gtavc.exe", "gta-vc.exe", "gta_vc.exe"],
    executableLabel: "GTAVC.exe",
    directoryHints: [
      "vice city de",
      "gtavc de",
      "vice city definitive",
      "vice city remastered",
      "gta trilogy",
    ],
    usesVictory: false,
  },
  gtasa: {
    type: "gtasa",
    label: "GTA San Andreas",
    short: "SA",
    family: "SA",
    description: "圣安地列斯 · 1992",
    cover: `${COVER_ROOT}/gtasa.webp`,
    icon: `${ICON_ROOT}/gtasa.jpg`,
    executableNames: ["gta-sa.exe", "gta_sa.exe"],
    executableLabel: "gta-sa.exe",
    directoryHints: ["san andreas", "gtasa", "gta sa"],
    usesVictory: false,
  },
  gtasa_de: {
    type: "gtasa_de",
    label: "GTA San Andreas（重置版）",
    short: "SA 重置",
    family: "SA",
    description: "圣安地列斯 · 1992",
    cover: `${COVER_ROOT}/gtasa_de.webp`,
    icon: `${ICON_ROOT}/gtasa.jpg`,
    executableNames: ["gtasa.exe", "gta-sa.exe", "gta_sa.exe"],
    executableLabel: "GTASA.exe",
    directoryHints: [
      "san andreas de",
      "gtasa de",
      "san andreas definitive",
      "san andreas remastered",
      "gta trilogy",
    ],
    usesVictory: false,
  },
  gtaiv: {
    type: "gtaiv",
    label: "GTA IV",
    short: "IV",
    family: "IV",
    description: "自由城 · 2008",
    cover: `${COVER_ROOT}/gtaiv.jpg`,
    icon: `${ICON_ROOT}/gtaiv.png`,
    executableNames: ["gtaiv.exe", "gta4.exe", "eflc.exe"],
    executableLabel: "GTAIV.exe",
    directoryHints: ["gta iv", "gta 4", "grand theft auto iv", "episodes from liberty city"],
    usesVictory: false,
  },
  gtav: {
    type: "gtav",
    label: "GTA V",
    short: "V",
    family: "V",
    description: "洛圣都 · 2013",
    cover: `${COVER_ROOT}/gtav.jpg`,
    icon: `${ICON_ROOT}/gtav.png`,
    executableNames: ["gta5.exe"],
    executableLabel: "GTA5.exe",
    directoryHints: ["gta v", "gta 5", "grand theft auto v", "grand theft auto 5"],
    usesVictory: false,
  },
  gtav_de: {
    type: "gtav_de",
    label: "GTA V（增强版）",
    short: "V 增强",
    family: "V",
    description: "洛圣都 · 2013",
    cover: `${COVER_ROOT}/gtav.jpg`,
    icon: `${ICON_ROOT}/gtav.png`,
    executableNames: ["gta5_enhanced.exe", "gta5.exe"],
    executableLabel: "GTA5_Enhanced.exe",
    directoryHints: [
      "gta v de",
      "gta 5 de",
      "gta v enhanced",
      "gta 5 enhanced",
      "enhanced",
    ],
    usesVictory: false,
  },
  gtalcs: {
    type: "gtalcs",
    label: "GTA Liberty City Stories",
    short: "LCS",
    family: "LCS",
    description: "自由城故事 · 2005",
    cover: `${COVER_ROOT}/gtalcs.webp`,
    icon: `${ICON_ROOT}/gtalcs.webp`,
    executableNames: ["gta-lcs.exe", "gtalcs.exe"],
    executableLabel: "gta-lcs.exe",
    directoryHints: ["liberty city stories", "gtalcs", "gta lcs"],
    usesVictory: false,
  },
  gtavcs: {
    type: "gtavcs",
    label: "GTA Vice City Stories",
    short: "VCS",
    family: "VCS",
    description: "罪恶都市传奇 · 1984",
    cover: `${COVER_ROOT}/gtavcs.webp`,
    icon: `${ICON_ROOT}/gtavc.ico`,
    executableNames: ["gta-vcs.exe", "gtavcs.exe"],
    executableLabel: "gta-vcs.exe",
    directoryHints: [
      "vice city stories",
      "gtavcs",
      "gta vcs",
      "罪恶都市传奇",
    ],
    usesVictory: false,
  },
  gtacw: {
    type: "gtacw",
    label: "GTA Chinatown Wars",
    short: "CW",
    family: "CW",
    description: "血战唐人街 · 2009",
    cover: `${COVER_ROOT}/gta_cw.webp`,
    icon: `${ICON_ROOT}/rockstar.ico`,
    executableNames: ["gtacw.exe", "gta-ctw.exe"],
    executableLabel: "gtacw.exe",
    directoryHints: [
      "chinatown wars",
      "gtacw",
      "gta cw",
      "血战唐人街",
    ],
    usesVictory: false,
  },
  gtaadvance: {
    type: "gtaadvance",
    label: "GTA Advance",
    short: "Advance",
    family: "ADVANCE",
    description: "前进 · 2004",
    cover: `${COVER_ROOT}/gta_advance.webp`,
    icon: `${ICON_ROOT}/rockstar.ico`,
    executableNames: ["gtaadvance.exe", "gta-advance.exe"],
    executableLabel: "gtaadvance.exe",
    directoryHints: ["gta advance", "gtaadvance", "gta 前进", "前进"],
    usesVictory: false,
  },
  gtavi_pc_for_xbox: {
    type: "gtavi_pc_for_xbox",
    label: "GTA VI（Xbox 移植版）",
    short: "VI Xbox",
    family: "VI",
    description: "罪恶都市 · 雷奥尼达",
    cover: `${COVER_ROOT}/gtavi.webp`,
    icon: `${ICON_ROOT}/gtavi.webp`,
    executableNames: ["game_scarlett_master.exe"],
    executableLabel: "game_scarlett_master.exe",
    directoryHints: ["gta vi", "gta 6", "gta6", "scarlett"],
    usesVictory: true,
  },
  custom: {
    type: "custom",
    label: "自定义",
    short: "自定义",
    family: "CUSTOM",
    description: "手动配置的可执行程序",
    cover: null,
    icon: null,
    executableNames: [],
    executableLabel: "任意可执行文件",
    directoryHints: [],
    usesVictory: false,
  },
}

export const SELECTABLE_GAME_TYPES: GameType[] = [...GAME_TYPES]

export function isGameType(value: unknown): value is GameType {
  return (
    typeof value === "string" &&
    (GAME_TYPES as readonly string[]).includes(value)
  )
}

export function getGameTypeMeta(type: GameType): GameTypeMeta {
  return GAME_TYPE_META[type] ?? GAME_TYPE_META.custom
}

export function isGta6Type(type: GameType): boolean {
  return type === "gtavi_pc_for_xbox"
}

export function isGta5Type(type: GameType): boolean {
  return type === "gtav" || type === "gtav_de"
}

export function isUnrealDefinitiveType(type: GameType): boolean {
  return type === "gtasa_de" || type === "gtaiii_de" || type === "gtavc_de"
}

export function usesVictoryRuntime(type: GameType): boolean {
  return getGameTypeMeta(type).usesVictory
}

export function gameTypeLabel(type: GameType): string {
  return getGameTypeMeta(type).label
}

export function gameTypeShort(type: GameType): string {
  return getGameTypeMeta(type).short
}

export function gameTypeCover(type: GameType): string | null {
  return getGameTypeMeta(type).cover
}

export function gameTypeIcon(type: GameType): string | null {
  return getGameTypeMeta(type).icon
}

function baseTypeForExecutable(executableName: string): GameType | null {
  const name = executableName.trim().toLowerCase()
  if (!name) {
    return null
  }
  if (name === "gta3.exe") {
    return "gtaiii"
  }
  if (name === "gtavc.exe" || name === "gta-vc.exe" || name === "gta_vc.exe") {
    return "gtavc"
  }
  if (name === "gtasa.exe" || name === "gta-sa.exe" || name === "gta_sa.exe") {
    return "gtasa"
  }
  if (name === "gtaiv.exe" || name === "gta4.exe" || name === "eflc.exe") {
    return "gtaiv"
  }
  if (name === "gta5.exe" || name === "gta5_enhanced.exe") {
    return "gtav"
  }
  if (name === "gta-lcs.exe" || name === "gtalcs.exe") {
    return "gtalcs"
  }
  if (name === "gta-vcs.exe" || name === "gtavcs.exe") {
    return "gtavcs"
  }
  if (name === "gtacw.exe" || name === "gta-ctw.exe") {
    return "gtacw"
  }
  if (name === "game_scarlett_master.exe") {
    return "gtavi_pc_for_xbox"
  }
  return null
}

function looksRemastered(value: string): boolean {
  const normalized = value.toLowerCase()
  return (
    normalized.includes("_de") ||
    normalized.includes("-de") ||
    normalized.includes(" de ") ||
    normalized.endsWith(" de") ||
    normalized.includes("definitive") ||
    normalized.includes("remaster") ||
    normalized.includes("enhanced") ||
    normalized.includes("决定版") ||
    normalized.includes("重置版") ||
    normalized.includes("增强版")
  )
}

function withRemasterVariant(type: GameType, remastered: boolean): GameType {
  if (!remastered) {
    return type
  }
  if (type === "gtaiii") {
    return "gtaiii_de"
  }
  if (type === "gtavc") {
    return "gtavc_de"
  }
  if (type === "gtasa") {
    return "gtasa_de"
  }
  if (type === "gtav") {
    return "gtav_de"
  }
  return type
}

function baseTypeForDirectory(path: string): GameType | null {
  const normalized = path.toLowerCase()
  const ordered: GameType[] = [
    "gtavcs",
    "gtacw",
    "gtaadvance",
    "gtavc",
    "gtasa",
    "gtalcs",
    "gtaiii",
    "gtaiv",
    "gtavi_pc_for_xbox",
    "gtav",
  ]
  for (const type of ordered) {
    const meta = GAME_TYPE_META[type]
    if (
      meta.directoryHints.some((hint) => normalized.includes(hint)) ||
      normalized.includes(type)
    ) {
      return type
    }
  }
  return null
}

export function inferGameType(
  path: string,
  executable = "",
): GameType {
  const executableName =
    executable.trim().split(/[\\/]/).pop()?.toLowerCase() ?? ""
  const base =
    baseTypeForExecutable(executableName) ?? baseTypeForDirectory(path)
  if (!base) {
    return "custom"
  }
  const remastered = looksRemastered(path) || looksRemastered(executable)
  return withRemasterVariant(base, remastered)
}

export function executableForType(type: GameType): string {
  return getGameTypeMeta(type).executableLabel
}
