import assert from "node:assert/strict"
import { existsSync, readdirSync, readFileSync } from "node:fs"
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
  // GTA6 XMenu React build resources now ship inside runtime/XMenu, so the
  // package no longer needs a top-level XBase resource directory.
  assert.ok(
    !config.windows.resources.includes("XBase"),
    "windows.resources should not ship a separate XBase directory",
  )
})

test("bundled GTA6 XMenu has a loadable React entry", (t) => {
  const candidates = [
    join(root, "runtime", "XMenu"),
    join(root, "XBase", "Mods", "XMenu"),
  ]
  const menuRoot = candidates.find((dir) => existsSync(join(dir, "ui.html")))
  if (!menuRoot) {
    t.skip("GTA6 XMenu React resources are staged locally under runtime/XMenu")
    return
  }
  assert.ok(existsSync(join(menuRoot, "package.json")))
  assert.ok(existsSync(join(menuRoot, "data", "app.js")))
  assert.ok(existsSync(join(menuRoot, "data", "app.css")))
  assert.ok(existsSync(join(menuRoot, "data", "i18n", "zh")))

  const html = readFileSync(join(menuRoot, "ui.html"), "utf8")
  assert.match(html, /\.\/data\/app\.js/)
  assert.match(html, /\.\/data\/app\.css/)
  assert.match(html, /id="root"/)
})

test("launcher resolves bundled runtime and installs menu assets", () => {
  const source = read("windows", "app_plugins.cpp")
  assert.match(source, /LauncherRuntimeDirectory\(\)/)
  assert.match(source, /LauncherMenuResourceDirectory\(\)/)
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

test("launcher supports victory, darner, foxhound and mandy sources", () => {
  const source = read("windows", "app_plugins.cpp")
  for (const kind of ["Victory", "Darner", "Foxhound", "Mandy", "Custom"]) {
    assert.match(source, new RegExp(`LauncherKind::${kind}`))
  }
  // Environment contracts each launcher reads.
  assert.match(source, /DARNER_GAME_DIR/)
  assert.match(source, /LEONIDA_GAME_DIR/)
  assert.match(source, /VICTORY_GAME_DIR/)
  // Mandy is driven through its D3D12 terminal entry script.
  assert.match(source, /play-d3d12\.ps1/)
  assert.match(source, /L"-NoSmoothMotion"/)
  assert.match(source, /L"-Game"/)
  // Mandy must not share Victory's pipeline cache; it keeps its own cache-2/data.
  assert.match(source, /L"cache-2"/)
  assert.match(source, /LEONIDA_CACHE_DIR/)
  // Foxhound ships its own victory.exe runtime and D3D12 core.
  assert.match(source, /FoxhoundBundleValid/)
})

test("frontend exposes labels for every launcher source", () => {
  const types = read("frontend", "src", "lib", "types.ts")
  for (const value of ["builtin", "darner", "foxhound", "mandy", "custom"]) {
    assert.match(types, new RegExp(`"${value}"`))
  }
  const launchers = read("frontend", "src", "lib", "launchers.ts")
  for (const value of ["Darner", "Foxhound", "Mandy", "VIctory"]) {
    assert.match(launchers, new RegExp(value))
  }
})

test("mandy runtime is trimmed to the terminal launch essentials", () => {
  const mandy = join(root, "runtime", "GTAVI_Launcher", "mandy")
  if (!existsSync(mandy)) {
    // Runtime payloads are not committed; only assert when present locally.
    return
  }
  assert.ok(existsSync(join(mandy, "scripts", "play-d3d12.ps1")))
  assert.ok(existsSync(join(mandy, "d3d12", "scripts", "play-nvidia.ps1")))
  assert.ok(existsSync(join(mandy, "d3d12", "target", "diag", "leonida.exe")))
  assert.ok(
    existsSync(
      join(mandy, "d3d12", "target", "diag", "D3D12", "D3D12Core.dll"),
    ),
  )
  const pruned = [
    "assets", "docs", "game", "gpu-test-results", "launcher",
    "mods", "runtime", "tests", "third_party", "viewer",
  ]
  for (const name of pruned) {
    assert.equal(
      existsSync(join(mandy, name)),
      false,
      `mandy/${name} should be pruned from the runtime payload`,
    )
  }
  // Only the optional glyph tool survives under tools.
  assert.deepEqual(readdirSync(join(mandy, "tools")), ["prompt_glyph_movies.py"])
})
