# Trendline UI (React + Vite)

Source for the browser UI. `npm run build` writes the result to `../ui/`
(`index.html`, `app.js`, `style.css`), which the C++ server serves and CMake
copies next to the executable. Commit the rebuilt `../ui/` with any change here,
so people without Node can still build the app.

```
npm install
npm run build        # -> ../ui
TL_PORT=8765 npm run dev   # hot reload, proxies /api and /ws to a running trendline_app
```

The server sends `default-src 'self'`, so everything must be bundled: no CDN
scripts, fonts or styles. It also serves flat file names only, which is why
`vite.config.js` disables hashed sub-folder output.
