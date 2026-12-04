import assert from "node:assert/strict"
import { existsSync, readFileSync } from "node:fs"
import { dirname, join } from "node:path"
import { fileURLToPath } from "node:url"
import test from "node:test"

const root = join(dirname(fileURLToPath(import.meta.url)), "..")
const read = (...parts) => readFileSync(join(root, ...parts), "utf8")

test("Windows resources bundle runtime and GTA6 menu data", () => {
  const config = JSON.parse(read("kasumi.config.json"))
  assert.ok(
    config.windows.resources.includes("runtime"),
    "windows.resources must include runtime",
  )
  assert.ok(
    config.windows.resources.includes("XBase"),
    "windows.resources must include XBase",
  )
})

test("bundled GTA6 XMenu has a loadable React entry", () => {
  const menuRoot = join(root, "XBase", "Mods", "XMenu")
  assert.ok(existsSync(join(menuRoot, "ui.html")))
  assert.ok(existsSync(join(menuRoot, "package.json")))
  assert.ok(existsSync(join(menuRoot, "data", "app.js")))
  assert.ok(existsSync(join(menuRoot, "data", "app.css")))
  assert.ok(existsSync(join(menuRoot, "data", "i18n", "zh")))

  const html = read("XBase", "Mods", "XMenu", "ui.html")
  assert.match(html, /\.\/data\/app\.js/)
  assert.match(html, /\.\/data\/app\.css/)
  assert.match(html, /id="root"/)
})

test("launcher resolves bundled runtime and installs menu assets", () => {
  const source = read("windows", "app_plugins.cpp")
  assert.match(source, /LauncherRuntimeDirectory\(\)/)
  assert.match(source, /InstallGta6MenuAssets\(game_root\)/)
  assert.match(source, /runtime[\\/]victory\.exe|L"runtime"/)
})

test("MOD list exposes link health and install metadata", () => {
  const source = read("windows", "app_plugins.cpp")
  for (const field of [
    "linkHealth",
    "missingLinks",
    "linkFallbacks",
    "installedAt",
    "sourcePath",
  ]) {
    assert.match(source, new RegExp(`"${field}"`))
  }

  const types = read("frontend", "src", "lib", "types.ts")
  for (const field of ["linkHealth", "missingLinks", "conflicts", "sourcePath"]) {
    assert.match(types, new RegExp(`${field}\\??:`))
  }
})

test("MOD workspace keeps search, health summary and detail views", () => {
  const panel = read(
    "frontend",
    "src",
    "components",
    "game",
    "game-mods-panel.tsx",
  )
  assert.match(panel, /cb-mod-stats/)
  assert.match(panel, /cb-mods-search/)
  assert.match(panel, /cb-mod-detail/)
  assert.match(panel, /missingLinks/)
})
