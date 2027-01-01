import express from "express";
import path from "node:path";
import { fileURLToPath } from "node:url";

const __filename = fileURLToPath(import.meta.url);
const __dirname = path.dirname(__filename);

const PORT = Number(process.env.PORT) || 3000;
const HOST = "0.0.0.0";
const WASM_DIR = path.join(__dirname, "src", "wasm");
const MSGPACKR_DIST = path.join(__dirname, "node_modules", "msgpackr", "dist", "index.js");

const app = express();

// Match src/wasm/serve.py headers so SharedArrayBuffer / crossOriginIsolated works when permitted.
app.use((req, res, next) => {
  res.setHeader("Cross-Origin-Opener-Policy", "same-origin");
  res.setHeader("Cross-Origin-Embedder-Policy", "require-corp");
  res.setHeader("Cross-Origin-Resource-Policy", "same-origin");
  next();
});

app.get("/vendor/msgpackr.js", (req, res) => {
  res.type("application/javascript");
  res.sendFile(MSGPACKR_DIST);
});

app.get("/health", (req, res) => {
  res.json({ ok: true });
});

app.use(express.static(WASM_DIR));

app.get("/{*splat}", (req, res) => {
  res.sendFile(path.join(WASM_DIR, "index.html"));
});

app.listen(PORT, HOST, () => {
  console.log(`Serving nvim.wasm RPC client on http://${HOST}:${PORT}`);
});
