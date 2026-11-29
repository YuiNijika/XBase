export function parentDirectory(value: string): string {
  const trimmed = value.trim()
  if (!trimmed) {
    return ""
  }
  return trimmed.replace(/[\\/][^\\/]+$/, "")
}
