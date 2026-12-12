// SPDX-License-Identifier: GPL-3.0-or-later
// nav.js - keypad navigation inside the page.
//
// Runs in an isolated script world, so page scripts cannot see or change it.
// The first half is pure logic on rectangles (unit-tested without a DOM);
// the second half talks to the DOM and to the browser through the "kb"
// script message handler.
'use strict';

var KbNav = (function () {
  const N = {};

  // ---- pure logic -------------------------------------------------------
  // A rect is {x, y, w, h} in viewport (CSS px) coordinates.

  function cy(r) { return r.y + r.h / 2; }
  function cx(r) { return r.x + r.w / 2; }

  // Two rects share a line when the vertical centre of the shorter lies
  // inside the taller one.
  function sameLine(a, b) {
    const s = a.h <= b.h ? a : b, t = s === a ? b : a;
    const c = cy(s);
    return c >= t.y && c <= t.y + t.h;
  }

  // Indexes of @rects in reading order: lines top to bottom, and inside a
  // line left to right.
  N.readingOrder = function (rects) {
    const idx = rects.map((_, i) => i);
    idx.sort((i, j) => rects[i].y - rects[j].y || rects[i].x - rects[j].x);
    const lines = [];
    for (const i of idx) {
      const r = rects[i];
      const line = lines.length ? lines[lines.length - 1] : null;
      if (line && sameLine(line.rect, r)) {
        line.items.push(i);
        // Compare later items with the shortest item of the line, so that a
        // tall image beside two lines of text does not merge them.
        if (r.h < line.rect.h) line.rect = r;
      } else {
        lines.push({ rect: r, items: [i] });
      }
    }
    const out = [];
    for (const l of lines) {
      l.items.sort((i, j) => rects[i].x - rects[j].x);
      out.push(...l.items);
    }
    return out;
  };

  function fullyVisible(r, v, m) {
    return r.y >= m && r.y + r.h <= v.h - m && r.x + r.w > 0 && r.x < v.w;
  }
  function onScreen(r, v) {
    return r.y + r.h > 0 && r.y < v.h && r.x + r.w > 0 && r.x < v.w;
  }

  // Decide what Up/Down/Left/Right does.
  //   rects: in reading order; cur: index of the focused item or -1
  //   dir: 'up' | 'down' | 'left' | 'right'
  //   view: {w, h, canLeft, canRight} - viewport size and horizontal room
  //   opts: {step: px for one scroll, margin: px kept around a focused item}
  // Returns {focus: index or -1, dx, dy}: scroll by dx/dy first, then focus.
  N.pick = function (rects, cur, dir, view, opts) {
    const step = Math.max(1, Math.round((opts && opts.step) || view.h * 0.6));
    const m = (opts && opts.margin !== undefined) ? opts.margin : 4;
    const none = { focus: -1, dx: 0, dy: 0 };
    const curOk = cur >= 0 && cur < rects.length && onScreen(rects[cur], view);

    if (dir === 'down' || dir === 'up') {
      const down = dir === 'down';
      let next = -1;
      if (curOk) {
        next = down ? cur + 1 : cur - 1;
      } else if (down) {
        next = rects.findIndex(r => r.y >= 0 || (r.y + r.h > 0 && r.y < view.h));
      } else {
        for (let i = rects.length - 1; i >= 0; i--) {
          const r = rects[i];
          if (r.y + r.h <= view.h || (r.y < view.h && r.y + r.h > 0)) { next = i; break; }
        }
      }
      if (next < 0 || next >= rects.length)
        return { focus: -1, dx: 0, dy: down ? step : -step };
      const r = rects[next];
      if (fullyVisible(r, view, 0))
        return { focus: next, dx: 0, dy: 0 };
      // How far we must scroll to show it (its top edge when it is taller
      // than the view).
      let need;
      if (down) {
        need = r.h + 2 * m > view.h ? r.y - m : r.y + r.h - view.h + m;
        if (need <= 0) // partly above the top edge while going down
          return { focus: next, dx: 0, dy: Math.min(0, r.y - m) };
      } else {
        need = r.y - m;
        if (need >= 0)
          return { focus: next, dx: 0, dy: Math.max(0, r.y + r.h - view.h + m) };
      }
      if (Math.abs(need) <= step)
        return { focus: next, dx: 0, dy: need };
      // Too far away: scroll one step, and focus it only if it then shows.
      const dy = down ? step : -step;
      const moved = { x: r.x, y: r.y - dy, w: r.w, h: r.h };
      return { focus: fullyVisible(moved, view, 0) ? next : -1, dx: 0, dy };
    }

    if (dir === 'left' || dir === 'right') {
      const right = dir === 'right';
      const hstep = Math.round(view.w * 0.5);
      const scroll = (right ? view.canRight : view.canLeft)
        ? { focus: -1, dx: right ? hstep : -hstep, dy: 0 } : none;
      if (!curOk)
        return scroll;
      const c = rects[cur];
      // 1. a neighbour on the same line
      let best = -1, bestD = Infinity;
      rects.forEach((r, i) => {
        if (i === cur || !sameLine(c, r)) return;
        const d = right ? r.x - (c.x + c.w / 2) : (c.x + c.w / 2) - (r.x + r.w);
        if (d < -c.w / 2 + 1 || (right ? cx(r) <= cx(c) : cx(r) >= cx(c))) return;
        if (d < bestD) { bestD = d; best = i; }
      });
      if (best >= 0 && onScreen(rects[best], view))
        return { focus: best, dx: 0, dy: 0 };
      // 2. the page is wider than the view: scroll sideways
      if (scroll.dx)
        return scroll;
      // 3. another column: nearest visible item on that side
      rects.forEach((r, i) => {
        if (i === cur || !fullyVisible(r, view, 0)) return;
        if (right ? r.x < c.x + c.w - 1 : r.x + r.w > c.x + 1) return;
        const dx = right ? r.x - (c.x + c.w) : c.x - (r.x + r.w);
        const d = Math.max(0, dx) + 2 * Math.abs(cy(r) - cy(c));
        if (d < bestD) { bestD = d; best = i; }
      });
      return best >= 0 ? { focus: best, dx: 0, dy: 0 } : none;
    }
    return none;
  };

  N.flashUrl = function (type, classid, urls) {
    const mime = (type || '').split(';', 1)[0].trim().toLowerCase();
    const flash = mime === 'application/x-shockwave-flash' || mime === 'application/futuresplash' ||
      (classid || '').trim().toLowerCase() === 'clsid:d27cdb6e-ae6d-11cf-96b8-444553540000';
    return urls.find(url => url && (url.protocol === 'http:' || url.protocol === 'https:') &&
      (flash || /\.swf$/i.test(url.pathname)));
  };

  N.flashHref = function (href, flashvars) {
    if (!flashvars) return href;
    const hash = href.indexOf('#');
    const url = hash === -1 ? href : href.slice(0, hash);
    const fragment = hash === -1 ? '' : href.slice(hash);
    const query = url.indexOf('?');
    const separator = query === -1 ? '?' : query === url.length - 1 ? '' : '&';
    // The form data is already escaped and can contain Shift_JIS bytes.
    return url + separator + flashvars + fragment;
  };

  if (typeof document === 'undefined')
    return N; // unit tests: no DOM

  // ---- DOM side ---------------------------------------------------------

  const FOCUSABLE = 'a[href], area[href], button, input:not([type=hidden]), select, textarea, ' +
    'summary, [tabindex]:not([tabindex="-1"]), [contenteditable=""], [contenteditable="true"], ' +
    '[role=button], [role=link], [role=checkbox], [role=tab], [role=menuitem], [onclick]';
  const TEXT_TYPES = ['text', 'search', 'email', 'url', 'tel', 'password', 'number', 'date',
    'datetime-local', 'month', 'time', 'week', ''];
  const ATTR = 'data-kb-focus';

  let current = null;     // highlighted element
  let lastSent = null;    // last editing state sent to the browser
  const flashLinks = new WeakMap();

  function post(msg) {
    try { window.webkit.messageHandlers.kb.postMessage(msg); } catch (e) { /* no browser */ }
  }

  function flashParams(el) {
    const params = new Map();
    for (const child of el.children) {
      if (child.localName !== 'param') continue;
      const name = (child.getAttribute('name') || '').toLowerCase();
      if (!params.has(name)) params.set(name, child.getAttribute('value'));
    }
    return params;
  }

  function embeddedFlashUrl(el, params) {
    const urls = [el.getAttribute('src'), el.getAttribute('data'), params.get('movie'), params.get('src')];
    return N.flashUrl(el.getAttribute('type'), el.getAttribute('classid'), urls.map(value => {
      if (!value || !value.trim()) return null;
      try { return new URL(value, document.baseURI); } catch (e) { return null; }
    }));
  }

  function replaceFlash(el) {
    if (!el.isConnected) return;
    // An <embed> inside a replaced <object> is usually its fallback.
    for (let parent = el.parentElement?.closest('object'); parent; parent = parent.parentElement?.closest('object')) {
      if (flashLinks.has(parent)) return;
    }
    const params = flashParams(el);
    const url = embeddedFlashUrl(el, params);
    if (!url) return;
    const flashvars = params.get('flashvars') ?? el.getAttribute('flashvars');
    const href = N.flashHref(url.href, flashvars);
    const existing = flashLinks.get(el);
    if (existing) {
      existing.setAttribute('href', href);
      return;
    }

    const link = document.createElement('a');
    link.setAttribute('href', href);
    link.className = 'kb-flash-play';
    link.textContent = '▶ Flash を再生';
    const width = parseFloat(el.getAttribute('width') || el.style.width);
    const height = parseFloat(el.getAttribute('height') || el.style.height);
    link.style.width = Math.max(96, Math.min(320, width || 160)) + 'px';
    link.style.minHeight = `min(${Math.max(44, Math.min(96, height || 44))}px, 50vh)`;

    flashLinks.set(el, link);
    el.before(link);
    el.style.setProperty('display', 'none', 'important');
    // A fallback may have been discovered before the object's movie param.
    if (el.localName === 'object') {
      for (const fallback of el.querySelectorAll('embed, object')) {
        flashLinks.get(fallback)?.remove();
        flashLinks.delete(fallback);
      }
    }
  }

  function scanFlash(node) {
    if (node.nodeType === Node.ELEMENT_NODE) {
      if (node.matches('embed, object')) replaceFlash(node);
      // A parser or script may add movie or FlashVars params after the object.
      if (node.localName === 'param' && node.parentElement?.localName === 'object')
        replaceFlash(node.parentElement);
    }
    for (const el of node.querySelectorAll('embed, object')) replaceFlash(el);
  }

  new MutationObserver(records => {
    for (const record of records) {
      for (const node of record.addedNodes) {
        if (node.nodeType === Node.ELEMENT_NODE) scanFlash(node);
      }
    }
  }).observe(document, { childList: true, subtree: true });
  scanFlash(document);

  function isTextField(el) {
    if (!el) return false;
    if (el.isContentEditable) return true;
    const t = el.tagName;
    if (t === 'TEXTAREA') return true;
    if (t === 'INPUT') return TEXT_TYPES.includes((el.getAttribute('type') || '').toLowerCase());
    return false;
  }

  function visibleRect(el) {
    const r = el.getBoundingClientRect();
    if (r.width < 1 || r.height < 1) return null;
    const s = getComputedStyle(el);
    if (s.visibility === 'hidden' || s.display === 'none' || parseFloat(s.opacity) === 0) return null;
    // Wrapped inline links: use the first line box so that reading order
    // follows where the link starts.
    const rs = el.getClientRects();
    const f = rs.length > 1 ? rs[0] : r;
    return { x: f.left, y: f.top, w: Math.max(1, f.width), h: Math.max(1, f.height) };
  }

  // Elements nested inside another focusable (e.g. a <span tabindex> in a
  // link) would make two stops for one target; keep the outer one.
  function collect() {
    const els = [], rects = [];
    const all = document.querySelectorAll(FOCUSABLE);
    // Only items within a few screens matter for one key press; skipping
    // the rest keeps long pages (thousands of links) fast on slow phones.
    const lo = -2 * innerHeight, hi = 3 * innerHeight;
    for (const el of all) {
      if (el.disabled) continue;
      const b = el.getBoundingClientRect();
      if (b.bottom < lo || b.top > hi) continue;
      if (el.parentElement && el.parentElement.closest(FOCUSABLE)) {
        const outer = el.parentElement.closest(FOCUSABLE);
        if (outer.tagName === 'A' || outer.tagName === 'BUTTON') continue;
      }
      const r = visibleRect(el);
      if (!r) continue;
      els.push(el); rects.push(r);
    }
    const order = N.readingOrder(rects);
    return { els: order.map(i => els[i]), rects: order.map(i => rects[i]) };
  }

  function scroller() {
    const se = document.scrollingElement || document.documentElement;
    if (se.scrollHeight > se.clientHeight + 1) return se;
    // Some sites scroll an inner element: find one under the centre.
    let el = document.elementFromPoint(innerWidth / 2, innerHeight / 2);
    while (el && el !== document.body && el !== document.documentElement) {
      const s = getComputedStyle(el);
      if ((s.overflowY === 'auto' || s.overflowY === 'scroll') && el.scrollHeight > el.clientHeight + 1)
        return el;
      el = el.parentElement;
    }
    return se;
  }

  function scrollBy(dx, dy) {
    if (!dx && !dy) return;
    const s = scroller();
    if (s === document.scrollingElement || s === document.documentElement)
      window.scrollBy({ left: dx, top: dy, behavior: 'instant' });
    else
      s.scrollBy({ left: dx, top: dy, behavior: 'instant' });
  }

  function setCurrent(el) {
    if (current && current !== el) current.removeAttribute(ATTR);
    current = el;
    if (!el) return;
    el.setAttribute(ATTR, '');
    // Links and buttons get real focus (pages style :focus); text fields only
    // get it on Select, so that moving over a form does not start the IME.
    if (!isTextField(el) && el.tagName !== 'SELECT') {
      try { el.focus({ preventScroll: true }); } catch (e) { }
    } else if (document.activeElement && document.activeElement !== el &&
               document.activeElement !== document.body) {
      document.activeElement.blur();
    }
    post({ type: 'current', tag: el.tagName.toLowerCase(), text: isTextField(el) ? 'edit' : '',
           href: el.href ? String(el.href) : '' });
  }

  N.move = function (dir, stepRatio) {
    const ae = document.activeElement;
    if (ae && isTextField(ae)) ae.blur();
    const { els, rects } = collect();
    let cur = current ? els.indexOf(current) : -1;
    if (cur < 0 && ae && ae !== document.body) cur = els.indexOf(ae);
    const s = scroller();
    const view = {
      w: innerWidth, h: innerHeight,
      canLeft: s.scrollLeft > 0,
      canRight: s.scrollLeft + s.clientWidth < s.scrollWidth - 1,
    };
    const res = N.pick(rects, cur, dir, view, { step: innerHeight * (stepRatio || 0.6), margin: 4 });
    scrollBy(res.dx, res.dy);
    if (res.focus >= 0) setCurrent(els[res.focus]);
    else if (current) {
      const r = visibleRect(current);
      if (!r || !onScreen(r, view)) {
        // the highlighted item scrolled away: drop the highlight
        current.removeAttribute(ATTR);
        current = null;
        post({ type: 'current', tag: '', text: '', href: '' });
      }
    }
    return res.focus >= 0;
  };

  N.scrollPage = function (fraction) {
    scrollBy(0, Math.round(innerHeight * fraction));
  };
  N.scrollEdge = function (bottom) {
    const s = scroller();
    const top = bottom ? s.scrollHeight : 0;
    if (s === document.scrollingElement || s === document.documentElement)
      window.scrollTo({ top, behavior: 'instant' });
    else
      s.scrollTo({ top, behavior: 'instant' });
    if (current) { current.removeAttribute(ATTR); current = null; }
  };
  N.scrollRaw = function (dx, dy) { scrollBy(dx, dy); };

  function click(el, x, y) {
    const opts = { bubbles: true, cancelable: true, composed: true, view: window,
                   clientX: x, clientY: y, button: 0 };
    try {
      el.dispatchEvent(new PointerEvent('pointerdown', opts));
      el.dispatchEvent(new MouseEvent('mousedown', opts));
      el.dispatchEvent(new PointerEvent('pointerup', opts));
      el.dispatchEvent(new MouseEvent('mouseup', opts));
    } catch (e) { }
    el.click();
  }

  function activate(el, x, y) {
    if (!el) return false;
    if (el.tagName === 'SELECT') {
      post({
        type: 'select',
        multiple: el.multiple,
        options: Array.from(el.options).map(o => ({
          label: (o.label || o.text || '').trim(), selected: o.selected, disabled: o.disabled })),
      });
      N._select = el;
      return true;
    }
    if (isTextField(el)) {
      el.focus();
      return true;
    }
    if (x === undefined) {
      const r = el.getBoundingClientRect();
      x = r.left + Math.min(r.width / 2, 8); y = r.top + r.height / 2;
    }
    click(el, x, y);
    return true;
  }

  N.activate = function () {
    let el = current;
    if (!el || !el.isConnected) {
      const ae = document.activeElement;
      el = ae && ae !== document.body ? ae : null;
    }
    return activate(el);
  };

  N.chooseOption = function (index) {
    const el = N._select;
    N._select = null;
    if (!el || index < 0 || index >= el.options.length) return;
    if (el.multiple) el.options[index].selected = !el.options[index].selected;
    else el.selectedIndex = index;
    el.dispatchEvent(new Event('input', { bubbles: true }));
    el.dispatchEvent(new Event('change', { bubbles: true }));
  };

  // Pointer mode: x/y in CSS px of the viewport.
  N.clickAt = function (x, y) {
    let el = document.elementFromPoint(x, y);
    if (!el) return false;
    const target = el.closest(FOCUSABLE) || el;
    if (target.tagName === 'SELECT' || isTextField(target)) return activate(target);
    if (current) { current.removeAttribute(ATTR); current = null; }
    click(target, x, y);
    return true;
  };
  N.hoverAt = function (x, y) {
    const el = document.elementFromPoint(x, y);
    if (el) {
      const o = { bubbles: true, clientX: x, clientY: y, view: window };
      try { el.dispatchEvent(new MouseEvent('mousemove', o)); el.dispatchEvent(new MouseEvent('mouseover', o)); } catch (e) { }
    }
    const t = el && el.closest(FOCUSABLE);
    return t ? (isTextField(t) ? 'text' : 'link') : '';
  };

  N.blur = function () {
    const ae = document.activeElement;
    if (ae && ae !== document.body) ae.blur();
  };

  N.describe = function () {
    const el = current || document.activeElement;
    if (!el || el === document.body) return '';
    return el.id || (el.textContent || el.value || el.tagName).trim().slice(0, 40);
  };

  // Tell the browser when a text field gains or loses focus, so that digits
  // and BackSpace go to the field instead of being shortcuts.
  function report() {
    // Inside frames, document.activeElement of the top document is the
    // <iframe>; each frame reports for itself.
    const ae = document.activeElement;
    const editing = isTextField(ae);
    const multi = editing && (ae.tagName === 'TEXTAREA' || ae.isContentEditable);
    const key = editing + ':' + multi;
    if (key === lastSent) return;
    lastSent = key;
    post({ type: 'editing', editing, multiline: multi, frame: window !== window.top });
  }
  document.addEventListener('focusin', report, true);
  document.addEventListener('focusout', () => setTimeout(report, 0), true);
  if (window === window.top) {
    window.addEventListener('pagehide', () => { lastSent = null; });
    report();
  }
  return N;
})();
