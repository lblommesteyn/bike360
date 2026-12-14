// Inlines the bundled 3D scene into a single self-contained page (the dashboard serves one file).
import { readFileSync, writeFileSync } from "node:fs";
const page = readFileSync(new URL("app.html", import.meta.url), "utf8");
const js = readFileSync(new URL("dist/scene.js", import.meta.url), "utf8").replace(/<\/script/gi, "<\\/script");
import { existsSync } from "node:fs";
const traceUrl = new URL("trace.json", import.meta.url);
const trace = existsSync(traceUrl) ? readFileSync(traceUrl, "utf8").trim() : "null";
if (!page.includes("<!--SCENE-->")) throw new Error("app.html is missing <!--SCENE-->");
writeFileSync(new URL("../index.html", import.meta.url),
  page.replace("<!--SCENE-->", () => `<script>${js}</script>`).replace("/*TRACE*/null", () => trace));
console.log("wrote web/index.html");
