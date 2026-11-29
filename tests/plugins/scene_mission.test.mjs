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

test("Scene 公共头暴露任务计时冻结与任务编辑接口", () => {
  const header = read("include/XBase/Scene.h");
  assert.match(header, /bool AbortMission\(\);/);
  assert.match(header, /bool PassMission\(\);/);
  assert.match(header, /bool SetMissionTimerFrozen\(bool frozen\);/);
  assert.match(header, /bool IsMissionTimerFrozen\(\);/);
});

test("三个后端分别使用正确的计时器字段", () => {
  const sa = read("src/controllers/Scene.cpp");
  assert.ok(sa.includes("CUserDisplay::OnscnTimer.m_bPaused"));
  assert.ok(sa.includes("CTheScripts::FailCurrentMission"));
  assert.ok(sa.includes("plugin::Commands::REGISTER_MISSION_PASSED"));
  assert.ok(sa.includes("plugin::Commands::MISSION_HAS_FINISHED"));

  const vc = read("src/backends/SceneBackend_vc.cpp");
  assert.ok(vc.includes("CUserDisplay::OnscnTimer.m_bTimerFeezed"));
  assert.ok(vc.includes("plugin::Commands::REGISTER_MISSION_PASSED"));
  assert.ok(vc.includes("plugin::Commands::MISSION_HAS_FINISHED"));
  assert.ok(vc.includes("CGame::currArea != 0"));
  assert.ok(vc.includes("CCutsceneMgr::ms_running"));

  const iii = read("src/backends/SceneBackend_iii.cpp");
  assert.ok(iii.includes("CUserDisplay::OnscnTimer.m_bDisabled"));
  assert.ok(iii.includes("plugin::Commands::REGISTER_MISSION_PASSED"));
  assert.ok(iii.includes("plugin::Commands::MISSION_HAS_FINISHED"));
  assert.ok(iii.includes("CTheScripts::bAlreadyRunningAMissionScript"));
  assert.ok(iii.includes("CCutsceneMgr::ms_cutsceneProcessing"));
});

test("强制通过任务必须真正结束任务状态", () => {
  for (const path of [
    "src/controllers/Scene.cpp",
    "src/backends/SceneBackend_iii.cpp",
    "src/backends/SceneBackend_vc.cpp",
  ]) {
    const source = read(path);
    const finished = source.indexOf("plugin::Commands::MISSION_HAS_FINISHED");
    const register = source.indexOf("plugin::Commands::REGISTER_MISSION_PASSED");
    assert.ok(register >= 0 && finished > register, `${path} 中结束任务必须晚于登记通过`);
    assert.ok(source.includes("s_lastMissionId > 0"), `${path} 不应把 0 号任务登记为通过`);
  }
});

test("便携层把场景任务接口转发到后端", () => {
  const portable = read("src/controllers/ScenePortable.cpp");
  assert.ok(portable.includes("Detail::SceneBackend::PassMission()"));
  assert.ok(portable.includes("Detail::SceneBackend::SetMissionTimerFrozen(frozen)"));
  assert.ok(portable.includes("Detail::SceneBackend::IsMissionTimerFrozen()"));
});

test("能力矩阵声明任务计时器为支持、强制通过与任务保持一致", () => {
  const header = read("include/XBase/Capabilities.h");
  assert.ok(header.includes("SceneMissionTimer"));
  assert.ok(header.includes("SceneMissionPass"));

  const source = read("src/controllers/Capabilities.cpp");
  assert.ok(source.includes("FeatureCapability::SceneMissionTimer"));
  assert.ok(source.includes("FeatureCapability::SceneMissionPass"));
});

test("XPlugins 运行时向脚本开放任务命令", () => {
  const host = read("src/plugins/PluginRuntimeHost.cpp");
  for (const command of [
    "scene.getMissionStatus",
    "scene.startMission",
    "scene.abortMission",
    "scene.passMission",
    "scene.setMissionTimerFrozen",
    "scene.getMissionTimerFrozen",
  ]) {
    assert.ok(host.includes(`"${command}"`), `缺少命令 ${command}`);
  }
});

test("日志栈回溯使用符号解析与逐帧输出", () => {
  const header = read("include/XBase/Log.h");
  assert.match(header, /void Trace\(const char\* message\);/);
  assert.match(header, /void ErrorWithTrace\(const char\* message\);/);
  assert.match(header, /void SetStackTraceEnabled\(bool enabled\);/);
  assert.match(header, /std::string ResolveAddress\(const void\* address\);/);

  const source = read("src/controllers/Log.cpp");
  assert.ok(source.includes("CaptureStackBackTrace"));
  assert.ok(source.includes("SymFromAddr"));
  assert.ok(source.includes("IMAGE_EXPORT_DIRECTORY"));
  assert.ok(source.includes("调用栈 "));
});

test("栈帧还原到函数与段", () => {
  const source = read("src/controllers/Log.cpp");
  // PE 段表解析
  assert.ok(source.includes("IMAGE_FIRST_SECTION"));
  assert.ok(source.includes("IMAGE_SCN_MEM_EXECUTE"));
  assert.ok(source.includes("std::string SectionOf("));
  // 无符号时用序言扫描近似还原函数
  assert.ok(source.includes("bool LooksLikePrologue("));
  assert.ok(source.includes("void ParseFunctions("));
  assert.ok(source.includes("std::string NearestFunction("));
  assert.ok(source.includes('"sub_"'));
  // 最终格式包含函数名与段
  assert.ok(source.includes('" (" << section << ")"'));
});

test("栈帧优先使用随附的 SDK 符号表并保留段信息", () => {
  const source = read("src/controllers/Log.cpp");
  assert.ok(source.includes("void ParseSdkSymbols(ModuleImage& image)"));
  assert.ok(source.includes('".sym"'));
  assert.ok(source.includes('"symbols\\\\"'));
  assert.ok(source.includes("sdkSymbols"));
  assert.ok(source.includes("NearestSdkSymbol"));
  assert.ok(source.includes("thread_local std::map<std::uintptr_t, ModuleImage>"));
  assert.ok(source.includes("std::try_to_lock"));
  assert.ok(source.includes("LOAD_LIBRARY_SEARCH_SYSTEM32"));

  const pdb = source.indexOf("const std::string pdb = TryPdbSymbol(address);");
  const sdk = source.indexOf("const std::string sdkName = NearestSdkSymbol");
  const exports = source.indexOf("const std::string exportName = NearestExport");
  const prologue = source.indexOf("NearestFunction(*image");
  assert.ok(pdb >= 0 && pdb < sdk, "PDB 应优先于 SDK 符号");
  assert.ok(sdk < exports, "SDK 符号应优先于 PE 导出表");
  assert.ok(exports < prologue, "PE 导出表应优先于序言扫描");
  assert.ok(source.includes("IsExecutableOffset"));
});

test("构建脚本生成并发布游戏符号表", () => {
  const build = read("Build.bat");
  assert.ok(build.includes("gen_game_symbols.py"));
  assert.ok(build.includes("Library\\symbols"));
});
