import { KSM } from "kasumi-bridge"

import { initializeKasumiBridge } from "@/lib/runtime"

const MOD_API_URL = "https://api.miomoe.cn/modx/mods"
const MOD_API_PREVIEW_URL = "/modx/mods"
const MOD_SITE_URL = "https://gtamodx.com"

export const MOD_CATEGORIES = [
  { value: "", label: "全部分类" },
  { value: "plugins", label: "插件与脚本" },
  { value: "vehicles", label: "载具" },
  { value: "skins", label: "人物与皮肤" },
  { value: "maps", label: "地图" },
  { value: "main", label: "主程序与汉化" },
  { value: "tools", label: "工具" },
] as const

export const MOD_GAMES = [
  { value: "", label: "全部作品" },
  { value: "Grand-Theft-Auto-Vice-City", label: "罪恶都市" },
  { value: "Grand-Theft-Auto-San-Andreas", label: "圣安地列斯" },
  { value: "Grand-Theft-Auto-III", label: "GTA III" },
  { value: "Grand-Theft-Auto-Liberty-City-Stories", label: "自由城故事" },
] as const

export const MOD_PAGE_SIZES = [6, 12, 20] as const

export type ModCategory = {
  name: string
  slug: string
}

export type ModAuthor = {
  name: string
}

export type ModCatalogItem = {
  id: string
  shortId: string
  slug: string | null
  title: string
  summary: string | null
  coverImage: string | null
  author: ModAuthor | null
  originalAuthor: string | null
  reposted: boolean
  category: ModCategory | null
  game: string | null
  downloads: number
  views: number
  likes: number
  comments: number
}

export type ModCatalogPagination = {
  page: number
  limit: number
  total: number
  totalPages: number
}

export type ModCatalogPage = {
  items: ModCatalogItem[]
  pagination: ModCatalogPagination
}

export type ModSearchResult = {
  title: string
  url: string
  slug: string
  coverImage: string | null
  summary: string
  game: string | null
}

export type ModCatalogQuery = {
  page: number
  limit: number
  category: string
  game: string
}

function recordValue(value: unknown): Record<string, unknown> | null {
  return value && typeof value === "object" && !Array.isArray(value)
    ? (value as Record<string, unknown>)
    : null
}

function stringValue(value: unknown, fallback = ""): string {
  return typeof value === "string" ? value : fallback
}

function nullableString(value: unknown): string | null {
  return typeof value === "string" && value.trim() ? value : null
}

function numberValue(value: unknown, fallback = 0): number {
  return typeof value === "number" && Number.isFinite(value) ? value : fallback
}

function normalizeCategory(value: unknown): ModCategory | null {
  const source = recordValue(value)
  if (!source) {
    return null
  }
  const name = stringValue(source.name).trim()
  const slug = stringValue(source.slug).trim()
  return name ? { name, slug } : null
}

function normalizeAuthor(value: unknown): ModAuthor | null {
  const source = recordValue(value)
  if (!source) {
    return null
  }
  const name = stringValue(source.name).trim()
  return name ? { name } : null
}

function normalizeItem(value: unknown): ModCatalogItem | null {
  const source = recordValue(value)
  if (!source) {
    return null
  }
  const id = stringValue(source.id).trim()
  const title = stringValue(source.title).trim()
  if (!id || !title) {
    return null
  }
  return {
    id,
    shortId: stringValue(source.short_id).trim(),
    slug: nullableString(source.slug),
    title,
    summary: nullableString(source.summary),
    coverImage: nullableString(source.cover_image),
    author: normalizeAuthor(source.author),
    originalAuthor: nullableString(source.original_author),
    reposted: source.reposted === true,
    category: normalizeCategory(source.category),
    game: nullableString(source.game),
    downloads: numberValue(source.downloads),
    views: numberValue(source.views),
    likes: numberValue(source.like_count),
    comments: numberValue(source.comments_count),
  }
}

function normalizePayload(value: unknown): ModCatalogPage {
  const payload = recordValue(value)
  if (!payload || payload.success !== true) {
    throw new Error(
      stringValue(payload?.message, "MOD 接口没有返回有效数据。"),
    )
  }
  const data = recordValue(payload.data)
  const pagination = recordValue(data?.pagination)
  if (!data || !Array.isArray(data.items) || !pagination) {
    throw new Error("MOD 接口返回的数据结构不完整。")
  }
  return {
    items: data.items
      .map(normalizeItem)
      .filter((item): item is ModCatalogItem => item !== null),
    pagination: {
      page: Math.max(1, numberValue(pagination.page, 1)),
      limit: Math.max(1, numberValue(pagination.limit, 12)),
      total: Math.max(0, numberValue(pagination.total)),
      totalPages: Math.max(0, numberValue(pagination.total_pages)),
    },
  }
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
  }
  throw new Error("MOD 接口返回了无法解析的响应。")
}

function responseText(body: unknown): string {
  if (typeof body === "string") {
    return body
  }
  if (body && typeof body === "object") {
    const payload = body as Record<string, unknown>
    if (payload.kind === "text" && typeof payload.text === "string") {
      return payload.text
    }
    if (payload.kind === "json") {
      return JSON.stringify(payload.value)
    }
  }
  throw new Error("搜索接口返回了无法解析的响应。")
}

function parseSearchResults(html: string): ModSearchResult[] {
  const document = new DOMParser().parseFromString(html, "text/html")
  const results: ModSearchResult[] = []
  const seen = new Set<string>()

  for (const anchor of document.querySelectorAll<HTMLAnchorElement>(
    'a[href^="/mods/"]',
  )) {
    const href = anchor.getAttribute("href")?.trim() ?? ""
    if (!href || href === "/mods" || seen.has(href)) {
      continue
    }
    const title =
      anchor.querySelector("h3")?.textContent?.trim() ||
      anchor.querySelector("img[alt]")?.getAttribute("alt")?.trim() ||
      ""
    if (!title) {
      continue
    }
    const summary =
      anchor.querySelector("p")?.textContent?.trim() ?? ""
    const cover =
      anchor.querySelector("img[src]")?.getAttribute("src") ?? null
    const game =
      Array.from(anchor.querySelectorAll("img[alt]"))
        .map((image) => image.getAttribute("alt")?.trim() ?? "")
        .find(
          (name) =>
            name !== title &&
            /GTA|圣安地列斯|罪恶都市|Vice City|San Andreas/i.test(name),
        ) ?? null
    results.push({
      title,
      url: new URL(href, MOD_SITE_URL).href,
      slug: href.replace(/^\/mods\//, ""),
      coverImage: cover ? new URL(cover, MOD_SITE_URL).href : null,
      summary,
      game,
    })
    seen.add(href)
    if (results.length >= 24) {
      break
    }
  }

  return results
}

function queryString(query: ModCatalogQuery): string {
  const params = new URLSearchParams({
    page: String(query.page),
    limit: String(query.limit),
  })
  if (query.game) {
    params.set("game", query.game)
  }
  if (query.category) {
    params.set("type", query.category)
  }
  return params.toString()
}

export async function fetchModCatalog(
  query: ModCatalogQuery,
): Promise<ModCatalogPage> {
  const suffix = queryString(query)
  if (!initializeKasumiBridge()) {
    const response = await fetch(`${MOD_API_PREVIEW_URL}?${suffix}`, {
      headers: { Accept: "application/json" },
    })
    if (!response.ok) {
      throw new Error(`MOD 接口请求失败（HTTP ${response.status}）。`)
    }
    return normalizePayload(await response.json())
  }

  const response = await KSM.http.request({
    url: `${MOD_API_URL}?${suffix}`,
    method: "GET",
    timeoutMs: 20000,
  })
  if (response.status < 200 || response.status >= 300) {
    throw new Error(`MOD 接口请求失败（HTTP ${response.status}）。`)
  }
  return normalizePayload(parseResponseBody(response.body))
}

export async function searchMods(query: string): Promise<ModSearchResult[]> {
  const trimmed = query.trim()
  if (!trimmed) {
    return []
  }
  const path = `/search/mods?q=${encodeURIComponent(trimmed)}`
  let html: string
  if (!initializeKasumiBridge()) {
    const response = await fetch(`/gtamodx${path}`, {
      headers: { Accept: "text/html" },
    })
    if (!response.ok) {
      throw new Error(`MOD 搜索请求失败（HTTP ${response.status}）。`)
    }
    html = await response.text()
  } else {
    const response = await KSM.http.request({
      url: `${MOD_SITE_URL}${path}`,
      method: "GET",
      timeoutMs: 20000,
    })
    if (response.status < 200 || response.status >= 300) {
      throw new Error(`MOD 搜索请求失败（HTTP ${response.status}）。`)
    }
    html = responseText(response.body)
  }
  return parseSearchResults(html)
}

export function modPageUrl(item: ModCatalogItem): string | null {
  const slug = item.slug || item.shortId
  return slug ? `${MOD_SITE_URL}/mods/${encodeURIComponent(slug)}` : null
}

async function openUrl(url: string): Promise<void> {
  if (!initializeKasumiBridge()) {
    window.open(url, "_blank", "noopener,noreferrer")
    return
  }
  const result = await KSM.shell.openExternal({ url })
  if (!result.opened) {
    throw new Error("系统浏览器没有接受这个链接。")
  }
}

export async function openModPage(item: ModCatalogItem): Promise<void> {
  const url = modPageUrl(item)
  if (!url) {
    throw new Error("这个 MOD 没有可打开的详情地址。")
  }
  await openUrl(url)
}

export async function openModSearchResult(
  item: ModSearchResult,
): Promise<void> {
  await openUrl(item.url)
}

export async function openModLibrary(): Promise<void> {
  await openUrl(MOD_SITE_URL)
}
