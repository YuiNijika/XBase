import {
  FolderOpen,
  ImagePlus,
  LoaderCircle,
  Plus,
  Sparkles,
  X,
} from "lucide-react"
import { useEffect, useState } from "react"

import { createCustomGame, defaultWorkingDirectory } from "@/lib/games"
import {
  getGameTypeMeta,
  inferGameType,
  SELECTABLE_GAME_TYPES,
  type GameType,
} from "@/lib/game-types"
import {
  detectGame,
  formatError,
  pickDirectory,
  pickExecutable,
  readImage,
} from "@/lib/runtime"
import type { GameProfile } from "@/lib/types"

type AddGameDialogProps = {
  open: boolean
  runtimeAvailable: boolean
  onClose: () => void
  onAdd: (game: GameProfile) => void
  onNotify: (
    tone: "success" | "error" | "info",
    title: string,
    message?: string,
  ) => void
}

function executableStem(path: string): string {
  const name = path.split(/[\\/]/).pop() ?? ""
  return name.replace(/\.exe$/i, "")
}

export function AddGameDialog({
  open,
  runtimeAvailable,
  onClose,
  onAdd,
  onNotify,
}: AddGameDialogProps) {
  const [name, setName] = useState("")
  const [version, setVersion] = useState("")
  const [type, setType] = useState<GameType>("custom")
  const [gamePath, setGamePath] = useState("")
  const [workingDirectory, setWorkingDirectory] = useState("")
  const [argumentsValue, setArgumentsValue] = useState("")
  const [coverImage, setCoverImage] = useState<string | null>(null)
  const [busy, setBusy] = useState<"directory" | "exe" | "cover" | null>(null)
  const [error, setError] = useState("")

  useEffect(() => {
    if (!open) {
      return
    }
    setName("")
    setVersion("")
    setType("custom")
    setGamePath("")
    setWorkingDirectory("")
    setArgumentsValue("")
    setCoverImage(null)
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

  async function chooseDirectory() {
    if (!runtimeAvailable) {
      setError("选择目录需要 Kasumi 原生宿主，当前为浏览器预览。")
      return
    }
    try {
      const selected = await pickDirectory()
      if (!selected) {
        return
      }
      setBusy("directory")
      setError("")
      const detected = await detectGame(selected)
      const inferredType = inferGameType(selected, detected.executable)
      const detectedType =
        inferredType !== "custom"
          ? inferredType
          : detected.suggestedType || "custom"
      setGamePath(detected.executable)
      setWorkingDirectory(detected.workingDirectory || selected)
      setType(detectedType)
      setName((current) => current.trim() || detected.name)
      onNotify(
        "success",
        "已识别游戏目录",
        detected.executables.length > 1
          ? `找到 ${detected.executables.length} 个可执行文件，已识别为 ${getGameTypeMeta(detectedType).label}。`
          : `已识别为 ${getGameTypeMeta(detectedType).label}，并回填主程序与工作目录。`,
      )
    } catch (reason) {
      setError(formatError(reason))
    } finally {
      setBusy(null)
    }
  }

  async function chooseExecutable() {
    if (!runtimeAvailable) {
      setError("选择主程序需要 Kasumi 原生宿主，当前为浏览器预览。")
      return
    }
    try {
      const selected = await pickExecutable()
      if (!selected) {
        return
      }
      setGamePath(selected)
      setWorkingDirectory((current) => current || defaultWorkingDirectory(selected))
      setName((current) => current.trim() || executableStem(selected))
      setType(inferGameType(selected, selected))
      setError("")
    } catch (reason) {
      setError(formatError(reason))
    }
  }

  async function chooseCover() {
    if (!runtimeAvailable) {
      setError("选择封面需要 Kasumi 原生宿主，当前为浏览器预览。")
      return
    }
    try {
      const selected = await pickExecutable()
      if (!selected) {
        return
      }
      setBusy("cover")
      setError("")
      const dataUrl = await readImage(selected)
      setCoverImage(dataUrl)
    } catch (reason) {
      setError(formatError(reason))
    } finally {
      setBusy(null)
    }
  }

  function submit() {
    if (!name.trim()) {
      setError("请填写游戏名称。")
      return
    }
    if (!gamePath.trim()) {
      setError("请选择游戏主程序。")
      return
    }
    const game = createCustomGame({
      name,
      version:
        version.trim() ||
        (type === "gtavi_pc_for_xbox" ? "VIctory" : ""),
      type,
      gamePath,
      workingDirectory,
      arguments: argumentsValue,
      coverImage,
    })
    onAdd(game)
  }

  return (
    <div className="cb-modal-backdrop" role="presentation" onMouseDown={onClose}>
      <div
        className="cb-modal"
        role="dialog"
        aria-modal="true"
        aria-labelledby="add-game-title"
        onMouseDown={(event) => event.stopPropagation()}
      >
        <header className="cb-modal-head">
          <div>
            <span>本地游戏</span>
            <h2 id="add-game-title">添加游戏</h2>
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
          <div className="cb-field">
            <span>游戏类型</span>
            <div className="cb-type-picker" role="group" aria-label="游戏类型">
              {SELECTABLE_GAME_TYPES.map((option) => {
                const meta = getGameTypeMeta(option)
                const active = type === option
                return (
                  <button
                    key={option}
                    type="button"
                    className="cb-type-option"
                    data-active={active ? "true" : "false"}
                    aria-pressed={active}
                    onClick={() => setType(option)}
                    title={meta.description}
                  >
                    <span className="cb-type-option-icon" aria-hidden="true">
                      {meta.icon ? (
                        <img src={meta.icon} alt="" />
                      ) : (
                        <Sparkles size={14} strokeWidth={1.8} />
                      )}
                    </span>
                    <span>
                      <strong>{meta.short}</strong>
                      <small>{meta.label}</small>
                    </span>
                  </button>
                )
              })}
            </div>
          </div>

          <div className="cb-form-row">
            <label className="cb-field">
              <span>游戏名称</span>
              <input
                value={name}
                onChange={(event) => setName(event.currentTarget.value)}
                placeholder={`例如：${getGameTypeMeta(type).label}`}
                autoFocus
              />
            </label>
            <label className="cb-field cb-field-small">
              <span>版本</span>
              <input
                value={version}
                onChange={(event) => setVersion(event.currentTarget.value)}
                placeholder="可选"
              />
            </label>
          </div>

          <div className="cb-field">
            <span>游戏目录</span>
            <div className="cb-input-row">
              <input
                value={workingDirectory}
                onChange={(event) =>
                  setWorkingDirectory(event.currentTarget.value)
                }
                placeholder="选择游戏根目录后自动识别主程序"
              />
              <button
                type="button"
                className="cb-button cb-button-ghost"
                onClick={() => void chooseDirectory()}
                disabled={busy !== null}
              >
                {busy === "directory" ? (
                  <LoaderCircle className="spin" size={14} />
                ) : (
                  <FolderOpen size={14} strokeWidth={1.8} />
                )}
                浏览
              </button>
            </div>
          </div>

          <div className="cb-field">
            <span>主程序</span>
            <div className="cb-input-row">
              <input
                value={gamePath}
                onChange={(event) => setGamePath(event.currentTarget.value)}
                placeholder="游戏可执行文件路径"
              />
              <button
                type="button"
                className="cb-button cb-button-ghost"
                onClick={() => void chooseExecutable()}
              >
                <FolderOpen size={14} strokeWidth={1.8} />
                选择
              </button>
            </div>
          </div>

          <div className="cb-form-row">
            <label className="cb-field">
              <span>启动参数</span>
              <input
                value={argumentsValue}
                onChange={(event) =>
                  setArgumentsValue(event.currentTarget.value)
                }
                placeholder="可选，例如 -windowed"
              />
            </label>
            <div className="cb-field cb-field-small">
              <span>封面</span>
              <div className="cb-cover-picker">
                {coverImage ? (
                  <img src={coverImage} alt="封面预览" />
                ) : (
                  <span className="cb-cover-empty" aria-hidden="true">
                    <ImagePlus size={16} strokeWidth={1.7} />
                  </span>
                )}
                <button
                  type="button"
                  className="cb-button cb-button-ghost"
                  onClick={() => void chooseCover()}
                  disabled={busy !== null}
                >
                  {busy === "cover" ? (
                    <LoaderCircle className="spin" size={14} />
                  ) : (
                    <ImagePlus size={14} strokeWidth={1.8} />
                  )}
                  选择
                </button>
              </div>
            </div>
          </div>

          {error ? (
            <p className="cb-form-error" role="alert">
              {error}
            </p>
          ) : null}
        </div>

        <footer className="cb-modal-foot">
          <button type="button" className="cb-button cb-button-ghost" onClick={onClose}>
            取消
          </button>
          <button
            type="button"
            className="cb-button cb-button-primary"
            onClick={submit}
          >
            <Plus size={14} strokeWidth={2} aria-hidden="true" />
            添加到游戏库
          </button>
        </footer>
      </div>
    </div>
  )
}
