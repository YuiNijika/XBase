import path from 'node:path'
import { fileURLToPath } from 'node:url'

import react from '@vitejs/plugin-react'
import { defineConfig } from 'vite'

const frontendRoot = path.dirname(fileURLToPath(import.meta.url))

export default defineConfig({
  root: frontendRoot,
  plugins: [react()],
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
