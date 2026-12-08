/* ==========================================================================
   charts.js — tiny dependency-free SVG chart library (works offline)
   Charts.bar(el, opts)      grouped vertical bars
   Charts.line(el, opts)     multi-series lines (optional log-x)
   Charts.scatter(el, opts)  scatter with optional reference lines
   ========================================================================== */
(function (global) {
  'use strict';
  const NS = 'http://www.w3.org/2000/svg';
  const tip = () => document.getElementById('tooltip');

  function svgEl(tag, attrs, parent) {
    const e = document.createElementNS(NS, tag);
    for (const k in attrs) if (attrs[k] !== undefined) e.setAttribute(k, attrs[k]);
    if (parent) parent.appendChild(e);
    return e;
  }
  function cssVar(name) { return getComputedStyle(document.documentElement).getPropertyValue(name).trim(); }
  function color(c) { return c && c.startsWith('--') ? cssVar(c) : c; }

  function showTip(evt, html) {
    const t = tip(); if (!t) return;
    t.innerHTML = html; t.classList.add('show');
    const pad = 14, w = t.offsetWidth, h = t.offsetHeight;
    let x = evt.clientX + pad, y = evt.clientY + pad;
    if (x + w > innerWidth - 8) x = evt.clientX - w - pad;
    if (y + h > innerHeight - 8) y = evt.clientY - h - pad;
    t.style.left = x + 'px'; t.style.top = y + 'px';
  }
  function hideTip() { const t = tip(); if (t) t.classList.remove('show'); }
  function attachTip(node, html) {
    node.addEventListener('mousemove', e => showTip(e, typeof html === 'function' ? html() : html));
    node.addEventListener('mouseleave', hideTip);
  }

  function niceTicks(min, max, count) {
    if (max === min) { max = min + 1; }
    const span = max - min, step0 = span / Math.max(1, count);
    const mag = Math.pow(10, Math.floor(Math.log10(step0)));
    const norm = step0 / mag;
    const step = (norm > 7 ? 10 : norm > 3 ? 5 : norm > 1.5 ? 2 : 1) * mag;
    const lo = Math.floor(min / step) * step, hi = Math.ceil(max / step) * step;
    const ticks = [];
    for (let v = lo; v <= hi + step * 1e-9; v += step) ticks.push(+v.toFixed(10));
    return ticks;
  }
  function logTicks(min, max) {
    const t = [];
    for (let e = Math.floor(Math.log10(min)); e <= Math.ceil(Math.log10(max)); e++) t.push(Math.pow(10, e));
    return t;
  }
  const fmtDefault = v => Math.abs(v) >= 1000 ? v.toLocaleString() : (+v.toFixed(2)).toString();

  function legend(el, series, kind) {
    const lg = document.createElement('div'); lg.className = 'legend';
    series.forEach(s => {
      const sp = document.createElement('span');
      sp.innerHTML = `<i class="${kind === 'line' ? 'line' : ''}" style="background:${color(s.color)}"></i>${s.name}`;
      lg.appendChild(sp);
    });
    el.appendChild(lg);
  }

  function frame(el, opts) {
    el.innerHTML = '';
    const W = opts.width || Math.max(320, el.clientWidth || 600);
    const H = opts.height || 300;
    const m = Object.assign({ top: 14, right: 16, bottom: 46, left: 58 }, opts.margin || {});
    const svg = svgEl('svg', { viewBox: `0 0 ${W} ${H}`, preserveAspectRatio: 'xMidYMid meet', role: 'img' }, el);
    return { svg, W, H, m, iw: W - m.left - m.right, ih: H - m.top - m.bottom };
  }

  function yAxis(f, ticks, y, fmt, title) {
    ticks.forEach(t => {
      const yy = y(t);
      svgEl('line', { x1: f.m.left, x2: f.W - f.m.right, y1: yy, y2: yy, class: 'gridline' }, f.svg);
      const tx = svgEl('text', { x: f.m.left - 8, y: yy + 4, 'text-anchor': 'end' }, f.svg);
      tx.textContent = fmt(t);
    });
    if (title) {
      const tt = svgEl('text', { x: -(f.m.top + f.ih / 2), y: 14, transform: 'rotate(-90)', 'text-anchor': 'middle', class: 'axis-title' }, f.svg);
      tt.textContent = title;
    }
  }

  // ------------------------------------------------------------------ bar --
  function bar(el, o) {
    const f = frame(el, o);
    const cats = o.categories, series = o.series;
    let vmax = o.yMax != null ? o.yMax : Math.max(0, ...series.flatMap(s => s.values.filter(v => v != null)));
    let vmin = o.yMin != null ? o.yMin : Math.min(0, ...series.flatMap(s => s.values.filter(v => v != null)));
    const ticks = niceTicks(vmin, vmax, 5);
    vmin = ticks[0]; vmax = ticks[ticks.length - 1];
    const y = v => f.m.top + f.ih - (v - vmin) / (vmax - vmin) * f.ih;
    const fmt = o.yFormat || fmtDefault;
    yAxis(f, ticks, y, fmt, o.yTitle);

    const band = f.iw / cats.length;
    const groupPad = band * (o.groupPad != null ? o.groupPad : 0.22);
    const bw = (band - groupPad) / series.length;
    const rotate = o.rotateLabels || (band < 56 && cats.some(c => String(c).length > 6));
    cats.forEach((c, i) => {
      const x0 = f.m.left + i * band + groupPad / 2;
      series.forEach((s, j) => {
        const v = s.values[i];
        if (v == null) return;
        const yv = y(v), y0 = y(Math.max(vmin, 0));
        const r = svgEl('rect', {
          x: x0 + j * bw + 1, y: Math.min(yv, y0), width: Math.max(1, bw - 2), height: Math.max(0.5, Math.abs(y0 - yv)),
          rx: Math.min(4, bw / 4), fill: color(s.color), class: 'bar-rect'
        }, f.svg);
        attachTip(r, () => (o.tooltip ? o.tooltip(c, s, v, i) : `<b>${c}</b><div class="tt-row"><span>${s.name}</span><span>${fmt(v)}</span></div>`));
      });
      if (o.showLabels !== false && (o.labelEvery ? i % o.labelEvery === 0 : true)) {
        const lx = f.m.left + i * band + band / 2, ly = f.m.top + f.ih + 16;
        const t = svgEl('text', rotate
          ? { x: lx, y: ly - 6, 'text-anchor': 'end', transform: `rotate(-35 ${lx} ${ly - 6})` }
          : { x: lx, y: ly, 'text-anchor': 'middle' }, f.svg);
        t.textContent = c;
      }
    });
    svgEl('line', { x1: f.m.left, x2: f.W - f.m.right, y1: y(Math.max(vmin, 0)), y2: y(Math.max(vmin, 0)), class: 'axisline' }, f.svg);
    if (o.xTitle) {
      const t = svgEl('text', { x: f.m.left + f.iw / 2, y: f.H - 4, 'text-anchor': 'middle', class: 'axis-title' }, f.svg);
      t.textContent = o.xTitle;
    }
    if (series.length > 1 && o.legend !== false) legend(el, series, 'bar');
  }

  // ------------------------------------------------------- line / scatter --
  function xyChart(el, o, kind) {
    const f = frame(el, o);
    const pts = o.series.flatMap(s => s.points);
    const xs = pts.map(p => p.x), ys = pts.map(p => p.y);
    (o.refLines || []).forEach(r => r.points.forEach(p => { xs.push(p.x); ys.push(p.y); }));
    let xmin = o.xMin != null ? o.xMin : Math.min(...xs), xmax = o.xMax != null ? o.xMax : Math.max(...xs);
    let ymin = o.yMin != null ? o.yMin : Math.min(0, ...ys), ymax = o.yMax != null ? o.yMax : Math.max(...ys);
    const fmtY = o.yFormat || fmtDefault, fmtX = o.xFormat || fmtDefault;

    let x, xticks;
    if (o.xLog) {
      xticks = logTicks(xmin, xmax);
      const a = Math.log10(xticks[0]), b = Math.log10(xticks[xticks.length - 1]);
      x = v => f.m.left + (Math.log10(v) - a) / (b - a || 1) * f.iw;
    } else {
      xticks = niceTicks(xmin, xmax, 6);
      xmin = xticks[0]; xmax = xticks[xticks.length - 1];
      x = v => f.m.left + (v - xmin) / (xmax - xmin || 1) * f.iw;
    }
    let yticks;
    if (o.yLog) {
      yticks = logTicks(Math.max(1e-9, Math.min(...ys.filter(v => v > 0))), ymax);
      const a = Math.log10(yticks[0]), b = Math.log10(yticks[yticks.length - 1]);
      var y = v => f.m.top + f.ih - (Math.log10(Math.max(v, yticks[0])) - a) / (b - a || 1) * f.ih;
    } else {
      yticks = niceTicks(ymin, ymax, 5);
      ymin = yticks[0]; ymax = yticks[yticks.length - 1];
      var y = v => f.m.top + f.ih - (v - ymin) / (ymax - ymin || 1) * f.ih;
    }
    yAxis(f, yticks, y, fmtY, o.yTitle);
    xticks.forEach(t => {
      const xx = x(t);
      svgEl('line', { x1: xx, x2: xx, y1: f.m.top, y2: f.m.top + f.ih, class: 'gridline' }, f.svg);
      const tx = svgEl('text', { x: xx, y: f.m.top + f.ih + 16, 'text-anchor': 'middle' }, f.svg);
      tx.textContent = fmtX(t);
    });
    svgEl('line', { x1: f.m.left, x2: f.W - f.m.right, y1: f.m.top + f.ih, y2: f.m.top + f.ih, class: 'axisline' }, f.svg);
    if (o.xTitle) {
      const t = svgEl('text', { x: f.m.left + f.iw / 2, y: f.H - 6, 'text-anchor': 'middle', class: 'axis-title' }, f.svg);
      t.textContent = o.xTitle;
    }

    (o.refLines || []).forEach(r => {
      const d = r.points.map((p, i) => (i ? 'L' : 'M') + x(p.x).toFixed(1) + ' ' + y(p.y).toFixed(1)).join(' ');
      svgEl('path', { d, fill: 'none', stroke: color(r.color || '--text-3'), 'stroke-width': 1.4, 'stroke-dasharray': '5 4' }, f.svg);
      if (r.label) {
        const lp = r.points[r.points.length - 1];
        const t = svgEl('text', { x: x(lp.x) - 4, y: y(lp.y) - 6, 'text-anchor': 'end' }, f.svg);
        t.textContent = r.label;
      }
    });

    o.series.forEach(s => {
      const c = color(s.color);
      const ptsSorted = kind === 'line' ? s.points.slice().sort((a, b) => a.x - b.x) : s.points;
      if (kind === 'line' && ptsSorted.length > 1) {
        const d = ptsSorted.map((p, i) => (i ? 'L' : 'M') + x(p.x).toFixed(1) + ' ' + y(p.y).toFixed(1)).join(' ');
        svgEl('path', { d, fill: 'none', stroke: c, 'stroke-width': 2.4, 'stroke-linejoin': 'round', 'stroke-linecap': 'round' }, f.svg);
      }
      ptsSorted.forEach(p => {
        const dot = svgEl('circle', { cx: x(p.x), cy: y(p.y), r: kind === 'line' ? 3.6 : 5.5, fill: c, stroke: cssVar('--bg-elev'), 'stroke-width': 1.5, class: 'pt' }, f.svg);
        attachTip(dot, () => o.tooltip ? o.tooltip(s, p) : `<b>${s.name}</b><div class="tt-row"><span>x</span><span>${fmtX(p.x)}</span></div><div class="tt-row"><span>y</span><span>${fmtY(p.y)}</span></div>`);
      });
    });
    if (o.legend !== false && o.series.length > 0) legend(el, o.series, kind === 'line' ? 'line' : 'bar');
  }

  global.Charts = {
    bar,
    line: (el, o) => xyChart(el, o, 'line'),
    scatter: (el, o) => xyChart(el, o, 'scatter'),
    showTip, hideTip, cssVar
  };
})(window);
