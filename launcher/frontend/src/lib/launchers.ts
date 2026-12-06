import type { VictorySource } from "@/lib/types"

export const LAUNCHER_LABELS: Record<VictorySource, string> = {
  builtin: "内置 VIctory",
  darner: "Darner",
  foxhound: "Foxhound",
  mandy: "Mandy",
  larp: "larp",
  custom: "自定义启动器",
}

export const LAUNCHER_SHORT_LABELS: Record<VictorySource, string> = {
  builtin: "VIctory",
  darner: "Darner",
  foxhound: "Foxhound",
  mandy: "Mandy",
  larp: "larp",
  custom: "自定义",
}

export function launcherLabel(
  source: VictorySource | undefined,
): string {
  return LAUNCHER_LABELS[source ?? "builtin"]
}

export function launcherShortLabel(
  source: VictorySource | undefined,
): string {
  return LAUNCHER_SHORT_LABELS[source ?? "builtin"]
}
