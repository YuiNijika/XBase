import {
  ArrowUpRight,
  CheckCircle2,
  LoaderCircle,
  LogOut,
  UserRound,
  X,
} from "lucide-react"
import { useEffect, useState } from "react"

import {
  clearAuthSession,
  completeOAuthLogin,
  startOAuthLogin,
  type AuthSession,
} from "@/lib/auth"

type LoginDialogProps = {
  open: boolean
  session: AuthSession | null
  onClose: () => void
  onLogin: (session: AuthSession) => void
  onLogout: () => void
  onNotify: (
    tone: "success" | "error" | "info",
    title: string,
    message?: string,
  ) => void
}

export function LoginDialog({
  open,
  session,
  onClose,
  onLogin,
  onLogout,
  onNotify,
}: LoginDialogProps) {
  const [started, setStarted] = useState(false)
  const [callback, setCallback] = useState("")
  const [busy, setBusy] = useState<"start" | "complete" | null>(null)
  const [error, setError] = useState("")

  useEffect(() => {
    if (!open) {
      return
    }
    setStarted(false)
    setCallback("")
    setBusy(null)
    setError("")
  }, [open])

  useEffect(() => {
    if (!open) {
      return
    }
    function handleKey(event: KeyboardEvent) {
      if (event.key === "Escape") {
        onClose()
      }
    }
    document.addEventListener("keydown", handleKey)
    return () => document.removeEventListener("keydown", handleKey)
  }, [onClose, open])

  if (!open) {
    return null
  }

  async function begin() {
    setBusy("start")
    setError("")
    try {
      await startOAuthLogin()
      setStarted(true)
      onNotify(
        "info",
        "已在浏览器中打开授权页",
        "授权完成后会自动跳回启动器；若没有自动返回，可粘贴回调地址。",
      )
    } catch (reason) {
      setError(reason instanceof Error ? reason.message : String(reason))
    } finally {
      setBusy(null)
    }
  }

  async function complete() {
    setBusy("complete")
    setError("")
    try {
      const next = await completeOAuthLogin(callback)
      onLogin(next)
      onNotify("success", "登录成功", next.user.name || next.user.id)
      onClose()
    } catch (reason) {
      setError(reason instanceof Error ? reason.message : String(reason))
    } finally {
      setBusy(null)
    }
  }

  function logout() {
    clearAuthSession()
    onLogout()
    setStarted(false)
    setCallback("")
    onNotify("info", "已退出登录")
    onClose()
  }

  return (
    <div className="cb-modal-backdrop" role="presentation" onMouseDown={onClose}>
      <div
        className="cb-modal cb-modal-login"
        role="dialog"
        aria-modal="true"
        aria-labelledby="login-title"
        onMouseDown={(event) => event.stopPropagation()}
      >
        <header className="cb-modal-head">
          <div>
            <span>XBase 账号</span>
            <h2 id="login-title">{session ? "账号信息" : "登录 XBase"}</h2>
          </div>
          <button
            type="button"
            className="cb-icon-button"
            onClick={onClose}
            aria-label="关闭"
          >
            <X size={16} strokeWidth={1.8} aria-hidden="true" />
          </button>
        </header>

        <div className="cb-modal-body">
          {session ? (
            <section className="cb-login-profile">
              <span className="cb-login-avatar">
                {session.user.avatarUrl ? (
                  <img src={session.user.avatarUrl} alt="" />
                ) : (
                  <UserRound size={22} strokeWidth={1.7} aria-hidden="true" />
                )}
              </span>
              <div>
                <strong>{session.user.name || "XBase 用户"}</strong>
                <span>{session.user.email || session.user.id}</span>
              </div>
              <span className="cb-login-badge">
                <CheckCircle2 size={13} strokeWidth={2} aria-hidden="true" />
                已登录
              </span>
            </section>
          ) : (
            <>
              <ol className="cb-login-steps">
                <li>
                  <span>1</span>
                  <div>
                    <strong>在浏览器中授权</strong>
                    <p>
                      使用 XBase 官方 OAuth 入口；若浏览器提示未登录，请先在站点登录后再打开授权页。启动器不会接触你的密码。
                    </p>
                  </div>
                </li>
                <li>
                  <span>2</span>
                  <div>
                    <strong>自动返回启动器</strong>
                    <p>
                      授权完成后浏览器会通过 xbase:// 回跳并自动登录；未自动返回时可粘贴回调地址。
                    </p>
                  </div>
                </li>
              </ol>

              {!started ? (
                <button
                  type="button"
                  className="cb-button cb-button-primary cb-login-start"
                  onClick={() => void begin()}
                  disabled={busy !== null}
                >
                  {busy === "start" ? (
                    <LoaderCircle className="spin" size={15} />
                  ) : (
                    <ArrowUpRight size={15} strokeWidth={2} />
                  )}
                  在浏览器中登录
                </button>
              ) : (
                <div className="cb-login-callback">
                  <label className="cb-field">
                    <span>回调地址（备用）</span>
                    <textarea
                      value={callback}
                      onChange={(event) =>
                        setCallback(event.currentTarget.value)
                      }
                      placeholder="粘贴带 code 与 state 的完整回调地址"
                      rows={3}
                    />
                  </label>
                  <div className="cb-login-callback-actions">
                    <button
                      type="button"
                      className="cb-button cb-button-ghost"
                      onClick={() => void begin()}
                      disabled={busy !== null}
                    >
                      重新打开授权页
                    </button>
                    <button
                      type="button"
                      className="cb-button cb-button-primary"
                      onClick={() => void complete()}
                      disabled={busy !== null || !callback.trim()}
                    >
                      {busy === "complete" ? (
                        <LoaderCircle className="spin" size={15} />
                      ) : (
                        <CheckCircle2 size={15} strokeWidth={1.9} />
                      )}
                      完成登录
                    </button>
                  </div>
                </div>
              )}
            </>
          )}

          {error ? (
            <p className="cb-form-error" role="alert">
              {error}
            </p>
          ) : null}
        </div>

        <footer className="cb-modal-foot">
          {session ? (
            <button
              type="button"
              className="cb-button cb-button-ghost"
              onClick={logout}
            >
              <LogOut size={14} strokeWidth={1.8} aria-hidden="true" />
              退出登录
            </button>
          ) : null}
          <button type="button" className="cb-button" onClick={onClose}>
            关闭
          </button>
        </footer>
      </div>
    </div>
  )
}
