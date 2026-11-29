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
      }
    }
  },
  build: {
    outDir: path.join(frontendRoot, 'dist'),
    emptyOutDir: true
  }
})
