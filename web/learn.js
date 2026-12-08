/* ==========================================================================
   learn.js — "Step by step" tab: walks through the algorithm on short text.
   All data comes from the C++ engine (POST /api/explain); this file only
   draws it: frequency table, every heap merge (forest of trees), the final
   tree, original vs. canonical codes, the bit stream, the .huf bytes.
   ========================================================================== */
(function () {
  'use strict';
  const $ = (s, r = document) => r.querySelector(s);
  const $$ = (s, r = document) => Array.from(r.querySelectorAll(s));
  const NS = 'http://www.w3.org/2000/svg';
  const esc = s => String(s).replace(/[&<>"]/g, c => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;' }[c]));
  const svgEl = (t, a, p) => { const e = document.createElementNS(NS, t); for (const k in a) e.setAttribute(k, a[k]); if (p) p.appendChild(e); return e; };

  const STEPS = ['Count', 'Build tree', 'Codes', 'Encode', 'File', 'Decode'];
  const S = { data: null, step: 0, merge: 0, timer: null, nodes: null, order: null };

  // ------------------------------------------------------------ fetch --
  async function run() {
    const text = $('#learn-input').value;
    stopPlay();
    $('#learn-error').classList.add('hidden');
    if (!text) return showError('Type some text first.');
    try {
      const r = await fetch('/api/explain', { method: 'POST', body: new Blob([text]) });
      const j = await r.json();
      if (!r.ok) throw new Error(j.error || 'HTTP ' + r.status);
      S.data = j;
      prepare(j);
      S.merge = 0;
      $('#learn-body').classList.remove('hidden');
      go(0);
    } catch (e) {
      showError(e.message === 'Failed to fetch' ? 'Cannot reach the C++ server. Is it running?' : e.message);
    }
  }
  function showError(m) { const b = $('#learn-error'); b.textContent = m; b.classList.remove('hidden'); }

  // Build the node table: leaves (id = byte value) + merged nodes (id >= 256).
  function prepare(d) {
    const nodes = {}, order = {};
    d.symbols.forEach((s, i) => { nodes[s.s] = { id: s.s, label: s.l, w: s.f, leaf: true }; order[s.s] = i; });
    d.merges.forEach((m, k) => {
      nodes[m.parent] = { id: m.parent, label: m.parentLabel, w: m.parentWeight, left: m.left, right: m.right };
      order[m.parent] = d.symbols.length + k;   // same tie-break as the C++ heap
    });
    S.nodes = nodes; S.order = order;
  }

  // Roots of the forest after `t` merges, in priority-queue order.
  function forestAt(t) {
    const d = S.data, merged = new Set();
    let roots = d.symbols.map(s => s.s);
    for (let k = 0; k < t; k++) {
      const m = d.merges[k];
      merged.add(m.left); merged.add(m.right);
      roots.push(m.parent);
    }
    roots = roots.filter(id => !merged.has(id));
    return roots.sort((a, b) => S.nodes[a].w - S.nodes[b].w || S.order[a] - S.order[b]);
  }

  // ---------------------------------------------------------- drawing --
  function drawForest(container, roots, opts = {}) {
    container.innerHTML = '';
    const LEAF = 46, LEVEL = 62, GAP = 26, R = 17;
    const placed = [];
    let x = 0, maxDepth = 0;
    function layout(id, depth, code) {
      const n = S.nodes[id];
      maxDepth = Math.max(maxDepth, depth);
      const p = { id, n, depth, code, children: [] };
      if (n.leaf) { p.x = x; x += LEAF; }
      else {
        p.children.push(layout(n.left, depth + 1, code + '0'));
        p.children.push(layout(n.right, depth + 1, code + '1'));
        p.x = (p.children[0].x + p.children[1].x) / 2;
      }
      p.y = depth * LEVEL;
      placed.push(p);
      return p;
    }
    const trees = roots.map(r => { const t = layout(r, 0, ''); x += GAP; return t; });
    const W = Math.max(x - GAP, LEAF), H = maxDepth * LEVEL;
    const pad = 30;
    const svg = svgEl('svg', { viewBox: `${-pad} ${-pad} ${W + 2 * pad} ${H + 2 * pad + 18}`, class: 'forest-svg' }, container);
    svg.style.maxHeight = Math.min(520, (H + 2 * pad + 18) * 1.2) + 'px';
    const gE = svgEl('g', {}, svg), gN = svgEl('g', {}, svg);
    const hl = new Set(opts.highlight || []);
    const fresh = opts.fresh;
    placed.forEach(p => p.children.forEach((c, i) => {
      svgEl('line', { x1: p.x, y1: p.y, x2: c.x, y2: c.y, class: 'f-edge' + (p.id === fresh ? ' fresh' : '') }, gE);
      if (opts.bits) {
        const t = svgEl('text', { x: (p.x + c.x) / 2 + (i ? 7 : -7), y: (p.y + c.y) / 2 - 2, class: 'f-bit', 'text-anchor': i ? 'start' : 'end' }, gE);
        t.textContent = i;
      }
    }));
    placed.forEach(p => {
      const cls = (p.n.leaf ? 'f-leaf' : 'f-int') + (hl.has(p.id) ? ' pick' : '') + (p.id === fresh ? ' fresh' : '');
      const g = svgEl('g', { class: 'f-node ' + cls }, gN);
      svgEl('circle', { cx: p.x, cy: p.y, r: R }, g);
      const t = svgEl('text', { x: p.x, y: p.y, class: 'f-label' }, g);
      t.textContent = p.n.leaf ? (p.n.label.length > 3 ? p.n.label.slice(-2) : p.n.label) : p.n.w;
      if (p.n.leaf) {
        const wt = svgEl('text', { x: p.x, y: p.y + R + 13, class: 'f-weight' }, g);
        wt.textContent = opts.bits ? (p.code || '0') : p.n.w;
      }
      const title = svgEl('title', {}, g);
      title.textContent = p.n.leaf ? `'${p.n.label}' weight ${p.n.w}${opts.bits ? ', code ' + (p.code || '0') : ''}` : `${p.n.label}: weight ${p.n.w}`;
    });
  }

  // ------------------------------------------------------------ steps --
  function go(step) {
    S.step = Math.max(0, Math.min(STEPS.length - 1, step));
    $$('#learn-steps button').forEach((b, i) => { b.classList.toggle('active', i === S.step); b.classList.toggle('done', i < S.step); });
    $('#learn-prev').disabled = S.step === 0;
    $('#learn-next').textContent = S.step === STEPS.length - 1 ? 'Start over' : 'Next step →';
    stopPlay();
    [renderCount, renderBuild, renderCodes, renderEncode, renderFile, renderDecode][S.step]();
  }

  function card(title, sub, html) {
    $('#learn-stage').innerHTML = `<div class="learn-head"><div class="learn-num">${S.step + 1}</div><div><h3>${title}</h3><p>${sub}</p></div></div>${html}`;
  }

  function renderCount() {
    const d = S.data, max = Math.max(...d.symbols.map(s => s.f));
    const sorted = d.symbols.slice().sort((a, b) => b.f - a.f || a.s - b.s);
    card('Count how often each symbol occurs',
      `One pass over the ${d.length} input bytes fills the table <code>freq[256]</code>. These counts are the weights of the tree leaves.`,
      `<div class="freq-list">${sorted.map(s => `
        <div class="freq-row"><span class="sym big">${esc(s.l)}</span>
          <div class="freq-bar"><div style="width:${(100 * s.f / max).toFixed(1)}%"></div></div>
          <b>${s.f}</b><span class="muted">${(100 * s.f / d.length).toFixed(1)}%</span></div>`).join('')}</div>
       <div class="learn-note">${d.symbols.length} distinct symbols. Shannon entropy <b>H = ${d.entropy.toFixed(4)}</b> bits per symbol: no symbol code can average fewer bits than this.</div>`);
  }

  function renderBuild() {
    const d = S.data, K = d.merges.length;
    if (!K) {
      card('Build the tree', 'There is only one distinct symbol, so no merges are needed.',
        `<div class="forest" id="forest"></div><div class="learn-note">Entropy is 0: the decoder just repeats this symbol, so the payload is empty.</div>`);
      drawForest($('#forest'), forestAt(0));
      return;
    }
    const t = S.merge;
    const roots = forestAt(t);
    const next = t < K ? d.merges[t] : null;
    const prev = t > 0 ? d.merges[t - 1] : null;
    card('Build the tree with a min-heap',
      'Take the <b>two lightest</b> nodes out of the priority queue, join them under a new parent whose weight is their sum, and put the parent back. Repeat until one tree is left.',
      `<div class="merge-bar">
         <div class="merge-ctrl">
           <button class="btn btn-ghost sm" id="m-first" title="First">⏮</button>
           <button class="btn btn-ghost sm" id="m-prev">◀ Back</button>
           <button class="btn btn-primary sm" id="m-play">${S.timer ? '❚❚ Pause' : '▶ Play'}</button>
           <button class="btn btn-ghost sm" id="m-next">Merge ▶</button>
           <button class="btn btn-ghost sm" id="m-last" title="Last">⏭</button>
         </div>
         <div class="merge-count">Merge <b>${t}</b> of ${K}</div>
       </div>
       <div class="queue"><span class="muted">Priority queue (lightest first):</span>
         ${roots.map(id => `<span class="qchip ${next && (id === next.left || id === next.right) ? 'pick' : ''} ${prev && id === prev.parent ? 'fresh' : ''}">${esc(S.nodes[id].label)}<i>${S.nodes[id].w}</i></span>`).join('')}
       </div>
       <div class="merge-msg">${next
        ? `Next: merge <b>${esc(next.leftLabel)}</b> (${next.leftWeight}) + <b>${esc(next.rightLabel)}</b> (${next.rightWeight}) → <b class="new">${esc(next.parentLabel)}</b> (${next.parentWeight})`
        : `✔ Done: one tree with weight ${d.length} = total number of symbols. ${K} merges for ${d.symbols.length} symbols (always k − 1).`}</div>
       <div class="forest" id="forest"></div>`);
    drawForest($('#forest'), roots, { highlight: next ? [next.left, next.right] : [], fresh: prev ? prev.parent : null });
    const set = v => { S.merge = Math.max(0, Math.min(K, v)); renderBuild(); };
    $('#m-first').onclick = () => { stopPlay(); set(0); };
    $('#m-prev').onclick = () => { stopPlay(); set(S.merge - 1); };
    $('#m-next').onclick = () => { stopPlay(); set(S.merge + 1); };
    $('#m-last').onclick = () => { stopPlay(); set(K); };
    $('#m-play').onclick = () => {
      if (S.timer) { stopPlay(); renderBuild(); return; }
      if (S.merge >= K) S.merge = 0;
      S.timer = setInterval(() => { if (S.merge >= K) { stopPlay(); renderBuild(); } else set(S.merge + 1); }, 1100);
      renderBuild();
    };
  }

  function renderCodes() {
    const d = S.data;
    const rows = d.symbols.slice().sort((a, b) => b.f - a.f || a.s - b.s);
    card('Read off the codes',
      'Walk from the root to each leaf: left = <b>0</b>, right = <b>1</b>. Then make them <b>canonical</b>: keep each code\'s length but renumber in (length, symbol) order. The file then only needs the lengths.',
      `<div class="forest" id="forest"></div>
       <div class="table-wrap" style="max-height:none;margin-top:14px"><table><thead><tr><th>Symbol</th><th class="num">Freq</th><th>Code from tree</th><th>Canonical code (stored)</th><th class="num">Bits</th><th class="num">Freq × bits</th></tr></thead><tbody>
       ${rows.map(s => `<tr><td><span class="sym">${esc(s.l)}</span></td><td class="num">${s.f}</td><td><span class="bits muted-bits">${s.treeCode}</span></td><td><span class="bits">${s.code || '–'}</span></td><td class="num">${s.len}</td><td class="num">${s.f * (d.symbols.length > 1 ? s.len : 0)}</td></tr>`).join('')}
       </tbody></table></div>
       <div class="learn-note">Frequent symbols get short codes. Average length <b>L = ${d.avgCodeLen.toFixed(4)}</b> bits vs. entropy H = ${d.entropy.toFixed(4)}, so <b>H ≤ L &lt; H + 1</b> holds (Shannon's theorem).</div>`);
    drawForest($('#forest'), [S.data.root], { bits: true });
  }

  function renderEncode() {
    const d = S.data, n = d.length, bits = d.stats.payloadBits;
    const shown = d.encoded;
    card('Encode: replace every symbol by its code',
      'The codes are written one after another and packed into bytes, most significant bit first. No separators are needed, because no code is a prefix of another.',
      `<div class="enc">${shown.map((e, i) => `<div class="enc-cell c${i % 6}"><span>${esc(e.l)}</span><b>${e.code || '∅'}</b></div>`).join('')}${n > shown.length ? `<div class="enc-cell more">+${n - shown.length} more</div>` : ''}</div>
       <div class="compare">
         <div><span class="muted">Original</span><b>${n * 8} bits</b><small>${n} symbols × 8 bits</small></div>
         <div class="arrow">→</div>
         <div><span class="muted">Huffman payload</span><b class="good">${bits} bits</b><small>${(100 * (1 - bits / (n * 8))).toFixed(1)}% smaller</small></div>
       </div>`);
  }

  function renderFile() {
    const d = S.data, k = d.symbols.length, hdr = d.stats.headerSize;
    const fields = [[0, 4, 'magic "HUF1"', 'f1'], [4, 5, 'version', 'f2'], [5, 6, 'flags', 'f3'], [6, 14, 'original size', 'f4'],
      [14, 18, 'CRC-32', 'f5'], [18, 19, 'padding bits', 'f6'], [19, 21, 'symbol count k', 'f2']];
    if (k > 0) { fields.push([21, 53, 'symbol bitmap', 'f7']); fields.push([53, 53 + k, 'code lengths', 'f8']); }
    if (d.compressedSize > hdr) fields.push([hdr, d.compressedSize, 'payload', 'f9']);
    const cls = i => { const f = fields.find(f => i >= f[0] && i < f[1]); return f ? f[3] : ''; };
    const hex = d.bytes.map((b, i) => `<span class="hx ${cls(i)}" title="byte ${i}">${b.toString(16).toUpperCase().padStart(2, '0')}</span>`).join('');
    card('Write the .huf file',
      'A small header lets the decoder rebuild exactly the same codes, followed by the packed bit stream. Hover a byte to see its position.',
      `<div class="hexdump">${hex}${d.compressedSize > d.bytes.length ? '<span class="muted"> …</span>' : ''}</div>
       <div class="hex-legend">${fields.map(f => `<span><i class="${f[3]}"></i>${f[2]} <small>${f[1] - f[0]} B</small></span>`).join('')}</div>
       <div class="compare">
         <div><span class="muted">Input</span><b>${d.length} B</b></div><div class="arrow">→</div>
         <div><span class="muted">.huf file</span><b class="${d.compressedSize < d.length ? 'good' : 'bad'}">${d.compressedSize} B</b><small>header ${hdr} B + payload ${d.stats.payloadSize} B</small></div>
       </div>
       ${d.compressedSize >= d.length ? '<div class="learn-note warn">For very short text the 53+k-byte header costs more than the coding saves. Try a longer text, or compress a real file on the Compress tab.</div>' : ''}`);
  }

  function renderDecode() {
    const d = S.data;
    card('Decode and verify',
      'The decoder reads the header, rebuilds the canonical codes from the lengths, then reads bits until they match a code, outputs that symbol, and repeats. A CRC-32 check confirms the result.',
      `<div class="decoded">${esc(d.decoded)}</div>
       <div class="verdict ${d.lossless ? 'ok' : 'bad'}">${d.lossless ? '✔ Identical to the input: lossless, CRC-32 verified' : '✘ Mismatch'}</div>
       <div class="kpi-grid" style="grid-template-columns:repeat(4,1fr)">
         <div class="kpi"><div class="k-label">Entropy H</div><div class="k-value">${d.entropy.toFixed(3)}</div><div class="k-sub">bits / symbol</div></div>
         <div class="kpi"><div class="k-label">Huffman L</div><div class="k-value">${d.avgCodeLen.toFixed(3)}</div><div class="k-sub">bits / symbol</div></div>
         <div class="kpi"><div class="k-label">Efficiency</div><div class="k-value">${d.avgCodeLen ? (100 * d.entropy / d.avgCodeLen).toFixed(1) + '%' : '100%'}</div><div class="k-sub">H / L</div></div>
         <div class="kpi"><div class="k-label">Payload</div><div class="k-value">${d.stats.payloadBits} b</div><div class="k-sub">vs ${d.length * 8} bits</div></div>
       </div>`);
  }

  function stopPlay() { if (S.timer) { clearInterval(S.timer); S.timer = null; } }

  // ------------------------------------------------------------- wire --
  $('#learn-run').addEventListener('click', run);
  $('#learn-input').addEventListener('keydown', e => { if (e.key === 'Enter') run(); });
  $$('#learn-examples .chip').forEach(c => c.addEventListener('click', () => { $('#learn-input').value = c.dataset.text; run(); }));
  $('#learn-steps').innerHTML = STEPS.map((s, i) => `<button><span>${i + 1}</span>${s}</button>`).join('');
  $$('#learn-steps button').forEach((b, i) => b.addEventListener('click', () => S.data && go(i)));
  $('#learn-prev').addEventListener('click', () => go(S.step - 1));
  $('#learn-next').addEventListener('click', () => go(S.step === STEPS.length - 1 ? 0 : S.step + 1));
  document.addEventListener('keydown', e => {
    if (!S.data || !$('#view-learn').classList.contains('active') || e.target.tagName === 'INPUT') return;
    if (e.key === 'ArrowRight') go(S.step + 1);
    if (e.key === 'ArrowLeft') go(S.step - 1);
  });
  window.HuffLearn = { run };
})();
