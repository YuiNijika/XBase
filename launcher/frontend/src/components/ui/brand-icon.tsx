export type BrandKind =
  | "quark"
  | "xunlei"
  | "baidu"
  | "pan123"
  | "gtamodx"
  | "github"
  | "bilibili"

const BRAND_SRC: Record<BrandKind, string> = {
  quark: "/icons/kuake.png",
  xunlei: "/icons/xunlei.png",
  baidu: "/icons/baidu.png",
  pan123: "/icons/123.png",
  gtamodx: "/icons/gtamodx.png",
  github: "/icons/github.ico",
  bilibili: "/icons/bilibili.ico",
}

export function isBrandKind(value: string): value is BrandKind {
  return Object.prototype.hasOwnProperty.call(BRAND_SRC, value)
}

type BrandIconProps = {
  kind: BrandKind
  size?: number
  className?: string
}

export function BrandIcon({ kind, size = 16, className }: BrandIconProps) {
  return (
    <img
      className={className ? `cb-brand-icon ${className}` : "cb-brand-icon"}
      src={BRAND_SRC[kind]}
      width={size}
      height={size}
      alt=""
      aria-hidden="true"
      loading="lazy"
      draggable={false}
    />
  )
}
