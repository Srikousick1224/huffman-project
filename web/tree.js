/* ==========================================================================
   tree.js — interactive Huffman tree viewer (SVG, pan + zoom, path tracing)
   Input: the canonical tree JSON produced by the C++ server:
     internal node: { w: weight, c: [left, right] }
     leaf:          { w: weight, s: byteValue, l: "label" }
   ========================================================================== */
(function (global) {
  'use strict';
  const NS = 'http://www.w3.org/2000/svg';
  const el = (t, a, p) => { const e = document.createElementNS(NS, t); for (const k in a) e.setAttribute(k, a[k]); if (p) p.appendChild(e); return e; };

  const LEAF_GAP = 34, LEVEL_GAP = 62, R_INT = 11, R_LEAF = 14;

  const state = { svg: null, g: null, tx: 0, ty: 0, k: 1, width: 0, height: 0, leaves: [], nodes: [], info: null, shell: null };

  function layout(root) {
    const nodes = [], leaves = [];
    let maxDepth = 0;
    (function walk(n, depth, parent, bit, code) {
      const node = { data: n, depth, parent, bit, code, children: [] };
      nodes.push(node);
      maxDepth = Math.max(maxDepth, depth);
      if (n.c) {
        n.c.forEach((ch, i) => { if (ch) node.children.push(walk(ch, depth + 1, node, i, code + i)); });
      } else {
        node.x = leaves.length * LEAF_GAP;
        leaves.push(node);
      }
      if (node.children.length) node.x = node.children.reduce((a, c) => a + c.x, 0) / node.children.length;
      node.y = depth * LEVEL_GAP;
      return node;
    })(root, 0, null, null, '');
    return { nodes, leaves, maxDepth, width: Math.max(1, (leaves.length - 1) * LEAF_GAP), height: maxDepth * LEVEL_GAP };
  }

  function fmtW(w) {
    if (w >= 1e9) return (w / 1e9).toFixed(1) + 'G';
    if (w >= 1e6) return (w / 1e6).toFixed(1) + 'M';
    if (w >= 1e4) return (w / 1e3).toFixed(0) + 'k';
    if (w >= 1e3) return (w / 1e3).toFixed(1) + 'k';
    return String(w);
  }

  function apply() { state.g.setAttribute('transform', `translate(${state.tx},${state.ty}) scale(${state.k})`); }

  function fit() {
    const r = state.shell.getBoundingClientRect();
    const pad = 40;
    const kx = (r.width - 2 * pad) / Math.max(1, state.width + 2 * R_LEAF);
    const ky = (r.height - 2 * pad - 30) / Math.max(1, state.height + 2 * R_LEAF);
    state.k = Math.max(0.05, Math.min(1.6, kx, ky));
    state.tx = (r.width - state.width * state.k) / 2;
    state.ty = pad;
    apply();
  }

  function zoomAt(factor, cx, cy) {
    const nk = Math.max(0.03, Math.min(6, state.k * factor));
    state.tx = cx - (cx - state.tx) * (nk / state.k);
    state.ty = cy - (cy - state.ty) * (nk / state.k);
    state.k = nk;
    apply();
  }

  function clearHL() { state.svg.querySelectorAll('.hl').forEach(e => e.classList.remove('hl')); }

  function highlight(leaf) {
    clearHL();
    let n = leaf;
    while (n) {
      n.circle && n.circle.classList.add('hl');
      if (n.edge) { n.edge.classList.add('hl'); n.edgeLabel.classList.add('hl'); }
      n = n.parent;
    }
    const d = leaf.data;
    const total = state.nodes[0].data.w || 1;
    state.info.innerHTML = `<b>${escapeHtml(d.l)}</b> (byte ${d.s}) · code <span class="bits">${leaf.code || '0'}</span> · ` +
      `${leaf.code.length || 1} bits · freq ${d.w.toLocaleString()} (${(100 * d.w / total).toFixed(2)}%)`;
  }

  function escapeHtml(s) { return String(s).replace(/[&<>"]/g, c => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;' }[c])); }

  function render(shell, tree) {
    state.shell = shell;
    state.info = shell.querySelector('.tree-info');
    shell.querySelectorAll('svg.tree-svg').forEach(s => s.remove());
    if (!tree) { state.info.textContent = 'Empty file: no tree'; return; }

    const L = layout(tree);
    Object.assign(state, { nodes: L.nodes, leaves: L.leaves, width: L.width, height: L.height });

    const svg = el('svg', { class: 'tree-svg' });
    shell.insertBefore(svg, shell.firstChild);
    const g = el('g', {}, svg);
    state.svg = svg; state.g = g;

    const edges = el('g', {}, g), labels = el('g', {}, g), nodesG = el('g', {}, g);
    const big = L.leaves.length > 120;

    L.nodes.forEach(n => {
      if (n.parent) {
        const p = n.parent;
        const midY = (p.y + n.y) / 2;
        n.edge = el('path', { class: 'edge', d: `M${p.x},${p.y} C${p.x},${midY} ${n.x},${midY} ${n.x},${n.y}` }, edges);
        n.edgeLabel = el('text', { class: 'edge-label', x: (p.x + n.x) / 2 + (n.bit ? 6 : -6), y: midY - 2, 'text-anchor': n.bit ? 'start' : 'end' }, labels);
        n.edgeLabel.textContent = n.bit;
      }
      if (n.children.length) {
        n.circle = el('circle', { class: 'node-int', cx: n.x, cy: n.y, r: R_INT }, nodesG);
        if (!big || n.depth < 6) {
          const t = el('text', { class: 'w-label', x: n.x, y: n.y }, nodesG);
          t.textContent = fmtW(n.data.w);
        }
      } else {
        n.circle = el('circle', { class: 'node-leaf', cx: n.x, cy: n.y, r: R_LEAF }, nodesG);
        const t = el('text', { class: 'leaf-label', x: n.x, y: n.y }, nodesG);
        const lab = n.data.l;
        t.textContent = lab.length > 3 ? lab.slice(-2) : lab;
        if (lab.length > 3) t.setAttribute('font-size', '9');
        const wl = el('text', { class: 'w-label', x: n.x, y: n.y + R_LEAF + 10 }, nodesG);
        wl.textContent = fmtW(n.data.w);
        n.circle.addEventListener('mouseenter', () => highlight(n));
      }
    });

    state.info.innerHTML = `<b>${L.leaves.length}</b> leaves · depth <b>${L.maxDepth}</b> · ${L.nodes.length} nodes. Hover a leaf to trace its code.`;
    fit();
  }

  function search(q) {
    if (!state.leaves.length) return false;
    q = q.trim();
    if (!q) { clearHL(); return false; }
    let target = null;
    const hex = /^0x([0-9a-f]{1,2})$/i.exec(q);
    if (hex) target = state.leaves.find(l => l.data.s === parseInt(hex[1], 16));
    if (!target) target = state.leaves.find(l => l.data.l === q) || state.leaves.find(l => l.data.l.toLowerCase() === q.toLowerCase());
    if (!target && /^\d+$/.test(q)) target = state.leaves.find(l => l.data.s === +q);
    if (!target && q === ' ') target = state.leaves.find(l => l.data.s === 32);
    if (!target) return false;
    highlight(target);
    const r = state.shell.getBoundingClientRect();
    state.k = Math.max(state.k, 0.9);
    state.tx = r.width / 2 - target.x * state.k;
    state.ty = r.height / 2 - target.y * state.k;
    apply();
    return true;
  }

  function init(shell) {
    let drag = null;
    shell.addEventListener('mousedown', e => { if (e.target.closest('.tree-toolbar')) return; drag = { x: e.clientX, y: e.clientY, tx: state.tx, ty: state.ty }; });
    window.addEventListener('mousemove', e => { if (!drag) return; state.tx = drag.tx + e.clientX - drag.x; state.ty = drag.ty + e.clientY - drag.y; apply(); });
    window.addEventListener('mouseup', () => { drag = null; });
    shell.addEventListener('wheel', e => {
      if (!state.g) return;
      e.preventDefault();
      const r = shell.getBoundingClientRect();
      zoomAt(e.deltaY < 0 ? 1.15 : 1 / 1.15, e.clientX - r.left, e.clientY - r.top);
    }, { passive: false });
    const center = () => { const r = shell.getBoundingClientRect(); return [r.width / 2, r.height / 2]; };
    shell.querySelector('#tree-zoom-in').addEventListener('click', () => state.g && zoomAt(1.3, ...center()));
    shell.querySelector('#tree-zoom-out').addEventListener('click', () => state.g && zoomAt(1 / 1.3, ...center()));
    shell.querySelector('#tree-fit').addEventListener('click', () => state.g && fit());
  }

  global.TreeView = { init, render, search, fit: () => state.g && fit() };
})(window);
