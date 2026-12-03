import { KSM, type KSMJsonValue } from "kasumi-bridge"

import { initializeKasumiBridge } from "@/lib/runtime"

const API_BASE_URL = (
  import.meta.env.VITE_XBASE_API_BASE_URL ?? "https://api.miomoe.cn"
).replace(/\/+$/, "")
const DISCOVERY_ENDPOINT = `${API_BASE_URL}/xbase/oauth`
const SESSION_KEY = "xbase.auth.session.v1"
const PENDING_KEY = "xbase.auth.pending.v1"

const OAUTH_CLIENT_ID =
  (import.meta.env.VITE_XBASE_OAUTH_CLIENT_ID ?? "").trim() ||
  "oc_wWxOvTzhPBVubLL0"
const OAUTH_SCOPES = ["basic", "email"]
const DEFAULT_AUTHORIZE_URL = `${API_BASE_URL}/xbase/oauth/authorize`
const DEFAULT_TOKEN_URL = `${API_BASE_URL}/xbase/oauth/token`
const DEFAULT_USERINFO_URL = `${API_BASE_URL}/xbase/oauth/userinfo`

const redirectUri =
  (import.meta.env.VITE_XBASE_OAUTH_REDIRECT_URI ?? "").trim() ||
  "xbase://oauth/callback"

export interface AuthUser {
  id: string
  name: string
  email: string
  avatarUrl: string | null
}

export interface AuthSession {
  accessToken: string
  refreshToken: string
  expiresAt: number
  user: AuthUser
}

interface OAuthDiscovery {
  clientId: string
  authorizeUrl: string
  tokenUrl: string
  userinfoUrl: string
  scopes: string[]
}

interface PendingAuthorization {
  state: string
  verifier: string
  createdAt: number
  clientId: string
  redirectUri: string
  tokenUrl: string
  userinfoUrl: string
}

function text(value: unknown, fallback = ""): string {
  return typeof value === "string" ? value.trim() : fallback
}

function recordValue(value: unknown): Record<string, unknown> | null {
  return value && typeof value === "object" && !Array.isArray(value)
    ? (value as Record<string, unknown>)
    : null
}

export function isOAuthCallbackUrl(value: string): boolean {
  try {
    const url = new URL(value)
    return (
      url.protocol === "xbase:" &&
      url.hostname === "oauth" &&
      url.pathname.replace(/\/+$/, "") === "/callback"
    )
  } catch {
    return false
  }
}

function base64Url(bytes: Uint8Array): string {
  let binary = ""
  for (const byte of bytes) {
    binary += String.fromCharCode(byte)
  }
  return window
    .btoa(binary)
    .replace(/\+/g, "-")
    .replace(/\//g, "_")
    .replace(/=+$/, "")
}

function randomToken(size = 48): string {
  const bytes = new Uint8Array(size)
  window.crypto.getRandomValues(bytes)
  return base64Url(bytes)
}

async function pkceChallenge(verifier: string): Promise<string> {
  const digest = await window.crypto.subtle.digest(
    "SHA-256",
    new TextEncoder().encode(verifier),
  )
  return base64Url(new Uint8Array(digest))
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
      return payload.text.trim()
        ? (JSON.parse(payload.text) as unknown)
        : null
    }
  }
  return body
}

function errorMessageFromPayload(payload: unknown): string {
  const root = recordValue(payload)
  if (!root) {
    return ""
  }
  const data = recordValue(root.data)
  const candidates = [
    root.message,
    root.error_description,
    root.error,
    data?.message,
    data?.error_description,
    data?.error,
  ]
  for (const candidate of candidates) {
    const value = text(candidate)
    if (value) {
      return value
    }
  }
  return ""
}

async function requestJson(
  url: string,
  init: {
    method?: "GET" | "POST"
    body?: Record<string, unknown>
    token?: string
  } = {},
): Promise<unknown> {
  const method = init.method ?? "GET"
  const headers: Record<string, string> = {
    Accept: "application/json",
  }
  if (init.body) {
    headers["Content-Type"] = "application/json"
  }
  if (init.token) {
    headers.Authorization = `Bearer ${init.token}`
  }

  if (!initializeKasumiBridge()) {
    const response = await fetch(url, {
      method,
      headers,
      body: init.body ? JSON.stringify(init.body) : undefined,
    })
    const body = await response.text()
    if (!response.ok) {
      throw new Error(
        body.trim() || `登录接口请求失败（HTTP ${response.status}）。`,
      )
    }
    return body.trim() ? (JSON.parse(body) as unknown) : null
  }

  const response = await KSM.http.request({
    url,
    method,
    headers: Object.entries(headers).map(([name, value]) => ({
      name,
      value,
    })),
    ...(init.body
      ? {
          body: {
            kind: "json" as const,
            value: init.body as KSMJsonValue,
          },
        }
      : {}),
    timeoutMs: 20000,
  })
  if (response.status < 200 || response.status >= 300) {
    let payload: unknown = null
    try {
      payload = parseResponseBody(response.body)
    } catch {
      payload = null
    }
    const message = errorMessageFromPayload(payload)
    throw new Error(
      message || `登录接口请求失败（HTTP ${response.status}）。`,
    )
  }
  return parseResponseBody(response.body)
}

function normalizeUser(payload: unknown): AuthUser {
  const root = recordValue(payload)
  const envelope = recordValue(root?.data) ?? root ?? {}
  const data = recordValue(envelope.user) ?? envelope
  const profile = recordValue(data.profile) ?? {}
  const avatar = text(
    data.avatar ??
      data.avatar_url ??
      data.avatarUrl ??
      data.picture ??
      profile.avatar ??
      profile.avatar_url ??
      profile.avatarUrl,
  )
  const publicName =
    data.display_name ??
    data.displayName ??
    data.nickname ??
    data.nick_name ??
    data.screen_name ??
    data.public_name ??
    data.publicName ??
    profile.display_name ??
    profile.displayName ??
    profile.nickname ??
    profile.nick_name ??
    profile.screen_name ??
    data.preferred_username ??
    data.name ??
    profile.name
  return {
    id: text(
      data.openid ?? data.id ?? data.user_id ?? data.sub ?? data.username,
    ),
    name: text(publicName) || text(data.username) || "XBase 用户",
    email: text(data.email),
    avatarUrl: avatar || null,
  }
}

function normalizeSession(
  tokenPayload: unknown,
  user: AuthUser,
): AuthSession {
  const root = recordValue(tokenPayload)
  const data = recordValue(root?.data) ?? root ?? {}
  const accessToken = text(data.access_token ?? data.accessToken)
  if (!accessToken) {
    throw new Error("登录接口没有返回 access_token。")
  }
  const expiresIn =
    typeof data.expires_in === "number"
      ? data.expires_in
      : typeof data.expiresIn === "number"
        ? data.expiresIn
        : 3600
  return {
    accessToken,
    refreshToken: text(data.refresh_token ?? data.refreshToken),
    expiresAt: Date.now() + Math.max(60, expiresIn) * 1000,
    user,
  }
}

function savePending(value: PendingAuthorization): void {
  window.localStorage.setItem(PENDING_KEY, JSON.stringify(value))
}

function readPending(): PendingAuthorization | null {
  try {
    const raw = window.localStorage.getItem(PENDING_KEY)
    if (!raw) {
      return null
    }
    const parsed = recordValue(JSON.parse(raw) as unknown)
    if (!parsed) {
      return null
    }
    const state = text(parsed.state)
    const verifier = text(parsed.verifier)
    const clientId = text(parsed.clientId)
    const tokenUrl = text(parsed.tokenUrl)
    const userinfoUrl = text(parsed.userinfoUrl)
    if (!state || !verifier || !clientId || !tokenUrl || !userinfoUrl) {
      return null
    }
    return {
      state,
      verifier,
      createdAt:
        typeof parsed.createdAt === "number" ? parsed.createdAt : Date.now(),
      clientId,
      redirectUri: text(parsed.redirectUri) || redirectUri,
      tokenUrl,
      userinfoUrl,
    }
  } catch {
    return null
  }
}

function clearPending(): void {
  window.localStorage.removeItem(PENDING_KEY)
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

async function discoverOAuth(): Promise<OAuthDiscovery> {
  const fallback: OAuthDiscovery = {
    clientId: OAUTH_CLIENT_ID,
    authorizeUrl: DEFAULT_AUTHORIZE_URL,
    tokenUrl: DEFAULT_TOKEN_URL,
    userinfoUrl: DEFAULT_USERINFO_URL,
    scopes: [...OAUTH_SCOPES],
  }
  try {
    const payload = await requestJson(DISCOVERY_ENDPOINT)
    const root = recordValue(payload)
    const data = recordValue(root?.data) ?? root ?? {}
    const endpoints = recordValue(data.endpoints) ?? {}
    const clientId = text(data.client_id ?? data.clientId) || fallback.clientId
    const authorize = text(endpoints.authorize)
    const token = text(endpoints.token)
    const userinfo = text(endpoints.userinfo)
    const scopes = Array.isArray(data.scopes)
      ? data.scopes.filter(
          (scope): scope is string => typeof scope === "string" && !!scope,
        )
      : []
    return {
      clientId,
      authorizeUrl: authorize
        ? new URL(authorize, `${API_BASE_URL}/`).toString()
        : fallback.authorizeUrl,
      tokenUrl: token
        ? new URL(token, `${API_BASE_URL}/`).toString()
        : fallback.tokenUrl,
      userinfoUrl: userinfo
        ? new URL(userinfo, `${API_BASE_URL}/`).toString()
        : fallback.userinfoUrl,
      scopes: scopes.length > 0 ? scopes : fallback.scopes,
    }
  } catch {
    // The discovery endpoint may require a site session. Public client
    // metadata is enough to start authorization, so fall back to the
    // built-in endpoints instead of blocking login.
    return fallback
  }
}

export async function startOAuthLogin(): Promise<string> {
  const discovery = await discoverOAuth()
  const verifier = randomToken(48)
  const challenge = await pkceChallenge(verifier)
  const state = randomToken(24)
  savePending({
    state,
    verifier,
    createdAt: Date.now(),
    clientId: discovery.clientId,
    redirectUri,
    tokenUrl: discovery.tokenUrl,
    userinfoUrl: discovery.userinfoUrl,
  })
  const url = new URL(discovery.authorizeUrl)
  url.searchParams.set("client_id", discovery.clientId)
  url.searchParams.set("response_type", "code")
  url.searchParams.set("code_challenge", challenge)
  url.searchParams.set("code_challenge_method", "S256")
  if (discovery.scopes.length > 0) {
    url.searchParams.set("scope", discovery.scopes.join(" "))
  }
  url.searchParams.set("state", state)
  await openExternalUrl(url.toString())
  return url.toString()
}

export function parseAuthorizationInput(input: string): {
  code: string
  state: string
  redirectUri: string
} {
  const value = input.trim()
  if (!value) {
    throw new Error("请粘贴浏览器回调地址或授权码。")
  }
  const candidates: URL[] = []
  try {
    candidates.push(new URL(value))
  } catch {
    try {
      candidates.push(new URL(value, "http://localhost"))
    } catch {
      // Treated as a raw authorization code below.
    }
  }
  for (const candidate of candidates) {
    const code = candidate.searchParams.get("code")?.trim() ?? ""
    if (code) {
      const pathname = candidate.pathname.replace(/\/+$/, "") || "/"
      return {
        code,
        state: candidate.searchParams.get("state")?.trim() ?? "",
        redirectUri:
          candidate.protocol === "http:" || candidate.protocol === "https:"
            ? `${candidate.origin}${pathname}`
            : `${candidate.protocol}//${candidate.host}${pathname}`,
      }
    }
  }
  return { code: value, state: "", redirectUri: "" }
}

export async function completeOAuthLogin(
  callbackInput: string,
): Promise<AuthSession> {
  const pending = readPending()
  if (!pending) {
    throw new Error("登录会话已过期，请重新发起登录。")
  }
  if (Date.now() - pending.createdAt > 15 * 60 * 1000) {
    clearPending()
    throw new Error("登录会话已过期，请重新发起登录。")
  }
  const { code, state, redirectUri: callbackRedirectUri } =
    parseAuthorizationInput(callbackInput)
  if (state && state !== pending.state) {
    throw new Error("授权回调的 state 不匹配，请重新登录。")
  }
  const tokenPayload = await requestJson(pending.tokenUrl, {
    method: "POST",
    body: {
      grant_type: "authorization_code",
      code,
      redirect_uri: callbackRedirectUri || pending.redirectUri,
      code_verifier: pending.verifier,
    },
  })
  const tokenRecord = recordValue(tokenPayload)
  const tokenData = recordValue(tokenRecord?.data) ?? tokenRecord ?? {}
  const accessToken = text(
    tokenData.access_token ?? tokenData.accessToken,
  )
  if (!accessToken) {
    throw new Error("登录接口没有返回 access_token。")
  }
  const userPayload = await requestJson(pending.userinfoUrl, {
    token: accessToken,
  })
  const session = normalizeSession(tokenPayload, normalizeUser(userPayload))
  clearPending()
  saveAuthSession(session)
  return session
}

export function loadAuthSession(): AuthSession | null {
  try {
    const raw = window.localStorage.getItem(SESSION_KEY)
    if (!raw) {
      return null
    }
    const parsed = recordValue(JSON.parse(raw) as unknown)
    if (!parsed) {
      return null
    }
    const accessToken = text(parsed.accessToken)
    const expiresAt =
      typeof parsed.expiresAt === "number" ? parsed.expiresAt : 0
    const user = recordValue(parsed.user)
    if (!accessToken || !user || expiresAt <= Date.now()) {
      window.localStorage.removeItem(SESSION_KEY)
      return null
    }
    return {
      accessToken,
      refreshToken: text(parsed.refreshToken),
      expiresAt,
      user: {
        id: text(user.id),
        name: text(user.name, "XBase 用户"),
        email: text(user.email),
        avatarUrl: text(user.avatarUrl) || null,
      },
    }
  } catch {
    return null
  }
}

export function saveAuthSession(session: AuthSession): void {
  window.localStorage.setItem(SESSION_KEY, JSON.stringify(session))
}

export async function refreshAuthSessionUser(
  session: AuthSession,
): Promise<AuthSession> {
  try {
    const discovery = await discoverOAuth()
    const payload = await requestJson(discovery.userinfoUrl, {
      token: session.accessToken,
    })
    if (!recordValue(payload)) {
      return session
    }
    const user = normalizeUser(payload)
    if (
      !user.id &&
      !user.email &&
      !user.avatarUrl &&
      user.name === "XBase 用户"
    ) {
      return session
    }
    const next = { ...session, user }
    saveAuthSession(next)
    return next
  } catch {
    return session
  }
}

export function clearAuthSession(): void {
  window.localStorage.removeItem(SESSION_KEY)
  clearPending()
}
