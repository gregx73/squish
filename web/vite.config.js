import { defineConfig } from 'vite'
import react from '@vitejs/plugin-react'
import { spawn } from 'node:child_process'
import path from 'node:path'
import { fileURLToPath } from 'node:url'

const __dirname = path.dirname(fileURLToPath(import.meta.url))

function backend() {
  return {
    name: 'squish-backend',
    configureServer(server) {
      const child = spawn('python3', [path.resolve(__dirname, '../server.py')], {
        cwd: path.resolve(__dirname, '..'),
        stdio: 'inherit',
      })
      const kill = () => { if (!child.killed) child.kill() }
      server.httpServer?.on('close', kill)
      process.on('exit', kill)
      for (const s of ['SIGINT', 'SIGTERM']) process.on(s, () => { kill(); process.exit() })
    },
  }
}

export default defineConfig({
  plugins: [react(), backend()],
  server: { port: 1673, strictPort: true, proxy: { '/api': 'http://127.0.0.1:1674' } },
})
