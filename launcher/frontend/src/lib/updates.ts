import { KSM } from "kasumi-bridge"

import { initializeKasumiBridge } from "@/lib/runtime"

const UPDATE_API_URL = "https://api.miomoe.cn/modx/mod/xbase_launcher"
const UPDATE_PREVIEW_URL = "/modx/mod/xbase_launcher"
const UPDATE_CACHE_KEY = "xbase.update-check.v1"
const UPDATE_CACHE_TTL_MS = 24 * 60 * 60 * 1000

export const UPDATE_PAGE_URL = "https://gtamodx.com/mods/xbase_launcher"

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
}

interface UpdateCacheRecord {
  checkedAt: number
  latestVersion: string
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

function extractLatestVersion(payload: unknown): {
  version: string
  message: string
} {
  const root = recordValue(payload)
  if (!root) {
    return { version: "", message: "" }
  }
  const data = recordValue(root.data)
  const version =
    versionValue(data?.version) ||
    versionValue(root.version) ||
    versionValue(root.tag_name)
  return {
    version,
    message: stringValue(root.message),
  }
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
  message?: string,
): UpdateCheckResult {
  const comparison = compareVersions(currentVersion, latestVersion)
  return {
    status: comparison < 0 ? "update" : comparison > 0 ? "local-newer" : "current",
    currentVersion: normalizeVersion(currentVersion),
    latestVersion: normalizeVersion(latestVersion),
    checkedAt,
    fromCache,
    ...(message ? { message } : {}),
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
    return { checkedAt, latestVersion }
  } catch {
    return null
  }
}

function writeCache(latestVersion: string): number {
  const checkedAt = Date.now()
  try {
    window.localStorage.setItem(
      UPDATE_CACHE_KEY,
      JSON.stringify({ checkedAt, latestVersion } satisfies UpdateCacheRecord),
    )
  } catch {
    // A failed cache write must not block the update check.
  }
  return checkedAt
}

async function fetchPayload(): Promise<{ status: number; payload: unknown }> {
  if (!initializeKasumiBridge()) {
    const response = await fetch(UPDATE_PREVIEW_URL, {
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
    url: UPDATE_API_URL,
    method: "GET",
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
      )
    }
  }

  try {
    const response = await fetchPayload()
    if (response.status === 404) {
      return {
        status: "unavailable",
        currentVersion: normalizedCurrent,
        latestVersion: "",
        checkedAt: Date.now(),
        fromCache: false,
        message: "该 MOD 尚未在 GTAMODX 公开，接口返回 404，不影响启动器使用。",
      }
    }
    if (response.status < 200 || response.status >= 300) {
      return {
        status: "error",
        currentVersion: normalizedCurrent,
        latestVersion: "",
        checkedAt: Date.now(),
        fromCache: false,
        message: `版本接口请求失败（HTTP ${response.status}）。`,
      }
    }

    const extracted = extractLatestVersion(response.payload)
    if (!extracted.version) {
      return {
        status: "unavailable",
        currentVersion: normalizedCurrent,
        latestVersion: "",
        checkedAt: Date.now(),
        fromCache: false,
        message: extracted.message || "版本接口没有返回 data.version。",
      }
    }

    const checkedAt = writeCache(extracted.version)
    return buildResult(
      normalizedCurrent,
      extracted.version,
      checkedAt,
      false,
      extracted.message || undefined,
    )
  } catch (error) {
    return {
      status: "error",
      currentVersion: normalizedCurrent,
      latestVersion: "",
      checkedAt: Date.now(),
      fromCache: false,
      message: error instanceof Error ? error.message : String(error),
    }
  }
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

export async function openUpdatePage(): Promise<void> {
  if (!initializeKasumiBridge()) {
    window.open(UPDATE_PAGE_URL, "_blank", "noopener,noreferrer")
    return
  }
  const result = await KSM.shell.openExternal({ url: UPDATE_PAGE_URL })
  if (!result.opened) {
    throw new Error("系统浏览器没有接受这个链接。")
  }
}
