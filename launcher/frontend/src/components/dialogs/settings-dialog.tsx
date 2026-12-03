import {
  Check,
  Copy,
  Folder,
  Globe,
  Palette,
  RefreshCw,
  ScrollText,
  Settings2,
  X,
} from "lucide-react"
import { useEffect, useState } from "react"

import { AppearanceControls } from "@/components/app/appearance-controls"
import { BrandIcon, type BrandKind } from "@/components/ui/brand-icon"
import { openExternalUrl } from "@/lib/runtime"
import { useAppearance } from "@/lib/use-appearance"
import type { RuntimeInfo } from "@/lib/types"

type SettingsDialogProps = {
  open: boolean
  appVersion: string
  runtime: RuntimeInfo
  runtimeAvailable: boolean
  onClose: () => void
}

type SettingsSectionId =
  | "preferences"
  | "updates"
  | "folders"
  | "advanced"
  | "links"
  | "logs"

const SECTIONS: Array<{
  id: SettingsSectionId
  label: string
  icon: typeof Palette
}> = [
  { id: "preferences", label: "偏好设置", icon: Palette },
  { id: "updates", label: "更新", icon: RefreshCw },
  { id: "folders", label: "文件夹", icon: Folder },
  { id: "advanced", label: "高级", icon: Settings2 },
  { id: "links", label: "项目链接", icon: Globe },
  { id: "logs", label: "日志", icon: ScrollText },
]

const PROJECT_LINKS: Array<{ label: string; kind: BrandKind; url: string }> = [
  { label: "GitHub", kind: "github", url: "https://github.com/YuiNijika/XBase" },
  {
    label: "GTAMODX",
    kind: "gtamodx",
    url: "https://gtamodx.com/mods/xbase_launcher",
  },
  {
    label: "Bilibili",
    kind: "bilibili",
    url: "https://space.bilibili.com/435502585",
  },
]

export function SettingsDialog({
  open,
  appVersion,
  runtime,
  runtimeAvailable,
  onClose,
}: SettingsDialogProps) {
  const [section, setSection] = useState<SettingsSectionId>("preferences")
  const [copied, setCopied] = useState(false)
  const { resolvedMode } = useAppearance()

  useEffect(() => {
    if (!open) {
      return
    }
    setSection("preferences")
    setCopied(false)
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

  useEffect(() => {
    if (!copied) {
      return
    }
    const timer = window.setTimeout(() => setCopied(false), 1800)
    return () => window.clearTimeout(timer)
  }, [copied])

  if (!open) {
    return null
  }

  const version = appVersion || runtime.appVersion || "—"
  const active = SECTIONS.find((item) => item.id === section) ?? SECTIONS[0]
  const diagnostics = [
    `XBase Launcher ${version}`,
    `theme: ${resolvedMode}`,
    `host: ${runtimeAvailable ? "kasumi" : "browser-preview"}`,
    `platform: ${runtime.platform || "—"}`,
    `commands: ${runtime.commandCount}`,
  ].join("\n")

  async function copyDiagnostics() {
    try {
      await navigator.clipboard.writeText(diagnostics)
      setCopied(true)
    } catch {
      setCopied(false)
    }
  }

  return (
    <div className="cb-modal-backdrop" role="presentation" onMouseDown={onClose}>
      <div
        className="cb-settings-wrap"
        onMouseDown={(event) => event.stopPropagation()}
      >
        <div
          className="cb-settings"
          role="dialog"
          aria-modal="true"
          aria-labelledby="settings-title"
        >
          <aside className="cb-settings-side">
            <h2 id="settings-title">桌面端设置</h2>
            <nav className="cb-settings-nav" aria-label="设置分类">
              {SECTIONS.map((item) => {
                const Icon = item.icon
                const isActive = item.id === section
                return (
                  <button
                    key={item.id}
                    type="button"
                    data-active={isActive ? "true" : "false"}
                    aria-current={isActive ? "page" : undefined}
                    onClick={() => setSection(item.id)}
                  >
                    <Icon size={15} strokeWidth={1.8} aria-hidden="true" />
                    {item.label}
                  </button>
                )
              })}
            </nav>
            <div className="cb-settings-side-foot">
              <strong>XBase Launcher</strong>
              <small>{version}</small>
            </div>
          </aside>

          <div className="cb-settings-main">
            <header>
              <div>
                <h3>{active.label}</h3>
                <p>
                  {section === "preferences"
                    ? "调整启动器的外观、主题与调色板。"
                    : section === "updates"
                      ? "查看版本信息与更新检测策略。"
                      : section === "folders"
                        ? "游戏、数据与缓存目录的配置位置。"
                        : section === "advanced"
                          ? "运行时信息与当前界面状态。"
                          : section === "links"
                            ? "访问 XBase 的项目主页、下载页与视频频道。"
                            : "排查问题时可以复制诊断信息。"}
                </p>
              </div>
            </header>

            <div className="cb-settings-scroll">
              {section === "preferences" ? (
                <>
                  <section className="cb-settings-section">
                    <h4>常规</h4>
                    <div className="cb-setting-row">
                      <div>
                        <strong>语言</strong>
                        <small>当前版本仅提供简体中文界面。</small>
                      </div>
                      <span className="cb-setting-value">简体中文</span>
                    </div>
                  </section>

                  <section className="cb-settings-section">
                    <h4>外观</h4>
                    <AppearanceControls />
                  </section>
                </>
              ) : null}

              {section === "updates" ? (
                <>
                  <section className="cb-settings-section">
                    <h4>版本</h4>
                    <div className="cb-setting-row">
                      <div>
                        <strong>启动器版本</strong>
                        <small>当前安装的 XBase Launcher 版本。</small>
                      </div>
                      <span className="cb-setting-value">{version}</span>
                    </div>
                    <div className="cb-setting-row">
                      <div>
                        <strong>运行环境</strong>
                        <small>启动器连接的原生宿主。</small>
                      </div>
                      <span className="cb-setting-value">
                        {runtimeAvailable ? "Kasumi 宿主" : "浏览器预览"}
                      </span>
                    </div>
                  </section>
                  <section className="cb-settings-section">
                    <h4>更新检测</h4>
                    <p className="cb-settings-note">
                      启动器会在打开时检查更新，并把结果缓存 24 小时。也可以点击标题栏右侧的版本号手动检查。
                    </p>
                  </section>
                </>
              ) : null}

              {section === "folders" ? (
                <section className="cb-settings-section">
                  <h4>目录</h4>
                  <div className="cb-setting-row">
                    <div>
                      <strong>游戏目录</strong>
                      <small>在游戏详情页的“启动配置”中单独设置。</small>
                    </div>
                  </div>
                  <div className="cb-setting-row">
                    <div>
                      <strong>数据目录</strong>
                      <small>
                        GTA VI 的数据目录在启动配置中设置；未指定时使用游戏目录。
                      </small>
                    </div>
                  </div>
                  <div className="cb-setting-row">
                    <div>
                      <strong>缓存目录</strong>
                      <small>
                        GTA VI 的缓存目录在启动配置中设置；未指定时使用游戏目录。
                      </small>
                    </div>
                  </div>
                </section>
              ) : null}

              {section === "advanced" ? (
                <section className="cb-settings-section">
                  <h4>运行时</h4>
                  <div className="cb-setting-row">
                    <div>
                      <strong>宿主状态</strong>
                      <small>文件选择、路径检测与启动依赖原生宿主。</small>
                    </div>
                    <span className="cb-setting-value">
                      {runtimeAvailable ? "已连接" : "未连接"}
                    </span>
                  </div>
                  <div className="cb-setting-row">
                    <div>
                      <strong>平台</strong>
                      <small>当前运行平台。</small>
                    </div>
                    <span className="cb-setting-value">
                      {runtime.platform || "—"}
                    </span>
                  </div>
                  <div className="cb-setting-row">
                    <div>
                      <strong>命令数</strong>
                      <small>宿主注册的命令数量。</small>
                    </div>
                    <span className="cb-setting-value">
                      {runtime.commandCount}
                    </span>
                  </div>
                  <div className="cb-setting-row">
                    <div>
                      <strong>当前外观</strong>
                      <small>跟随系统时会自动切换浅色与深色。</small>
                    </div>
                    <span className="cb-setting-value">
                      {resolvedMode === "dark" ? "深色" : "浅色"}
                    </span>
                  </div>
                </section>
              ) : null}

              {section === "links" ? (
                <section className="cb-settings-section">
                  <h4>项目与社区</h4>
                  <p className="cb-settings-note">
                    访问 XBase 的项目主页、下载页与视频频道。
                  </p>
                  <div className="cb-settings-links">
                    {PROJECT_LINKS.map((link) => (
                      <button
                        key={link.label}
                        type="button"
                        className="cb-button cb-button-ghost cb-settings-link"
                        onClick={() =>
                          void openExternalUrl(link.url).catch(() => undefined)
                        }
                      >
                        <BrandIcon kind={link.kind} size={15} />
                        {link.label}
                      </button>
                    ))}
                  </div>
                </section>
              ) : null}

              {section === "logs" ? (
                <section className="cb-settings-section">
                  <h4>运行日志</h4>
                  <p className="cb-settings-note">
                    启动器日志由 Kasumi 宿主输出到控制台；浏览器预览可在开发者工具中查看。
                  </p>
                  <pre className="cb-settings-log">{diagnostics}</pre>
                  <button
                    type="button"
                    className="cb-button cb-button-ghost cb-settings-copy"
                    onClick={() => void copyDiagnostics()}
                  >
                    {copied ? (
                      <Check size={14} strokeWidth={2} aria-hidden="true" />
                    ) : (
                      <Copy size={14} strokeWidth={1.9} aria-hidden="true" />
                    )}
                    {copied ? "已复制" : "复制诊断信息"}
                  </button>
                </section>
              ) : null}
            </div>
          </div>
        </div>

        <button
          type="button"
          className="cb-settings-close"
          onClick={onClose}
          aria-label="关闭设置"
          title="关闭"
        >
          <X size={17} strokeWidth={1.8} aria-hidden="true" />
        </button>
      </div>
    </div>
  )
}
