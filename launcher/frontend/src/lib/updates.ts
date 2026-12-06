import { KSM } from "kasumi-bridge"

import { initializeKasumiBridge } from "@/lib/runtime"

const GTAMODX_API_URL = "https://api.miomoe.cn/modx/mods/xbase_launcher"
const GTAMODX_PREVIEW_URL = "/modx/mods/xbase_launcher"
const GITHUB_RELEASES_API =
  "https://api.github.com/repos/YuiNijika/XBase/releases?per_page=10"
const GITHUB_PREVIEW_URL = "/github/repos/YuiNijika/XBase/releases?per_page=10"
const GITHUB_HEADERS = [
  { name: "Accept", value: "application/vnd.github+json" },
]
const UPDATE_CACHE_KEY = "xbase.update-check.v2"
const UPDATE_CACHE_TTL_MS = 24 * 60 * 60 * 1000

export const UPDATE_PAGE_URL = "https://gtamodx.com/mods/xbase_launcher"
export const GITHUB_RELEASES_PAGE = "https://github.com/YuiNijika/XBase/releases"

export type UpdateCheckStatus =
  | "update"
  | "current"
  | "local-newer"
  | "unavailable"
  | "error"

export interface UpdateCheckResult {
  status: UpdateCheckStatus
  currentVersion: string
  latestVersion: string
  checkedAt: number
  fromCache: boolean
  message?: string
  notes?: string
  githubUrl?: string
  gtamodxUrl?: string
  githubVersion?: string
  gtamodxVersion?: string
}

interface UpdateCacheRecord {
  checkedAt: number
  latestVersion: string
  notes: string
  githubUrl: string
  githubVersion: string
  gtamodxVersion: string
}

function recordValue(value: unknown): Record<string, unknown> | null {
  return value && typeof value === "object" && !Array.isArray(value)
    ? (value as Record<string, unknown>)
    : null
}

function stringValue(value: unknown): string {
  return typeof value === "string" ? value.trim() : ""
}

function versionValue(value: unknown): string {
  if (typeof value === "string") {
    return value.trim()
  }
  if (typeof value === "number" && Number.isFinite(value)) {
    return String(value)
  }
  return ""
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

export function normalizeVersion(value: string): string {
  return value.trim().replace(/^[vV]/, "")
}

export function formatVersionLabel(value: string): string {
  const normalized = normalizeVersion(value)
  return normalized ? `v${normalized}` : "—"
}

function versionParts(value: string): {
  numbers: number[]
  prerelease: string
} {
  const normalized = normalizeVersion(value)
  const [main = "", ...rest] = normalized.split("-")
  return {
    numbers: main
      .split(".")
      .map((part) => Number.parseInt(part.replace(/\D.*$/, ""), 10))
      .map((part) => (Number.isFinite(part) ? part : 0)),
    prerelease: rest.join("-"),
  }
}

function comparePrerelease(left: string, right: string): number {
  if (!left && !right) {
    return 0
  }
  if (!left) {
    return 1
  }
  if (!right) {
    return -1
  }
  const leftParts = left.split(".")
  const rightParts = right.split(".")
  const count = Math.max(leftParts.length, rightParts.length)
  for (let index = 0; index < count; index += 1) {
    const leftPart = leftParts[index] ?? ""
    const rightPart = rightParts[index] ?? ""
    if (leftPart === rightPart) {
      continue
    }
    const leftNumber = Number.parseInt(leftPart, 10)
    const rightNumber = Number.parseInt(rightPart, 10)
    if (Number.isFinite(leftNumber) && Number.isFinite(rightNumber)) {
      return leftNumber > rightNumber ? 1 : -1
    }
    return leftPart.localeCompare(rightPart, "en", { numeric: true })
  }
  return 0
}

export function compareVersions(left: string, right: string): number {
  const leftParts = versionParts(left)
  const rightParts = versionParts(right)
  const count = Math.max(leftParts.numbers.length, rightParts.numbers.length)
  for (let index = 0; index < count; index += 1) {
    const leftNumber = leftParts.numbers[index] ?? 0
    const rightNumber = rightParts.numbers[index] ?? 0
    if (leftNumber !== rightNumber) {
      return leftNumber > rightNumber ? 1 : -1
    }
  }
  return comparePrerelease(leftParts.prerelease, rightParts.prerelease)
}

function buildResult(
  currentVersion: string,
  latestVersion: string,
  checkedAt: number,
  fromCache: boolean,
  extra: {
    message?: string
    notes?: string
    githubUrl?: string
    gtamodxUrl?: string
    githubVersion?: string
    gtamodxVersion?: string
  } = {},
): UpdateCheckResult {
  const comparison = compareVersions(currentVersion, latestVersion)
  return {
    status:
      comparison < 0 ? "update" : comparison > 0 ? "local-newer" : "current",
    currentVersion: normalizeVersion(currentVersion),
    latestVersion: normalizeVersion(latestVersion),
    checkedAt,
    fromCache,
    ...(extra.message ? { message: extra.message } : {}),
    ...(extra.notes ? { notes: extra.notes } : {}),
    ...(extra.githubUrl ? { githubUrl: extra.githubUrl } : {}),
    ...(extra.gtamodxUrl ? { gtamodxUrl: extra.gtamodxUrl } : {}),
    ...(extra.githubVersion ? { githubVersion: extra.githubVersion } : {}),
    ...(extra.gtamodxVersion ? { gtamodxVersion: extra.gtamodxVersion } : {}),
  }
}

function readCache(): UpdateCacheRecord | null {
  try {
    const raw = window.localStorage.getItem(UPDATE_CACHE_KEY)
    if (!raw) {
      return null
    }
    const record = recordValue(JSON.parse(raw) as unknown)
    const checkedAt =
      typeof record?.checkedAt === "number" && Number.isFinite(record.checkedAt)
        ? record.checkedAt
        : 0
    const latestVersion = stringValue(record?.latestVersion)
    if (
      !latestVersion ||
      checkedAt <= 0 ||
      Date.now() - checkedAt > UPDATE_CACHE_TTL_MS
    ) {
      return null
    }
    return {
      checkedAt,
      latestVersion,
      notes: stringValue(record?.notes),
      githubUrl: stringValue(record?.githubUrl),
      githubVersion: stringValue(record?.githubVersion),
      gtamodxVersion: stringValue(record?.gtamodxVersion),
    }
  } catch {
    return null
  }
}

function writeCache(record: UpdateCacheRecord): void {
  try {
    window.localStorage.setItem(UPDATE_CACHE_KEY, JSON.stringify(record))
  } catch {
    // A failed cache write must not block the update check.
  }
}

async function requestJson(
  liveUrl: string,
  previewUrl: string,
  headers: Array<{ name: string; value: string }> = [],
): Promise<{ status: number; payload: unknown }> {
  if (!initializeKasumiBridge()) {
    const response = await fetch(previewUrl, {
      headers: { Accept: "application/json" },
    })
    if (response.status < 200 || response.status >= 300) {
      return { status: response.status, payload: null }
    }
    const text = await response.text()
    return {
      status: response.status,
      payload: text.trim() ? (JSON.parse(text) as unknown) : null,
    }
  }

  const response = await KSM.http.request({
    url: liveUrl,
    method: "GET",
    headers,
    timeoutMs: 20000,
  })
  if (response.status < 200 || response.status >= 300) {
    return { status: response.status, payload: null }
  }
  return {
    status: response.status,
    payload: parseResponseBody(response.body),
  }
}

async function fetchGtamodx(): Promise<{ version: string; notes: string }> {
  try {
    const response = await requestJson(GTAMODX_API_URL, GTAMODX_PREVIEW_URL)
    if (response.status === 404 || !response.payload) {
      return { version: "", notes: "" }
    }
    const root = recordValue(response.payload)
    const data = recordValue(root?.data)
    return {
      version: versionValue(data?.version) || versionValue(root?.version),
      notes: stringValue(data?.description),
    }
  } catch {
    return { version: "", notes: "" }
  }
}

async function fetchGithub(): Promise<{
  version: string
  notes: string
  url: string
}> {
  try {
    const response = await requestJson(
      GITHUB_RELEASES_API,
      GITHUB_PREVIEW_URL,
      GITHUB_HEADERS,
    )
    if (
      response.status < 200 ||
      response.status >= 300 ||
      !Array.isArray(response.payload)
    ) {
      return { version: "", notes: "", url: "" }
    }
    let bestTag = ""
    let bestRelease: Record<string, unknown> | null = null
    for (const entry of response.payload) {
      const release = recordValue(entry)
      const tag = stringValue(release?.tag_name)
      if (!tag) {
        continue
      }
      if (!bestTag || compareVersions(tag, bestTag) > 0) {
        bestTag = tag
        bestRelease = release
      }
    }
    if (!bestTag || !bestRelease) {
      return { version: "", notes: "", url: "" }
    }
    return {
      version: normalizeVersion(bestTag),
      notes: stringValue(bestRelease.body),
      url: stringValue(bestRelease.html_url) || GITHUB_RELEASES_PAGE,
    }
  } catch {
    return { version: "", notes: "", url: "" }
  }
}

async function performCheck(
  currentVersion: string,
  force: boolean,
): Promise<UpdateCheckResult> {
  const normalizedCurrent = normalizeVersion(currentVersion)
  if (!force) {
    const cached = readCache()
    if (cached) {
      return buildResult(
        normalizedCurrent,
        cached.latestVersion,
        cached.checkedAt,
        true,
        {
          notes: cached.notes,
          githubUrl: cached.githubUrl,
          githubVersion: cached.githubVersion,
          gtamodxVersion: cached.gtamodxVersion,
          gtamodxUrl: UPDATE_PAGE_URL,
        },
      )
    }
  }

  const [gtamodx, github] = await Promise.all([fetchGtamodx(), fetchGithub()])
  const candidates = [gtamodx.version, github.version].filter(Boolean)
  if (candidates.length === 0) {
    return {
      status: "unavailable",
      currentVersion: normalizedCurrent,
      latestVersion: "",
      checkedAt: Date.now(),
      fromCache: false,
      message: "版本接口没有返回有效数据（GitHub 与 GTAMODX 均不可用）。",
    }
  }

  let latest = candidates[0]
  for (const candidate of candidates) {
    if (compareVersions(candidate, latest) > 0) {
      latest = candidate
    }
  }

  const checkedAt = Date.now()
  const notes = github.notes || gtamodx.notes
  const githubUrl = github.url || GITHUB_RELEASES_PAGE
  writeCache({
    checkedAt,
    latestVersion: normalizeVersion(latest),
    notes,
    githubUrl,
    githubVersion: normalizeVersion(github.version),
    gtamodxVersion: normalizeVersion(gtamodx.version),
  })

  return buildResult(
    normalizedCurrent,
    latest,
    checkedAt,
    false,
    {
      notes,
      githubUrl,
      githubVersion: normalizeVersion(github.version),
      gtamodxVersion: normalizeVersion(gtamodx.version),
      gtamodxUrl: UPDATE_PAGE_URL,
    },
  )
}

let activeCheck: Promise<UpdateCheckResult> | null = null

export function checkForUpdates(
  currentVersion: string,
  options: { force?: boolean } = {},
): Promise<UpdateCheckResult> {
  if (activeCheck) {
    return activeCheck
  }
  activeCheck = performCheck(currentVersion, options.force === true).finally(
    () => {
      activeCheck = null
    },
  )
  return activeCheck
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

export async function openUpdatePage(): Promise<void> {
  await openUrl(UPDATE_PAGE_URL)
}

export async function openGithubReleases(): Promise<void> {
  await openUrl(GITHUB_RELEASES_PAGE)
}
