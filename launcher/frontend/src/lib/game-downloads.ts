import { KSM } from "kasumi-bridge"

import { getGameTypeMeta, type GameType } from "@/lib/game-types"
import { initializeKasumiBridge } from "@/lib/runtime"

const GAME_DOWNLOAD_API = "https://api.miomoe.cn/xbase/games/downlaod/list"
const GAME_DOWNLOAD_PREVIEW = "/xbase/games/downlaod/list"
const GTAMODX_GAME_ROOT = "https://gtamodx.com/game"

export type GameDownloadSourceKind =
  | "quark"
  | "xunlei"
  | "baidu"
  | "pan123"
  | "gtamodx"
  | "github"
  | "other"

export interface GameDownloadSource {
  kind: GameDownloadSourceKind
  label: string
  url: string
}

export interface GameDownloadItem {
  id: string
  type: GameType
  title: string
  subtitle: string
  description: string
  tags: string[]
  sizeLabel: string
  sources: GameDownloadSource[]
  cover: string | null
  icon: string | null
}

export interface GameDownloadCategory {
  id: string
  name: string
  description: string
  tags: string[]
  games: GameDownloadItem[]
}

export interface GameDownloadResult {
  categories: GameDownloadCategory[]
  totalGames: number
  degraded: boolean
  message?: string
}

const LINK_META: Record<
  string,
  { kind: GameDownloadSourceKind; label: string; order: number }
> = {
  quark: { kind: "quark", label: "夸克网盘", order: 1 },
  xunlei: { kind: "xunlei", label: "迅雷网盘", order: 2 },
  baidu: { kind: "baidu", label: "百度网盘", order: 3 },
  pan123: { kind: "pan123", label: "123 网盘", order: 4 },
}

function recordValue(value: unknown): Record<string, unknown> | null {
  return value && typeof value === "object" && !Array.isArray(value)
    ? (value as Record<string, unknown>)
    : null
}

function stringValue(value: unknown): string {
  if (typeof value === "string") {
    return value.trim()
  }
  if (typeof value === "number" && Number.isFinite(value)) {
    return String(value)
  }
  return ""
}

function stringList(value: unknown): string[] {
  return Array.isArray(value)
    ? value.map((entry) => stringValue(entry)).filter(Boolean)
    : []
}

function parseResponseBody(body: unknown): unknown {
  if (typeof body === "string") {
    return body.trim() ? (JSON.parse(body) as unknown) : null
  }
  if (body && typeof body === "object") {
    const payload = body as Record<string, unknown>
    if (payload.kind === "json") {
      return payload.value
    }
    if (payload.kind === "text" && typeof payload.text === "string") {
      return payload.text.trim() ? (JSON.parse(payload.text) as unknown) : null
    }
    if (payload.kind === "empty") {
      return null
    }
  }
  return body
}

function isDefinitive(text: string): boolean {
  return (
    text.includes("决定版") ||
    text.includes("重制") ||
    text.includes("重置") ||
    text.includes("definitive") ||
    text.includes("remaster") ||
    text.includes("enhanced") ||
    text.includes("增强")
  )
}

function isMobile(text: string): boolean {
  return (
    text.includes("手机") ||
    text.includes("移动端") ||
    text.includes("mobile")
  )
}

function detectDownloadType(name: string, tags: string[]): GameType {
  const text = `${name} ${tags.join(" ")}`.toLowerCase()
  if (
    text.includes("gta6") ||
    text.includes("gta vi") ||
    text.includes("gta 6")
  ) {
    return "gtavi_pc_for_xbox"
  }
  // 外传标题里含有城市名，需先于正传匹配。
  if (
    text.includes("血战唐人街") ||
    text.includes("chinatown") ||
    /\bctw\b/.test(text)
  ) {
    return "gtacw"
  }
  if (text.includes("前进") || text.includes("advance")) {
    return "gtaadvance"
  }
  if (
    text.includes("罪恶都市传奇") ||
    text.includes("vice city stories") ||
    /\bvcs\b/.test(text)
  ) {
    return "gtavcs"
  }
  if (
    text.includes("自由城故事") ||
    text.includes("liberty city stories") ||
    /\blcs\b/.test(text)
  ) {
    return "gtalcs"
  }
  if (text.includes("圣安地列斯") || text.includes("san andreas")) {
    return isDefinitive(text) ? "gtasa_de" : "gtasa"
  }
  if (text.includes("罪恶都市") || text.includes("vice city")) {
    return isDefinitive(text) ? "gtavc_de" : "gtavc"
  }
  if (
    text.includes("gta3") ||
    text.includes("gta iii") ||
    text.includes("gta 3") ||
    text.includes("gta三") ||
    text.includes("自由城")
  ) {
    return isDefinitive(text) ? "gtaiii_de" : "gtaiii"
  }
  if (
    text.includes("gta4") ||
    text.includes("gta iv") ||
    text.includes("gta 4")
  ) {
    return "gtaiv"
  }
  if (
    text.includes("gta5") ||
    text.includes("gta v") ||
    text.includes("gta 5")
  ) {
    return "gtav"
  }
  return "custom"
}

const MOBILE_COVER: Partial<Record<GameType, string>> = {
  gtasa: "/games/icon/gtasa_mobile.webp",
  gtavc: "/games/icon/gtavc_mobile.webp",
  gtaiii: "/games/icon/gtaiii_mobile.webp",
}

function resolveMedia(
  type: GameType,
  name: string,
  tags: string[],
): { cover: string | null; icon: string | null } {
  const meta = getGameTypeMeta(type)
  const text = `${name} ${tags.join(" ")}`.toLowerCase()
  if (text.includes("速通")) {
    return { cover: "/games/cover/gtavc_speedrun.webp", icon: meta.icon }
  }
  if (isMobile(text) && MOBILE_COVER[type]) {
    return { cover: MOBILE_COVER[type] ?? meta.cover, icon: meta.icon }
  }
  return { cover: meta.cover, icon: meta.icon }
}

function parseLinks(value: unknown): GameDownloadSource[] {
  const record = recordValue(value)
  if (!record) {
    return []
  }
  const resolved: Array<GameDownloadSource & { order: number }> = []
  for (const [key, raw] of Object.entries(record)) {
    const url = stringValue(raw)
    if (!url) {
      continue
    }
    const meta = LINK_META[key]
    resolved.push({
      kind: meta?.kind ?? "other",
      label: meta?.label ?? key,
      url,
      order: meta?.order ?? 99,
    })
  }
  return resolved
    .sort((left, right) => left.order - right.order)
    .map(({ order: _order, ...source }) => source)
}

function buildItem(
  raw: Record<string, unknown>,
  categoryId: string,
): GameDownloadItem | null {
  const title = stringValue(raw.name)
  if (!title) {
    return null
  }
  const id = stringValue(raw.id) || `${categoryId}-${title}`
  const tags = stringList(raw.tags)
  const type = detectDownloadType(title, tags)
  const media = resolveMedia(type, title, tags)
  const platform = stringValue(raw.platform)
  const edition = stringValue(raw.edition)
  const subtitle = [platform, edition].filter(Boolean).join(" · ")
  return {
    id,
    type,
    title,
    subtitle: subtitle || stringValue(raw.language),
    description: stringValue(raw.description),
    tags,
    sizeLabel: stringValue(raw.size) || "体积未知",
    sources: parseLinks(raw.downloadLinks),
    cover: media.cover,
    icon: media.icon,
  }
}

async function requestDownloadList(): Promise<unknown> {
  if (!initializeKasumiBridge()) {
    const response = await fetch(GAME_DOWNLOAD_PREVIEW, {
      headers: { Accept: "application/json" },
    })
    if (!response.ok) {
      throw new Error(`下载接口返回 ${response.status}`)
    }
    const text = await response.text()
    return text.trim() ? (JSON.parse(text) as unknown) : null
  }
  const response = await KSM.http.request({
    url: GAME_DOWNLOAD_API,
    method: "GET",
    headers: [{ name: "Accept", value: "application/json" }],
    timeoutMs: 20000,
  })
  if (response.status < 200 || response.status >= 300) {
    throw new Error(`下载接口返回 ${response.status}`)
  }
  return parseResponseBody(response.body)
}

function parseCategories(payload: unknown): GameDownloadCategory[] {
  const root = recordValue(payload)
  const data = recordValue(root?.data)
  const rawCategories = Array.isArray(data?.categories) ? data.categories : []
  const categories: GameDownloadCategory[] = []
  for (const entry of rawCategories) {
    const category = recordValue(entry)
    if (!category) {
      continue
    }
    const id = stringValue(category.id) || `category-${categories.length}`
    const rawGames = Array.isArray(category.games) ? category.games : []
    const games = rawGames
      .map((game) => buildItem(recordValue(game) ?? {}, id))
      .filter((game): game is GameDownloadItem => Boolean(game))
    if (games.length === 0) {
      continue
    }
    categories.push({
      id,
      name: stringValue(category.name) || "未命名分类",
      description: stringValue(category.description),
      tags: stringList(category.tags),
      games,
    })
  }
  return categories
}

function fallbackItem(
  type: GameType,
  title: string,
  subtitle: string,
  sizeLabel: string,
  slug: string,
): GameDownloadItem {
  const meta = getGameTypeMeta(type)
  return {
    id: `fallback-${type}`,
    type,
    title,
    subtitle,
    description: "下载源暂不可用，可稍后重试或前往 GTAMODX 获取。",
    tags: [meta.short],
    sizeLabel,
    sources: [
      {
        kind: "gtamodx",
        label: "GTAMODX",
        url: `${GTAMODX_GAME_ROOT}/${slug}`,
      },
    ],
    cover: meta.cover,
    icon: meta.icon,
  }
}

function fallbackCategories(): GameDownloadCategory[] {
  return [
    {
      id: "fallback",
      name: "推荐下载",
      description: "下载接口暂不可用，以下为常用作品入口。",
      tags: ["离线备用"],
      games: [
        fallbackItem(
          "gtavi_pc_for_xbox",
          "GTA VI（Xbox 移植版）",
          "罪恶都市 · 雷奥尼达",
          "需要单独游戏文件",
          "Grand-Theft-Auto-VI",
        ),
        fallbackItem(
          "gtaiv",
          "GTA IV",
          "自由城 · 2008",
          "约 20 GB",
          "Grand-Theft-Auto-IV",
        ),
        fallbackItem(
          "gtav",
          "GTA V",
          "洛圣都 · 2013",
          "约 106 GB",
          "Grand-Theft-Auto-V",
        ),
        fallbackItem(
          "gtasa",
          "GTA San Andreas",
          "圣安地列斯 · 1992",
          "约 4 GB",
          "Grand-Theft-Auto-San-Andreas",
        ),
        fallbackItem(
          "gtavc",
          "GTA Vice City",
          "罪恶都市 · 1986",
          "约 1.2 GB",
          "Grand-Theft-Auto-Vice-City",
        ),
        fallbackItem(
          "gtaiii",
          "GTA III",
          "自由城 · 2001",
          "约 680 MB",
          "Grand-Theft-Auto-III",
        ),
        fallbackItem(
          "gtalcs",
          "GTA Liberty City Stories",
          "自由城故事 · 2005",
          "约 1.2 GB",
          "Grand-Theft-Auto-Liberty-City-Stories",
        ),
        fallbackItem(
          "gtavcs",
          "GTA Vice City Stories",
          "罪恶都市传奇 · 1984",
          "约 800 MB",
          "Grand-Theft-Auto-Vice-City-Stories",
        ),
        fallbackItem(
          "gtacw",
          "GTA Chinatown Wars",
          "血战唐人街 · 2009",
          "约 700 MB",
          "Grand-Theft-Auto-Chinatown-Wars",
        ),
      ],
    },
  ]
}

export async function fetchGameDownloads(): Promise<GameDownloadResult> {
  try {
    const categories = parseCategories(await requestDownloadList())
    if (categories.length === 0) {
      throw new Error("下载接口没有返回可用数据。")
    }
    const totalGames = categories.reduce(
      (sum, category) => sum + category.games.length,
      0,
    )
    return { categories, totalGames, degraded: false }
  } catch (error) {
    const categories = fallbackCategories()
    const totalGames = categories.reduce(
      (sum, category) => sum + category.games.length,
      0,
    )
    return {
      categories,
      totalGames,
      degraded: true,
      message: error instanceof Error ? error.message : String(error),
    }
  }
}

export async function openDownloadSource(url: string): Promise<void> {
  if (!initializeKasumiBridge()) {
    window.open(url, "_blank", "noopener,noreferrer")
    return
  }
  const result = await KSM.shell.openExternal({ url })
  if (!result.opened) {
    throw new Error("系统浏览器没有接受这个链接。")
  }
}
