import { StrictMode } from 'react'
import { createRoot } from 'react-dom/client'
import { KSM } from 'kasumi-bridge'
import './index.css'
import App from './App.tsx'
import { DEFAULT_LAUNCH_CONFIG } from './lib/launch-config.ts'
import { initializeAppearance } from './lib/palette.ts'
import {
  closeWindow,
  initializeKasumiBridge,
  inspectGta6,
} from './lib/runtime.ts'

initializeAppearance()
const bridgeReady = initializeKasumiBridge()

function smokeLog(message: string): void {
  console.info(`[xbase][smoke] ${message}`)
  if (typeof window !== 'undefined') {
    const record = window as unknown as Record<string, unknown>
    const steps = (record.__XBASE_SMOKE__ as string[] | undefined) ?? []
    steps.push(message)
    record.__XBASE_SMOKE__ = steps
  }
  try {
    // 冒烟日志尽力而为，不能因为它反把流程卡死。
    void KSM.log.write({ level: 'info', message: `[smoke] ${message}` }).catch(
      () => undefined,
    )
  } catch {
    // 忽略日志能力缺失。
  }
}

function delay(ms: number): Promise<void> {
  return new Promise((resolve) => window.setTimeout(resolve, ms))
}

function withTimeout<T>(
  promise: Promise<T>,
  timeoutMs: number,
  label: string,
): Promise<T> {
  return Promise.race([
    promise,
    new Promise<T>((_resolve, reject) => {
      window.setTimeout(
        () => reject(new Error(`${label} 超时（${timeoutMs}ms）`)),
        timeoutMs,
      )
    }),
  ])
}

async function runSmokeTest(ready: boolean): Promise<void> {
  let reason = 'unknown'
  try {
    smokeLog(`start bridgeReady=${ready}`)
    if (!ready) {
      reason = 'bridge-unavailable'
      return
    }
    // 首条消息可能早于宿主消息通道就绪而丢失，重试几次。
    let pong: { pong?: boolean } | null = null
    for (let attempt = 1; attempt <= 6; attempt += 1) {
      try {
        pong = await withTimeout(KSM.ping(), 2000, 'ping')
        if (pong?.pong) {
          break
        }
      } catch (error) {
        smokeLog(`ping attempt ${attempt}: ${String(error)}`)
        await delay(350)
      }
    }
    smokeLog(`ping pong=${String(pong?.pong)}`)
    if (!pong?.pong) {
      reason = 'ping-timeout'
      return
    }
    const inspection = await withTimeout(
      inspectGta6({
        ...DEFAULT_LAUNCH_CONFIG,
        victorySource: 'builtin',
        workingDirectory: 'C:\\xbase-smoke',
        gamePath: 'C:\\xbase-smoke\\game_scarlett_master.exe',
      }),
      5000,
      'inspectGta6-builtin',
    )
    if (inspection.builtinVictory !== true) {
      throw new Error('内置 VIctory 分流失败')
    }
    const custom = await withTimeout(
      inspectGta6({
        ...DEFAULT_LAUNCH_CONFIG,
        victorySource: 'custom',
        victoryPath: 'C:\\xbase-smoke\\custom\\victory.exe',
        workingDirectory: 'C:\\xbase-smoke\\custom',
        gamePath: 'C:\\xbase-smoke\\game_scarlett_master.exe',
      }),
      5000,
      'inspectGta6-custom',
    )
    if (custom.builtinVictory !== false) {
      throw new Error('自定义 VIctory 分流失败')
    }
    for (const source of ['darner', 'foxhound', 'mandy', 'larp'] as const) {
      const result = await withTimeout(
        inspectGta6({
          ...DEFAULT_LAUNCH_CONFIG,
          victorySource: source,
          workingDirectory: 'C:\\xbase-smoke',
          gamePath: 'C:\\xbase-smoke\\game_scarlett_master.exe',
        }),
        5000,
        `inspectGta6-${source}`,
      )
      if (result.launcherKind !== source) {
        throw new Error(`${source} 分流失败`)
      }
    }
    smokeLog(
      `inspect builtin=${String(inspection.builtinVictory)} custom=${String(custom.builtinVictory)} missing=${JSON.stringify(custom.missing)}`,
    )
    reason = 'ok'
  } catch (error) {
    reason = `error ${String(error)}`
    smokeLog(`failure ${String(error)}`)
  } finally {
    smokeLog(`exiting reason=${reason}`)
    try {
      // 该 SDK 版本未实现 app.exit，用关闭主窗口来结束进程。
      await withTimeout(closeWindow(), 3000, 'close')
    } catch {
      // 原生侧冒烟计时器会兜底退出。
    }
  }
}

function scheduleSmokeTest(): void {
  const start = () => {
    window.setTimeout(() => void runSmokeTest(bridgeReady), 350)
  }
  if (document.readyState === 'complete') {
    start()
  } else {
    window.addEventListener('load', start, { once: true })
  }
}

if (new URLSearchParams(window.location.search).has('smoke')) {
  scheduleSmokeTest()
}

createRoot(document.getElementById('root')!).render(
  <StrictMode>
    <App />
  </StrictMode>,
)
