declare const __APP_VERSION__: string

interface ImportMetaEnv {
  readonly VITE_XBASE_API_BASE_URL?: string
  readonly VITE_XBASE_OAUTH_CLIENT_ID?: string
  readonly VITE_XBASE_OAUTH_REDIRECT_URI?: string
}

interface ImportMeta {
  readonly env: ImportMetaEnv
}
