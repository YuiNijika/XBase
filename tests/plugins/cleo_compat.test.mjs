import assert from "node:assert/strict";
import { readdirSync, readFileSync, statSync } from "node:fs";
import { dirname, join } from "node:path";
import test from "node:test";
import { fileURLToPath } from "node:url";

const testDirectory = dirname(fileURLToPath(import.meta.url));
const repoRoot = join(testDirectory, "..", "..");
const sourceRoot = join(repoRoot, "src");

function collectSources(directory) {
    const files = [];
    for (const entry of readdirSync(directory)) {
        const path = join(directory, entry);
        if (statSync(path).isDirectory()) {
            files.push(...collectSources(path));
        } else if (/\.(cpp|h)$/i.test(entry)) {
            files.push(path);
        }
    }
    return files;
}

test("XBase 不依赖 CLEO 私有的 CScript 布局", () => {
    for (const file of collectSources(sourceRoot)) {
        const source = readFileSync(file, "utf8");
        assert.ok(!/\bCScript\b/.test(source), `${file} 不应引用 CLEO 的 CScript`);
        assert.ok(!source.includes("pActiveScriptsList"), `${file} 不应写 CLEO 的脚本列表`);
    }
});

test("XBase 不覆盖 CLEO 的脚本引擎入口", () => {
    const forbidden = ["0x439500", "0x4386C0", "0x4382E0", "0x438460", "0x438809", "0x43882A"];
    for (const file of collectSources(sourceRoot)) {
        const source = readFileSync(file, "utf8");
        for (const address of forbidden) {
            assert.ok(!source.includes(address), `${file} 不应修改 CLEO 脚本入口 ${address}`);
        }
    }
});

test("III 任务接口只使用官方任务标志与 SCM 命令", () => {
    const backend = readFileSync(join(sourceRoot, "backends", "SceneBackend_iii.cpp"), "utf8");
    assert.ok(backend.includes("CTheScripts::OnAMissionFlag"));
    assert.ok(backend.includes("plugin::Commands::LOAD_AND_LAUNCH_MISSION_INTERNAL"));
    assert.ok(backend.includes("plugin::Commands::REGISTER_MISSION_PASSED"));
    assert.ok(!backend.includes("0x439500"));
});
