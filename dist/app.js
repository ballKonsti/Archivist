const { invoke } = window.__TAURI__.core;
const { listen } = window.__TAURI__.event;

const state = {
  recState: "idle",
  elapsedSec: 0,
  quickNotes: [],
  vaultItems: [],
  selectedIdx: 0,
  targetBars: new Array(44).fill(0),
  displayBars: new Array(44).fill(0),
  focusPane: "list", // "list" | "preview"
  helpOpen: false,
  questionsOpen: false,
  pendingQuestions: [],
};

const el = (id) => document.getElementById(id);

function fmtDur(sec) {
  const total = Math.max(0, Math.floor(sec));
  const m = Math.floor((total / 60) % 60);
  const s = total % 60;
  const h = Math.floor(total / 3600);
  const pad = (n) => String(n).padStart(2, "0");
  return h > 0 ? `${pad(h)}:${pad(m)}:${pad(s)}` : `${pad(m)}:${pad(s)}`;
}

function addLog(msg) {
  const list = el("pipe-log");
  const entry = document.createElement("div");
  entry.className = "log-entry";
  const now = new Date().toTimeString().slice(0, 8);
  entry.innerHTML = `<span class="ts">${now}</span>${escapeHtml(msg)}`;
  list.appendChild(entry);
  list.scrollTop = list.scrollHeight;
}

function escapeHtml(str) {
  return str
    .replaceAll("&", "&amp;")
    .replaceAll("<", "&lt;")
    .replaceAll(">", "&gt;");
}

function formatInlineMd(raw) {
  return escapeHtml(raw)
    .replace(/\*\*(.*?)\*\*/g, "<strong>$1</strong>")
    .replace(/`([^`]+)`/g, "<code>$1</code>");
}

function renderSimpleMarkdown(md) {
  // Strip YAML frontmatter for clean preview
  let text = md.replace(/^---\n[\s\S]*?\n---\n*/, "");
  const lines = text.split("\n");
  let html = "";
  let inList = false;

  for (const raw of lines) {
    const line = raw.trimEnd();
    if (line.startsWith("# ")) {
      if (inList) { html += "</ul>"; inList = false; }
      html += `<h1>${formatInlineMd(line.slice(2))}</h1>`;
    } else if (line.startsWith("## ")) {
      if (inList) { html += "</ul>"; inList = false; }
      html += `<h2>${formatInlineMd(line.slice(3))}</h2>`;
    } else if (line.startsWith("### ")) {
      if (inList) { html += "</ul>"; inList = false; }
      html += `<h3>${formatInlineMd(line.slice(4))}</h3>`;
    } else if (line.trim() === "---") {
      if (inList) { html += "</ul>"; inList = false; }
      html += "<hr />";
    } else if (line.startsWith("> ")) {
      if (inList) { html += "</ul>"; inList = false; }
      const inner = line.slice(2).replace(/^\[![a-zA-Z]+\]-?\s*/, "");
      if (inner.trim()) {
        html += `<blockquote>${formatInlineMd(inner)}</blockquote>`;
      }
    } else if (line.startsWith("- ")) {
      if (!inList) { html += "<ul>"; inList = true; }
      html += `<li>${formatInlineMd(line.slice(2))}</li>`;
    } else if (line.trim() === "") {
      if (inList) { html += "</ul>"; inList = false; }
    } else {
      if (inList) { html += "</ul>"; inList = false; }
      html += `<p>${formatInlineMd(line)}</p>`;
    }
  }
  if (inList) html += "</ul>";
  return html;
}

function updateStepper(stageText, progress) {
  const steps = document.querySelectorAll(".step");
  let activeStep = 0;
  if (stageText.includes("Step 1")) activeStep = 1;
  else if (stageText.includes("Step 2")) activeStep = 2;
  else if (stageText.includes("Step 3")) activeStep = 3;
  else if (stageText.includes("Step 4")) activeStep = 4;
  else if (progress >= 100) activeStep = 5;

  steps.forEach((node) => {
    const n = Number(node.dataset.step);
    node.classList.remove("active", "done");
    if (n < activeStep) node.classList.add("done");
    else if (n === activeStep) node.classList.add("active");
  });
}

function updateStateUI(recState) {
  state.recState = recState;
  const dot = el("brand-dot");
  const pill = el("state-pill");
  const panelRec = el("panel-rec");
  const panelPipe = el("panel-pipe");

  dot.className = `brand-dot ${recState}`;
  pill.className = `brand-pill ${recState}`;
  pill.textContent = recState.toUpperCase();

  panelRec.classList.toggle("recording", recState === "recording");
  panelRec.classList.toggle("paused", recState === "paused");
  panelPipe.classList.toggle("processing", recState === "processing");
}

function renderNotes() {
  const list = el("notes-list");
  const items = [...state.quickNotes].sort((a, b) => a.timestamp_sec - b.timestamp_sec);

  if (items.length === 0) {
    list.innerHTML = `<div class="empty-hint">Press <kbd>N</kbd> to add a timestamped quick note during class.</div>`;
    return;
  }
  list.innerHTML = items
    .map(
      (n) =>
        `<div class="note-item"><span class="nts">[${fmtDur(n.timestamp_sec)}]</span>${escapeHtml(n.text)}</div>`
    )
    .join("");
  list.scrollTop = list.scrollHeight;
}

async function refreshVault(selectFirst = false) {
  try {
    state.vaultItems = await invoke("list_vault_items");
    if (selectFirst || state.selectedIdx >= state.vaultItems.length) {
      state.selectedIdx = 0;
    }
    renderVaultList();
    await loadSelectedPreview();
  } catch (err) {
    addLog(`Vault error: ${err}`);
  }
}

function renderVaultList() {
  const list = el("vault-list");
  if (state.vaultItems.length === 0) {
    list.innerHTML = `<div class="empty-hint">No notes or recordings yet.</div>`;
    return;
  }
  list.innerHTML = state.vaultItems
    .map((item, idx) => {
      const icon = item.kind === "note" ? "📝" : "🎙";
      const cls = idx === state.selectedIdx ? "vault-item selected" : "vault-item";
      return `<div class="${cls}" data-idx="${idx}">${icon} ${escapeHtml(item.name)}</div>`;
    })
    .join("");

  const selected = list.querySelector(".vault-item.selected");
  if (selected) selected.scrollIntoView({ block: "nearest" });
}

async function loadSelectedPreview() {
  const preview = el("vault-preview");
  const item = state.vaultItems[state.selectedIdx];
  if (!item) {
    preview.innerHTML = `<div class="empty-hint">Select a note to preview it here.</div>`;
    return;
  }
  if (item.kind === "audio") {
    preview.innerHTML = `<h2>Audio Recording</h2><p><code>${escapeHtml(item.path)}</code></p><p>Press <kbd>O</kbd> to transcribe &amp; analyze this recording with Whisper + Ollama AI.</p>`;
    return;
  }
  try {
    const md = await invoke("read_note", { path: item.path });
    preview.innerHTML = renderSimpleMarkdown(md);
    preview.scrollTop = 0;
  } catch (err) {
    preview.innerHTML = `<p>Failed to read note: ${escapeHtml(String(err))}</p>`;
  }
}

// 60fps smooth animated waveform canvas
function startWaveformLoop() {
  const canvas = el("waveform");
  const ctx = canvas.getContext("2d");

  function draw() {
    const rect = canvas.getBoundingClientRect();
    const dpr = window.devicePixelRatio || 1;
    if (canvas.width !== Math.floor(rect.width * dpr) || canvas.height !== Math.floor(rect.height * dpr)) {
      canvas.width = Math.floor(rect.width * dpr);
      canvas.height = Math.floor(rect.height * dpr);
    }

    const w = canvas.width;
    const h = canvas.height;
    ctx.clearRect(0, 0, w, h);

    const count = state.displayBars.length;
    const gap = 3 * dpr;
    const barW = Math.max(3, (w - gap * (count - 1)) / count);
    const blockH = Math.max(3, Math.floor(3 * dpr));
    const blockGap = Math.max(2, Math.floor(2 * dpr));
    const step = blockH + blockGap;
    const maxBlocks = Math.max(1, Math.floor((h - 4 * dpr) / step));

    ctx.shadowBlur = 0;

    for (let i = 0; i < count; i++) {
      state.displayBars[i] += (state.targetBars[i] - state.displayBars[i]) * 0.25;
      const val = state.displayBars[i];
      const activeBlocks = Math.max(1, Math.round((val / 100) * maxBlocks));
      const x = Math.floor(i * (barW + gap));

      for (let b = 0; b < maxBlocks; b++) {
        const y = Math.floor(h - (b + 1) * step);
        if (b < activeBlocks) {
          const ratio = b / maxBlocks;
          if (state.recState === "recording") {
            ctx.fillStyle = ratio > 0.78 ? "#e06c75" : ratio > 0.5 ? "#e5c07b" : "#4ade80";
          } else if (state.recState === "paused") {
            ctx.fillStyle = "#e5c07b";
          } else {
            ctx.fillStyle = "#56b6c2";
          }
        } else {
          ctx.fillStyle = "rgba(96, 114, 132, 0.14)";
        }
        ctx.fillRect(x, y, Math.floor(barW), blockH);
      }
    }
    requestAnimationFrame(draw);
  }
  requestAnimationFrame(draw);
}

// Keyboard-only navigation & actions
document.addEventListener("keydown", async (e) => {
  const activeTag = document.activeElement?.tagName;
  const isTyping = activeTag === "INPUT" || activeTag === "TEXTAREA";

  if (e.key === "Escape") {
    if (state.questionsOpen) {
      skipQuestions();
      return;
    }
    if (state.helpOpen) {
      state.helpOpen = false;
      el("help-modal").classList.remove("open");
      return;
    }
    if (isTyping) {
      document.activeElement.blur();
    }
    return;
  }

  if (state.questionsOpen) {
    if (e.key === "Enter" && document.activeElement?.classList.contains("q-input")) {
      e.preventDefault();
      submitQuestions();
    }
    return;
  }

  if (isTyping) {
    if (e.key === "Enter" && document.activeElement.id === "note-input") {
      const val = document.activeElement.value.trim();
      document.activeElement.value = "";
      document.activeElement.blur();
      if (val) {
        state.quickNotes.push({ timestamp_sec: state.elapsedSec, text: val });
        renderNotes();
      }
    } else if (e.key === "Enter" && (document.activeElement.id === "subject-input" || document.activeElement.id === "teacher-input")) {
      document.activeElement.blur();
    }
    return;
  }

  const key = e.key.toLowerCase();

  if (e.key === "?") {
    e.preventDefault();
    state.helpOpen = !state.helpOpen;
    el("help-modal").classList.toggle("open", state.helpOpen);
    return;
  }

  if (state.helpOpen) return;

  if (key === "r") {
    e.preventDefault();
    try {
      state.quickNotes = [];
      renderNotes();
      await invoke("start_recording");
      el("pipe-stage").textContent = "Step 1/4: Recording audio...";
      el("pipe-progress").style.width = "10%";
      updateStepper("Step 1", 10);
      addLog("Recording started.");
    } catch (err) {
      addLog(`Error: ${err}`);
    }
  } else if (key === "p" || e.key === " ") {
    e.preventDefault();
    try {
      const next = await invoke("toggle_pause");
      addLog(next === "paused" ? "Recording paused." : "Recording resumed.");
    } catch (err) {
      addLog(`Error: ${err}`);
    }
  } else if (key === "s") {
    e.preventDefault();
    try {
      const subject = el("subject-input").value.trim() || "General";
      const teacher = el("teacher-input").value.trim();
      await invoke("stop_and_analyze", {
        subject,
        teacher,
        quickNotes: state.quickNotes,
      });
      addLog("Stopped recording. Starting Whisper + Ollama pipeline...");
    } catch (err) {
      addLog(`Error: ${err}`);
    }
  } else if (key === "n") {
    e.preventDefault();
    el("note-input").focus();
  } else if (key === "e") {
    e.preventDefault();
    el("subject-input").focus();
    el("subject-input").select();
  } else if (key === "o") {
    e.preventDefault();
    const item = state.vaultItems[state.selectedIdx];
    if (!item || item.kind !== "audio") {
      addLog("Select a 🎙 .wav file in the Vault list first.");
      return;
    }
    try {
      const subject = el("subject-input").value.trim() || "General";
      const teacher = el("teacher-input").value.trim();
      await invoke("process_audio_file", {
        audioPath: item.path,
        subject,
        teacher,
      });
      addLog(`Processing ${item.name}...`);
    } catch (err) {
      addLog(`Error: ${err}`);
    }
  } else if (e.key === "Tab") {
    e.preventDefault();
    state.focusPane = state.focusPane === "list" ? "preview" : "list";
    el(state.focusPane === "list" ? "vault-list" : "vault-preview").focus();
  } else if (key === "j" || e.key === "ArrowDown") {
    e.preventDefault();
    if (state.focusPane === "preview") {
      el("vault-preview").scrollBy({ top: 60, behavior: "smooth" });
    } else if (state.vaultItems.length > 0) {
      state.selectedIdx = Math.min(state.vaultItems.length - 1, state.selectedIdx + 1);
      renderVaultList();
      await loadSelectedPreview();
    }
  } else if (key === "k" || e.key === "ArrowUp") {
    e.preventDefault();
    if (state.focusPane === "preview") {
      el("vault-preview").scrollBy({ top: -60, behavior: "smooth" });
    } else if (state.vaultItems.length > 0) {
      state.selectedIdx = Math.max(0, state.selectedIdx - 1);
      renderVaultList();
      await loadSelectedPreview();
    }
  } else if (e.key === "F5") {
    e.preventDefault();
    await refreshVault(false);
    addLog("Refreshed Obsidian vault.");
  } else if (key === "q") {
    e.preventDefault();
    await invoke("quit_app");
  }
});

function openQuestionsModal(questions) {
  state.pendingQuestions = questions;
  state.questionsOpen = true;
  const list = el("questions-list");
  list.innerHTML = questions
    .map(
      (q, i) => `
      <div class="q-item">
        <label class="q-label" for="q-input-${i}">${escapeHtml(q)}</label>
        <input type="text" class="q-input" id="q-input-${i}" data-idx="${i}" placeholder="Type your answer (or leave blank)..." />
      </div>`
    )
    .join("");
  el("questions-modal").classList.add("open");
  const first = list.querySelector(".q-input");
  if (first) first.focus();
}

async function submitQuestions() {
  const inputs = [...document.querySelectorAll(".q-input")];
  const answers = state.pendingQuestions.map((q, i) => ({
    question: q,
    answer: inputs[i]?.value.trim() || "",
  }));
  state.questionsOpen = false;
  el("questions-modal").classList.remove("open");
  try {
    addLog("Refining Obsidian note with your answers...");
    await invoke("submit_ai_clarifications", { answers });
  } catch (err) {
    addLog(`Clarification error: ${err}`);
  }
}

async function skipQuestions() {
  state.questionsOpen = false;
  el("questions-modal").classList.remove("open");
  try {
    await invoke("dismiss_ai_clarifications");
  } catch (_) {}
}

async function init() {
  startWaveformLoop();

  el("questions-submit")?.addEventListener("click", submitQuestions);
  el("questions-skip")?.addEventListener("click", skipQuestions);

  setInterval(() => {
    el("clock").textContent = new Date().toTimeString().slice(0, 8);
  }, 500);

  const cfg = await invoke("get_config");
  el("config-summary").textContent =
    `Vault: ${cfg.vault_path}  •  Whisper: ${cfg.whisper_model}  •  AI: ${cfg.ollama_model}`;

  await refreshVault(true);
  addLog("Ready. Press R to start recording or ? for shortcuts.");

  await listen("rec:tick", (event) => {
    const p = event.payload;
    state.elapsedSec = p.elapsed_sec;
    updateStateUI(p.state);
    el("rec-timer").textContent = fmtDur(p.elapsed_sec);
    el("rec-size").textContent = `${(p.size_bytes / (1024 * 1024)).toFixed(1)} MB`;

    if (p.state === "recording") {
      state.targetBars.shift();
      state.targetBars.push(p.rms);
    } else {
      state.targetBars.shift();
      state.targetBars.push(0);
    }
  });

  await listen("pipeline:update", async (event) => {
    const p = event.payload;
    el("pipe-stage").textContent = p.stage;
    el("pipe-progress").style.width = `${p.progress}%`;
    updateStepper(p.stage, p.progress);
    if (p.log) addLog(p.log);
    if (p.done && !p.error) {
      await refreshVault(true);
    }
  });

  await listen("pipeline:questions", (event) => {
    const qs = event.payload?.questions || [];
    if (qs.length > 0) {
      addLog(`AI asked ${qs.length} clarification question(s).`);
      openQuestionsModal(qs);
    }
  });
}

init();
