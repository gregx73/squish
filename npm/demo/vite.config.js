import { defineConfig } from 'vite'
import react from '@vitejs/plugin-react'

export default defineConfig({
  plugins: [react()],
  // Vite's development server bundles dependencies first, which would lose the package's .wasm and worker files
  optimizeDeps: { exclude: ['squish-image'] },
  server: {
    port: 1675,
    strictPort: true,
    fs: { allow: ['..'] },   // only for this demo: it uses the package from the folder above
  },
  preview: { port: 1675, strictPort: true },
})
