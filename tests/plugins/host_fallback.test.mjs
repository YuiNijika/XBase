import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import { dirname, join } from "node:path";
import test from "node:test";
import { fileURLToPath } from "node:url";

const testDirectory = dirname(fileURLToPath(import.meta.url));
const repoRoot = join(testDirectory, "..", "..");

function read(relativePath) {
    return readFileSync(join(repoRoot, relativePath), "utf8");
}

test("后注册宿主缺失命令时回退到运行时宿主", () => {
    const engine = read("src/plugins/PluginEngine.cpp");
    assert.ok(engine.includes("std::unique_ptr<Host> g_fallbackHost;"));
    assert.ok(engine.includes('StartsWith(error, "UnknownCommand:")'));
    assert.ok(engine.includes("ok = g_fallbackHost->GameInvoke(command, argsJson, output, error);"));
});

test("宿主切换保留一个不同名的命令回退", () => {
    const engine = read("src/plugins/PluginEngine.cpp");
    assert.ok(engine.includes("sameAsPrimary"));
    assert.ok(engine.includes("sameAsFallback"));
    assert.ok(engine.includes("g_fallbackHost = std::move(g_host);"));
    assert.ok(engine.includes("g_fallbackHost = std::move(host);"));
});

test("覆盖层卸载后恢复运行时宿主", () => {
    const engine = read("src/plugins/PluginEngine.cpp");
    const clearHost = engine.indexOf("void ClearHost()");
    const restore = engine.indexOf("host services restored:", clearHost);
    assert.ok(clearHost >= 0 && restore > clearHost);
    assert.ok(engine.includes("g_host = std::move(g_fallbackHost);"));
});
