import { AlertTriangle, CheckCircle2, Info, X } from "lucide-react"
import { useEffect } from "react"

import type { AppNotice } from "@/lib/types"

type NoticeProps = {
  notice: AppNotice
  onDismiss: () => void
}

export function Notice({ notice, onDismiss }: NoticeProps) {
  useEffect(() => {
    const timer = window.setTimeout(onDismiss, 6400)
    return () => window.clearTimeout(timer)
  }, [notice.id, onDismiss])

  const Icon =
    notice.tone === "success"
      ? CheckCircle2
      : notice.tone === "error"
        ? AlertTriangle
        : Info

  return (
    <div className="notice-viewport" aria-live="polite" aria-atomic="true">
      <section className="notice" data-tone={notice.tone} role="status">
        <span className="notice-icon" aria-hidden="true">
          <Icon size={18} strokeWidth={2} />
        </span>
        <div className="notice-copy">
          <strong>{notice.title}</strong>
          {notice.message ? <p>{notice.message}</p> : null}
        </div>
        <button
          type="button"
          className="notice-close"
          onClick={onDismiss}
          aria-label="关闭通知"
        >
          <X size={15} aria-hidden="true" />
        </button>
      </section>
    </div>
  )
}
