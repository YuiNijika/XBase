import { ChevronDown, RefreshCw } from "lucide-react"
import { useEffect, useMemo, useRef, useState, type ReactNode } from "react"

import { BrandIcon } from "@/components/ui/brand-icon"
import { formatError } from "@/lib/runtime"
import {
  checkForUpdates,
  formatVersionLabel,
  normalizeVersion,
  openGithubReleases,
  openUpdatePage,
  type UpdateCheckResult,
  type UpdateCheckStatus,
} from "@/lib/updates"

type UpdateMenuProps = {
  appVersion: string
  onError: (message: string) => void
}

const STATUS_LABELS: Record<UpdateCheckStatus, string> = {
  update: "可更新",
  current: "最新",
  "local-newer": "本地更新",
  unavailable: "未公开",
  error: "检查失败",
}

function buildVersion(): string {
  return typeof __APP_VERSION__ === "string" ? __APP_VERSION__ : "0.0.0"
}

function resolveCurrentVersion(appVersion: string): string {
  const runtimeVersion = normalizeVersion(appVersion)
  return runtimeVersion && runtimeVersion !== "—"
    ? runtimeVersion
    : normalizeVersion(buildVersion())
}

function checkedAtLabel(timestamp: number): string {
  return new Intl.DateTimeFormat("zh-CN", {
    month: "2-digit",
    day: "2-digit",
    hour: "2-digit",
    minute: "2-digit",
  }).format(timestamp)
}

function cleanInline(text: string): string {
  return text
    .replace(/\*\*(.+?)\*\*/g, "$1")
    .replace(/`(.+?)`/g, "$1")
    .replace(/\[(.+?)\]\((.+?)\)/g, "$1")
    .trim()
}

function ReleaseNotes({ notes }: { notes: string }) {
  const nodes: ReactNode[] = []
  const lines = notes.split(/\r?\n/)
  lines.forEach((rawLine, index) => {
    const line = rawLine.trimEnd()
    const trimmed = line.trim()
    if (!trimmed) {
      return
    }
    if (/^#{1,6}\s+/.test(trimmed)) {
      nodes.push(
        <p key={index} className="update-note-heading">
          {cleanInline(trimmed.replace(/^#{1,6}\s+/, ""))}
        </p>,
      )
      return
    }
    if (/^[-*]\s+/.test(trimmed)) {
      nodes.push(
        <p key={index} className="update-note-item">
          {cleanInline(trimmed.replace(/^[-*]\s+/, ""))}
        </p>,
      )
      return
    }
    nodes.push(
      <p key={index} className="update-note-text">
        {cleanInline(trimmed)}
      </p>,
    )
  })
  return <div className="update-notes-body">{nodes}</div>
}

export function UpdateMenu({ appVersion, onError }: UpdateMenuProps) {
  const currentVersion = useMemo(
    () => resolveCurrentVersion(appVersion),
    [appVersion],
  )
  const [pinned, setPinned] = useState(false)
  const [hovered, setHovered] = useState(false)
  const [checking, setChecking] = useState(false)
  const [result, setResult] = useState<UpdateCheckResult | null>(null)
  const menuRef = useRef<HTMLDivElement | null>(null)
  const triggerRef = useRef<HTMLButtonElement | null>(null)
  const autoVersionRef = useRef("")
  const hoverTimerRef = useRef<number | null>(null)

  useEffect(() => {
    if (autoVersionRef.current === currentVersion) {
      return
    }
    autoVersionRef.current = currentVersion
    setChecking(true)
    void checkForUpdates(currentVersion)
      .then(setResult)
      .finally(() => setChecking(false))
  }, [currentVersion])

  const visibleStatus: UpdateCheckStatus | "checking" | "idle" = checking
    ? "checking"
    : result?.status ?? "idle"

  const hasUpdate = visibleStatus === "update"
  const open = pinned || (hovered && hasUpdate)

  useEffect(() => {
    if (!pinned) {
      return
    }
    function handlePointerDown(event: globalThis.PointerEvent) {
      if (
        event.target instanceof Node &&
        !menuRef.current?.contains(event.target)
      ) {
        setPinned(false)
      }
    }
    function handleKeyDown(event: globalThis.KeyboardEvent) {
      if (event.key === "Escape") {
        setPinned(false)
        setHovered(false)
        window.requestAnimationFrame(() => triggerRef.current?.focus())
      }
    }
    document.addEventListener("pointerdown", handlePointerDown)
    document.addEventListener("keydown", handleKeyDown)
    return () => {
      document.removeEventListener("pointerdown", handlePointerDown)
      document.removeEventListener("keydown", handleKeyDown)
    }
  }, [pinned])

  useEffect(() => {
    return () => {
      if (hoverTimerRef.current !== null) {
        window.clearTimeout(hoverTimerRef.current)
      }
    }
  }, [])

  function handleMouseEnter() {
    if (hoverTimerRef.current !== null) {
      window.clearTimeout(hoverTimerRef.current)
      hoverTimerRef.current = null
    }
    setHovered(true)
  }

  function handleMouseLeave() {
    if (hoverTimerRef.current !== null) {
      window.clearTimeout(hoverTimerRef.current)
    }
    hoverTimerRef.current = window.setTimeout(() => {
      hoverTimerRef.current = null
      setHovered(false)
    }, 160)
  }

  const currentLabel = formatVersionLabel(currentVersion)
  const latestLabel = result?.latestVersion
    ? formatVersionLabel(result.latestVersion)
    : "—"
  const triggerLabel =
    visibleStatus === "update"
      ? "可更新"
      : checking
        ? "检查中"
        : ""
  const pillLabel = checking
    ? "检查中"
    : result
      ? STATUS_LABELS[result.status]
      : "待检查"

  function messageForState(): string {
    if (checking) {
      return "正在读取 GitHub 与 GTA ModX 的最新版本…"
    }
    if (!result) {
      return "打开面板后可手动检查云端版本。"
    }
    switch (result.status) {
      case "update":
        return `发现新版本 ${formatVersionLabel(result.latestVersion)}，可通过下方下载源获取。`
      case "current":
        return "当前版本与云端一致，无需更新。"
      case "local-newer":
        return "本地版本高于云端记录，可能是尚未同步的测试版本。"
      case "unavailable":
        return result.message || "版本接口没有返回有效数据。"
      case "error":
        return `检查失败：${result.message || "网络请求失败。"}`
    }
  }

  async function handleRefresh() {
    if (checking) {
      return
    }
    setChecking(true)
    const next = await checkForUpdates(currentVersion, { force: true })
    setResult(next)
    setChecking(false)
  }

  async function handleOpen(action: () => Promise<void>, label: string) {
    try {
      await action()
    } catch (error) {
      onError(`打开 ${label} 失败：${formatError(error)}`)
    }
  }

  const triggerTitle = hasUpdate
    ? `发现新版本 ${formatVersionLabel(result?.latestVersion ?? "")}，悬停查看更新内容`
    : checking
      ? "正在检查更新"
      : `当前版本 ${currentLabel}，点击检查更新`

  return (
    <div
      className="update-menu"
      ref={menuRef}
      onMouseEnter={handleMouseEnter}
      onMouseLeave={handleMouseLeave}
    >
      <button
        ref={triggerRef}
        type="button"
        className="update-trigger"
        data-tone={visibleStatus}
        aria-expanded={open}
        aria-controls="xbase-update-panel"
        aria-label={`${triggerTitle}，打开版本面板`}
        title={triggerTitle}
        onClick={() => setPinned((value) => !value)}
      >
        <span className="update-dot" aria-hidden="true" />
        <span className="update-trigger-version">{currentLabel}</span>
        {triggerLabel ? (
          <span className="update-trigger-label">{triggerLabel}</span>
        ) : null}
        <ChevronDown
          className="update-trigger-chevron"
          size={13}
          strokeWidth={1.8}
          aria-hidden="true"
        />
      </button>

      {open ? (
        <div
          id="xbase-update-panel"
          className="update-popover"
          role="group"
          aria-label="版本与更新"
        >
          <div className="update-popover-head">
            <div>
              <span className="update-eyebrow">版本通道</span>
              <strong>版本与更新</strong>
            </div>
            <span className="update-status-pill" data-tone={visibleStatus}>
              {pillLabel}
            </span>
          </div>

          <dl className="update-version-grid">
            <div>
              <dt>当前版本</dt>
              <dd>{currentLabel}</dd>
            </div>
            <div>
              <dt>云端版本</dt>
              <dd>{latestLabel}</dd>
            </div>
          </dl>

          {result?.githubVersion || result?.gtamodxVersion ? (
            <div className="update-sources">
              {result?.githubVersion ? (
                <span>GitHub {formatVersionLabel(result.githubVersion)}</span>
              ) : null}
              {result?.gtamodxVersion ? (
                <span>GTAMODX {formatVersionLabel(result.gtamodxVersion)}</span>
              ) : null}
            </div>
          ) : null}

          <p className="update-message" data-tone={visibleStatus}>
            {messageForState()}
          </p>

          {result?.notes ? (
            <div className="update-notes">
              <span className="update-notes-title">更新内容</span>
              <ReleaseNotes notes={result.notes} />
            </div>
          ) : null}

          <div className="update-actions">
            <button
              type="button"
              className="update-action update-action-primary"
              onClick={() => void handleRefresh()}
              disabled={checking}
              aria-busy={checking}
            >
              <RefreshCw
                className="update-refresh-icon"
                data-spin={checking ? "true" : "false"}
                size={13}
                strokeWidth={2}
                aria-hidden="true"
              />
              {checking ? "检查中" : "刷新更新"}
            </button>
            <button
              type="button"
              className="update-action update-action-secondary"
              onClick={() =>
                void handleOpen(openGithubReleases, "GitHub")
              }
            >
              <BrandIcon kind="github" size={13} />
              GitHub
            </button>
            <button
              type="button"
              className="update-action update-action-secondary"
              onClick={() =>
                void handleOpen(openUpdatePage, "GTA ModX")
              }
            >
              <BrandIcon kind="gtamodx" size={13} />
              GTAMODX
            </button>
          </div>

          <p className="update-footnote">
            {result
              ? `${result.fromCache ? "使用 24 小时缓存" : "上次检查"} · ${checkedAtLabel(result.checkedAt)}`
              : "GitHub 与 GTAMODX 均不可用时显示未公开。"}
          </p>
        </div>
      ) : null}
    </div>
  )
}
