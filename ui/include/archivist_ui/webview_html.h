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
    --bg: #0b0d12;
    --surface: #13161f;
    --surface-2: #1a1e2b;
    --border: rgba(255, 255, 255, 0.08);
    --border-active: rgba(10, 132, 255, 0.65);
    --text: #f3f4f6;
    --muted: #8e95a5;
    --dim: #5c6373;
    --blue: #0a84ff;
    --cyan: #64d2ff;
    --green: #30d158;
    --amber: #ff9f0a;
    --red: #ff453a;
    --purple: #bf5af2;
    --radius: 16px;
    --radius-sm: 10px;
  }
  * { box-sizing: border-box; margin: 0; padding: 0; }
  html, body {
    height: 100%;
    background: var(--bg);
    color: var(--text);
    font-family: -apple-system, BlinkMacSystemFont, "SF Pro Text", "Inter", system-ui, sans-serif;
    font-size: 13px;
    line-height: 1.45;
    overflow: hidden;
    -webkit-font-smoothing: antialiased;
  }
  .app {
    display: flex;
    flex-direction: column;
    height: 100vh;
    padding: 12px;
    gap: 10px;
  }
  .topbar {
    display: flex;
    align-items: center;
    justify-content: space-between;
    gap: 12px;
    background: var(--surface);
    border: 1px solid var(--border);
    border-radius: var(--radius);
    padding: 8px 14px;
    flex-shrink: 0;
  }
  .brand {
    display: flex;
    align-items: center;
    gap: 10px;
    font-weight: 600;
    font-size: 14px;
    letter-spacing: -0.01em;
  }
  .dot {
    width: 9px; height: 9px;
    border-radius: 50%;
    background: var(--green);
    box-shadow: 0 0 8px rgba(48, 209, 88, 0.5);
    transition: all 0.2s ease;
  }
  .dot.rec { background: var(--red); box-shadow: 0 0 10px rgba(255, 69, 58, 0.7); }
  .dot.paused { background: var(--amber); box-shadow: 0 0 8px rgba(255, 159, 10, 0.6); }
  .dot.proc { background: var(--blue); box-shadow: 0 0 10px rgba(10, 132, 255, 0.7); }
  .meta-inputs {
    display: flex;
    align-items: center;
    gap: 8px;
  }
  input[type="text"], .text-input {
    background: var(--surface-2);
    border: 1px solid var(--border);
    border-radius: var(--radius-sm);
    color: var(--text);
    padding: 6px 10px;
    font-size: 12.5px;
    outline: none;
    transition: border-color 0.15s ease;
  }
  input[type="text"]:focus, .text-input:focus {
    border-color: var(--blue);
  }
  .btn-group {
    display: flex;
    align-items: center;
    gap: 6px;
  }
  button {
    background: var(--surface-2);
    color: var(--text);
    border: 1px solid var(--border);
    border-radius: var(--radius-sm);
    padding: 6px 12px;
    font-size: 12.5px;
    font-weight: 500;
    cursor: pointer;
    transition: all 0.15s ease;
  }
  button:hover { background: #23293a; border-color: rgba(255,255,255,0.16); }
  button.primary { background: var(--blue); border-color: transparent; color: #fff; }
  button.primary:hover { background: #2091ff; }
  button.danger { background: rgba(255, 69, 58, 0.16); border-color: rgba(255, 69, 58, 0.45); color: #ff6961; }
  button.danger:hover { background: rgba(255, 69, 58, 0.25); }
  button.ghost { padding: 5px 9px; color: var(--muted); }

  .bento {
    flex: 1;
    min-height: 0;
    display: grid;
    grid-template-columns: 1fr 1fr;
    grid-template-rows: 1fr 1fr;
    gap: 10px;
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
    padding: 10px 14px;
    border-bottom: 1px solid var(--border);
    font-weight: 600;
    font-size: 12.5px;
    color: var(--text);
    flex-shrink: 0;
  }
  .badge {
    font-family: "JetBrains Mono", "SF Mono", monospace;
    font-size: 11px;
    padding: 2px 8px;
    border-radius: 999px;
    background: var(--surface-2);
    color: var(--muted);
    border: 1px solid var(--border);
  }
  .badge.rec { color: #ff6961; border-color: rgba(255,69,58,0.45); background: rgba(255,69,58,0.12); }
  .badge.clip { color: #fff; background: var(--red); border-color: transparent; }
  .card-body {
    flex: 1;
    min-height: 0;
    padding: 12px 14px;
    display: flex;
    flex-direction: column;
    gap: 10px;
    overflow: hidden;
  }
  canvas#waveCanvas {
    width: 100%;
    flex: 1;
    min-height: 90px;
    background: rgba(0, 0, 0, 0.22);
    border-radius: var(--radius-sm);
    border: 1px solid var(--border);
  }
  .meter-row {
    display: flex;
    align-items: center;
    gap: 10px;
    font-size: 11.5px;
    color: var(--muted);
    font-family: "JetBrains Mono", monospace;
  }
  .meter-track {
    flex: 1;
    height: 6px;
    background: var(--surface-2);
    border-radius: 999px;
    overflow: hidden;
  }
  .meter-fill {
    height: 100%;
    width: 0%;
    background: linear-gradient(90deg, var(--green), var(--amber) 75%, var(--red));
    border-radius: 999px;
    transition: width 0.08s linear;
  }
  .stepper {
    display: flex;
    align-items: center;
    gap: 6px;
    flex-wrap: wrap;
  }
  .step-pill {
    font-size: 11px;
    padding: 3px 9px;
    border-radius: 999px;
    background: var(--surface-2);
    color: var(--dim);
    border: 1px solid var(--border);
  }
  .step-pill.active { color: var(--blue); border-color: var(--border-active); background: rgba(10,132,255,0.12); }
  .step-pill.done { color: var(--green); border-color: rgba(48,209,88,0.4); background: rgba(48,209,88,0.1); }
  .log-box {
    flex: 1;
    min-height: 0;
    overflow-y: auto;
    background: rgba(0, 0, 0, 0.22);
    border: 1px solid var(--border);
    border-radius: var(--radius-sm);
    padding: 8px 10px;
    font-family: "JetBrains Mono", "SF Mono", monospace;
    font-size: 11.5px;
    color: var(--muted);
  }
  .log-line { margin-bottom: 3px; word-break: break-word; }

  .notes-list {
    flex: 1;
    min-height: 0;
    overflow-y: auto;
    display: flex;
    flex-direction: column;
    gap: 6px;
  }
  .note-item {
    display: flex;
    gap: 8px;
    padding: 7px 10px;
    background: var(--surface-2);
    border-radius: var(--radius-sm);
    border: 1px solid var(--border);
    font-size: 12.5px;
  }
  .ts {
    font-family: "JetBrains Mono", monospace;
    color: var(--amber);
    font-size: 11.5px;
    flex-shrink: 0;
  }
  .ts.slide { color: var(--green); }

  .vault-split {
    flex: 1;
    min-height: 0;
    display: grid;
    grid-template-columns: 210px 1fr;
    gap: 10px;
  }
  .vault-list {
    overflow-y: auto;
    border-right: 1px solid var(--border);
    padding-right: 8px;
    display: flex;
    flex-direction: column;
    gap: 3px;
  }
  .vault-item {
    padding: 6px 9px;
    border-radius: 8px;
    cursor: pointer;
    color: var(--muted);
    font-size: 12px;
    white-space: nowrap;
    overflow: hidden;
    text-overflow: ellipsis;
  }
  .vault-item:hover { background: var(--surface-2); color: var(--text); }
  .vault-item.selected { background: rgba(10, 132, 255, 0.18); color: #fff; font-weight: 500; }
  .vault-item.audio { color: var(--amber); }

  .md-preview {
    overflow-y: auto;
    padding: 4px 6px;
    font-size: 12.5px;
  }
  .md-preview h1 { font-size: 16px; margin-bottom: 8px; color: #fff; }
  .md-preview h2 { font-size: 13.5px; margin: 12px 0 6px; color: var(--cyan); }
  .md-preview h3 { font-size: 12.5px; margin: 8px 0 4px; color: var(--blue); }
  .md-preview blockquote {
    border-left: 3px solid var(--purple);
    padding: 6px 10px;
    margin: 6px 0;
    background: rgba(191, 90, 242, 0.08);
    border-radius: 0 8px 8px 0;
    color: #d4d7df;
  }
  .md-preview ul { padding-left: 18px; margin: 4px 0; }
  .md-preview li { margin: 3px 0; }

  .keybar {
    display: flex;
    align-items: center;
    justify-content: space-between;
    padding: 6px 14px;
    background: var(--surface);
    border: 1px solid var(--border);
    border-radius: 12px;
    font-size: 11.5px;
    color: var(--dim);
    flex-shrink: 0;
  }

  .modal-backdrop {
    position: fixed;
    inset: 0;
    background: rgba(0, 0, 0, 0.65);
    backdrop-filter: blur(8px);
    display: none;
    align-items: center;
    justify-content: center;
    z-index: 50;
  }
  .modal-backdrop.open { display: flex; }
  .modal {
    width: min(560px, 92vw);
    max-height: 82vh;
    background: var(--surface);
    border: 1px solid rgba(255,255,255,0.14);
    border-radius: 18px;
    padding: 18px;
    display: flex;
    flex-direction: column;
    gap: 12px;
    overflow-y: auto;
    box-shadow: 0 24px 64px rgba(0,0,0,0.6);
  }
  .modal h3 { font-size: 15px; font-weight: 600; }
  .shortcut-grid {
    display: grid;
    grid-template-columns: 95px 1fr;
    gap: 6px 12px;
    font-size: 12.5px;
  }
  .kbd {
    font-family: "JetBrains Mono", monospace;
    background: var(--surface-2);
    border: 1px solid var(--border);
    border-radius: 6px;
    padding: 2px 7px;
    text-align: center;
    color: var(--cyan);
  }
  .clar-card {
    background: var(--surface-2);
    border: 1px solid var(--border);
    border-radius: 12px;
    padding: 10px 12px;
    display: flex;
    flex-direction: column;
    gap: 8px;
  }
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
        <div class="meter-track"><div id="pipeFill" class="meter-fill" style="background: var(--blue);"></div></div>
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
    <span>R Rec · P/Space Pause · S Stop · C Slide · N Note · E Meta · J/K Nav · O Process WAV · F5 Refresh · ? Help · Q Quit</span>
    <span id="modelSummary">whisper.cpp + Ollama</span>
  </footer>
</div>

<div id="helpModal" class="modal-backdrop">
  <div class="modal">
    <h3>Keyboard Shortcuts</h3>
    <div class="shortcut-grid">
      <span class="kbd">R</span><span>Start recording (48 kHz)</span>
      <span class="kbd">P / Space</span><span>Pause or resume recording</span>
      <span class="kbd">S</span><span>Stop recording &amp; run Whisper + Ollama + RAG</span>
      <span class="kbd">C</span><span>Capture slide screenshot + Tesseract OCR</span>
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

function drawWave() {
  const canvas = el('waveCanvas');
  const dpr = window.devicePixelRatio || 1;
  const w = canvas.clientWidth, h = canvas.clientHeight;
  if (w > 0 && h > 0 && (canvas.width !== Math.floor(w * dpr) || canvas.height !== Math.floor(h * dpr))) {
    canvas.width = Math.floor(w * dpr);
    canvas.height = Math.floor(h * dpr);
  }
  const ctx = canvas.getContext('2d');
  ctx.setTransform(dpr, 0, 0, dpr, 0, 0);
  ctx.clearRect(0, 0, w, h);

  const n = waveHistory.length;
  const step = w / n;
  const mid = h / 2;
  const grad = ctx.createLinearGradient(0, 0, w, 0);
  grad.addColorStop(0, '#0a84ff');
  grad.addColorStop(0.6, '#30d158');
  grad.addColorStop(1, '#64d2ff');
  ctx.fillStyle = grad;

  for (let i = 0; i < n; i++) {
    const amp = Math.max(0.03, Math.min(1, waveHistory[i]));
    const bh = amp * (h * 0.84);
    const x = i * step + 1;
    const bw = Math.max(2, step - 2);
    const y = mid - bh / 2;
    ctx.beginPath();
    if (ctx.roundRect) ctx.roundRect(x, y, bw, bh, 2);
    else ctx.rect(x, y, bw, bh);
    ctx.fill();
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
  dot.className = 'dot';
  timer.className = 'badge';
  if (state.rec_state === 'recording') {
    dot.classList.add('rec'); timer.classList.add('rec');
    timer.textContent = `REC ${state.elapsed || '00:00'}`;
  } else if (state.rec_state === 'paused') {
    dot.classList.add('paused');
    timer.textContent = `PAUSED ${state.elapsed || '00:00'}`;
  } else if (state.rec_state === 'processing') {
    dot.classList.add('proc');
    timer.textContent = 'PROCESSING';
  } else {
    timer.textContent = 'IDLE';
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
    if (document.activeElement) document.activeElement.blur();
    return;
  }
  const tag = document.activeElement?.tagName;
  if (tag === 'INPUT' || tag === 'TEXTAREA') return;
  if (el('clarModal').classList.contains('open') || el('glossModal').classList.contains('open')) return;

  if (e.key === '?') el('helpModal').classList.toggle('open');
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
