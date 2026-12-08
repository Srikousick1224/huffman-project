/* ==========================================================================
   app.js — Huffman Lab front-end logic
   Talks to the C++ server's REST API; all compression happens in C++.
   ========================================================================== */
(function () {
  'use strict';
  const $ = (s, r = document) => r.querySelector(s);
  const $$ = (s, r = document) => Array.from(r.querySelectorAll(s));

  const state = { mode: 'compress', last: null, lastFile: null, lastFilename: '', lastMode: 'compress', lastDownloadName: '', histOrder: 'freq', sort: { key: 'f', asc: false }, bench: null };

  // ------------------------------------------------------------ helpers --
  function bytes(n) {
    if (n == null) return '–';
    const u = ['B', 'KB', 'MB', 'GB', 'TB']; let i = 0, v = n;
    while (v >= 1024 && i < u.length - 1) { v /= 1024; i++; }
    return (i === 0 ? v.toFixed(0) : v.toFixed(v >= 100 ? 1 : 2)) + ' ' + u[i];
  }
  const pct = (f, d = 1) => (f * 100).toFixed(d) + '%';
  const num = n => Number(n).toLocaleString();
  const esc = s => String(s).replace(/[&<>"]/g, c => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;' }[c]));
  function ms(v) { return v < 1 ? v.toFixed(3) + ' ms' : v < 1000 ? v.toFixed(1) + ' ms' : (v / 1000).toFixed(2) + ' s'; }
  function store(k, v) { try { localStorage.setItem(k, v); } catch (e) {} }

  // --------------------------------------------------------------- tabs --
  function showView(name) {
    $$('.tab').forEach(t => t.classList.toggle('active', t.dataset.view === name));
    $$('.view').forEach(v => v.classList.toggle('active', v.id === 'view-' + name));
    if (name === 'analysis' && state.last) requestAnimationFrame(() => { renderCharts(); TreeView.fit(); });
    if (name === 'experiments') loadBenchmarks();
    if (name === 'learn' && !state.learnStarted && window.HuffLearn) { state.learnStarted = true; HuffLearn.run(); }
    if (location.hash !== '#' + name) history.replaceState(null, '', '#' + name);
  }
  $$('.tab').forEach(t => t.addEventListener('click', () => showView(t.dataset.view)));
  $$('[data-goto]').forEach(b => b.addEventListener('click', () => showView(b.dataset.goto)));
  $('#goto-analysis').addEventListener('click', () => showView('analysis'));

  // -------------------------------------------------------------- theme --
  $('#theme-toggle').addEventListener('click', () => {
    const t = document.documentElement.getAttribute('data-theme') === 'dark' ? 'light' : 'dark';
    document.documentElement.setAttribute('data-theme', t);
    store('huff-theme', t);
    rerenderAll();
  });

  // ------------------------------------------------------------- health --
  async function health() {
    const st = $('#server-status');
    try {
      const r = await fetch('/api/health');
      const j = await r.json();
      st.className = 'status online';
      st.querySelector('span').textContent = 'C++ engine v' + j.version;
      $('#limit-note').textContent = 'Max upload ' + j.maxUploadMB + ' MB';
    } catch (e) {
      st.className = 'status offline';
      st.querySelector('span').textContent = 'Server offline';
    }
  }

  // --------------------------------------------------------------- mode --
  function setMode(m) {
    state.mode = m;
    $$('#mode-switch button').forEach(b => { b.classList.toggle('active', b.dataset.mode === m); b.setAttribute('aria-checked', b.dataset.mode === m); });
    $('#dz-title').textContent = m === 'compress' ? 'Drop a file to compress' : 'Drop a .huf file to decompress';
    $('#dz-sub').innerHTML = m === 'compress'
      ? 'or <b>browse</b> your computer. Any file type works: text, images, binaries.'
      : 'or <b>browse</b> for a file produced by this tool. Its integrity is checked with CRC-32.';
    $('#samples').classList.toggle('hidden', m !== 'compress');
    $('#file-input').value = '';
  }
  $$('#mode-switch button').forEach(b => b.addEventListener('click', () => setMode(b.dataset.mode)));

  // ------------------------------------------------------------- upload --
  const dz = $('#dropzone'), input = $('#file-input');
  ['dragenter', 'dragover'].forEach(ev => dz.addEventListener(ev, e => { e.preventDefault(); dz.classList.add('drag'); }));
  ['dragleave', 'drop'].forEach(ev => dz.addEventListener(ev, e => { e.preventDefault(); dz.classList.remove('drag'); }));
  dz.addEventListener('drop', e => { const f = e.dataTransfer.files[0]; if (f) process(f, f.name); });
  dz.addEventListener('keydown', e => { if (e.key === 'Enter' || e.key === ' ') { e.preventDefault(); input.click(); } });
  input.addEventListener('change', () => { const f = input.files[0]; if (f) process(f, f.name); });

  $$('#samples .chip').forEach(c => c.addEventListener('click', async () => {
    try {
      progress('Loading sample…', null);
      const r = await fetch('samples/' + c.dataset.sample);
      if (!r.ok) throw new Error('sample not found (run the dataset generator)');
      const blob = await r.blob();
      process(blob, c.dataset.sample);
    } catch (e) { fail(e.message); }
  }));

  function progress(label, frac) {
    $('#progress').classList.remove('hidden');
    $('#progress-label').textContent = label;
    const bar = $('#progress-bar');
    if (frac == null) { bar.classList.add('indeterminate'); $('#progress-pct').textContent = ''; }
    else { bar.classList.remove('indeterminate'); $('#progress-fill').style.width = (frac * 100).toFixed(1) + '%'; $('#progress-pct').textContent = Math.round(frac * 100) + '%'; }
  }
  function doneProgress() { $('#progress').classList.add('hidden'); }
  function fail(msg) {
    doneProgress();
    const b = $('#error-box');
    b.innerHTML = `<svg width="18" height="18" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2.2" stroke-linecap="round" style="flex:none;margin-top:1px"><circle cx="12" cy="12" r="9"/><path d="M12 8v5M12 16.5v.5"/></svg><div><b>Could not ${state.mode}.</b> ${esc(msg)}</div>`;
    b.classList.remove('hidden');
  }

  function process(blob, name) {
    $('#error-box').classList.add('hidden');
    const mode = state.mode;
    const xhr = new XMLHttpRequest();
    xhr.open('POST', `/api/${mode}?name=${encodeURIComponent(name)}`);
    xhr.setRequestHeader('Content-Type', 'application/octet-stream');
    xhr.upload.onprogress = e => { if (e.lengthComputable) progress(`Uploading ${bytes(e.total)}…`, e.loaded / e.total); };
    xhr.upload.onload = () => progress(mode === 'compress' ? 'Building Huffman tree & encoding…' : 'Decoding & verifying CRC-32…', null);
    xhr.onerror = () => fail('Network error: is the C++ server running?');
    xhr.onload = () => {
      let j;
      try { j = JSON.parse(xhr.responseText); } catch (e) { return fail('Invalid server response'); }
      if (xhr.status !== 200) return fail(j.error || ('HTTP ' + xhr.status));
      doneProgress();
      j.inputSize = blob.size;
      state.last = j;
      state.lastFile = blob;
      state.lastFilename = name;
      state.lastMode = mode;
      state.lastDownloadName = j.downloadName;
      renderResult(j);
      renderAnalysis(j);
    };
    progress('Uploading…', 0);
    xhr.send(blob);
  }

  // ------------------------------------------------------------- result --
  function renderResult(j) {
    $('#result-empty').classList.add('hidden');
    $('#result-body').classList.remove('hidden');
    const isC = j.mode === 'compress';
    const orig = isC ? j.compression.originalSize : j.outputSize;
    const comp = isC ? j.compression.compressedSize : j.inputSize;
    const saved = orig ? 1 - comp / orig : 0;

    $('#res-name').textContent = j.filename;
    $('#res-from').textContent = bytes(isC ? orig : comp);
    $('#res-to').textContent = bytes(isC ? comp : orig);
    const C = 2 * Math.PI * 52;
    const frac = Math.max(0, Math.min(1, saved));
    $('#ring-fg').style.strokeDashoffset = (C * (1 - frac)).toFixed(2);
    $('#ring-value').textContent = (saved < 0 ? '−' : '') + Math.abs(saved * 100).toFixed(1) + '%';
    $('#ring-caption').textContent = saved < 0 ? 'size increase' : 'space saved';

    const ver = isC ? j.verification : j.decompression;
    const badges = [];
    badges.push(ver.crcOk && (isC ? j.lossless : true)
      ? `<span class="badge good">✔ Lossless · CRC ${ver.computedCrc}</span>`
      : `<span class="badge bad">✘ Verification failed</span>`);
    badges.push(`<span class="badge neutral">${j.analysis.uniqueSymbols} distinct bytes</span>`);
    if (isC && j.compression.lengthLimited) badges.push('<span class="badge neutral">length-limited codes</span>');
    if (!isC) badges.push(`<span class="badge neutral">${ver.decoder} decoder</span>`);
    $('#res-badges').innerHTML = badges.join('');

    const dl = $('#download-btn');
    dl.href = '#';
    $('#download-label').textContent = 'Download ' + (j.downloadName.length > 28 ? j.downloadName.slice(0, 25) + '…' : j.downloadName);

    const a = j.analysis;
    let insight;
    if (a.total === 0) insight = '<b>Empty file.</b> Only the 21-byte header is stored.';
    else if (a.uniqueSymbols === 1) insight = '<b>Only one distinct byte.</b> Entropy is 0 bits, so no payload is needed. The header alone reconstructs the file.';
    else if (a.entropy > 7.9) insight = `<b>Near-random data</b> (entropy ${a.entropy.toFixed(3)} bits/byte). Every byte is about equally likely, so a symbol code cannot do better than 8 bits per byte. This is typical of already-compressed or encrypted files.`;
    else if (saved > 0.4) insight = `<b>Highly compressible.</b> Entropy is only ${a.entropy.toFixed(3)} of 8 bits per byte, and Huffman reaches ${a.avgCodeLen.toFixed(3)} bits (${pct(a.entropy / a.avgCodeLen)} efficiency).`;
    else insight = `Entropy is <b>${a.entropy.toFixed(3)}</b> bits/byte and Huffman averages <b>${a.avgCodeLen.toFixed(3)}</b> bits, within ${(a.avgCodeLen - a.entropy).toFixed(3)} bits of the theoretical limit.`;
    $('#insight').innerHTML = insight;

    // KPIs
    const k = [];
    if (isC) {
      const c = j.compression;
      k.push(['Ratio', c.ratio.toFixed(4), 'compressed / original']);
      k.push(['Time', ms(c.millis), c.throughputMBs.toFixed(1) + ' MB/s']);
      k.push(['Entropy', c.entropy.toFixed(3), 'bits / symbol']);
      k.push(['Avg. code', c.avgCodeLen.toFixed(3), 'bits / symbol']);
      k.push(['Efficiency', pct(c.efficiency, 2), 'H / L']);
      k.push(['Header', bytes(c.headerSize), `vs ${bytes(c.naiveHeaderSize)} raw table`]);
      k.push(['Payload', bytes(c.payloadSize), num(c.payloadBits) + ' bits']);
      k.push(['Longest code', c.maxCodeLen + ' bits', 'shortest ' + Math.min(...a.codes.map(x => x.len)) + ' bits']);
      k.push(['Verify decode', ms(j.verification.millis), j.verification.throughputMBs.toFixed(1) + ' MB/s']);
      k.push(['Distinct bytes', c.uniqueSymbols, 'of 256']);
      k.push(['Padding', c.paddingBits + ' bits', 'in last byte']);
      k.push(['CRC-32', c.crc32, 'of original data']);
    } else {
      const d = j.decompression;
      k.push(['Restored', bytes(d.originalSize), num(d.originalSize) + ' B']);
      k.push(['Time', ms(d.millis), d.throughputMBs.toFixed(1) + ' MB/s']);
      k.push(['Decoder', d.decoder, 'canonical']);
      k.push(['Entropy', a.entropy.toFixed(3), 'bits / symbol']);
      k.push(['Header', bytes(j.headerSize), 'canonical lengths']);
      k.push(['CRC-32', d.computedCrc, d.crcOk ? 'matches header ✔' : 'MISMATCH']);
    }
    $('#kpis').innerHTML = k.map(x => `<div class="kpi"><div class="k-label">${x[0]}</div><div class="k-value" title="${esc(x[1])}">${esc(x[1])}</div><div class="k-sub">${esc(x[2])}</div></div>`).join('');
    $('#kpis').classList.remove('hidden');

    // size bars
    const bound = a.entropy * a.total / 8;
    const rows = [['Original', orig, '--s5']];
    rows.push(['Huffman (.huf)', comp, '--s1']);
    if (isC && j.rleSize) rows.push(['RLE baseline', j.rleSize, '--s3']);
    rows.push(['Entropy bound', Math.ceil(bound), '--s2']);
    const max = Math.max(...rows.map(r => r[1]), 1);
    $('#size-bars').innerHTML = rows.map(r => `<div class="hbar"><div class="hb-label">${r[0]}</div><div class="hb-track"><div class="hb-fill" data-w="${(100 * r[1] / max).toFixed(2)}" style="background:var(${r[2]})"></div></div><div class="hb-val">${bytes(r[1])}</div></div>`).join('');
    $('#compare-card').classList.remove('hidden');
    requestAnimationFrame(() => $$('#size-bars .hb-fill').forEach(f => { f.style.width = f.dataset.w + '%'; }));
    $('#tab-analysis').classList.add('has-data');
  }

  $('#download-btn').addEventListener('click', async e => {
    e.preventDefault();
    if (!state.lastFile) return;
    progress('Preparing download…', null);
    try {
      const name = encodeURIComponent(state.lastFilename);
      const response = await fetch(`/api/${state.lastMode}/download?name=${name}`, {
        method: 'POST',
        headers: { 'Content-Type': 'application/octet-stream' },
        body: state.lastFile
      });
      let result = response;
      if (result.status === 404 && state.last.id) {
        result = await fetch('/api/download/' + encodeURIComponent(state.last.id));
      }
      if (!result.ok) {
        const error = await result.json().catch(() => ({}));
        throw new Error(error.error || ('HTTP ' + result.status));
      }
      const file = await result.blob();
      const url = URL.createObjectURL(file);
      const link = document.createElement('a');
      link.href = url;
      link.download = state.lastDownloadName;
      document.body.appendChild(link);
      link.click();
      link.remove();
      setTimeout(() => URL.revokeObjectURL(url), 1000);
    } catch (error) {
      fail(error.message || 'download failed');
    } finally {
      doneProgress();
    }
  });

  // ----------------------------------------------------------- analysis --
  function renderAnalysis(j) {
    const a = j.analysis;
    $('#analysis-empty').classList.add('hidden');
    $('#analysis-body').classList.remove('hidden');
    $('#analysis-sub').innerHTML = `<b>${esc(j.filename)}</b>: ${bytes(a.total)}, ${a.uniqueSymbols} distinct byte values, longest code ${a.maxCodeLen} bits.`;
    a.codes.forEach(c => { c.p = a.total ? c.f / a.total : 0; c.info = c.p ? -Math.log2(c.p) : 0; c.bits = c.f * c.len; });
    renderGauge(a);
    renderTable();
    TreeView.render($('#tree-shell'), a.tree);
    if ($('#view-analysis').classList.contains('active')) renderCharts();
  }

  function renderCharts() {
    const j = state.last; if (!j) return;
    const a = j.analysis;
    // histogram
    let codes = a.codes.slice();
    if (state.histOrder === 'freq') codes.sort((x, y) => y.f - x.f); else codes.sort((x, y) => x.s - y.s);
    const shown = codes.slice(0, 64);
    $('#hist-sub').textContent = codes.length > 64 ? `Top 64 of ${codes.length} byte values` : `All ${codes.length} byte values that occur`;
    if (!shown.length) { $('#hist-chart').innerHTML = '<p class="muted">Empty file</p>'; }
    else Charts.bar($('#hist-chart'), {
      categories: shown.map(c => c.l), height: 290, groupPad: 0.18, rotateLabels: shown.length > 24, labelEvery: shown.length > 40 ? 2 : 1,
      margin: { bottom: 52 }, yTitle: 'Occurrences', yFormat: v => v >= 1e6 ? (v / 1e6).toFixed(1) + 'M' : v >= 1e3 ? (v / 1e3).toFixed(0) + 'k' : v,
      series: [{ name: 'Frequency', color: '--s1', values: shown.map(c => c.f) }],
      tooltip: (cat, s, v, i) => { const c = shown[i]; return `<b>${esc(c.l)}</b> · byte ${c.s}<div class="tt-row"><span>Frequency</span><span>${num(c.f)}</span></div><div class="tt-row"><span>Probability</span><span>${pct(c.p, 3)}</span></div><div class="tt-row"><span>Code</span><span>${c.code}</span></div>`; }
    });
    // code length distribution
    const byLen = {};
    a.codes.forEach(c => { byLen[c.len] = (byLen[c.len] || 0) + 1; });
    const lens = Object.keys(byLen).map(Number).sort((x, y) => x - y);
    if (lens.length) Charts.bar($('#len-chart'), {
      categories: lens.map(l => l + 'b'), height: 250, yTitle: 'Symbols', xTitle: 'Code length (bits)',
      series: [{ name: 'Symbols', color: '--s6', values: lens.map(l => byLen[l]) }],
      tooltip: (c, s, v) => `<b>${c.replace('b', '')}-bit codes</b><div class="tt-row"><span>Symbols</span><span>${v}</span></div>`
    });
    // contribution
    const contrib = a.codes.slice().sort((x, y) => y.bits - x.bits).slice(0, 30);
    const totalBits = a.codes.reduce((s, c) => s + c.bits, 0) || 1;
    if (contrib.length) Charts.bar($('#contrib-chart'), {
      categories: contrib.map(c => c.l), height: 250, yTitle: 'Share of payload', yFormat: v => (v * 100).toFixed(0) + '%',
      series: [{ name: 'Share', color: '--s4', values: contrib.map(c => c.bits / totalBits) }],
      tooltip: (cat, s, v, i) => { const c = contrib[i]; return `<b>${esc(c.l)}</b><div class="tt-row"><span>${num(c.f)} × ${c.len} bits</span><span>${num(c.bits)} bits</span></div><div class="tt-row"><span>Share of payload</span><span>${pct(v, 2)}</span></div>`; }
    });
  }

  function renderGauge(a) {
    const max = 8;
    const eff = a.avgCodeLen ? a.entropy / a.avgCodeLen : 1;
    $('#entropy-gauge').innerHTML = `
      <div class="big-stat"><b>${pct(eff, 2)}</b><span>coding efficiency (H / L)</span></div>
      <div class="gauge-row"><div class="gr-head"><span>Shannon entropy H</span><b>${a.entropy.toFixed(4)}</b></div><div class="gauge-track"><div class="gauge-fill" style="width:0;background:var(--s2)" data-w="${100 * a.entropy / max}"></div></div></div>
      <div class="gauge-row"><div class="gr-head"><span>Huffman average length L</span><b>${a.avgCodeLen.toFixed(4)}</b></div><div class="gauge-track"><div class="gauge-fill" style="width:0;background:var(--s1)" data-w="${100 * a.avgCodeLen / max}"></div></div></div>
      <div class="gauge-row"><div class="gr-head"><span>Uncompressed (fixed 8-bit)</span><b>8.0000</b></div><div class="gauge-track"><div class="gauge-fill" style="width:0;background:var(--s5)" data-w="100"></div></div></div>
      <p class="note">Redundancy L − H = <b>${(a.avgCodeLen - a.entropy).toFixed(4)}</b> bits/symbol. Huffman is optimal among codes that assign a whole number of bits to each symbol; only arithmetic coding can close the remaining gap.</p>`;
    requestAnimationFrame(() => $$('#entropy-gauge .gauge-fill').forEach(f => { f.style.width = f.dataset.w + '%'; }));
  }

  // ------------------------------------------------------------- table --
  function renderTable() {
    const a = state.last.analysis;
    const q = $('#code-search').value.trim().toLowerCase();
    const { key, asc } = state.sort;
    let rows = a.codes.filter(c => !q || c.l.toLowerCase().includes(q) || String(c.s) === q || c.code.startsWith(q));
    rows.sort((x, y) => { const vx = x[key], vy = y[key]; const r = typeof vx === 'string' ? vx.localeCompare(vy) : vx - vy; return asc ? r : -r; });
    const maxF = Math.max(...a.codes.map(c => c.f), 1);
    $('#code-table tbody').innerHTML = rows.map(c => `<tr>
      <td class="num">${c.s}</td><td><span class="sym">${esc(c.l)}</span></td>
      <td class="num"><span class="minibar" style="width:${Math.max(2, 60 * c.f / maxF)}px"></span>${num(c.f)}</td>
      <td class="num">${pct(c.p, 3)}</td><td class="num">${c.info.toFixed(3)}</td><td class="num">${c.len}</td>
      <td><span class="bits">${c.code}</span></td><td class="num">${num(c.bits)}</td></tr>`).join('');
    $('#table-sub').textContent = `${rows.length} of ${a.codes.length} symbols · canonical codes (sorted by length, then byte value)`;
    $$('#code-table th').forEach(th => { th.classList.toggle('sorted', th.dataset.key === key); th.classList.toggle('asc', th.dataset.key === key && asc); });
  }
  $$('#code-table th').forEach(th => th.addEventListener('click', () => {
    const k = th.dataset.key;
    state.sort = { key: k, asc: state.sort.key === k ? !state.sort.asc : (k === 'l' || k === 'code' || k === 's') };
    if (state.last) renderTable();
  }));
  $('#code-search').addEventListener('input', () => state.last && renderTable());
  $('#export-codes').addEventListener('click', () => {
    if (!state.last) return;
    const lines = ['byte,symbol,frequency,probability,code_length,code'];
    state.last.analysis.codes.forEach(c => lines.push([c.s, '"' + c.l.replace(/"/g, '""') + '"', c.f, c.p.toFixed(8), c.len, "'" + c.code].join(',')));
    const url = URL.createObjectURL(new Blob([lines.join('\n')], { type: 'text/csv' }));
    const a = document.createElement('a'); a.href = url; a.download = state.last.filename + '.codes.csv'; a.click();
    setTimeout(() => URL.revokeObjectURL(url), 2000);
  });
  $$('#hist-order button').forEach(b => b.addEventListener('click', () => {
    state.histOrder = b.dataset.order;
    $$('#hist-order button').forEach(x => x.classList.toggle('active', x === b));
    renderCharts();
  }));
  TreeView.init($('#tree-shell'));
  $('#tree-search').addEventListener('input', e => TreeView.search(e.target.value));

  // -------------------------------------------------------- experiments --
  const ALGOS = [
    { key: 'huffman', name: 'Huffman (this)', color: '--s1' },
    { key: 'gzip', name: 'gzip -6 (DEFLATE)', color: '--s2' },
    { key: 'bzip2', name: 'bzip2 -9', color: '--s3' },
    { key: 'xz', name: 'xz / LZMA (7z)', color: '--s4' },
    { key: 'rle', name: 'RLE', color: '--s5' },
  ];

  async function loadBenchmarks() {
    if (state.bench) { renderExperiments(); return; }
    try {
      const r = await fetch('/api/benchmarks');
      if (!r.ok) throw new Error();
      state.bench = await r.json();
      const sizes = [...new Set(state.bench.results.filter(x => x.size > 0).map(x => x.size))].sort((a, b) => a - b);
      const sel = $('#exp-size');
      sel.innerHTML = sizes.map(s => `<option value="${s}">${bytes(s)}</option>`).join('');
      sel.value = sizes.includes(1048576) ? 1048576 : sizes[sizes.length - 1];
      sel.addEventListener('change', renderExperiments);
      renderExperiments();
    } catch (e) {
      $('#exp-empty').classList.remove('hidden');
      $('#exp-body').classList.add('hidden');
    }
  }

  function renderExperiments() {
    const B = state.bench; if (!B) return;
    $('#exp-empty').classList.add('hidden');
    $('#exp-body').classList.remove('hidden');
    const size = +$('#exp-size').value;
    const R = B.results;
    const atSize = R.filter(r => r.size === size && r.kind !== 'edge');
    $('#exp-sub').innerHTML = `${R.length} test files · ${B.categories.length} categories · ${B.runs} timed runs each · ${esc(B.machine.cpu || '')} · generated ${esc(B.generated)}`;

    // findings
    const text = R.find(r => r.category === 'English text' && r.size === size);
    const rnd = R.find(r => r.category === 'Random bytes' && r.size === size);
    const avgEff = R.filter(r => r.huffman.avgCodeLen > 0).reduce((s, r, _, arr) => s + r.huffman.efficiency / arr.length, 0);
    const big = R.filter(r => r.category === 'English text').sort((a, b) => b.size - a.size)[0];
    const f = [];
    if (text) f.push([pct(text.huffman.savings), `space saved on English text (${bytes(size)}); gzip saves ${pct(text.gzip.savings)}`]);
    if (rnd) f.push([pct(rnd.huffman.savings, 2), 'saved on random bytes: incompressible, as entropy theory predicts']);
    f.push([pct(avgEff, 2), 'average coding efficiency (H / L) across all files: very close to optimal']);
    if (big) f.push([big.huffman.decompressTableMBs.toFixed(0) + ' MB/s', `table-driven decoding of ${bytes(big.size)} text (${(big.huffman.decompressTableMBs / big.huffman.decompressTreeMBs).toFixed(1)}× the tree walk)`]);
    if (big) f.push([big.huffman.compressMBs.toFixed(0) + ' MB/s', `compression throughput on ${bytes(big.size)} text`]);
    if (B.memory && B.memory.length) { const m = B.memory[B.memory.length - 1]; f.push([m.compressPeakMB.toFixed(1) + ' MB', `peak memory compressing a ${bytes(m.size)} file (streaming)`]); }
    $('#findings').innerHTML = f.slice(0, 6).map(x => `<div class="finding"><b>${x[0]}</b><span>${x[1]}</span></div>`).join('');

    // category chart
    const cats = atSize.map(r => r.category);
    $('#cat-sub').textContent = `Space saved (higher is better) at ${bytes(size)}. Negative means the output grew.`;
    Charts.bar($('#cat-chart'), {
      categories: cats, height: 330, rotateLabels: true, margin: { bottom: 80 },
      yTitle: 'Space saved', yFormat: v => (v * 100).toFixed(0) + '%',
      series: ALGOS.map(a => ({ name: a.name, color: a.color, values: atSize.map(r => r[a.key] ? Math.max(-0.2, r[a.key].savings) : null) })),
      tooltip: (c, s, v, i) => { const r = atSize[i]; const al = ALGOS.find(a => a.name === s.name); const d = r[al.key]; return `<b>${esc(c)}</b> · ${s.name}<div class="tt-row"><span>Saved</span><span>${pct(d.savings, 2)}</span></div><div class="tt-row"><span>Output</span><span>${bytes(d.size)}</span></div>`; }
    });

    // entropy vs avg code length
    const pts = R.filter(r => r.huffman.avgCodeLen > 0);
    Charts.scatter($('#entropy-chart'), {
      height: 300, xMin: 0, xMax: 8, yMin: 0, yMax: 9, xTitle: 'Shannon entropy H (bits/symbol)', yTitle: 'Huffman L (bits/symbol)',
      refLines: [{ points: [{ x: 0, y: 0 }, { x: 8, y: 8 }], label: 'L = H', color: '--s2' }, { points: [{ x: 0, y: 1 }, { x: 8, y: 9 }], label: 'L = H + 1', color: '--s4' }],
      series: [{ name: 'Test files', color: '--s1', points: pts.map(r => ({ x: r.huffman.entropy, y: r.huffman.avgCodeLen, r })) }],
      legend: false,
      tooltip: (s, p) => `<b>${esc(p.r.category)}</b> · ${bytes(p.r.size)}<div class="tt-row"><span>H</span><span>${p.x.toFixed(4)}</span></div><div class="tt-row"><span>L</span><span>${p.y.toFixed(4)}</span></div><div class="tt-row"><span>Efficiency</span><span>${pct(p.r.huffman.efficiency, 2)}</span></div>`
    });

    // throughput vs size (English text)
    const series = (cat) => R.filter(r => r.category === cat && r.size > 0).sort((a, b) => a.size - b.size);
    const T = series('English text');
    // log-axis ticks are powers of ten, so label them in decimal units
    const tf = v => v >= 1e9 ? v / 1e9 + ' GB' : v >= 1e6 ? v / 1e6 + ' MB' : v >= 1e3 ? v / 1e3 + ' KB' : v + ' B';
    Charts.line($('#tput-chart'), {
      height: 300, xLog: true, xTitle: 'File size', yTitle: 'MB/s', xFormat: tf,
      series: [
        { name: 'Compress', color: '--s1', points: T.map(r => ({ x: r.size, y: r.huffman.compressMBs })) },
        { name: 'Decompress (table)', color: '--s2', points: T.map(r => ({ x: r.size, y: r.huffman.decompressTableMBs })) },
        { name: 'Decompress (tree)', color: '--s3', points: T.map(r => ({ x: r.size, y: r.huffman.decompressTreeMBs })) },
      ],
      tooltip: (s, p) => `<b>${s.name}</b><div class="tt-row"><span>${bytes(p.x)}</span><span>${p.y.toFixed(1)} MB/s</span></div>`
    });

    // overhead
    const ov = ['English text', 'Server logs', 'DNA sequence'].map((c, i) => ({ name: c, color: ['--s1', '--s2', '--s3'][i], points: series(c).map(r => ({ x: r.size, y: r.huffman.ratio, r })) })).filter(s => s.points.length);
    Charts.line($('#overhead-chart'), {
      height: 300, xLog: true, xTitle: 'File size', yTitle: 'Compression ratio', xFormat: tf, yMin: 0,
      refLines: [{ points: [{ x: ov[0].points[0].x, y: 1 }, { x: ov[0].points[ov[0].points.length - 1].x, y: 1 }], label: 'no compression', color: '--bad' }],
      series: ov,
      tooltip: (s, p) => `<b>${s.name}</b> · ${bytes(p.x)}<div class="tt-row"><span>Ratio</span><span>${p.y.toFixed(4)}</span></div><div class="tt-row"><span>Header</span><span>${p.r.huffman.headerSize} B (${pct(p.r.huffman.headerSize / p.r.huffman.compressedSize)})</span></div>`
    });

    // decoder comparison at selected size
    Charts.bar($('#decoder-chart'), {
      categories: atSize.map(r => r.category), height: 300, rotateLabels: true, margin: { bottom: 80 }, yTitle: 'MB/s',
      series: [
        { name: 'Table decoder', color: '--s2', values: atSize.map(r => r.huffman.decompressTableMBs) },
        { name: 'Tree walk', color: '--s3', values: atSize.map(r => r.huffman.decompressTreeMBs) },
      ],
      tooltip: (c, s, v) => `<b>${esc(c)}</b><div class="tt-row"><span>${s.name}</span><span>${v.toFixed(1)} MB/s</span></div>`
    });

    // memory
    if (B.memory && B.memory.length) Charts.line($('#mem-chart'), {
      height: 300, xLog: true, xTitle: 'File size', yTitle: 'Peak working set (MB)', xFormat: tf, yMin: 0,
      series: [
        { name: 'Compress', color: '--s1', points: B.memory.map(m => ({ x: m.size, y: m.compressPeakMB })) },
        { name: 'Decompress', color: '--s4', points: B.memory.map(m => ({ x: m.size, y: m.decompressPeakMB })) },
      ],
      tooltip: (s, p) => `<b>${s.name}</b> · ${bytes(p.x)}<div class="tt-row"><span>Peak memory</span><span>${p.y.toFixed(2)} MB</span></div>`
    });

    // trade-off
    const tr = R.find(r => r.category === 'English text' && r.size === size) || T[T.length - 1];
    if (tr) Charts.scatter($('#tradeoff-chart'), {
      height: 300, xLog: true, yMin: 0, xTitle: 'Compression speed (MB/s, log)', yTitle: 'Space saved', yFormat: v => (v * 100).toFixed(0) + '%', xFormat: v => v >= 1 ? v.toFixed(0) : v.toFixed(1),
      series: ALGOS.filter(a => tr[a.key] && tr[a.key].compressMBs).map(a => ({ name: a.name, color: a.color, points: [{ x: tr[a.key].compressMBs, y: tr[a.key].savings }] })),
      tooltip: (s, p) => `<b>${s.name}</b><div class="tt-row"><span>Speed</span><span>${p.x.toFixed(1)} MB/s</span></div><div class="tt-row"><span>Saved</span><span>${pct(p.y, 2)}</span></div>`
    });

    renderResultsTable();
  }

  function renderResultsTable() {
    const B = state.bench;
    const q = $('#res-search').value.trim().toLowerCase();
    const head = ['Category', 'Size', 'Entropy', 'Avg L', 'Eff.', 'Huffman', 'gzip', 'bzip2', 'xz', 'RLE', 'Comp MB/s', 'Dec MB/s', 'Lossless'];
    $('#results-table thead').innerHTML = '<tr>' + head.map((h, i) => `<th class="${i > 1 ? 'num' : ''}">${h}</th>`).join('') + '</tr>';
    const sv = d => d ? `<span class="${d.savings >= 0 ? 'pos' : 'neg'}">${pct(d.savings)}</span>` : '–';
    $('#results-table tbody').innerHTML = B.results
      .filter(r => !q || r.category.toLowerCase().includes(q) || bytes(r.size).toLowerCase().includes(q))
      .map(r => `<tr><td>${esc(r.category)}</td><td>${bytes(r.size)}</td>
        <td class="num">${r.huffman.entropy.toFixed(3)}</td><td class="num">${r.huffman.avgCodeLen.toFixed(3)}</td>
        <td class="num">${r.huffman.avgCodeLen ? pct(r.huffman.efficiency) : '–'}</td>
        <td class="num"><b>${sv(r.huffman)}</b></td><td class="num">${sv(r.gzip)}</td><td class="num">${sv(r.bzip2)}</td><td class="num">${sv(r.xz)}</td><td class="num">${sv(r.rle)}</td>
        <td class="num">${r.size >= 1024 ? r.huffman.compressMBs.toFixed(1) : '–'}</td><td class="num">${r.size >= 1024 ? r.huffman.decompressTableMBs.toFixed(1) : '–'}</td>
        <td class="num">${r.huffman.lossless ? '<span class="pos">✔</span>' : '<span class="neg">✘</span>'}</td></tr>`).join('');
  }
  $('#res-search').addEventListener('input', () => state.bench && renderResultsTable());

  // ------------------------------------------------------------ resize --
  function rerenderAll() {
    if (state.last && $('#view-analysis').classList.contains('active')) renderCharts();
    if (state.bench && $('#view-experiments').classList.contains('active')) renderExperiments();
  }
  let rt;
  window.addEventListener('resize', () => { clearTimeout(rt); rt = setTimeout(rerenderAll, 150); });

  // --------------------------------------------------------------- boot --
  health();
  const initial = (location.hash || '#compress').slice(1);
  if (['compress', 'learn', 'analysis', 'experiments', 'about'].includes(initial)) showView(initial);
})();
