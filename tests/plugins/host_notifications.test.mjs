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

test("host messages never enter the game HUD font pipeline", () => {
    const host = read("src/controllers/Host.cpp");

    assert.ok(!host.includes("CHud.h"), "Host.cpp must not include CHud.h");
    assert.ok(
        !/CHud::SetHelpMessage\s*\(/.test(host),
        "Host.cpp must not call CHud::SetHelpMessage",
    );
    assert.ok(!host.includes("MultiByteToWideChar"), "host messages must stay UTF-8");
    assert.ok(!host.includes("CMessages.h"), "Host.cpp must not use game message helpers");
});

test("host messages queue as UTF-8 text and are drawn by ImGui", () => {
    const host = read("src/controllers/Host.cpp");
    const header = read("include/XBase/Host.h");

    assert.ok(host.includes("std::deque<std::string> s_pendingMessages;"));
    assert.ok(host.includes("s_pendingMessages.emplace_back(message);"));
    assert.ok(host.includes("Hooks::RegisterDrawCallback(DrawNotifications)"));
    assert.ok(host.includes("ImGui::GetBackgroundDrawList()"));
    assert.ok(host.includes("constexpr std::size_t kMaxPendingMessages"));
    assert.match(header, /UTF-8/);
});

test("transient host notifications request render frames without taking input", () => {
    const host = read("src/controllers/Host.cpp");
    const hooks = read("src/controllers/Hooks.cpp");
    const hooksHeader = read("include/XBase/Hooks.h");

    assert.match(host, /Hooks::SetNotificationRenderActive\(true\)/);
    assert.match(hooks, /g_notificationRenderActive\.load\(std::memory_order_acquire\)/);
    assert.match(hooks, /void SetNotificationRenderActive\(bool active\)/);
    assert.match(hooksHeader, /void SetNotificationRenderActive\(bool active\);/);
    assert.ok(!hooks.includes("g_notificationRenderActive) ApplyGameInputBlock"));
});

test("performance plugin still posts Chinese notifications", () => {
    const performance = read("plugins/performance/main.js");

    assert.ok(performance.includes("性能监视已启用"));
    assert.match(performance, /xbase\.host\.message\(/);
});
