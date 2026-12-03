import { readFileSync } from 'node:fs'
import path from 'node:path'
import { fileURLToPath } from 'node:url'

import react from '@vitejs/plugin-react'
import { defineConfig } from 'vite'

const frontendRoot = path.dirname(fileURLToPath(import.meta.url))
const packageJson = JSON.parse(
  readFileSync(path.join(frontendRoot, '..', 'package.json'), 'utf8')
) as { version?: string }

export default defineConfig({
  root: frontendRoot,
  publicDir: path.join(frontendRoot, '..', 'assets'),
  plugins: [react()],
  define: {
    __APP_VERSION__: JSON.stringify(packageJson.version ?? '0.0.0')
  },
  resolve: {
    alias: {
      '@': path.join(frontendRoot, 'src')
    }
  },
  server: {
    host: '127.0.0.1',
    port: 5173,
    strictPort: true,
    proxy: {
      '/modx': {
        target: 'https://api.miomoe.cn',
        changeOrigin: true
      },
      '/xbase': {
        target: 'https://api.miomoe.cn',
        changeOrigin: true
      },
      '/gtamodx': {
        target: 'https://gtamodx.com',
        changeOrigin: true,
        rewrite: (path) => path.replace(/^\/gtamodx/, '')
      },
      '/github': {
        target: 'https://api.github.com',
        changeOrigin: true,
        rewrite: (path) => path.replace(/^\/github/, '')
      }
    }
  },
  build: {
    outDir: path.join(frontendRoot, 'dist'),
    emptyOutDir: true
  }
})
