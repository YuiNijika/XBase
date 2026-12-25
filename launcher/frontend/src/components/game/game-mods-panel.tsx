import {
  AlertTriangle,
  ChevronDown,
  Download,
  FileArchive,
  FileCode2,
  FolderOpen,
  FolderPlus,
  Link2,
  LoaderCircle,
  Package,
  Puzzle,
  RefreshCw,
  Search,
  ShieldCheck,
  Trash2,
  X,
} from "lucide-react"
import { useCallback, useEffect, useRef, useState } from "react"

import { openModLibrary } from "@/lib/mods"
import {
  isGta5Type,
  isGta6Type,
  isUnrealDefinitiveType,
} from "@/lib/game-types"
import {
  formatError,
  importGameMod,
  installPrerequisites,
  listGameMods,
  pickDirectory,
  pickModArchive,
  pickModFile,
  removeGameMod,
  revealPath,
  setGamePluginEnabled,
} from "@/lib/runtime"
import type {
  AppNotice,
  GameModEntry,
  GameModsSnapshot,
  GameProfile,
  GamePrerequisiteEntry,
  RuntimeInfo,
} from "@/lib/types"

type GameModsPanelProps = {
  game: GameProfile
  runtime: RuntimeInfo
  onNotify: (
    tone: AppNotice["tone"],
    title: string,
    message?: string,
  ) => void
}

type ModFilter = string

type EnvState = "ok" | "warn" | "unknown"

// 筛选标签按 MOD 类型动态生成（默认“全部”），不再使用固定标签表

const linkModeLabels: Record<string, string> = {
  symlink: "软链接",
  hardlink: "硬链接",
  copy: "复制",
  mixed: "混合链接",
}

type PrereqTag = "传统" | "可选"
type PrereqCatalogItem = {
  key: string
  label: string
  desc: string
  tag: PrereqTag
  xbaseRecommended: boolean
}

// III / VC / SA 的常规前置目录与说明（顺序即安装建议）。
const LEGACY_PREREQ_CATALOG: PrereqCatalogItem[] = [
  {
    key: "asiloader",
    label: "ASI Loader",
    desc: "Ultimate ASI Loader，以 dinput8.dll 代理加载 .asi 插件。传统前置，必装。",
    tag: "传统",
    xbaseRecommended: true,
  },
  {
    key: "modloader",
    label: "ModLoader",
    desc: "thelink ModLoader，按 modloader\\ 目录加载模型、纹理与数据资源。传统前置，必装。",
    tag: "传统",
    xbaseRecommended: true,
  },
  {
    key: "cleo",
    label: "CLEO",
    desc: "CLEO 脚本引擎，运行 .cs 脚本。",
    tag: "传统",
    xbaseRecommended: false,
  },
  {
    key: "cleo_redux",
    label: "CLEO Redux",
    desc: "CLEO Redux，运行 .js / .ts 脚本。",
    tag: "传统",
    xbaseRecommended: false,
  },
  {
    key: "silentpatch",
    label: "SilentPatch",
    desc: "修复游戏已知问题的补丁，可选。",
    tag: "可选",
    xbaseRecommended: false,
  },
  {
    key: "d3d8to9",
    label: "D3D8to9",
    desc: "把 D3D8 调用转为 D3D9 的渲染兼容层，可选。",
    tag: "可选",
    xbaseRecommended: false,
  },
]
const XBASE_RECOMMENDED_KEYS = LEGACY_PREREQ_CATALOG.filter(
  (item) => item.xbaseRecommended,
).map((item) => item.key)

function formatInstalledAt(value?: number) {
  if (!value) {
    return ""
  }
  const date = new Date(value)
  if (Number.isNaN(date.getTime())) {
    return ""
  }
  return new Intl.DateTimeFormat("zh-CN", {
    year: "numeric",
    month: "2-digit",
    day: "2-digit",
    hour: "2-digit",
    minute: "2-digit",
  }).format(date)
}

export function GameModsPanel({
  game,
  runtime,
  onNotify,
}: GameModsPanelProps) {
  const [snapshot, setSnapshot] = useState<GameModsSnapshot | null>(null)
  const [loading, setLoading] = useState(false)
  const [error, setError] = useState("")
  const [toggling, setToggling] = useState<string | null>(null)
  const [importing, setImporting] = useState(false)
  const [removing, setRemoving] = useState<string | null>(null)
  const [importOpen, setImportOpen] = useState(false)
  const [query, setQuery] = useState("")
  const [filter, setFilter] = useState<ModFilter>("all")
  const [expandedMod, setExpandedMod] = useState<string | null>(null)
  const importMenuRef = useRef<HTMLDivElement | null>(null)
  const importTriggerRef = useRef<HTMLButtonElement | null>(null)
  const [prereqOpen, setPrereqOpen] = useState(false)
  const [prereqMode, setPrereqMode] = useState<"xbase" | "custom">("xbase")
  const [prereqSelected, setPrereqSelected] = useState<string[]>(
    XBASE_RECOMMENDED_KEYS,
  )
  const [prereqInstalling, setPrereqInstalling] = useState(false)

  const hasPath =
    Boolean(game.gamePath.trim()) || Boolean(game.workingDirectory.trim())

  useEffect(() => {
    if (!importOpen) {
      return
    }
    function handlePointerDown(event: globalThis.PointerEvent) {
      if (
        event.target instanceof Node &&
        !importMenuRef.current?.contains(event.target)
      ) {
        setImportOpen(false)
      }
    }
    function handleKeyDown(event: globalThis.KeyboardEvent) {
      if (event.key === "Escape") {
        setImportOpen(false)
        window.requestAnimationFrame(() => importTriggerRef.current?.focus())
      }
    }
    document.addEventListener("pointerdown", handlePointerDown)
    document.addEventListener("keydown", handleKeyDown)
    return () => {
      document.removeEventListener("pointerdown", handlePointerDown)
      document.removeEventListener("keydown", handleKeyDown)
    }
  }, [importOpen])

  const refresh = useCallback(async () => {
    if (!hasPath) {
      setSnapshot(null)
      setError("请先在「启动配置」中选择游戏主程序或目录。")
      return
    }
    if (!runtime.available) {
      setSnapshot(null)
      setError("浏览器预览模式无法读取本地 MOD，请在 Windows 宿主中查看。")
      return
    }
    setLoading(true)
    setError("")
    try {
      setSnapshot(await listGameMods(game))
    } catch (reason) {
      setSnapshot(null)
      setError(formatError(reason))
    } finally {
      setLoading(false)
    }
  }, [game, runtime.available, hasPath])

  useEffect(() => {
    void refresh()
  }, [refresh])

  async function handleImport(sourcePath: string) {
    setImporting(true)
    try {
      const result = await importGameMod(game, sourcePath, {
        gameType: game.type,
      })
      const warning = result.warnings?.length
        ? ` ${result.warnings.join(" ")}`
        : ""
      const modeLabel: Record<string, string> = {
        symlink: "软链接",
        hardlink: "硬链接",
        copy: "复制",
        mixed: "混合链接",
      }
      const linkInfo = result.linkMode
        ? ` 挂载方式：${modeLabel[result.linkMode] ?? result.linkMode}。`
        : ""
      const storageInfo = result.storagePath
        ? ` 原始文件：${result.storagePath}。`
        : ""
      onNotify(
        result.warnings?.length ? "info" : "success",
        `已导入 ${result.name}`,
        `共 ${result.fileCount} 个文件（${result.type}）。${linkInfo}${storageInfo}${warning}`.trim(),
      )
      await refresh()
    } catch (reason) {
      onNotify("error", "导入 MOD 失败", formatError(reason))
    } finally {
      setImporting(false)
    }
  }

  async function importFolder() {
    const path = await pickDirectory()
    if (path) {
      await handleImport(path)
    }
  }

  async function importArchive() {
    const path = await pickModArchive()
    if (path) {
      await handleImport(path)
    }
  }

  async function importModFile() {
    const path = await pickModFile()
    if (path) {
      await handleImport(path)
    }
  }

  function chooseImport(action: () => Promise<void>) {
    setImportOpen(false)
    void action()
  }

  function togglePrereqKey(key: string) {
    setPrereqSelected((prev) =>
      prev.includes(key) ? prev.filter((item) => item !== key) : [...prev, key],
    )
  }

  async function handleInstallPrerequisites() {
    const keys =
      prereqMode === "xbase" ? XBASE_RECOMMENDED_KEYS : prereqSelected
    if (keys.length === 0) {
      onNotify("info", "未选择前置", "请至少选择一个前置组件。")
      return
    }
    setPrereqInstalling(true)
    try {
      const result = await installPrerequisites(game, prereqMode, keys)
      const missing = result.missing ?? []
      if (missing.length) {
        onNotify(
          "info",
          "部分前置未随包提供",
          `已安装 ${result.installed.length} 个；缺 ${missing.join("、")}（放入 launcher 的 prerequisites/<game>/ 后重试）。共写入 ${result.copiedFiles} 个文件。`,
        )
      } else {
        onNotify(
          "success",
          "前置安装完成",
          `已安装 ${result.installed.length} 个，写入 ${result.copiedFiles} 个文件。`,
        )
      }
      setPrereqOpen(false)
      await refresh()
    } catch (reason) {
      onNotify("error", "安装前置失败", formatError(reason))
    } finally {
      setPrereqInstalling(false)
    }
  }

  async function togglePlugin(id: string, enabled: boolean, name: string) {
    setToggling(id)
    try {
      await setGamePluginEnabled(game, id, enabled)
      setSnapshot((current) =>
        current
          ? {
              ...current,
              plugins: current.plugins.map((plugin) =>
                plugin.id === id ? { ...plugin, enabled } : plugin,
              ),
            }
          : current,
      )
      onNotify("success", enabled ? "插件已启用" : "插件已停用", name)
    } catch (reason) {
      onNotify("error", "切换插件失败", formatError(reason))
    } finally {
      setToggling(null)
    }
  }

  async function removeMod(mod: GameModEntry) {
    if (!window.confirm(`确定卸载「${mod.name}」并删除其安装的文件？`)) {
      return
    }
    setRemoving(mod.id)
    try {
      const result = await removeGameMod(game, mod.id)
      onNotify(
        "success",
        `已卸载 ${mod.name}`,
        `删除了 ${result.fileCount} 个文件。`,
      )
      await refresh()
    } catch (reason) {
      onNotify("error", "卸载 MOD 失败", formatError(reason))
    } finally {
      setRemoving(null)
    }
  }

  async function openFolder(path: string) {
    try {
      await revealPath(path)
    } catch (reason) {
      onNotify("error", "无法打开目录", formatError(reason))
    }
  }

  const mods = (snapshot?.mods ?? []).filter((mod) => {
    const basename =
      (mod.id || mod.path || "").split(/[\\/]/).pop()?.toLocaleLowerCase("en") ??
      ""
    return basename !== ".data" && basename !== ".profiles"
  })
  const plugins = snapshot?.plugins ?? []
  const gta5 = isGta5Type(game.type)
  const gta6 = isGta6Type(game.type)
  const unreal = isUnrealDefinitiveType(game.type)
  const legacy = !gta5 && !unreal && !gta6
  const directories = snapshot?.modDirectories ?? []
  const launcherMods = mods.filter((mod) => mod.origin === "launcher")
  const brokenMods = launcherMods.filter((mod) => mod.linkHealth === "broken")
  const modTypes = Array.from(
    new Set(mods.map((mod) => (mod.type ?? "").trim()).filter(Boolean)),
  )
  const filterChips: Array<{ key: string; label: string; count: number }> = [
    { key: "all", label: "全部", count: mods.length },
    ...modTypes.map((type) => ({
      key: type,
      label: type,
      count: mods.filter((mod) => (mod.type ?? "").trim() === type).length,
    })),
    { key: "broken", label: "链接异常", count: brokenMods.length },
  ]
  const filteredMods = mods.filter((mod) => {
    if (filter === "all") {
      return true
    }
    if (filter === "broken") {
      return mod.linkHealth === "broken"
    }
    return (mod.type ?? "").trim() === filter
  })
  const normalizedQuery = query.trim().toLocaleLowerCase("zh-CN")
  const visibleMods = normalizedQuery
    ? filteredMods.filter((mod) =>
        [
          mod.name,
          mod.id,
          mod.author,
          mod.description,
          mod.type,
          mod.version,
        ]
          .join(" ")
          .toLocaleLowerCase("zh-CN")
          .includes(normalizedQuery),
      )
    : filteredMods
  const preferredDirectoryIds = gta5
    ? ["mods"]
    : unreal
      ? ["paks"]
      : gta6
        ? ["launcherMods", "xbaseMods"]
        : ["modloader"]
  const primaryModsDirectory =
    preferredDirectoryIds.reduce<string | undefined>(
      (match, id) =>
        match ??
        directories.find(
          (directory) => directory.id === id && directory.exists,
        )?.path,
      undefined,
    ) ??
    snapshot?.launcherModsDirectory ??
    snapshot?.gameRoot ??
    snapshot?.modsDirectory ??
    ""
  const supportText = gta5
    ? "支持 ASI、ScriptHookVDotNet、LML 与完整 DLC 文件夹；OIV / RPF 资源请用 OpenIV 安装。"
    : unreal
      ? "支持 .pak / .utoc / .ucas、LogicMods、UE4SS 与 Lua 脚本，安装到 Gameface。"
      : "原始文件存于 XBase/Launcher/Mods，游戏目录使用软链接挂载；冲突文件自动备份并在卸载时恢复。"
  const needsModLoader =
    legacy &&
    Boolean(snapshot?.xbaseExists) &&
    snapshot?.modLoaderInstalled === false &&
    mods.some((mod) => mod.origin === "launcher")
  const emptyModsText = gta5
    ? "暂未发现 MOD。可导入 ASI、ScriptHookVDotNet 脚本、LML 文件夹或 DLC。"
    : unreal
      ? "暂未发现 MOD。可导入 .pak / .utoc / .ucas、UE4SS 或 Lua 脚本。"
      : "暂未发现 MOD，点击「导入 MOD」选择文件夹、压缩包或单文件安装。"

  const envChecks: Array<{ label: string; state: EnvState; detail: string }> =
    []
  if (snapshot) {
    if (gta5) {
      envChecks.push({
        label: "ScriptHookV",
        state: snapshot.scriptHookInstalled ? "ok" : "warn",
        detail: snapshot.scriptHookInstalled ? "已安装" : "未检测到",
      })
      envChecks.push({
        label: "ASI Loader",
        state: snapshot.asiLoaderInstalled ? "ok" : "warn",
        detail: snapshot.asiLoaderInstalled ? "已安装" : "未检测到",
      })
    } else if (unreal) {
      envChecks.push({
        label: "UE4SS",
        state: snapshot.ue4ssInstalled ? "ok" : "warn",
        detail: snapshot.ue4ssInstalled ? "已安装" : "未检测到",
      })
      envChecks.push({
        label: "ASI Loader",
        state: snapshot.asiLoaderInstalled ? "ok" : "warn",
        detail: snapshot.asiLoaderInstalled ? "已安装" : "未检测到",
      })
    } else if (legacy) {
      envChecks.push({
        label: "ModLoader",
        state:
          snapshot.modLoaderInstalled === false
            ? "warn"
            : snapshot.modLoaderInstalled
              ? "ok"
              : "unknown",
        detail:
          snapshot.modLoaderInstalled === false
            ? "未检测到"
            : snapshot.modLoaderInstalled
              ? "已安装"
              : "未检测",
      })
      envChecks.push({
        label: "ASI Loader",
        state:
          snapshot.asiLoaderInstalled === false
            ? "warn"
            : snapshot.asiLoaderInstalled
              ? "ok"
              : "unknown",
        detail:
          snapshot.asiLoaderInstalled === false
            ? "未检测到"
            : snapshot.asiLoaderInstalled
              ? "已安装"
              : "未检测",
      })
    }
  }

  const requiredByMap = new Map<string, string[]>()
  const registerRequirement = (key: string, modName: string) => {
    const list = requiredByMap.get(key)
    if (!list) {
      requiredByMap.set(key, [modName])
      return
    }
    if (!list.includes(modName)) {
      list.push(modName)
    }
  }
  for (const mod of mods) {
    const type = (mod.type ?? "").toLocaleLowerCase("en")
    const keys = new Set<string>()
    for (const requirement of mod.prerequisites ?? []) {
      const normalized = requirement.trim().toLocaleLowerCase("en")
      if (!normalized) {
        continue
      }
      if (normalized.includes("redux")) {
        keys.add("cleo_redux")
      } else if (normalized.includes("cleo")) {
        keys.add("cleo")
      } else if (normalized.includes("modloader")) {
        keys.add("modloader")
      } else if (normalized.includes("silentpatch")) {
        keys.add("silentpatch")
      } else if (normalized.includes("d3d8to9")) {
        keys.add("d3d8to9")
      } else if (
        normalized.includes("scripthookv") &&
        normalized.includes("dotnet")
      ) {
        keys.add("scripthookvdotnet")
      } else if (normalized.includes("scripthook")) {
        keys.add("scripthookv")
      } else if (normalized.includes("ue4ss")) {
        keys.add("ue4ss")
      } else if (normalized.includes("lml") || normalized.includes("lenny")) {
        keys.add("lml")
      } else if (normalized.includes("asi")) {
        keys.add("asiloader")
      }
    }
    if (type.includes("redux")) {
      keys.add("cleo_redux")
    } else if (type.includes("cleo")) {
      keys.add("cleo")
    }
    if (type.includes("modloader")) {
      keys.add("modloader")
    }
    if (type.includes("lml")) {
      keys.add("lml")
    }
    if (type.includes("shvdn") || type.includes("scripthookvdotnet")) {
      keys.add("scripthookvdotnet")
    } else if (type === "scripts") {
      keys.add("scripthookvdotnet")
    }
    if (type.includes("ue4ss")) {
      keys.add("ue4ss")
    }
    if (type === "mixed") {
      keys.add("modloader")
      keys.add("asiloader")
    }
    if (type.includes("asi")) {
      keys.add("asiloader")
    }
    if (keys.size > 0) {
      keys.add("asiloader")
    }
    for (const key of keys) {
      registerRequirement(key, mod.name)
    }
  }

  const fallbackPrerequisites: GamePrerequisiteEntry[] = envChecks.map(
    (item) => ({
      key: item.label.toLocaleLowerCase("en").replace(/\s+/g, "_"),
      label: item.label,
      detected: item.state === "ok",
      detectedPath: null,
      scanScope: "root",
      hint: undefined,
    }),
  )
  const sourcePrerequisites =
    snapshot?.prerequisites && snapshot.prerequisites.length > 0
      ? snapshot.prerequisites
      : fallbackPrerequisites
  const prerequisiteItems = sourcePrerequisites.map((item) => ({
    ...item,
    requiredBy: requiredByMap.get(item.key) ?? [],
  }))
  const missingRequiredPrerequisites = prerequisiteItems.filter(
    (item) => item.requiredBy.length > 0 && !item.detected,
  )
  const requiredPrerequisites = prerequisiteItems.filter(
    (item) => item.requiredBy.length > 0,
  )
  const scopeLabel = (scope: string) =>
    scope === "scriptsPlugins"
      ? "检测位置：scripts / plugins"
      : "检测位置：游戏根目录"

  const noMatchText = normalizedQuery
    ? `没有匹配「${query.trim()}」的 MOD。`
    : filter === "broken"
      ? "没有链接异常的 MOD。"
      : filter === "launcher"
        ? "还没有通过启动器安装的 MOD。"
        : "没有可显示的 MOD。"

  return (
    <section className="cb-detail cb-mods-page">
      <div className="cb-mods-topbar">
        <p className="cb-mods-support">{supportText}</p>
        <div className="cb-mods-toolbar">
          <div className="cb-mods-import" ref={importMenuRef}>
            <button
              ref={importTriggerRef}
              type="button"
              className="cb-button cb-button-primary"
              onClick={() => setImportOpen((value) => !value)}
              disabled={!runtime.available || importing || !hasPath}
              aria-expanded={importOpen}
              aria-haspopup="menu"
              aria-controls="xbase-mods-import-menu"
            >
              <FolderPlus size={14} strokeWidth={1.9} />
              导入 MOD
              <ChevronDown
                className="cb-mods-import-chevron"
                data-open={importOpen ? "true" : "false"}
                size={13}
                strokeWidth={1.9}
              />
            </button>
            {importOpen ? (
              <div
                id="xbase-mods-import-menu"
                className="cb-mods-import-menu"
                role="menu"
                aria-label="导入 MOD"
              >
                <button
                  type="button"
                  role="menuitem"
                  onClick={() => chooseImport(importFolder)}
                >
                  <FolderPlus size={14} strokeWidth={1.9} />
                  <span>
                    <strong>导入文件夹</strong>
                    <small>选择已解压的 MOD 目录</small>
                  </span>
                </button>
                <button
                  type="button"
                  role="menuitem"
                  onClick={() => chooseImport(importArchive)}
                >
                  <FileArchive size={14} strokeWidth={1.9} />
                  <span>
                    <strong>导入压缩包</strong>
                    <small>支持 .zip 压缩包</small>
                  </span>
                </button>
                <button
                  type="button"
                  role="menuitem"
                  onClick={() => chooseImport(importModFile)}
                >
                  <FileCode2 size={14} strokeWidth={1.9} />
                  <span>
                    <strong>导入 MOD 文件</strong>
                    <small>
                      选择 .asi、.dll、.cs、.pak、.lua 等单文件
                    </small>
                  </span>
                </button>
              </div>
            ) : null}
          </div>
          <button
            type="button"
            className="cb-button cb-button-ghost"
            onClick={() => void refresh()}
            disabled={loading}
          >
            <RefreshCw
              className={loading ? "spin" : ""}
              size={14}
              strokeWidth={1.9}
            />
            刷新
          </button>
          <button
            type="button"
            className="cb-button cb-button-ghost"
            onClick={() => void openModLibrary()}
          >
            <Download size={14} strokeWidth={1.9} />
            在线 MOD 库
          </button>
        </div>
      </div>

      {importing ? (
        <p className="cb-panel-note cb-mods-status">
          <LoaderCircle className="spin" size={14} /> 正在导入…
        </p>
      ) : null}

      {loading ? (
        <p className="cb-panel-note cb-mods-status">
          <LoaderCircle className="spin" size={14} /> 正在读取…
        </p>
      ) : null}

      {error ? (
        <p className="cb-form-error" role="alert">
          {error}
        </p>
      ) : null}

      {needsModLoader ? (
        <p className="cb-mod-warning" role="alert">
          <AlertTriangle size={14} strokeWidth={1.9} />
          未检测到 ModLoader（scripts/modloader.asi）。依赖 modloader
          的模型、纹理等资源可能不会加载，请先安装 ModLoader。
        </p>
      ) : null}

      {snapshot && !snapshot.xbaseExists ? (
        <p className="cb-panel-note">
          该游戏目录还没有 XBase。启动一次游戏或安装 XBase 后即可在这里管理 MOD 与插件。
        </p>
      ) : null}

      {snapshot && snapshot.xbaseExists ? (
        <>
          <div className="cb-mod-stats" role="list" aria-label="MOD 概览">
            <div role="listitem">
              <Package size={14} strokeWidth={1.9} />
              <span>已安装 MOD</span>
              <strong>{mods.length}</strong>
            </div>
            <div role="listitem">
              <Link2 size={14} strokeWidth={1.9} />
              <span>Launcher 安装</span>
              <strong>{launcherMods.length}</strong>
            </div>
            <div role="listitem">
              <Puzzle size={14} strokeWidth={1.9} />
              <span>XPlugins</span>
              <strong>{plugins.length}</strong>
            </div>
            <div
              role="listitem"
              data-state={brokenMods.length ? "warning" : "ok"}
            >
              <ShieldCheck size={14} strokeWidth={1.9} />
              <span>链接异常</span>
              <strong>{brokenMods.length}</strong>
            </div>
          </div>

          {brokenMods.length ? (
            <p className="cb-mod-warning" role="alert">
              <AlertTriangle size={14} strokeWidth={1.9} />
              {brokenMods.length} 个 MOD
              的挂载链接已失效。游戏更新、手动移动文件或清理目录后可能出现，建议重新导入或卸载后重装。
            </p>
          ) : null}

          {missingRequiredPrerequisites.length > 0 ? (
            <p className="cb-mod-warning" role="alert">
              <AlertTriangle size={14} strokeWidth={1.9} />
              已安装的 MOD 缺少前置组件：
              {missingRequiredPrerequisites.map((item) => item.label).join("、")}
              。建议先补齐前置组件，否则相关 MOD 可能不会生效。
            </p>
          ) : null}

          <div className="cb-detail-grid">
            <div className="cb-panel cb-mods-panel">
              <header className="cb-panel-head">
                <div>
                  <h2>
                    已安装 MOD
                    <span className="cb-mod-count">{mods.length}</span>
                  </h2>
                  <span>
                    原始文件存于 XBase/Launcher/Mods，游戏目录用软链接挂载。
                  </span>
                </div>
                <button
                  type="button"
                  className="cb-button cb-button-ghost"
                  onClick={() =>
                    void openFolder(
                      primaryModsDirectory || snapshot.modsDirectory,
                    )
                  }
                >
                  <FolderOpen size={13} strokeWidth={1.8} />
                  打开 Mods
                </button>
              </header>

              {mods.length ? (
                <div className="cb-mods-controls">
                  <label className="cb-mods-search">
                    <Search size={14} strokeWidth={1.9} aria-hidden="true" />
                    <input
                      type="search"
                      value={query}
                      onChange={(event) => setQuery(event.currentTarget.value)}
                      placeholder="搜索 MOD 名称、作者或类型"
                      aria-label="搜索已安装 MOD"
                    />
                    {query ? (
                      <button
                        type="button"
                        onClick={() => setQuery("")}
                        aria-label="清除搜索"
                      >
                        清除
                      </button>
                    ) : null}
                  </label>
                  <div
                    className="cb-mods-filters"
                    role="tablist"
                    aria-label="筛选已安装 MOD"
                  >
                    {filterChips.map((chip) => (
                      <button
                        key={chip.key}
                        type="button"
                        role="tab"
                        data-active={filter === chip.key ? "true" : "false"}
                        aria-selected={filter === chip.key}
                        onClick={() => setFilter(chip.key)}
                      >
                        {chip.label}
                        <span>{chip.count}</span>
                      </button>
                    ))}
                  </div>
                </div>
              ) : null}

              {mods.length === 0 ? (
                <p className="cb-panel-note">{emptyModsText}</p>
              ) : visibleMods.length === 0 ? (
                <p className="cb-panel-note">{noMatchText}</p>
              ) : (
                <ul className="cb-mod-list">
                  {visibleMods.map((mod) => {
                    const rowKey = `${mod.origin ?? "pkg"}:${mod.id}`
                    const expanded = expandedMod === rowKey
                    const installedAt = formatInstalledAt(mod.installedAt)
                    const linkMode = mod.linkMode
                      ? (linkModeLabels[mod.linkMode] ?? mod.linkMode)
                      : ""
                    const prerequisites = Array.isArray(mod.prerequisites)
                      ? mod.prerequisites.filter(Boolean)
                      : []
                    return (
                      <li
                        key={rowKey}
                        className="cb-mod-row"
                        data-expanded={expanded ? "true" : "false"}
                      >
                        <div className="cb-mod-main">
                          <strong>{mod.name}</strong>
                          <span>
                            {[
                              mod.version && `v${mod.version}`,
                              mod.author,
                              mod.type,
                              typeof mod.fileCount === "number"
                                ? `${mod.fileCount} 个文件`
                                : "",
                            ]
                              .filter(Boolean)
                              .join(" · ") || mod.id}
                          </span>
                          <div className="cb-mod-badges">
                            {linkMode ? <em>{linkMode}</em> : null}
                            {mod.linkHealth === "broken" ? (
                              <em data-tone="danger">
                                缺失 {mod.missingLinks ?? 1} 个链接
                              </em>
                            ) : mod.origin === "launcher" ? (
                              <em data-tone="ok">链接正常</em>
                            ) : null}
                            {mod.conflicts ? (
                              <em data-tone="warn">
                                覆盖 {mod.conflicts} 个原文件
                              </em>
                            ) : null}
                            {mod.linkFallbacks ? (
                              <em data-tone="warn">
                                复制退化 {mod.linkFallbacks} 个
                              </em>
                            ) : null}
                          </div>
                          {mod.description ? <p>{mod.description}</p> : null}
                          {expanded ? (
                            <div className="cb-mod-detail">
                              <dl>
                                <div>
                                  <dt>安装方式</dt>
                                  <dd>{linkMode || "未知"}</dd>
                                </div>
                                <div>
                                  <dt>安装时间</dt>
                                  <dd>{installedAt || "未知"}</dd>
                                </div>
                                <div>
                                  <dt>记录路径</dt>
                                  <dd title={mod.recordPath}>
                                    {mod.recordPath || "未记录"}
                                  </dd>
                                </div>
                                <div>
                                  <dt>原始文件</dt>
                                  <dd title={mod.storagePath ?? mod.path}>
                                    {mod.storagePath || mod.path}
                                  </dd>
                                </div>
                                <div>
                                  <dt>来源</dt>
                                  <dd title={mod.sourcePath}>
                                    {mod.sourcePath || "未记录"}
                                  </dd>
                                </div>
                                {prerequisites.length ? (
                                  <div>
                                    <dt>前置依赖</dt>
                                    <dd>{prerequisites.join("、")}</dd>
                                  </div>
                                ) : null}
                              </dl>
                              {mod.linkHealth === "broken" ? (
                                <p className="cb-mod-detail-warning">
                                  <AlertTriangle
                                    size={13}
                                    strokeWidth={1.9}
                                  />
                                  挂载目标缺失，MOD
                                  文件可能不会在游戏中生效。请重新导入或卸载后重装。
                                </p>
                              ) : null}
                            </div>
                          ) : null}
                        </div>
                        <div className="cb-mod-actions">
                          <button
                            type="button"
                            className="cb-icon-button"
                            onClick={() =>
                              setExpandedMod(expanded ? null : rowKey)
                            }
                            aria-expanded={expanded}
                            title={expanded ? "收起详情" : "查看详情"}
                            aria-label={`${expanded ? "收起" : "查看"} ${mod.name} 详情`}
                          >
                            <ChevronDown
                              className="cb-mod-expand"
                              data-open={expanded ? "true" : "false"}
                              size={14}
                              strokeWidth={1.8}
                            />
                          </button>
                          {mod.origin === "launcher" ? (
                            <button
                              type="button"
                              className="cb-icon-button cb-icon-danger"
                              onClick={() => void removeMod(mod)}
                              disabled={removing === mod.id}
                              title="卸载并删除文件"
                              aria-label={`卸载 ${mod.name}`}
                            >
                              <Trash2 size={14} strokeWidth={1.8} />
                            </button>
                          ) : null}
                          <button
                            type="button"
                            className="cb-icon-button"
                            onClick={() => void openFolder(mod.path)}
                            aria-label={`打开 ${mod.name}`}
                          >
                            <FolderOpen size={14} strokeWidth={1.8} />
                          </button>
                        </div>
                      </li>
                    )
                  })}
                </ul>
              )}
            </div>

            <div className="cb-panel cb-mods-side">
              <header className="cb-panel-head">
                <div>
                  <h2>
                    XPlugins
                    <span className="cb-mod-count">{plugins.length}</span>
                  </h2>
                  <span>XBase 插件，可在此启用或停用。</span>
                </div>
                <button
                  type="button"
                  className="cb-button cb-button-ghost"
                  onClick={() => void openFolder(snapshot.pluginsDirectory)}
                >
                  <FolderOpen size={13} strokeWidth={1.8} />
                  打开 Plugins
                </button>
              </header>

              {plugins.length === 0 ? (
                <p className="cb-panel-note">暂未发现 XPlugins 插件。</p>
              ) : (
                <ul className="cb-mod-list">
                  {plugins.map((plugin) => (
                    <li key={plugin.id} className="cb-plugin-row">
                      <div>
                        <strong>{plugin.name}</strong>
                        <span>
                          {[plugin.version && `v${plugin.version}`, plugin.id]
                            .filter(Boolean)
                            .join(" · ")}
                        </span>
                        {plugin.description ? (
                          <p>{plugin.description}</p>
                        ) : null}
                      </div>
                      <label className="cb-switch">
                        <input
                          type="checkbox"
                          checked={plugin.enabled}
                          disabled={toggling === plugin.id}
                          onChange={(event) =>
                            void togglePlugin(
                              plugin.id,
                              event.currentTarget.checked,
                              plugin.name,
                            )
                          }
                        />
                        <span>{plugin.enabled ? "已启用" : "已停用"}</span>
                      </label>
                    </li>
                  ))}
                </ul>
              )}
            </div>
          </div>

          {requiredPrerequisites.length > 0 ? (
            <div className="cb-panel cb-prereq-panel">
              <header className="cb-panel-head">
                <div>
                  <h2>
                    前置组件
                    <span className="cb-mod-count">
                      {requiredPrerequisites.length}
                    </span>
                  </h2>
                  <span>
                    仅为已安装 MOD 所需的前置组件，缺失时相关 MOD 可能不会生效。
                  </span>
                </div>
                <div className="cb-prereq-head-actions">
                  {legacy ? (
                    <button
                      type="button"
                      className="cb-button cb-button-primary"
                      onClick={() => setPrereqOpen(true)}
                      disabled={!runtime.available || !hasPath}
                    >
                      <Download size={13} strokeWidth={1.9} />
                      安装前置
                    </button>
                  ) : null}
                  <button
                    type="button"
                    className="cb-button cb-button-ghost"
                    onClick={() => void refresh()}
                    disabled={loading}
                  >
                    <RefreshCw
                      className={loading ? "spin" : ""}
                      size={13}
                      strokeWidth={1.9}
                    />
                    重新检测
                  </button>
                </div>
              </header>
              <ul className="cb-prereq-grid">
                {requiredPrerequisites.map((item) => (
                  <li
                    key={item.key}
                    className="cb-prereq-item"
                    data-state={item.detected ? "ok" : "missing"}
                  >
                    <div className="cb-prereq-main">
                      <div className="cb-prereq-title">
                        <i aria-hidden="true" />
                        <strong>{item.label}</strong>
                      </div>
                      <span
                        className="cb-prereq-path"
                        title={item.detectedPath ?? undefined}
                      >
                        {item.detected
                          ? item.detectedPath
                            ? item.detectedPath.split(/[\\/]/).pop()
                            : "已检测到"
                          : item.hint || scopeLabel(item.scanScope)}
                      </span>
                      <span className="cb-prereq-by">
                        关联 MOD：{item.requiredBy.join("、")}
                      </span>
                    </div>
                    <span className="cb-prereq-state">
                      {item.detected ? "已检测" : "丢失"}
                    </span>
                  </li>
                ))}
              </ul>
            </div>
          ) : null}

          {prereqOpen ? (
            <div
              className="cb-modal-backdrop"
              role="dialog"
              aria-modal="true"
              aria-label="安装前置组件"
            >
              <div className="cb-modal cb-prereq-modal">
                <header className="cb-modal-head">
                  <div>
                    <h3>安装前置组件</h3>
                    <span>选择来源；推荐使用 XBase 附带，或自定义勾选传统前置。</span>
                  </div>
                  <button
                    type="button"
                    className="cb-icon-button"
                    onClick={() => setPrereqOpen(false)}
                    aria-label="关闭"
                  >
                    <X size={15} strokeWidth={1.9} />
                  </button>
                </header>
                <div className="cb-prereq-modes" role="tablist">
                  <button
                    type="button"
                    role="tab"
                    data-active={prereqMode === "xbase" ? "true" : "false"}
                    aria-selected={prereqMode === "xbase"}
                    onClick={() => setPrereqMode("xbase")}
                  >
                    <strong>XBase 推荐</strong>
                    <small>随 XBase 附带：ASI 加载桩 + XBaseModLoader</small>
                  </button>
                  <button
                    type="button"
                    role="tab"
                    data-active={prereqMode === "custom" ? "true" : "false"}
                    aria-selected={prereqMode === "custom"}
                    onClick={() => setPrereqMode("custom")}
                  >
                    <strong>自定义</strong>
                    <small>手动勾选传统前置（ASI Loader / ModLoader / CLEO…）</small>
                  </button>
                </div>
                {prereqMode === "xbase" ? (
                  <p className="cb-panel-note">
                    将安装 XBase 自带的 ASI 加载桩（dinput8）与
                    XBaseModLoader；需要 CLEO、SilentPatch 等请切到「自定义」勾选。
                  </p>
                ) : null}
                <ul className="cb-prereq-catalog">
                  {LEGACY_PREREQ_CATALOG.map((item) => {
                    const checked =
                      prereqMode === "xbase"
                        ? XBASE_RECOMMENDED_KEYS.includes(item.key)
                        : prereqSelected.includes(item.key)
                    return (
                      <li key={item.key} data-checked={checked ? "true" : "false"}>
                        <label>
                          <input
                            type="checkbox"
                            checked={checked}
                            disabled={prereqMode === "xbase"}
                            onChange={() => togglePrereqKey(item.key)}
                          />
                          <span>
                            <strong>{item.label}</strong>
                            <em data-tag={item.tag}>{item.tag}</em>
                          </span>
                        </label>
                        <p>{item.desc}</p>
                      </li>
                    )
                  })}
                </ul>
                <footer className="cb-modal-actions">
                  <button
                    type="button"
                    className="cb-button cb-button-ghost"
                    onClick={() => setPrereqOpen(false)}
                  >
                    取消
                  </button>
                  <button
                    type="button"
                    className="cb-button cb-button-primary"
                    onClick={() => void handleInstallPrerequisites()}
                    disabled={prereqInstalling}
                  >
                    {prereqInstalling ? (
                      <LoaderCircle className="spin" size={14} />
                    ) : (
                      <Download size={14} strokeWidth={1.9} />
                    )}
                    安装
                  </button>
                </footer>
              </div>
            </div>
          ) : null}
        </>
      ) : null}
    </section>
  )
}
