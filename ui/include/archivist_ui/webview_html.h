#pragma once

namespace archivist::ui {

inline constexpr const char* kWebViewHtml = R"HTML(<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="utf-8" />
<meta name="viewport" content="width=device-width, initial-scale=1.0" />
<title>Archivist</title>
<style>
  :root {
    --bg: #090a0d;
    --surface: #101216;
    --surface-2: #16181e;
    --border: rgba(255, 255, 255, 0.065);
    --border-active: rgba(255, 255, 255, 0.24);
    --text: #eceef2;
    --muted: #8b919e;
    --dim: #555b68;
    --accent: #e5e7eb;
    --accent-soft: rgba(255, 255, 255, 0.08);
    --rec: #e5484d;
    --radius: 12px;
    --radius-sm: 8px;
  }
  * { box-sizing: border-box; margin: 0; padding: 0; }
  html, body {
    height: 100%;
    background: var(--bg);
    color: var(--text);
    font-family: -apple-system, BlinkMacSystemFont, "SF Pro Text", "Inter", system-ui, sans-serif;
    font-size: 12.5px;
    line-height: 1.42;
    overflow: hidden;
    -webkit-font-smoothing: antialiased;
  }
  .app {
    display: flex;
    flex-direction: column;
    height: 100vh;
    padding: 10px;
    gap: 8px;
  }
  .topbar {
    display: flex;
    align-items: center;
    justify-content: space-between;
    gap: 10px;
    background: var(--surface);
    border: 1px solid var(--border);
    border-radius: var(--radius);
    padding: 6px 12px;
    flex-shrink: 0;
  }
  .brand {
    display: flex;
    align-items: center;
    gap: 8px;
    font-weight: 500;
    font-size: 13px;
    letter-spacing: -0.01em;
  }
  .dot {
    width: 7px; height: 7px;
    border-radius: 50%;
    background: var(--dim);
    transition: all 0.2s ease;
  }
  .dot.rec { background: var(--rec); box-shadow: 0 0 6px rgba(229, 72, 77, 0.6); }
  .dot.paused { background: var(--muted); }
  .dot.proc { background: var(--accent); box-shadow: 0 0 6px rgba(255, 255, 255, 0.35); }
  .meta-inputs {
    display: flex;
    align-items: center;
    gap: 6px;
  }
  input[type="text"], .text-input {
    background: var(--surface-2);
    border: 1px solid var(--border);
    border-radius: var(--radius-sm);
    color: var(--text);
    padding: 5px 9px;
    font-size: 12px;
    outline: none;
    transition: border-color 0.15s ease;
  }
  input[type="text"]:focus, .text-input:focus {
    border-color: var(--border-active);
  }
  .btn-group {
    display: flex;
    align-items: center;
    gap: 5px;
  }
  button {
    background: var(--surface-2);
    color: var(--text);
    border: 1px solid var(--border);
    border-radius: var(--radius-sm);
    padding: 5px 10px;
    font-size: 12px;
    font-weight: 500;
    cursor: pointer;
    transition: all 0.15s ease;
  }
  button:hover { background: #1d2028; border-color: rgba(255,255,255,0.14); }
  button.primary { background: var(--text); border-color: transparent; color: #090a0d; }
  button.primary:hover { background: #ffffff; }
  button.danger { background: rgba(229, 72, 77, 0.1); border-color: rgba(229, 72, 77, 0.3); color: #f28b8e; }
  button.danger:hover { background: rgba(229, 72, 77, 0.18); }
  button.ghost { padding: 4px 8px; color: var(--muted); background: transparent; border-color: transparent; }
  button.ghost:hover { background: var(--surface-2); color: var(--text); }

  .bento {
    flex: 1;
    min-height: 0;
    display: grid;
    grid-template-columns: 1fr 1fr;
    grid-template-rows: 1fr 1fr;
    gap: 8px;
  }
  .card {
    background: var(--surface);
    border: 1px solid var(--border);
    border-radius: var(--radius);
    display: flex;
    flex-direction: column;
    min-height: 0;
    overflow: hidden;
  }
  .card-hdr {
    display: flex;
    align-items: center;
    justify-content: space-between;
    padding: 8px 12px;
    border-bottom: 1px solid var(--border);
    font-weight: 500;
    font-size: 12px;
    color: var(--muted);
    flex-shrink: 0;
  }
  .badge {
    font-family: "JetBrains Mono", "SF Mono", monospace;
    font-size: 10.5px;
    padding: 1px 7px;
    border-radius: 999px;
    background: var(--surface-2);
    color: var(--muted);
    border: 1px solid var(--border);
  }
  .badge.rec { color: #f28b8e; border-color: rgba(229,72,77,0.35); background: rgba(229,72,77,0.08); }
  .badge.clip { color: #fff; background: var(--rec); border-color: transparent; }
  .card-body {
    flex: 1;
    min-height: 0;
    padding: 10px 12px;
    display: flex;
    flex-direction: column;
    gap: 8px;
    overflow: hidden;
  }
  canvas#waveCanvas {
    width: 100%;
    flex: 1;
    min-height: 84px;
    background: rgba(0, 0, 0, 0.18);
    border-radius: var(--radius-sm);
    border: 1px solid var(--border);
  }
  .meter-row {
    display: flex;
    align-items: center;
    gap: 8px;
    font-size: 11px;
    color: var(--dim);
    font-family: "JetBrains Mono", monospace;
  }
  .meter-track {
    flex: 1;
    height: 2px;
    background: var(--surface-2);
    border-radius: 999px;
    overflow: hidden;
  }
  .pipe-track {
    width: 100%;
    height: 2px;
    flex: 0 0 2px;
    background: var(--surface-2);
    border-radius: 999px;
    overflow: hidden;
  }
  .meter-fill {
    height: 100%;
    width: 0%;
    background: rgba(255, 255, 255, 0.72);
    border-radius: 999px;
    transition: width 0.08s linear;
  }
  .stepper {
    display: flex;
    align-items: center;
    gap: 5px;
    flex-wrap: wrap;
  }
  .step-pill {
    font-size: 10.5px;
    padding: 2px 8px;
    border-radius: 999px;
    background: transparent;
    color: var(--dim);
    border: 1px solid var(--border);
  }
  .step-pill.active { color: var(--text); border-color: var(--border-active); background: var(--accent-soft); }
  .step-pill.done { color: var(--muted); border-color: rgba(255,255,255,0.14); background: var(--surface-2); }
  .log-box {
    flex: 1;
    min-height: 0;
    overflow-y: auto;
    background: rgba(0, 0, 0, 0.18);
    border: 1px solid var(--border);
    border-radius: var(--radius-sm);
    padding: 7px 9px;
    font-family: "JetBrains Mono", "SF Mono", monospace;
    font-size: 11px;
    color: var(--muted);
  }
  .log-line { margin-bottom: 2px; word-break: break-word; }

  .notes-list {
    flex: 1;
    min-height: 0;
    overflow-y: auto;
    display: flex;
    flex-direction: column;
    gap: 5px;
  }
  .note-item {
    display: flex;
    gap: 8px;
    padding: 6px 9px;
    background: var(--surface-2);
    border-radius: var(--radius-sm);
    border: 1px solid var(--border);
    font-size: 12px;
  }
  .ts {
    font-family: "JetBrains Mono", monospace;
    color: var(--muted);
    font-size: 11px;
    flex-shrink: 0;
  }
  .ts.slide { color: var(--text); }

  .vault-split {
    flex: 1;
    min-height: 0;
    display: grid;
    grid-template-columns: 195px 1fr;
    gap: 8px;
  }
  .vault-list {
    overflow-y: auto;
    border-right: 1px solid var(--border);
    padding-right: 6px;
    display: flex;
    flex-direction: column;
    gap: 2px;
  }
  .vault-item {
    padding: 5px 8px;
    border-radius: 6px;
    cursor: pointer;
    color: var(--muted);
    font-size: 11.5px;
    white-space: nowrap;
    overflow: hidden;
    text-overflow: ellipsis;
  }
  .vault-item:hover { background: var(--surface-2); color: var(--text); }
  .vault-item.selected { background: var(--accent-soft); color: #fff; font-weight: 500; }
  .vault-item.audio { color: var(--muted); }

  .md-preview {
    overflow-y: auto;
    padding: 2px 6px;
    font-size: 12px;
    color: #d1d5db;
  }
  .md-preview h1 { font-size: 15px; font-weight: 600; margin-bottom: 6px; color: #fff; }
  .md-preview h2 { font-size: 12.5px; font-weight: 600; margin: 10px 0 5px; color: #f3f4f6; }
  .md-preview h3 { font-size: 12px; font-weight: 500; margin: 7px 0 3px; color: var(--muted); }
  .md-preview blockquote {
    border-left: 2px solid rgba(255,255,255,0.22);
    padding: 4px 9px;
    margin: 5px 0;
    background: rgba(255, 255, 255, 0.03);
    border-radius: 0 6px 6px 0;
    color: var(--muted);
  }
  .md-preview ul { padding-left: 16px; margin: 4px 0; }
  .md-preview li { margin: 2px 0; }

  .keybar {
    display: flex;
    align-items: center;
    justify-content: space-between;
    padding: 5px 12px;
    background: var(--surface);
    border: 1px solid var(--border);
    border-radius: 10px;
    font-size: 11px;
    color: var(--dim);
    flex-shrink: 0;
  }

  .modal-backdrop {
    position: fixed;
    inset: 0;
    background: rgba(0, 0, 0, 0.68);
    backdrop-filter: blur(8px);
    display: none;
    align-items: center;
    justify-content: center;
    z-index: 50;
  }
  .modal-backdrop.open { display: flex; }
  .modal {
    width: min(520px, 92vw);
    max-height: 82vh;
    background: var(--surface);
    border: 1px solid rgba(255,255,255,0.1);
    border-radius: 14px;
    padding: 16px;
    display: flex;
    flex-direction: column;
    gap: 10px;
    overflow-y: auto;
    box-shadow: 0 24px 64px rgba(0,0,0,0.65);
  }
  .modal h3 { font-size: 14px; font-weight: 600; }
  .shortcut-grid {
    display: grid;
    grid-template-columns: 88px 1fr;
    gap: 5px 10px;
    font-size: 12px;
  }
  .kbd {
    font-family: "JetBrains Mono", monospace;
    background: var(--surface-2);
    border: 1px solid var(--border);
    border-radius: 5px;
    padding: 1px 6px;
    text-align: center;
    color: var(--text);
  }
  .clar-card {
    background: var(--surface-2);
    border: 1px solid var(--border);
    border-radius: 10px;
    padding: 9px 11px;
    display: flex;
    flex-direction: column;
    gap: 7px;
  }

  /* Zen Wave View (Z) */
  #zenOverlay {
    position: fixed;
    inset: 0;
    background: var(--bg);
    display: none;
    flex-direction: column;
    align-items: center;
    justify-content: center;
    z-index: 40;
  }
  body.zen-mode #zenOverlay { display: flex; }
  canvas#zenCanvas {
    width: 100%;
    height: 100%;
    display: block;
  }
  .zen-hud {
    position: fixed;
    bottom: 22px;
    left: 50%;
    transform: translateX(-50%);
    display: flex;
    align-items: center;
    gap: 10px;
    padding: 5px 14px;
    border-radius: 999px;
    background: rgba(16, 18, 22, 0.75);
    border: 1px solid var(--border);
    color: var(--dim);
    font-size: 11px;
    font-family: "JetBrains Mono", monospace;
    opacity: 0.45;
    transition: opacity 0.2s ease;
  }
  .zen-hud:hover { opacity: 1; color: var(--muted); }
</style>
</head>
<body>
<div class="app">
  <header class="topbar">
    <div class="brand">
      <span id="statusDot" class="dot"></span>
      <span>Archivist</span>
      <span id="recTimer" class="badge">IDLE</span>
    </div>
    <div class="meta-inputs">
      <input id="subjectInput" type="text" placeholder="Subject (e.g. Software Engineering)" value="General" style="width: 210px;" />
      <input id="teacherInput" type="text" placeholder="Teacher" style="width: 150px;" />
    </div>
    <div class="btn-group">
      <button id="btnRec" class="primary">Record</button>
      <button id="btnPause">Pause</button>
      <button id="btnStop" class="danger">Stop &amp; Note</button>
      <button id="btnSlide">Slide (C)</button>
      <button id="btnZen" class="ghost">Zen (Z)</button>
      <button id="btnHelp" class="ghost">?</button>
    </div>
  </header>

  <main class="bento">
    <section class="card">
      <div class="card-hdr">
        <span>1 · Audio Capture</span>
        <span id="clipBadge" class="badge">48 kHz mono</span>
      </div>
      <div class="card-body">
        <canvas id="waveCanvas"></canvas>
        <div class="meter-row">
          <span>RMS</span>
          <div class="meter-track"><div id="rmsFill" class="meter-fill"></div></div>
          <span id="peakText">pk 0.00</span>
        </div>
      </div>
    </section>

    <section class="card">
      <div class="card-hdr">
        <span>2 · Pipeline</span>
        <span id="pipeStageBadge" class="badge">Idle</span>
      </div>
      <div class="card-body">
        <div class="stepper">
          <span class="step-pill" data-step="1">1 Audio</span>
          <span class="step-pill" data-step="2">2 Whisper</span>
          <span class="step-pill" data-step="3">3 Ollama</span>
          <span class="step-pill" data-step="4">4 RAG</span>
          <span class="step-pill" data-step="5">5 Vault</span>
        </div>
        <div class="pipe-track"><div id="pipeFill" class="meter-fill"></div></div>
        <div id="logBox" class="log-box"></div>
      </div>
    </section>

    <section class="card">
      <div class="card-hdr">
        <span>3 · Quick Notes &amp; Slides</span>
        <span class="badge">N Focus · C Slide</span>
      </div>
      <div class="card-body">
        <div id="notesList" class="notes-list"></div>
        <input id="quickNoteInput" type="text" placeholder="Press N to write a timestamped quick note and hit Enter..." />
      </div>
    </section>

    <section class="card">
      <div class="card-hdr">
        <span>4 · Obsidian Vault</span>
        <div class="btn-group">
          <button id="btnProcessWav" class="ghost">Process WAV (O)</button>
          <button id="btnRefresh" class="ghost">Refresh (F5)</button>
        </div>
      </div>
      <div class="card-body">
        <div class="vault-split">
          <div id="vaultList" class="vault-list"></div>
          <div id="mdPreview" class="md-preview"></div>
        </div>
      </div>
    </section>
  </main>

  <footer class="keybar">
    <span>R Rec · P/Space Pause · S Stop · C Slide · Z Zen Wave · N Note · E Meta · J/K Nav · O WAV · ? Help · Q Quit</span>
    <span id="modelSummary">whisper.cpp + Ollama</span>
  </footer>
</div>

<div id="zenOverlay">
  <canvas id="zenCanvas"></canvas>
  <div class="zen-hud">
    <span id="zenDot" class="dot"></span>
    <span id="zenTimer">IDLE</span>
    <span>·</span>
    <span>Z Exit · R Rec · P Pause · S Stop</span>
  </div>
</div>

<div id="helpModal" class="modal-backdrop">
  <div class="modal">
    <h3>Keyboard Shortcuts</h3>
    <div class="shortcut-grid">
      <span class="kbd">R</span><span>Start recording (48 kHz)</span>
      <span class="kbd">P / Space</span><span>Pause or resume recording</span>
      <span class="kbd">S</span><span>Stop recording &amp; run Whisper + Ollama + RAG</span>
      <span class="kbd">C</span><span>Capture slide screenshot + Tesseract OCR</span>
      <span class="kbd">Z</span><span>Toggle Zen Wave focus view</span>
      <span class="kbd">N</span><span>Focus quick note input</span>
      <span class="kbd">E</span><span>Edit Subject &amp; Teacher</span>
      <span class="kbd">J / K</span><span>Navigate Vault list</span>
      <span class="kbd">O</span><span>Process selected .wav file</span>
      <span class="kbd">F5</span><span>Refresh Vault</span>
      <span class="kbd">Esc</span><span>Close modal / blur input</span>
      <span class="kbd">Q</span><span>Quit Archivist</span>
    </div>
    <div class="btn-group" style="justify-content: flex-end;">
      <button id="closeHelpBtn" class="primary">Close</button>
    </div>
  </div>
</div>

<div id="clarModal" class="modal-backdrop">
  <div class="modal">
    <h3>AI Clarification</h3>
    <p style="color: var(--muted); font-size: 12px;">Clarify low-confidence segments and refine your Obsidian note:</p>
    <div id="clarItems" style="display:flex; flex-direction:column; gap:10px;"></div>
    <div class="btn-group" style="justify-content: flex-end;">
      <button id="skipClarBtn">Skip</button>
      <button id="submitClarBtn" class="primary">Refine Note</button>
    </div>
  </div>
</div>

<div id="glossModal" class="modal-backdrop">
  <div class="modal">
    <h3>Save Subject Glossary Terms</h3>
    <p style="color: var(--muted); font-size: 12px;">Selected terms improve future Whisper transcription accuracy:</p>
    <div id="glossItems" style="display:flex; flex-direction:column; gap:6px;"></div>
    <div class="btn-group" style="justify-content: flex-end;">
      <button id="skipGlossBtn">Skip</button>
      <button id="saveGlossBtn" class="primary">Save Selected</button>
    </div>
  </div>
</div>

<script>
const post = (cmd, data = {}) => {
  if (window.webkit?.messageHandlers?.archivist) {
    window.webkit.messageHandlers.archivist.postMessage(JSON.stringify({ cmd, ...data }));
  }
};

const el = (id) => document.getElementById(id);
const waveHistory = new Array(72).fill(0.02);
let state = { rec_state: 'idle', vault: [], selected_idx: 0, logs: [], notes: [], slides: [] };

let wavePhase = 0;
let smoothAmp = 0.05;

function renderWaveCanvas(canvas, isZen) {
  const dpr = window.devicePixelRatio || 1;
  const w = canvas.clientWidth, h = canvas.clientHeight;
  if (w <= 0 || h <= 0) return;
  if (canvas.width !== Math.floor(w * dpr) || canvas.height !== Math.floor(h * dpr)) {
    canvas.width = Math.floor(w * dpr);
    canvas.height = Math.floor(h * dpr);
  }
  const ctx = canvas.getContext('2d');
  ctx.setTransform(dpr, 0, 0, dpr, 0, 0);
  ctx.clearRect(0, 0, w, h);

  const mid = h / 2;
  const padX = isZen ? w * 0.08 : 14;
  const span = w - padX * 2;
  const maxH = isZen ? h * 0.24 : h * 0.36;

  // Ultra-thin baseline
  ctx.beginPath();
  ctx.moveTo(padX, mid);
  ctx.lineTo(w - padX, mid);
  ctx.strokeStyle = 'rgba(255, 255, 255, 0.045)';
  ctx.lineWidth = 1;
  ctx.stroke();

  const layers = [
    { mul: 1.00, freq: 1.6, speed: 1.00, alpha: 0.85, lw: isZen ? 1.6 : 1.25 },
    { mul: 0.72, freq: 2.3, speed: -0.75, alpha: 0.36, lw: isZen ? 1.2 : 1.00 },
    { mul: 0.45, freq: 3.1, speed: 1.35, alpha: 0.16, lw: 0.90 },
  ];

  const pts = isZen ? 120 : 80;
  for (const l of layers) {
    for (const sign of [1, -1]) {
      ctx.beginPath();
      for (let i = 0; i <= pts; i++) {
        const t = i / pts;
        const x = padX + t * span;
        const win = Math.pow(Math.sin(t * Math.PI), 1.6);
        const mod = 0.65 + 0.35 * Math.cos(t * 4.5 - wavePhase * 0.6);
        const y = mid + sign * Math.sin(t * l.freq * Math.PI * 2 + wavePhase * l.speed) * smoothAmp * l.mul * win * mod * maxH;
        if (i === 0) ctx.moveTo(x, y);
        else ctx.lineTo(x, y);
      }
      ctx.strokeStyle = `rgba(236, 238, 242, ${l.alpha})`;
      ctx.lineWidth = l.lw;
      ctx.stroke();
    }
  }

  // Subtle floating crest nodes on primary wave
  const dots = isZen ? 28 : 18;
  ctx.fillStyle = state.rec_state === 'recording' ? 'rgba(229, 72, 77, 0.7)' : 'rgba(255, 255, 255, 0.45)';
  for (let i = 1; i < dots; i++) {
    const t = i / dots;
    const x = padX + t * span;
    const win = Math.pow(Math.sin(t * Math.PI), 1.6);
    const mod = 0.65 + 0.35 * Math.cos(t * 4.5 - wavePhase * 0.6);
    const offset = Math.sin(t * 1.6 * Math.PI * 2 + wavePhase) * smoothAmp * win * mod * maxH;
    ctx.beginPath();
    ctx.arc(x, mid + offset, isZen ? 1.8 : 1.3, 0, Math.PI * 2);
    ctx.fill();
  }
}

function drawWave() {
  const targetAmp = state.rec_state === 'recording'
    ? Math.max(0.10, Math.min(1.0, waveHistory[waveHistory.length - 1] * 1.25))
    : 0.06;
  smoothAmp += (targetAmp - smoothAmp) * 0.14;
  wavePhase += state.rec_state === 'recording' ? 0.085 : 0.022;

  if (document.body.classList.contains('zen-mode')) {
    renderWaveCanvas(el('zenCanvas'), true);
  } else {
    renderWaveCanvas(el('waveCanvas'), false);
  }
  requestAnimationFrame(drawWave);
}
requestAnimationFrame(drawWave);

function escapeHtml(s) {
  return s.replaceAll('&', '&amp;').replaceAll('<', '&lt;').replaceAll('>', '&gt;');
}

function renderMarkdown(md) {
  const lines = md.split('\n');
  let html = '';
  let inFm = false, fmChecked = false, inList = false;
  for (const raw of lines) {
    if (!fmChecked) {
      fmChecked = true;
      if (raw.trim() === '---') { inFm = true; continue; }
    } else if (inFm) {
      if (raw.trim() === '---') inFm = false;
      continue;
    }
    const line = raw.trimEnd();
    if (line.startsWith('- ')) {
      if (!inList) { html += '<ul>'; inList = true; }
      html += `<li>${escapeHtml(line.slice(2)).replace(/\*\*(.+?)\*\*/g, '<strong>$1</strong>')}</li>`;
      continue;
    } else if (inList) {
      html += '</ul>'; inList = false;
    }
    if (line.startsWith('# ')) html += `<h1>${escapeHtml(line.slice(2))}</h1>`;
    else if (line.startsWith('## ')) html += `<h2>${escapeHtml(line.slice(3))}</h2>`;
    else if (line.startsWith('### ')) html += `<h3>${escapeHtml(line.slice(4))}</h3>`;
    else if (line.startsWith('> ')) html += `<blockquote>${escapeHtml(line.slice(2))}</blockquote>`;
    else if (line.trim() !== '') html += `<p>${escapeHtml(line)}</p>`;
  }
  if (inList) html += '</ul>';
  return html || '<p style="color:var(--dim)">Select a note in the Vault to preview.</p>';
}

window.archivistUpdate = (patch) => {
  Object.assign(state, patch);
  if (typeof patch.rms_norm === 'number') {
    waveHistory.shift();
    waveHistory.push(Math.max(0.02, patch.rms_norm));
    el('rmsFill').style.width = `${Math.round(patch.rms_norm * 100)}%`;
  }
  if (typeof patch.peak === 'number') {
    el('peakText').textContent = `pk ${patch.peak.toFixed(2)}`;
  }
  if (patch.clipped) {
    el('clipBadge').textContent = 'CLIPPING!';
    el('clipBadge').className = 'badge clip';
  } else if (patch.rec_state === 'recording') {
    el('clipBadge').textContent = '48 kHz live';
    el('clipBadge').className = 'badge rec';
  } else {
    el('clipBadge').textContent = '48 kHz mono';
    el('clipBadge').className = 'badge';
  }

  const dot = el('statusDot');
  const timer = el('recTimer');
  const zdot = el('zenDot');
  const ztimer = el('zenTimer');
  dot.className = 'dot';
  zdot.className = 'dot';
  timer.className = 'badge';
  if (state.rec_state === 'recording') {
    dot.classList.add('rec'); zdot.classList.add('rec'); timer.classList.add('rec');
    timer.textContent = `REC ${state.elapsed || '00:00'}`;
    ztimer.textContent = timer.textContent;
  } else if (state.rec_state === 'paused') {
    dot.classList.add('paused'); zdot.classList.add('paused');
    timer.textContent = `PAUSED ${state.elapsed || '00:00'}`;
    ztimer.textContent = timer.textContent;
  } else if (state.rec_state === 'processing') {
    dot.classList.add('proc'); zdot.classList.add('proc');
    timer.textContent = 'PROCESSING';
    ztimer.textContent = 'PROCESSING';
  } else {
    timer.textContent = 'IDLE';
    ztimer.textContent = 'IDLE';
  }

  if (patch.pipe_stage !== undefined) el('pipeStageBadge').textContent = patch.pipe_stage;
  if (patch.pipe_progress !== undefined) el('pipeFill').style.width = `${Math.round(patch.pipe_progress * 100)}%`;
  if (patch.pipe_step !== undefined) {
    document.querySelectorAll('.step-pill').forEach((p) => {
      const s = Number(p.dataset.step);
      p.classList.toggle('done', patch.pipe_step > s);
      p.classList.toggle('active', patch.pipe_step === s);
    });
  }
  if (patch.model_summary) el('modelSummary').textContent = patch.model_summary;
  if (patch.logs) {
    const lb = el('logBox');
    lb.innerHTML = patch.logs.map((l) => `<div class="log-line">${escapeHtml(l)}</div>`).join('');
    lb.scrollTop = lb.scrollHeight;
  }
  if (patch.notes || patch.slides) {
    const nl = el('notesList');
    const items = [];
    for (const qn of (state.notes || [])) {
      items.push(`<div class="note-item"><span class="ts">[${escapeHtml(qn.ts)}]</span><span>${escapeHtml(qn.text)}</span></div>`);
    }
    for (const sl of (state.slides || [])) {
      items.push(`<div class="note-item"><span class="ts slide">[${escapeHtml(sl.ts)} Slide]</span><span>${escapeHtml(sl.preview)}</span></div>`);
    }
    nl.innerHTML = items.join('') || '<div style="color:var(--dim);font-size:12px;">No quick notes or slides yet.</div>';
  }
  if (patch.vault) {
    const vl = el('vaultList');
    vl.innerHTML = patch.vault.map((v, i) =>
      `<div class="vault-item ${v.kind === 'audio' ? 'audio' : ''} ${i === state.selected_idx ? 'selected' : ''}" data-idx="${i}">${v.kind === 'audio' ? '♪ ' : ''}${escapeHtml(v.name)}</div>`
    ).join('');
    vl.querySelectorAll('.vault-item').forEach((node) => {
      node.onclick = () => post('select_vault', { index: Number(node.dataset.idx) });
    });
  }
  if (patch.preview_markdown !== undefined) {
    el('mdPreview').innerHTML = renderMarkdown(patch.preview_markdown);
  }
  if (patch.clarifications) {
    const box = el('clarItems');
    box.innerHTML = patch.clarifications.map((c, i) => `
      <div class="clar-card">
        <div><span class="ts">[${escapeHtml(c.ts || '--:--')}]</span> ${escapeHtml(c.question)}</div>
        <div class="btn-group">
          <button onclick="post('play_snippet', { index: ${i} })">Play Snippet</button>
          <button onclick="post('stop_audio')">Stop Audio</button>
        </div>
        <input class="clar-ans text-input" data-idx="${i}" type="text" placeholder="Your clarification..." />
      </div>
    `).join('');
    el('clarModal').classList.add('open');
  }
  if (patch.glossary_terms) {
    const box = el('glossItems');
    box.innerHTML = patch.glossary_terms.map((t, i) => `
      <label style="display:flex;align-items:center;gap:8px;cursor:pointer;">
        <input class="gloss-cb" type="checkbox" checked data-term="${escapeHtml(t)}" />
        <span>${escapeHtml(t)}</span>
      </label>
    `).join('');
    el('glossModal').classList.add('open');
  }
};

el('btnRec').onclick = () => post('start_rec', { subject: el('subjectInput').value, teacher: el('teacherInput').value });
el('btnPause').onclick = () => post('toggle_pause');
el('btnStop').onclick = () => post('stop_analyze', { subject: el('subjectInput').value, teacher: el('teacherInput').value });
el('btnSlide').onclick = () => post('capture_slide');
el('btnZen').onclick = () => document.body.classList.toggle('zen-mode');
el('btnHelp').onclick = () => el('helpModal').classList.add('open');
el('closeHelpBtn').onclick = () => el('helpModal').classList.remove('open');
el('btnRefresh').onclick = () => post('refresh_vault');
el('btnProcessWav').onclick = () => post('process_wav', { subject: el('subjectInput').value, teacher: el('teacherInput').value });

el('quickNoteInput').addEventListener('keydown', (e) => {
  if (e.key === 'Enter' && el('quickNoteInput').value.trim()) {
    post('add_quick_note', { text: el('quickNoteInput').value.trim() });
    el('quickNoteInput').value = '';
    el('quickNoteInput').blur();
  } else if (e.key === 'Escape') {
    el('quickNoteInput').blur();
  }
});

el('skipClarBtn').onclick = () => { post('stop_audio'); el('clarModal').classList.remove('open'); };
el('submitClarBtn').onclick = () => {
  const answers = Array.from(document.querySelectorAll('.clar-ans')).map((inp) => inp.value.trim());
  post('submit_clarifications', { answers });
  el('clarModal').classList.remove('open');
};

el('skipGlossBtn').onclick = () => el('glossModal').classList.remove('open');
el('saveGlossBtn').onclick = () => {
  const terms = Array.from(document.querySelectorAll('.gloss-cb')).filter((c) => c.checked).map((c) => c.dataset.term);
  post('save_glossary', { terms });
  el('glossModal').classList.remove('open');
};

document.addEventListener('keydown', (e) => {
  if (e.key === 'Escape') {
    el('helpModal').classList.remove('open');
    document.body.classList.remove('zen-mode');
    if (document.activeElement) document.activeElement.blur();
    return;
  }
  const tag = document.activeElement?.tagName;
  if (tag === 'INPUT' || tag === 'TEXTAREA') return;
  if (el('clarModal').classList.contains('open') || el('glossModal').classList.contains('open')) return;

  if (e.key === '?') el('helpModal').classList.toggle('open');
  else if (e.key === 'z' || e.key === 'Z') document.body.classList.toggle('zen-mode');
  else if (e.key === 'r' || e.key === 'R') el('btnRec').click();
  else if (e.key === 'p' || e.key === 'P' || e.key === ' ') { e.preventDefault(); el('btnPause').click(); }
  else if (e.key === 's' || e.key === 'S') el('btnStop').click();
  else if (e.key === 'c' || e.key === 'C') el('btnSlide').click();
  else if (e.key === 'n' || e.key === 'N') { e.preventDefault(); el('quickNoteInput').focus(); }
  else if (e.key === 'e' || e.key === 'E') { e.preventDefault(); el('subjectInput').focus(); }
  else if (e.key === 'o' || e.key === 'O') el('btnProcessWav').click();
  else if (e.key === 'j' || e.key === 'J' || e.key === 'ArrowDown') post('nav_vault', { delta: 1 });
  else if (e.key === 'k' || e.key === 'K' || e.key === 'ArrowUp') post('nav_vault', { delta: -1 });
  else if (e.key === 'F5') { e.preventDefault(); post('refresh_vault'); }
  else if (e.key === 'q' || e.key === 'Q') post('quit');
});

window.addEventListener('DOMContentLoaded', () => post('init'));
</script>
</body>
</html>)HTML";

} // namespace archivist::ui
