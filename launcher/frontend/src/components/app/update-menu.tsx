import { ChevronDown, ExternalLink, RefreshCw } from "lucide-react"
import { useEffect, useMemo, useRef, useState } from "react"

import { formatError } from "@/lib/runtime"
import {
  checkForUpdates,
  formatVersionLabel,
  normalizeVersion,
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

export function UpdateMenu({ appVersion, onError }: UpdateMenuProps) {
  const currentVersion = useMemo(
    () => resolveCurrentVersion(appVersion),
    [appVersion],
  )
  const [open, setOpen] = useState(false)
  const [checking, setChecking] = useState(false)
  const [result, setResult] = useState<UpdateCheckResult | null>(null)
  const menuRef = useRef<HTMLDivElement | null>(null)
  const triggerRef = useRef<HTMLButtonElement | null>(null)
  const autoVersionRef = useRef("")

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

  useEffect(() => {
    if (!open) {
      return
    }
    function handlePointerDown(event: globalThis.PointerEvent) {
      if (
        event.target instanceof Node &&
        !menuRef.current?.contains(event.target)
      ) {
        setOpen(false)
      }
    }
    function handleKeyDown(event: globalThis.KeyboardEvent) {
      if (event.key === "Escape") {
        setOpen(false)
        window.requestAnimationFrame(() => triggerRef.current?.focus())
      }
    }
    document.addEventListener("pointerdown", handlePointerDown)
    document.addEventListener("keydown", handleKeyDown)
    return () => {
      document.removeEventListener("pointerdown", handlePointerDown)
      document.removeEventListener("keydown", handleKeyDown)
    }
  }, [open])

  const visibleStatus: UpdateCheckStatus | "checking" | "idle" = checking
    ? "checking"
    : result?.status ?? "idle"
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
      return "正在读取 GTAMODX 的 data.version 字段…"
    }
    if (!result) {
      return "打开面板后可手动检查云端版本。"
    }
    switch (result.status) {
      case "update":
        return `云端版本 ${formatVersionLabel(result.latestVersion)} 已可用，前往 GTAMODX 获取发布说明。`
      case "current":
        return "当前版本与云端记录一致，无需更新。"
      case "local-newer":
        return "本地版本高于云端记录，可能是尚未同步的测试版本。"
      case "unavailable":
        return result.message || "版本接口没有返回 data.version。"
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

  async function handleOpenPage() {
    try {
      await openUpdatePage()
    } catch (error) {
      onError(`打开 GTAMODX 失败：${formatError(error)}`)
    }
  }

  const triggerTitle =
    result?.status === "update"
      ? `发现新版本 ${formatVersionLabel(result.latestVersion)}`
      : checking
        ? "正在检查更新"
        : `当前版本 ${currentLabel}，点击检查更新`

  return (
    <div className="update-menu" ref={menuRef}>
      <button
        ref={triggerRef}
        type="button"
        className="update-trigger"
        data-tone={visibleStatus}
        aria-expanded={open}
        aria-controls="xbase-update-panel"
        aria-label={`${triggerTitle}，打开版本面板`}
        title={triggerTitle}
        onClick={() => setOpen((value) => !value)}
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
              <span className="update-eyebrow">UPDATE CHANNEL</span>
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

          <p className="update-message" data-tone={visibleStatus}>
            {messageForState()}
          </p>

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
              {checking ? "检查中" : "检查更新"}
            </button>
            <button
              type="button"
              className="update-action update-action-secondary"
              onClick={() => void handleOpenPage()}
            >
              <ExternalLink size={13} strokeWidth={2} aria-hidden="true" />
              GTAMODX
            </button>
          </div>

          <p className="update-footnote">
            {result
              ? `${result.fromCache ? "使用 24 小时缓存" : "上次检查"} · ${checkedAtLabel(result.checkedAt)}`
              : "MOD 未公开时接口返回 404，属正常状态。"}
          </p>
        </div>
      ) : null}
    </div>
  )
}
