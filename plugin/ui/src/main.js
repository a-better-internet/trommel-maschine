// The plugin window's UI code: the web instrument's own UI code (index.html, "UI CONTROLS & EVENTS",
// "BUILD SEQUENCER UI", "UI UPDATES", "BUILD CATEGORIZED PRESET UI"), with the same DOM, classes and
// texts. Instead of changing JS state and Web Audio nodes, every control sets a plugin parameter (so the
// host can automate it and saves it with the project) or sends a command to the audio processor; what
// the page shows is driven by the parameter values and events coming back from the plugin.
//
// Protocol (JUCE WebBrowserComponent native integration, event id "tm"):
//   UI -> plugin  { type: 'ready' }
//                 { type: 'param', id, value }            value in the parameter's own units
//                 { type: 'gesture', id, begin: bool }     slider drags, for host automation recording
//                 { type: 'cmd', name, lane? }             play, stop, fill, record, audition, exportWav,
//                                                          exportMidi, clearAll
//   plugin -> UI  { type: 'params', values: { id: value } }  full set after 'ready', then changes
//                 { type: 'playhead', step }   { type: 'fill', state }   { type: 'status', code }
//                 { type: 'record', on }       { type: 'take', wav, midi }
import {
  DRUM_NAMES, NUM_STEPS, DEFAULT_SOUNDS, SOUND_GROUPS, SOUNDS, RAW_PRESETS, FILL_STYLES, FILL_LENGTHS,
  SLIDERS, LANE_VOL, LANE_PITCH, CATEGORY_THEMES, DEFAULT_PRESET,
} from './data.generated.js';

// ---------------------------------------------------------------- backend
const juce = () => window.__JUCE__ && window.__JUCE__.backend;
const listeners = [];
function send (msg) {
  const b = juce();
  if (b) b.emitEvent('tm', msg);
  else mock(msg);
}
function onMessage (fn) { listeners.push(fn); }
function dispatch (msg) { for (const fn of listeners) fn(msg); }

// Browser preview without the plugin (npm run build, then open dist/index.html): parameters echo back so
// the page can be clicked through; there is no sound.
const mockParams = {};
function mock (msg) {
  if (msg.type === 'ready') dispatch({ type: 'params', values: { ...defaults() } });
  else if (msg.type === 'param') { mockParams[msg.id] = msg.value; dispatch({ type: 'params', values: { [msg.id]: msg.value } }); }
  else if (msg.type === 'cmd' && msg.name === 'clearAll') {
    const v = {};
    RAW_PRESETS.forEach((_, i) => { v[`p${i}`] = 0; });
    DRUM_NAMES.forEach((_, l) => { for (let k = 0; k < NUM_STEPS; k++) v[`s${l}_${k}`] = 0; });
    dispatch({ type: 'params', values: v });
  }
}

// Default parameter values (the web page's initial state)
function defaults () {
  const v = { tempo: SLIDERS.tempo.def, swing: SLIDERS.swing.def, drive: SLIDERS.drive.def, master: SLIDERS.master.def,
              humanize: SLIDERS.humanize.def, fillStyle: 0, fillLength: FILL_LENGTHS.findIndex(f => f.selected),
              play: 0, followHost: 1, fillTrigger: 0 };
  DRUM_NAMES.forEach((drum, l) => {
    v[`l${l}_mute`] = 0;
    v[`l${l}_sound`] = SOUNDS.findIndex(s => s.id === DEFAULT_SOUNDS[drum]);
    v[`l${l}_vol`] = LANE_VOL.def;
    v[`l${l}_pitch`] = LANE_PITCH.def;
    for (let k = 0; k < NUM_STEPS; k++) v[`s${l}_${k}`] = 0;
  });
  RAW_PRESETS.forEach((_, i) => { v[`p${i}`] = i === DEFAULT_PRESET ? 1 : 0; });
  return v;
}

// ---------------------------------------------------------------- state (mirrors the web page's globals)
const params = defaults();
const tracks = {};
DRUM_NAMES.forEach((drum) => { tracks[drum] = { vol: LANE_VOL.def, pitch: LANE_PITCH.def, muted: false, sound: DEFAULT_SOUNDS[drum], pattern: new Array(NUM_STEPS).fill(0) }; });
const activePresets = new Set([DEFAULT_PRESET]);
const PRESETS = RAW_PRESETS.map(p => ({ ...p, patterns: Object.fromEntries(Object.entries(p.patterns).map(([k, s]) => [k, s.split('').map(Number)])) }));

function setParam (id, value) {
  params[id] = value;
  send({ type: 'param', id, value });
}
function gesture (id, begin) { send({ type: 'gesture', id, begin }); }
function command (name, extra = {}) { send({ type: 'cmd', name, ...extra }); }

// A range input that automates a parameter: gesture begins with the first input of a drag, ends on change
function bindSlider (input, id, parse) {
  let dragging = false;
  input.addEventListener('input', (e) => {
    if (!dragging) { dragging = true; gesture(id, true); }
    setParam(id, parse(e.target.value));
  });
  input.addEventListener('change', () => { if (dragging) { dragging = false; gesture(id, false); } });
}
function toggleParam (id) {
  gesture(id, true);
  setParam(id, params[id] ? 0 : 1);
  gesture(id, false);
}

document.addEventListener('DOMContentLoaded', () => {
  // --- UI CONTROLS & EVENTS ---
  const tempoSlider = document.getElementById('tempoSlider');
  const swingSlider = document.getElementById('swingSlider');
  const driveSlider = document.getElementById('driveSlider');
  const masterSlider = document.getElementById('masterSlider');
  const humanizeSlider = document.getElementById('humanizeSlider');
  const statusDisplay = document.getElementById('statusDisplay');
  const recordBtn = document.getElementById('recordBtn');
  const recordIcon = document.getElementById('recordIcon');
  const exportWavBtn = document.getElementById('exportWavBtn');
  const exportMidiBtn = document.getElementById('exportMidiBtn');
  const fillBtn = document.getElementById('fillBtn');
  const fillStyleSel = document.getElementById('fillStyle');
  const fillLengthSel = document.getElementById('fillLength');

  function setStatus (text, color, pulse = false) {
    statusDisplay.textContent = text;
    statusDisplay.style.color = color;
    statusDisplay.classList.toggle('animate-pulse', pulse);
  }
  // The web page's setStatus() calls, by status code (Instrument.h: Status)
  const STATUS = [
    ['READY', '#F2CB05'],
    ['PLAYING', '#174382'],
    ['STOPPED', '#D9281C'],
    ['REC ARMED', '#D9281C', true],
    ['RECORDING', '#D9281C', true],
    ['RECORDING PAUSED', '#D9281C'],
    ['ENCODING…', '#F2CB05', true],
    ['TAKE READY', '#F2CB05'],
    ['FILL ARMED · PRESS PLAY', '#F2CB05'],
  ];

  // slider labels, exactly as the web page's input handlers write them
  const labels = {
    tempo: (v) => { document.getElementById('tempoValue').textContent = Math.round(v); },
    swing: (v) => { document.getElementById('swingValue').textContent = Math.round(v) + '%'; },
    drive: (v) => { document.getElementById('driveValue').textContent = v.toFixed(2); },
    humanize: (v) => { document.getElementById('humanizeValue').textContent = Math.round(v) + '%'; },
    master: (v) => { document.getElementById('masterValue').textContent = Math.round(v * 100) + '%'; },
  };
  const sliders = { tempo: tempoSlider, swing: swingSlider, drive: driveSlider, master: masterSlider, humanize: humanizeSlider };
  bindSlider(tempoSlider, 'tempo', (s) => parseInt(s));
  bindSlider(swingSlider, 'swing', (s) => parseInt(s));
  bindSlider(driveSlider, 'drive', (s) => parseFloat(s));
  bindSlider(humanizeSlider, 'humanize', (s) => parseInt(s));
  bindSlider(masterSlider, 'master', (s) => parseFloat(s));
  for (const [id, el] of Object.entries(sliders)) el.addEventListener('input', () => labels[id](parseFloat(el.value)));

  document.getElementById('playBtn').addEventListener('click', () => command('play'));
  document.getElementById('stopBtn').addEventListener('click', () => command('stop'));

  // --- FILL BUTTON ---
  fillBtn.addEventListener('click', () => command('fill'));
  fillStyleSel.addEventListener('change', () => {
    const i = FILL_STYLES.findIndex(f => f.id === fillStyleSel.value);
    gesture('fillStyle', true); setParam('fillStyle', i); gesture('fillStyle', false);
  });
  fillLengthSel.addEventListener('change', () => {
    const i = FILL_LENGTHS.findIndex(f => String(f.steps) === fillLengthSel.value);
    gesture('fillLength', true); setParam('fillLength', i); gesture('fillLength', false);
  });
  function setFillUI (state) {
    fillBtn.classList.remove('armed', 'playing');
    if (state !== 'idle') fillBtn.classList.add(state);
  }

  document.addEventListener('keydown', (e) => {
    if (e.repeat || e.metaKey || e.ctrlKey || e.altKey) return;
    if (['INPUT', 'SELECT', 'TEXTAREA'].includes(e.target.tagName)) return;
    if (e.key === 'f' || e.key === 'F') { e.preventDefault(); fillBtn.click(); }
  });

  // --- RECORD (24-BIT WAV + MIDI) AND EXPORT ---
  function setRecordUI (on) {
    recordIcon.classList.toggle('animate-pulse', on);
    if (on) {
      recordBtn.classList.replace('bg-black', 'bg-[#D9281C]');
      recordIcon.classList.replace('text-[#D9281C]', 'text-white');
    } else {
      recordBtn.classList.replace('bg-[#D9281C]', 'bg-black');
      recordIcon.classList.replace('text-white', 'text-[#D9281C]');
    }
  }
  recordBtn.addEventListener('click', () => command('record'));
  exportWavBtn.addEventListener('click', () => command('exportWav'));
  exportMidiBtn.addEventListener('click', () => command('exportMidi'));

  // --- HOST SYNC (plugin only: follow the DAW transport) ---
  // Same look as the transport buttons; sits after the Stop button.
  const syncBtn = document.createElement('button');
  syncBtn.id = 'syncBtn';
  syncBtn.className = 'bg-white hover:bg-[#F2CB05] text-black w-16 h-16 rounded-none flex flex-col items-center justify-center border-4 border-black brutal-shadow active:translate-y-1 active:shadow-none transition-all';
  syncBtn.title = 'Follow the host transport (DAW play/stop and position)';
  syncBtn.innerHTML = '<i class="fas fa-link text-lg"></i><span class="text-[10px] font-bold leading-none mt-1">SYNC</span>';
  syncBtn.addEventListener('click', () => toggleParam('followHost'));
  document.getElementById('stopBtn').after(syncBtn);
  function setSyncUI (on) {
    syncBtn.classList.toggle('bg-white', !on);
    syncBtn.classList.toggle('bg-[#F2CB05]', !!on);
  }

  // --- BUILD SEQUENCER UI ---
  const sequencerContainer = document.getElementById('sequencer');
  const stepButtons = [];
  const laneControls = [];

  function buildSoundSelect (drum, l) {
    const sel = document.createElement('select');
    sel.className = 'brutal-select w-full';
    sel.title = `Sound for ${drum}`;
    SOUND_GROUPS.forEach(group => {
      const og = document.createElement('optgroup');
      og.label = group;
      SOUNDS.forEach((s) => {
        if (s.group !== group) return;
        const opt = document.createElement('option');
        opt.value = s.id;
        opt.textContent = s.name;
        og.appendChild(opt);
      });
      sel.appendChild(og);
    });
    sel.value = tracks[drum].sound;
    sel.addEventListener('change', () => {
      tracks[drum].sound = sel.value;
      gesture(`l${l}_sound`, true);
      setParam(`l${l}_sound`, SOUNDS.findIndex(s => s.id === sel.value));
      gesture(`l${l}_sound`, false);
      command('audition', { lane: l });
    });
    return sel;
  }

  DRUM_NAMES.forEach((drum, trackIdx) => {
    const trackRow = document.createElement('div');
    trackRow.className = 'flex items-center gap-2 w-max';

    // Track Controls (Left Panel)
    const trackControls = document.createElement('div');
    trackControls.className = 'flex items-center bg-white px-2 py-1 border-4 border-black brutal-shadow-sm w-72 flex-shrink-0 mb-1';

    // Mute Button
    const muteBtn = document.createElement('button');
    muteBtn.className = 'w-8 h-8 flex-shrink-0 flex items-center justify-center text-sm font-bold border-2 border-black transition-colors mr-3';
    muteBtn.innerHTML = 'M';
    muteBtn.title = 'Mute';
    muteBtn.addEventListener('click', () => toggleParam(`l${trackIdx}_mute`));

    // Lane name (click to audition) + sound selector
    const voiceCol = document.createElement('div');
    voiceCol.className = 'flex flex-col gap-1 w-32 mr-3 min-w-0';

    const drumLabel = document.createElement('button');
    drumLabel.className = 'text-left font-bold text-xs text-black truncate tracking-widest hover:text-[#D9281C]';
    drumLabel.textContent = drum;
    drumLabel.title = 'Click to audition';
    drumLabel.addEventListener('click', () => command('audition', { lane: trackIdx }));

    const soundSel = buildSoundSelect(drum, trackIdx);
    voiceCol.appendChild(drumLabel);
    voiceCol.appendChild(soundSel);

    // Micro faders
    const paramControls = document.createElement('div');
    paramControls.className = 'flex flex-col gap-2 w-20';

    const volInput = document.createElement('input');
    volInput.type = 'range'; volInput.min = '0'; volInput.max = '1'; volInput.step = '0.01'; volInput.value = tracks[drum].vol;
    volInput.title = 'Volume';
    bindSlider(volInput, `l${trackIdx}_vol`, parseFloat);

    const pitchInput = document.createElement('input');
    pitchInput.type = 'range'; pitchInput.min = '0.5'; pitchInput.max = '2'; pitchInput.step = '0.01'; pitchInput.value = tracks[drum].pitch;
    pitchInput.title = 'Pitch';
    bindSlider(pitchInput, `l${trackIdx}_pitch`, parseFloat);

    paramControls.appendChild(volInput);
    paramControls.appendChild(pitchInput);

    trackControls.appendChild(muteBtn);
    trackControls.appendChild(voiceCol);
    trackControls.appendChild(paramControls);
    trackRow.appendChild(trackControls);

    // 16 Steps
    const trackSteps = [];
    const stepContainer = document.createElement('div');
    stepContainer.className = 'flex gap-1 mb-1';

    for (let i = 0; i < NUM_STEPS; i++) {
      const btn = document.createElement('button');
      const isBeat = i % 4 === 0;
      btn.className = `step-btn w-10 h-10 ${isBeat ? 'beat-marker' : ''}`;
      btn.addEventListener('click', () => {
        toggleParam(`s${trackIdx}_${i}`);
        tracks[drum].pattern[i] = params[`s${trackIdx}_${i}`];
        updateGridUI();
      });
      stepContainer.appendChild(btn);
      trackSteps.push(btn);
    }

    stepButtons.push(trackSteps);
    laneControls.push({ muteBtn, soundSel, volInput, pitchInput });
    trackRow.appendChild(stepContainer);
    sequencerContainer.appendChild(trackRow);
  });

  // --- UI UPDATES ---
  let lastStep = -1;
  function updatePlayhead (step) {
    if (lastStep >= 0) stepButtons.forEach(row => row[lastStep].classList.remove('current-step'));
    if (step >= 0) stepButtons.forEach(row => row[step].classList.add('current-step'));
    lastStep = step;
  }

  function updateGridUI () {
    DRUM_NAMES.forEach((drum, trackIdx) => {
      for (let i = 0; i < NUM_STEPS; i++) {
        const isManual = tracks[drum].pattern[i] > 0;
        let isPreset = false;
        for (const presetIdx of activePresets) {
          if (PRESETS[presetIdx].patterns[drum] && PRESETS[presetIdx].patterns[drum][i] > 0) { isPreset = true; break; }
        }
        const btn = stepButtons[trackIdx][i];
        btn.classList.remove('active', 'preset-active');
        if (isManual) btn.classList.add('active');          // Red for manual edits
        else if (isPreset) btn.classList.add('preset-active'); // Blue for presets
      }
    });
  }

  // --- BUILD CATEGORIZED PRESET UI ---
  const categoriesContainer = document.getElementById('preset-categories-container');
  const categoryBlocks = {};
  const presetButtons = [];
  PRESETS.forEach((preset, idx) => {
    if (!categoryBlocks[preset.category]) {
      const block = document.createElement('div');
      block.className = 'border-4 border-black bg-white brutal-shadow flex flex-col h-full';
      const header = document.createElement('div');
      const themeClass = CATEGORY_THEMES[preset.category] || 'bg-black text-white';
      header.className = `p-3 font-bold text-lg tracking-widest border-b-4 ${themeClass}`;
      header.textContent = preset.category;
      const btnGrid = document.createElement('div');
      btnGrid.className = 'p-4 flex flex-wrap gap-3 bg-[var(--bg-cream)] flex-grow content-start';
      block.appendChild(header);
      block.appendChild(btnGrid);
      categoriesContainer.appendChild(block);
      categoryBlocks[preset.category] = btnGrid;
    }
    const btn = document.createElement('button');
    btn.className = 'preset-btn text-xs py-2 px-3 brutal-shadow-sm active:translate-y-1 active:shadow-none transition-all';
    btn.textContent = preset.name;
    btn.dataset.presetIdx = idx;
    btn.addEventListener('click', () => toggleParam(`p${idx}`));
    categoryBlocks[preset.category].appendChild(btn);
    presetButtons.push(btn);
  });

  document.getElementById('clearAllBtn').addEventListener('click', () => command('clearAll'));

  // --- PARAMETER VALUES FROM THE PLUGIN ---
  let gridDirty = false;
  function applyParam (id, v) {
    const old = params[id];
    params[id] = v;
    if (id in sliders) {
      if (parseFloat(sliders[id].value) !== v) sliders[id].value = String(v);
      if (old !== v) labels[id](v);
    } else if (id === 'fillStyle') {
      fillStyleSel.value = FILL_STYLES[v].id;
    } else if (id === 'fillLength') {
      fillLengthSel.value = String(FILL_LENGTHS[v].steps);
    } else if (id === 'followHost') {
      setSyncUI(v);
    } else if (id[0] === 'p') {
      const idx = parseInt(id.slice(1));
      if (v) activePresets.add(idx); else activePresets.delete(idx);
      presetButtons[idx].classList.toggle('active', !!v);
      gridDirty = true;
    } else if (id[0] === 's') {
      const [l, k] = id.slice(1).split('_').map(Number);
      tracks[DRUM_NAMES[l]].pattern[k] = v ? 1 : 0;
      gridDirty = true;
    } else if (id[0] === 'l') {
      const u = id.indexOf('_');
      const l = parseInt(id.slice(1, u)), what = id.slice(u + 1), drum = DRUM_NAMES[l], c = laneControls[l];
      if (what === 'mute') {
        tracks[drum].muted = !!v;
        c.muteBtn.classList.toggle('bg-[#F2CB05]', !!v);
      } else if (what === 'sound') {
        tracks[drum].sound = SOUNDS[v].id;
        c.soundSel.value = SOUNDS[v].id;
      } else if (what === 'vol') {
        tracks[drum].vol = v;
        if (parseFloat(c.volInput.value) !== v) c.volInput.value = String(v);
      } else if (what === 'pitch') {
        tracks[drum].pitch = v;
        if (parseFloat(c.pitchInput.value) !== v) c.pitchInput.value = String(v);
      }
    }
  }

  onMessage((msg) => {
    switch (msg.type) {
      case 'params':
        for (const [id, v] of Object.entries(msg.values)) applyParam(id, v);
        if (gridDirty) { gridDirty = false; updateGridUI(); }
        break;
      case 'playhead': updatePlayhead(msg.step); break;
      case 'fill': setFillUI(msg.state); break;
      case 'status': { const s = STATUS[msg.code]; if (s) setStatus(s[0], s[1], !!s[2]); break; }
      case 'record': setRecordUI(!!msg.on); break;
      case 'take':
        exportWavBtn.classList.toggle('hidden', !msg.wav);
        exportMidiBtn.classList.toggle('hidden', !msg.midi);
        break;
    }
  });

  const b = juce();
  if (b) b.addEventListener('tm', dispatch);

  // Turn on first preset by default (until the plugin's state arrives)
  presetButtons[DEFAULT_PRESET].classList.add('active');
  setSyncUI(params.followHost);
  updateGridUI();
  send({ type: 'ready' });
});
