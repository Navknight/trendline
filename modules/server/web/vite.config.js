import { defineConfig } from 'vite';
import react from '@vitejs/plugin-react';

// The C++ server only serves flat file names (no sub-folders), so the build is
// emitted as ui/index.html + ui/app.js + ui/style.css.
export default defineConfig({
  plugins: [react()],
  base: './',
  build: {
    outDir: '../ui',
    emptyOutDir: true,
    cssCodeSplit: false,
    rollupOptions: {
      output: {
        entryFileNames: 'app.js',
        chunkFileNames: '[name].js',
        assetFileNames: (a) => ((a.names || [a.name || '']).some((n) => n.endsWith('.css')) ? 'style.css' : '[name][extname]'),
      },
    },
  },
  server: {
    // `npm run dev` proxies to a running trendline_app (pass its port in TL_PORT).
    proxy: {
      '/api': `http://127.0.0.1:${process.env.TL_PORT || 8765}`,
      '/ws': { target: `ws://127.0.0.1:${process.env.TL_PORT || 8765}`, ws: true },
    },
  },
});
