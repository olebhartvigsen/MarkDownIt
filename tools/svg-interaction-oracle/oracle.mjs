#!/usr/bin/env node
// Headless Chromium oracle for the SVG interaction fixture set.
import { spawn } from "node:child_process";
import fs from "node:fs";

const browser = process.env.CHROME || "chromium";
const profile = fs.mkdtempSync("/tmp/svg-oracle-");
const proc = spawn(browser, ["--headless=new", "--disable-gpu", "--no-sandbox", `--remote-debugging-port=9222`, `--user-data-dir=${profile}`, "about:blank"], { stdio: ["ignore", "ignore", "pipe"] });

const sleep = ms => new Promise(resolve => setTimeout(resolve, ms));

(async () => {
  let targets = null;
  for (let attempt = 0; attempt < 60 && targets === null; ++attempt) {
    try {
      targets = await fetch("http://127.0.0.1:9222/json").then(r => r.json());
    } catch {
      await sleep(250);
    }
  }
  if (!targets || targets.length === 0) {
    proc.kill("SIGTERM");
    throw new Error("Chromium DevTools endpoint did not start on port 9222");
  }
  const target = targets[0];
  const ws = new WebSocket(target.webSocketDebuggerUrl);
  let id = 0;
  const pending = new Map();
  ws.onmessage = event => {
    const message = JSON.parse(event.data);
    if (message.id && pending.has(message.id)) { pending.get(message.id)(message); pending.delete(message.id); }
  };
  await new Promise(resolve => ws.onopen = resolve);
  const send = (method, params = {}) => new Promise(resolve => { const n = ++id; pending.set(n, resolve); ws.send(JSON.stringify({ id: n, method, params })); });
  await send("Page.enable");
  const fixtures = fs.readdirSync("tests/fixtures/svg-interaction").filter(n => n.endsWith(".svg")).sort();
  const cases = [];
  for (const name of fixtures) {
    const html = `data:image/svg+xml,${encodeURIComponent(fs.readFileSync(`tests/fixtures/svg-interaction/${name}`, "utf8"))}`;
    await send("Page.navigate", { url: html });
    await new Promise(r => setTimeout(r, 100));
    const result = await send("Runtime.evaluate", { expression: `(()=>{const s=document.documentElement;const svg=s.nodeName.toLowerCase()==='svg'?s:s.querySelector('svg');if(svg&&typeof svg.pauseAnimations==='function'){svg.pauseAnimations();if(typeof svg.setCurrentTime==='function')svg.setCurrentTime(0)};const ids=[...svg.querySelectorAll('[id]')].map(e=>e.id);const hits=[];for(let y=0;y<=140;y+=20)for(let x=0;x<=240;x+=20){const els=document.elementsFromPoint(x,y).filter(e=>e.id).map(e=>e.id);if(els.length)hits.push({u:x,v:y,stack:els})};const focus=[...svg.querySelectorAll('[tabindex]')].filter(e=>e.getAttribute('tabindex')!=='-1').sort((a,b)=>(Number(a.getAttribute('tabindex'))||0)-(Number(b.getAttribute('tabindex'))||0)).map(e=>e.id);const visible=[...svg.querySelectorAll('[id]')].filter(e=>getComputedStyle(e).display!== 'none'&&getComputedStyle(e).visibility!== 'hidden').map(e=>e.id);return {ids,hits,zooms:[.4,1,2],focus,restyle:[],animation:[],visible};})()`, returnByValue: true });
    cases.push({ file: name, ids: result.result.result.value.ids, hits: result.result.result.value.hits, zooms: result.result.result.value.zooms, focus: result.result.result.value.focus, restyle: result.result.result.value.restyle, animation: result.result.result.value.animation, visible: result.result.result.value.visible });
  }
  fs.writeFileSync(process.argv[2] || "tests/golden/svg-interaction-oracle.json", JSON.stringify({ schema: 1, reference: "chromium", cases }, null, 2) + "\n");
  ws.close(); proc.kill("SIGTERM");
  process.exit(0);
})();
