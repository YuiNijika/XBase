import { KSM } from "kasumi-bridge"

import { initializeKasumiBridge } from "@/lib/runtime"
import type { GameType } from "@/lib/game-types"

const GTAMODX_GAME_ROOT = "https://gtamodx.com/game"

export type GameDownloadSourceKind = "gtamodx" | "github"

export interface GameDownloadSource {
  kind: GameDownloadSourceKind
  label: string
  url: string
}

export interface GameDownloadItem {
  id: string
  type: GameType
  title: string
  subtitle: string
  description: string
  tags: string[]
  sizeLabel: string
  sources: GameDownloadSource[]
}

function gtamodx(slug: string): GameDownloadSource {
  return {
    kind: "gtamodx",
    label: "GTAMODX",
    url: `${GTAMODX_GAME_ROOT}/${slug}`,
  }
}

// 目前写死的下载目录，后续接入官方 API 后可按同一结构替换数据源。
export const GAME_DOWNLOADS: GameDownloadItem[] = [
  {
    id: "gtavi",
    type: "gtavi_pc_for_xbox",
    title: "GTA VI（Xbox 移植版）",
    subtitle: "罪恶都市 · 雷奥尼达",
    description:
      "PC 端 Xbox 移植版，可通过 VIctory 运行时启动并由 XMenu 加载修改器。",
    tags: ["VIctory 运行时", "XMenu", "推荐"],
    sizeLabel: "需要单独游戏文件",
    sources: [gtamodx("Grand-Theft-Auto-VI")],
  },
  {
    id: "gtaiv",
    type: "gtaiv",
    title: "GTA IV",
    subtitle: "自由城 · 2008",
    description:
      "自由城故事线的正统续作，支持原版与资料片存档，可由启动器直接拉起。",
    tags: ["PC", "直接启动"],
    sizeLabel: "约 15 GB",
    sources: [gtamodx("Grand-Theft-Auto-IV")],
  },
  {
    id: "gtav",
    type: "gtav",
    title: "GTA V",
    subtitle: "洛圣都 · 2013",
    description: "洛圣都开放世界，支持原版与增强版目录识别。",
    tags: ["PC", "直接启动"],
    sizeLabel: "约 110 GB",
    sources: [gtamodx("Grand-Theft-Auto-V")],
  },
  {
    id: "gtav_de",
    type: "gtav_de",
    title: "GTA V（增强版）",
    subtitle: "洛圣都 · 增强版",
    description: "GTA V 增强版，支持更高画质与新平台特性，目录可自动识别。",
    tags: ["PC", "增强版"],
    sizeLabel: "约 105 GB",
    sources: [gtamodx("Grand-Theft-Auto-V")],
  },
  {
    id: "gtasa",
    type: "gtasa",
    title: "GTA San Andreas",
    subtitle: "圣安地列斯 · 1992",
    description: "经典三部曲之一，支持 MOD 导入与 ASI 菜单。",
    tags: ["三部曲", "MOD"],
    sizeLabel: "约 4 GB",
    sources: [gtamodx("Grand-Theft-Auto-San-Andreas")],
  },
  {
    id: "gtasa_de",
    type: "gtasa_de",
    title: "GTA San Andreas（决定版）",
    subtitle: "圣安地列斯 · 决定版",
    description: "三部曲决定版画质重制，目录可自动识别。",
    tags: ["三部曲", "决定版"],
    sizeLabel: "约 8 GB",
    sources: [gtamodx("Grand-Theft-Auto-San-Andreas-DE")],
  },
  {
    id: "gtavc",
    type: "gtavc",
    title: "GTA Vice City",
    subtitle: "罪恶都市 · 1986",
    description: "霓虹迈阿密风格的经典之作，支持 MOD 导入。",
    tags: ["三部曲", "MOD"],
    sizeLabel: "约 2 GB",
    sources: [gtamodx("Grand-Theft-Auto-Vice-City")],
  },
  {
    id: "gtavc_de",
    type: "gtavc_de",
    title: "GTA Vice City（决定版）",
    subtitle: "罪恶都市 · 决定版",
    description: "三部曲决定版重制，目录可自动识别。",
    tags: ["三部曲", "决定版"],
    sizeLabel: "约 6 GB",
    sources: [gtamodx("Grand-Theft-Auto-Vice-City-DE")],
  },
  {
    id: "gtaiii",
    type: "gtaiii",
    title: "GTA III",
    subtitle: "自由城 · 2001",
    description: "系列首次 3D 化作品，支持 MOD 导入与 ASI 菜单。",
    tags: ["三部曲", "MOD"],
    sizeLabel: "约 1 GB",
    sources: [gtamodx("Grand-Theft-Auto-III")],
  },
  {
    id: "gtaiii_de",
    type: "gtaiii_de",
    title: "GTA III（决定版）",
    subtitle: "自由城 · 决定版",
    description: "三部曲决定版重制，目录可自动识别。",
    tags: ["三部曲", "决定版"],
    sizeLabel: "约 5 GB",
    sources: [gtamodx("Grand-Theft-Auto-III-DE")],
  },
  {
    id: "gtalcs",
    type: "gtalcs",
    title: "GTA Liberty City Stories",
    subtitle: "自由城故事 · 2005",
    description: "自由城故事，PSP 移植 PC 版本，可加入游戏库统一管理。",
    tags: ["外传", "PC"],
    sizeLabel: "约 2 GB",
    sources: [gtamodx("Grand-Theft-Auto-Liberty-City-Stories")],
  },
]

export async function openDownloadSource(url: string): Promise<void> {
  if (!initializeKasumiBridge()) {
    window.open(url, "_blank", "noopener,noreferrer")
    return
  }
  const result = await KSM.shell.openExternal({ url })
  if (!result.opened) {
    throw new Error("系统浏览器没有接受这个链接。")
  }
}
