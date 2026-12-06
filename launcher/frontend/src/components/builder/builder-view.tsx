import {
  Check,
  ChevronDown,
  FileJson,
  FolderOpen,
  Hammer,
  Loader2,
  Package,
  RefreshCw,
  Upload,
} from "lucide-react"
import { useState } from "react"

import { BrandIcon } from "@/components/ui/brand-icon"
import {
  importGameMod,
  packageMod,
  pickDirectory,
  scanModSource,
  writeModManifest,
} from "@/lib/runtime"
import type {
  AppNotice,
  GameProfile,
  ModBuilderFileEntry,
  ModBuilderManifest,
  ModSourceFile,
  ModSourceScan,
} from "@/lib/types"

type BuilderViewProps = {
  activeGame: GameProfile | null
  runtimeAvailable: boolean
  onNotify: (tone: AppNotice["tone"], title: string, message?: string) => void
}

const GAME_FILTERS: Array<{ value: string; label: string }> = [
  { value: "gtaiii", label: "III" },
  { value: "gtavc", label: "VC" },
  { value: "gtasa", label: "SA" },
]

const MOD_TYPES = ["ModLoader", "CLEO", "ASI", "XBase", "Mixed"]

const CLEO_EXT = new Set(["cs", "js", "ts", "cleo", "csa"])
const ASI_EXT = new Set(["asi", "dll", "ini"])

function normalizePath(value: string): string {
  return value.replace(/\\/g, "/").replace(/^\/+|\/+$/g, "")
}

function normalizeGame(value: string): string {
  switch (value.toLowerCase()) {
    case "iii":
    case "gta3":
    case "gtaiii":
    case "gtaiii_de":
      return "gtaiii"
    case "vc":
    case "gtavc":
    case "gtavc_de":
      return "gtavc"
    case "sa":
    case "gtasa":
    case "gtasa_de":
      return "gtasa"
    default:
      return value.toLowerCase()
  }
}

function joinFolderTarget(
  installTo: string,
  sourcePath: string,
  suffix: string,
): string {
  const folder = normalizePath(sourcePath).split("/").filter(Boolean).pop() ?? ""
  const base = normalizePath(installTo)
  const baseLast = base.split("/").filter(Boolean).pop() ?? ""
  const joined =
    folder && baseLast !== folder ? (base ? `${base}/${folder}` : folder) : base
  if (!suffix) {
    return joined
  }
  return joined ? `${joined}/${suffix}` : suffix
}

function inferType(files: ModSourceFile[]): string {
  let hasModloader = false
  let hasCleo = false
  let hasAsi = false
  for (const file of files) {
    const ext = file.extension.toLowerCase()
    if (file.targetFolder === "modloader") {
      hasModloader = true
    } else if (file.targetFolder === "cleo" || CLEO_EXT.has(ext)) {
      hasCleo = true
    } else if (file.targetFolder === "plugins" || ASI_EXT.has(ext)) {
      hasAsi = true
    }
  }
  const kinds = [hasModloader, hasCleo, hasAsi].filter(Boolean).length
  if (kinds > 1) {
    return "Mixed"
  }
  if (hasModloader) {
    return "ModLoader"
  }
  if (hasCleo) {
    return "CLEO"
  }
  if (hasAsi) {
    return "ASI"
  }
  return "Mixed"
}

function sanitizeBaseName(value: string): string {
  const cleaned = value
    .replace(/[<>:"/\\|?*\u0000-\u001f]/g, "")
    .replace(/\s+/g, " ")
    .trim()
  return cleaned || "mod"
}

function inferXbaseTarget(relative: string, baseName: string): string {
  const path = normalizePath(relative)
  const lower = path.toLowerCase()
  if (lower.startsWith("xbase/") || lower.startsWith("plugins/")) {
    return path
  }
  const fileName = path.split("/").pop() ?? path
  const extension = fileName.includes(".")
    ? (fileName.split(".").pop() ?? "").toLowerCase()
    : ""
  if (
    extension === "asi" ||
    extension === "dll" ||
    extension === "ini" ||
    extension === "cxx"
  ) {
    return `plugins/${fileName}`
  }
  return `XBase/Mods/${baseName}/${path}`
}

function findLink(
  manifest: ModBuilderManifest | null,
  kind: "gtamodx" | "github",
): string {
  const link = manifest?.links?.find((item) => item.kind === kind)
  return link?.url ?? ""
}

function buildRows(
  scan: ModSourceScan,
  xbase = false,
  baseName = "",
): ModBuilderFileEntry[] {
  const entries = (scan.manifest?.files ?? [])
    .map((entry) => ({
      path: normalizePath(entry.path),
      installTo: normalizePath(entry.installTo),
      games: (entry.games ?? []).map(normalizeGame),
    }))
    .filter((entry) => entry.path && entry.installTo)
    .sort((left, right) => right.path.length - left.path.length)

  return scan.files.map((file) => {
    const rel = normalizePath(file.relativePath)
    const exact = entries.find((entry) => entry.path === rel)
    if (exact) {
      return { path: rel, installTo: exact.installTo, games: exact.games }
    }
    const folder = entries.find((entry) => rel.startsWith(`${entry.path}/`))
    if (folder) {
      const suffix = rel.slice(folder.path.length + 1)
      return {
        path: rel,
        installTo: joinFolderTarget(folder.installTo, folder.path, suffix),
        games: folder.games,
      }
    }
    return {
      path: rel,
      installTo: xbase
        ? inferXbaseTarget(rel, baseName || "mod")
        : file.suggestedInstallTo,
      games: [],
    }
  })
}

function formatBytes(value: number): string {
  if (!value) {
    return "0 B"
  }
  const units = ["B", "KB", "MB", "GB"]
  let size = value
  let unit = 0
  while (size >= 1024 && unit < units.length - 1) {
    size /= 1024
    unit += 1
  }
  return `${size.toFixed(unit === 0 ? 0 : 1)} ${units[unit]}`
}

export function BuilderView({
  activeGame,
  runtimeAvailable,
  onNotify,
}: BuilderViewProps) {
  const [scan, setScan] = useState<ModSourceScan | null>(null)
  const [files, setFiles] = useState<ModBuilderFileEntry[]>([])
  const [scanning, setScanning] = useState(false)
  const [busy, setBusy] = useState<"" | "generate" | "package" | "import">("")
  const [result, setResult] = useState<{ path: string; content: string } | null>(
    null,
  )
  const [showPreview, setShowPreview] = useState(false)
  const [form, setForm] = useState({
    name: "",
    version: "1.0.0",
    author: "",
    description: "",
    type: "ModLoader",
    baseName: "",
    xbaseEngines: "",
    gtamodx: "",
    github: "",
  })

  function applyScan(next: ModSourceScan) {
    setScan(next)
    const manifest = next.manifest
    const xbaseManifest = next.xbaseManifest ?? null
    const manifestType = (manifest?.type ?? "").toLowerCase()
    const isXbase =
      manifestType === "xbase" || next.hasXbaseManifest === true
    const baseName = sanitizeBaseName(
      manifest?.xbase?.baseName ||
        xbaseManifest?.xbase?.baseName ||
        xbaseManifest?.name ||
        manifest?.name ||
        next.name,
    )
    setForm({
      name: manifest?.name || xbaseManifest?.name || next.name || "",
      version: manifest?.version || xbaseManifest?.version || "1.0.0",
      author: manifest?.author || xbaseManifest?.author || "",
      description: manifest?.description || xbaseManifest?.description || "",
      type:
        manifestType === "xbase"
          ? "XBase"
          : manifest?.type || (isXbase ? "XBase" : inferType(next.files)),
      baseName,
      xbaseEngines:
        manifest?.xbase?.engines || xbaseManifest?.engines?.xbase || "",
      gtamodx: findLink(manifest, "gtamodx"),
      github: findLink(manifest, "github"),
    })
    setFiles(buildRows(next, isXbase, baseName))
    setResult(null)
    setShowPreview(false)
  }

  function activeBaseName(): string {
    return sanitizeBaseName(form.baseName || form.name || scan?.name || "mod")
  }

  function changeType(value: string) {
    const wasXbase = form.type === "XBase"
    const nowXbase = value === "XBase"
    const baseName = nowXbase
      ? sanitizeBaseName(form.baseName || form.name || scan?.name || "mod")
      : ""
    setForm((current) => ({
      ...current,
      type: value,
      ...(nowXbase && !current.baseName ? { baseName } : {}),
    }))
    if (scan && (wasXbase || nowXbase)) {
      setFiles(buildRows({ ...scan, manifest: null }, nowXbase, baseName))
    }
  }

  async function handlePick() {
    if (!runtimeAvailable) {
      onNotify("info", "当前是浏览器预览", "请在 Windows 宿主中使用 MOD 构建器。")
      return
    }
    if (scanning) {
      return
    }
    setScanning(true)
    try {
      const directory = await pickDirectory()
      if (!directory) {
        return
      }
      const scanned = await scanModSource(directory, activeGame?.type)
      applyScan(scanned)
      onNotify(
        "success",
        "已扫描 MOD 目录",
        `发现 ${scanned.fileCount} 个文件。${
          scanned.warnings?.length ? scanned.warnings.join(" ") : ""
        }`.trim(),
      )
    } catch (error) {
      onNotify(
        "error",
        "扫描失败",
        error instanceof Error ? error.message : String(error),
      )
    } finally {
      setScanning(false)
    }
  }

  async function handleRescan() {
    if (!scan || !runtimeAvailable || scanning) {
      return
    }
    setScanning(true)
    try {
      const scanned = await scanModSource(scan.root, activeGame?.type)
      applyScan(scanned)
      onNotify(
        "success",
        "已重新扫描",
        `发现 ${scanned.fileCount} 个文件。${
          scanned.warnings?.length ? scanned.warnings.join(" ") : ""
        }`.trim(),
      )
    } catch (error) {
      onNotify(
        "error",
        "重新扫描失败",
        error instanceof Error ? error.message : String(error),
      )
    } finally {
      setScanning(false)
    }
  }

  function resetMapping() {
    if (scan) {
      setFiles(
        buildRows(
          { ...scan, manifest: null },
          form.type === "XBase",
          activeBaseName(),
        ),
      )
    }
  }

  function patchFile(index: number, patch: Partial<ModBuilderFileEntry>) {
    setFiles((current) =>
      current.map((entry, position) =>
        position === index ? { ...entry, ...patch } : entry,
      ),
    )
  }

  function toggleGame(index: number, game: string) {
    setFiles((current) =>
      current.map((entry, position) => {
        if (position !== index) {
          return entry
        }
        const games = entry.games.includes(game)
          ? entry.games.filter((value) => value !== game)
          : [...entry.games, game]
        return { ...entry, games }
      }),
    )
  }

  function buildManifest(): ModBuilderManifest | null {
    const isXbase = form.type === "XBase"
    const baseName = activeBaseName()
    const valid = files
      .map((entry) => ({
        path: normalizePath(entry.path),
        installTo: normalizePath(entry.installTo),
        games: entry.games,
      }))
      .filter((entry) => entry.path && entry.installTo)
    if (valid.length === 0) {
      onNotify("error", "没有有效的文件映射", "请至少为一个文件填写安装目标路径。")
      return null
    }
    if (
      isXbase &&
      !valid.some((entry) => entry.path.toLowerCase() === "package.json")
    ) {
      valid.push({
        path: "package.json",
        installTo: `XBase/Mods/${baseName}/package.json`,
        games: [],
      })
    }
    const links: NonNullable<ModBuilderManifest["links"]> = []
    if (form.gtamodx.trim()) {
      links.push({ kind: "gtamodx", label: "GTAMODX", url: form.gtamodx.trim() })
    }
    if (form.github.trim()) {
      links.push({ kind: "github", label: "GitHub", url: form.github.trim() })
    }
    return {
      name: form.name.trim() || scan?.name || "Imported Mod",
      version: form.version.trim() || "1.0.0",
      author: form.author.trim(),
      description: form.description.trim(),
      type: form.type,
      ...(isXbase
        ? {
            xbase: {
              baseName,
              ...(form.xbaseEngines.trim()
                ? { engines: form.xbaseEngines.trim() }
                : {}),
            },
          }
        : {}),
      ...(links.length ? { links } : {}),
      ...(scan?.readmePath ? { readmePath: scan.readmePath } : {}),
      files: valid,
    }
  }

  async function ensureManifest(): Promise<{
    manifest: ModBuilderManifest
    path: string
    content: string
  } | null> {
    if (!scan || !runtimeAvailable) {
      return null
    }
    const manifest = buildManifest()
    if (!manifest) {
      return null
    }
    const written = await writeModManifest(scan.root, manifest)
    setResult({ path: written.path, content: written.content })
    return { manifest, path: written.path, content: written.content }
  }

  async function handleGenerate() {
    if (!scan || busy) {
      return
    }
    setBusy("generate")
    try {
      const written = await ensureManifest()
      if (written) {
        onNotify("success", "已生成 modx.json", written.path)
      }
    } catch (error) {
      onNotify(
        "error",
        "生成 modx.json 失败",
        error instanceof Error ? error.message : String(error),
      )
    } finally {
      setBusy("")
    }
  }

  async function handlePackage() {
    if (!scan || busy) {
      return
    }
    setBusy("package")
    try {
      const written = await ensureManifest()
      if (!written) {
        return
      }
      const packed = await packageMod(scan.root)
      onNotify(
        "success",
        "已打包 MOD",
        `${packed.path} · ${formatBytes(packed.size)}`,
      )
    } catch (error) {
      onNotify(
        "error",
        "打包失败",
        error instanceof Error ? error.message : String(error),
      )
    } finally {
      setBusy("")
    }
  }

  async function handleImport() {
    if (!scan || busy) {
      return
    }
    if (!activeGame) {
      onNotify("info", "还没有选择游戏", "请先在游戏库中选择一个游戏。")
      return
    }
    setBusy("import")
    try {
      const written = await ensureManifest()
      if (!written) {
        return
      }
      const imported = await importGameMod(activeGame, scan.root, {
        name: written.manifest.name,
        gameType: activeGame.type,
      })
      onNotify(
        "success",
        "已导入到游戏",
        `${imported.name} · ${imported.fileCount} 个文件${
          imported.warnings.length ? ` · ${imported.warnings.join("；")}` : ""
        }`,
      )
    } catch (error) {
      onNotify(
        "error",
        "导入失败",
        error instanceof Error ? error.message : String(error),
      )
    } finally {
      setBusy("")
    }
  }

  return (
    <div className="view cb-builder-view">
      <header className="cb-builder-head">
        <div>
          <h1>MOD 构建器</h1>
          <p>
            扫描 MOD 目录，自动推断安装目标，补齐元数据后生成 `modx.json`；XBase 类型同时生成 `package.json`，可直接导入当前游戏或打包为 ZIP。
          </p>
        </div>
        <button
          type="button"
          className="cb-button cb-button-primary"
          onClick={() => void handlePick()}
          disabled={scanning}
        >
          {scanning ? (
            <Loader2 size={14} className="cb-spin" aria-hidden="true" />
          ) : (
            <FolderOpen size={14} strokeWidth={2} aria-hidden="true" />
          )}
          选择 MOD 目录
        </button>
      </header>

      {!scan ? (
        <div className="cb-builder-empty">
          <Hammer size={30} strokeWidth={1.5} aria-hidden="true" />
          <strong>还没有选择 MOD 目录</strong>
          <span>
            选择包含模组文件的文件夹。经典 MOD 会按扩展名判断 modloader / cleo / plugins；
            选择 XBase 类型后会拆分为 plugins 与 XBase/Mods。
          </span>
        </div>
      ) : (
        <>
          <section className="cb-builder-source">
            <div className="cb-builder-source-main">
              <FileJson size={16} strokeWidth={2} aria-hidden="true" />
              <div>
                <strong>{scan.name || "MOD 目录"}</strong>
                <code>{scan.root}</code>
              </div>
            </div>
            <div className="cb-builder-source-meta">
              <span>{scan.fileCount} 个文件</span>
              {scan.hasManifest ? (
                <span className="cb-builder-badge">
                  <Check size={11} strokeWidth={2.5} aria-hidden="true" />
                  已含 modx.json
                </span>
              ) : null}
              <button
                type="button"
                className="cb-button cb-button-ghost"
                onClick={() => void handleRescan()}
                disabled={scanning}
              >
                <RefreshCw size={13} strokeWidth={2} aria-hidden="true" />
                重新扫描
              </button>
            </div>
          </section>

          <section className="cb-builder-section">
            <h2>元数据</h2>
            <div className="cb-builder-grid">
              <label>
                名称
                <input
                  value={form.name}
                  onChange={(event) =>
                    setForm({ ...form, name: event.target.value })
                  }
                  placeholder="模组名称"
                />
              </label>
              <label>
                版本
                <input
                  value={form.version}
                  onChange={(event) =>
                    setForm({ ...form, version: event.target.value })
                  }
                  placeholder="1.0.0"
                />
              </label>
              <label>
                作者
                <input
                  value={form.author}
                  onChange={(event) =>
                    setForm({ ...form, author: event.target.value })
                  }
                  placeholder="作者"
                />
              </label>
              <label>
                类型
                <select
                  value={form.type}
                  onChange={(event) => changeType(event.target.value)}
                >
                  {MOD_TYPES.map((type) => (
                    <option key={type} value={type}>
                      {type}
                    </option>
                  ))}
                </select>
              </label>
              {form.type === "XBase" ? (
                <>
                  <label>
                    XBase 载荷基名
                    <input
                      value={form.baseName}
                      onChange={(event) =>
                        setForm({ ...form, baseName: event.target.value })
                      }
                      placeholder="须与 XBasePayloadBaseName() 一致"
                    />
                  </label>
                  <label>
                    XBase 版本要求
                    <input
                      value={form.xbaseEngines}
                      onChange={(event) =>
                        setForm({ ...form, xbaseEngines: event.target.value })
                      }
                      placeholder="可选，例如 >=1.0.0"
                    />
                  </label>
                </>
              ) : null}
              <label className="cb-builder-wide">
                描述
                <input
                  value={form.description}
                  onChange={(event) =>
                    setForm({ ...form, description: event.target.value })
                  }
                  placeholder="一句话介绍"
                />
              </label>
              <label>
                <span className="cb-builder-label">
                  <BrandIcon kind="gtamodx" size={14} />
                  GTAMODX 链接
                </span>
                <input
                  value={form.gtamodx}
                  onChange={(event) =>
                    setForm({ ...form, gtamodx: event.target.value })
                  }
                  placeholder="https://gtamodx.com/mods/xbase_launcher"
                />
              </label>
              <label>
                <span className="cb-builder-label">
                  <BrandIcon kind="github" size={14} />
                  GitHub 链接
                </span>
                <input
                  value={form.github}
                  onChange={(event) =>
                    setForm({ ...form, github: event.target.value })
                  }
                  placeholder="https://github.com/YuiNijika/XBase"
                />
              </label>
            </div>
          </section>

          <section className="cb-builder-section">
            <div className="cb-builder-section-head">
              <h2>文件映射</h2>
              <button
                type="button"
                className="cb-button cb-button-ghost"
                onClick={resetMapping}
                title="按当前类型与 XBase 载荷基名重新生成文件映射"
              >
                重新映射
              </button>
            </div>
            <p className="cb-builder-hint">
              {form.type === "XBase"
                ? `.asi / .dll / .ini / .cxx 会安装到 plugins/，其余文件与 package.json 安装到 XBase/Mods/${activeBaseName()}/；勾选 III / VC / SA 可限定生效游戏。`
                : "每行可修改安装目标路径；勾选 III / VC / SA 可限定该文件仅对相应游戏生效，不勾选表示全部游戏通用。"}
            </p>
            <div className="cb-builder-files">
              {files.map((file, index) => (
                <div className="cb-builder-file" key={file.path}>
                  <code className="cb-builder-file-path" title={file.path}>
                    {file.path}
                  </code>
                  <span className="cb-builder-arrow">→</span>
                  <input
                    className="cb-builder-file-target"
                    value={file.installTo}
                    onChange={(event) =>
                      patchFile(index, { installTo: event.target.value })
                    }
                    placeholder="安装目标路径"
                  />
                  <div className="cb-builder-games">
                    {GAME_FILTERS.map((game) => (
                      <button
                        key={game.value}
                        type="button"
                        className={`cb-builder-chip${
                          file.games.includes(game.value) ? " is-active" : ""
                        }`}
                        onClick={() => toggleGame(index, game.value)}
                      >
                        {game.label}
                      </button>
                    ))}
                  </div>
                </div>
              ))}
            </div>
          </section>

          <div className="cb-builder-actions">
            <button
              type="button"
              className="cb-button cb-button-primary"
              onClick={() => void handleGenerate()}
              disabled={busy !== ""}
            >
              {busy === "generate" ? (
                <Loader2 size={14} className="cb-spin" aria-hidden="true" />
              ) : (
                <FileJson size={14} strokeWidth={2} aria-hidden="true" />
              )}
              生成 modx.json
            </button>
            <button
              type="button"
              className="cb-button cb-button-ghost"
              onClick={() => void handlePackage()}
              disabled={busy !== ""}
            >
              {busy === "package" ? (
                <Loader2 size={14} className="cb-spin" aria-hidden="true" />
              ) : (
                <Package size={14} strokeWidth={2} aria-hidden="true" />
              )}
              打包 ZIP
            </button>
            <button
              type="button"
              className="cb-button cb-button-ghost"
              onClick={() => void handleImport()}
              disabled={busy !== "" || !activeGame}
              title={activeGame ? undefined : "请先在游戏库中选择一个游戏"}
            >
              {busy === "import" ? (
                <Loader2 size={14} className="cb-spin" aria-hidden="true" />
              ) : (
                <Upload size={14} strokeWidth={2} aria-hidden="true" />
              )}
              导入到{activeGame ? ` ${activeGame.name}` : "当前游戏"}
            </button>
          </div>

          {result ? (
            <div className="cb-builder-result">
              <div className="cb-builder-result-head">
                <span>
                  <Check size={13} strokeWidth={2.5} aria-hidden="true" />
                  modx.json 已写入：<code>{result.path}</code>
                </span>
                <button
                  type="button"
                  className="cb-builder-preview-toggle"
                  onClick={() => setShowPreview((value) => !value)}
                >
                  {showPreview ? "收起" : "预览"}
                  <ChevronDown
                    size={13}
                    strokeWidth={2}
                    aria-hidden="true"
                    className={showPreview ? "is-open" : undefined}
                  />
                </button>
              </div>
              {showPreview ? (
                <pre className="cb-builder-preview">{result.content}</pre>
              ) : null}
            </div>
          ) : null}
        </>
      )}
    </div>
  )
}
