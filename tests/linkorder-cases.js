// SPDX-License-Identifier: GPL-3.0-or-later
// Cases for KbNav.readingOrder and KbNav.pick. Returns "ok" or failures.
(function () {
  const fails = [];
  function eq(name, got, want) {
    const g = JSON.stringify(got), w = JSON.stringify(want);
    if (g !== w) fails.push(name + ': got ' + g + ' want ' + w);
  }
  const R = (x, y, w, h) => ({ x, y, w, h });
  const view = { w: 200, h: 300, canLeft: false, canRight: false };
  const opts = { step: 180, margin: 4 };

  // --- reading order ---
  // Line 1: three links given out of order; line 2: one link.
  eq('order/lines', KbNav.readingOrder([R(120, 10, 30, 16), R(0, 10, 40, 16), R(60, 12, 30, 14), R(0, 40, 50, 16)]),
     [1, 2, 0, 3]);
  // A tall image link beside two text lines: image + first line, then second line.
  eq('order/tall', KbNav.readingOrder([R(0, 0, 50, 100), R(60, 10, 80, 16), R(60, 50, 80, 16)]),
     [0, 1, 2]);
  // Slight baseline differences stay on one line.
  eq('order/baseline', KbNav.readingOrder([R(100, 103, 30, 16), R(0, 100, 30, 18)]), [1, 0]);
  eq('order/empty', KbNav.readingOrder([]), []);

  // --- up / down ---
  const col = [R(0, 10, 100, 16), R(0, 40, 100, 16), R(0, 280, 100, 16), R(0, 900, 100, 16)];
  eq('down/first-visible', KbNav.pick(col, -1, 'down', view, opts), { focus: 0, dx: 0, dy: 0 });
  eq('down/next', KbNav.pick(col, 0, 'down', view, opts), { focus: 1, dx: 0, dy: 0 });
  // Next is partly below the bottom edge: focus and scroll just enough.
  eq('down/partly', KbNav.pick(col, 1, 'down', view, opts), { focus: 2, dx: 0, dy: 0 });
  const col2 = [R(0, 10, 100, 16), R(0, 290, 100, 16)];
  eq('down/peek', KbNav.pick(col2, 0, 'down', view, opts), { focus: 1, dx: 0, dy: 10 });
  // Next is far below: scroll one step and leave focus alone.
  eq('down/far', KbNav.pick(col, 2, 'down', view, opts), { focus: -1, dx: 0, dy: 180 });
  // Next becomes visible after one step: scroll and focus.
  const col3 = [R(0, 10, 100, 16), R(0, 400, 100, 16)];
  eq('down/within-step', KbNav.pick(col3, 0, 'down', view, opts), { focus: 1, dx: 0, dy: 120 });
  // End of the list: keep scrolling (the page may have text below).
  eq('down/end', KbNav.pick(col2, 1, 'down', view, opts), { focus: -1, dx: 0, dy: 180 });
  // Up from the first: scroll up.
  eq('up/start', KbNav.pick(col, 0, 'up', view, opts), { focus: -1, dx: 0, dy: -180 });
  eq('up/prev', KbNav.pick(col, 1, 'up', view, opts), { focus: 0, dx: 0, dy: 0 });
  // Focused item scrolled away: start again from what is on screen.
  const moved = [R(0, -500, 100, 16), R(0, 20, 100, 16), R(0, 60, 100, 16)];
  eq('down/offscreen-cur', KbNav.pick(moved, 0, 'down', view, opts), { focus: 1, dx: 0, dy: 0 });
  eq('up/offscreen-cur', KbNav.pick(moved, 0, 'up', view, opts), { focus: 2, dx: 0, dy: 0 });
  // Previous item above the top edge but within a step.
  const above = [R(0, -50, 100, 16), R(0, 20, 100, 16)];
  eq('up/peek', KbNav.pick(above, 1, 'up', view, opts), { focus: 0, dx: 0, dy: -54 });
  // A tall item (taller than the view) is shown from its top.
  const tall = [R(0, 10, 100, 16), R(0, 100, 100, 600)];
  eq('down/tall', KbNav.pick(tall, 0, 'down', view, opts), { focus: 1, dx: 0, dy: 96 });
  // No links at all: Down scrolls.
  eq('down/nolinks', KbNav.pick([], -1, 'down', view, opts), { focus: -1, dx: 0, dy: 180 });

  // --- left / right ---
  // One line of three links plus a line below.
  const row = [R(0, 10, 40, 16), R(60, 10, 40, 16), R(120, 10, 40, 16), R(0, 40, 40, 16)];
  eq('right/same-line', KbNav.pick(row, 0, 'right', view, opts), { focus: 1, dx: 0, dy: 0 });
  eq('left/same-line', KbNav.pick(row, 2, 'left', view, opts), { focus: 1, dx: 0, dy: 0 });
  eq('left/none', KbNav.pick(row, 0, 'left', view, opts), { focus: -1, dx: 0, dy: 0 });
  // At the end of a line with room to the right: scroll sideways.
  eq('right/scroll', KbNav.pick(row, 2, 'right', { w: 200, h: 300, canRight: true }, opts),
     { focus: -1, dx: 100, dy: 0 });
  // Two columns: right moves to the nearest item of the other column.
  const cols = [R(0, 10, 80, 16), R(0, 40, 80, 16), R(0, 70, 80, 16), R(110, 15, 80, 16), R(110, 75, 80, 16)];
  const ordered = KbNav.readingOrder(cols).map(i => cols[i]);
  // reading order: [0,3] on the first line, then 1, then [2,4]
  eq('cols/order', KbNav.readingOrder(cols), [0, 3, 1, 2, 4]);
  eq('cols/right-from-middle', KbNav.pick(ordered, 2, 'right', view, opts), { focus: 1, dx: 0, dy: 0 });
  eq('cols/left-back', KbNav.pick(ordered, 4, 'left', view, opts), { focus: 3, dx: 0, dy: 0 });
  // Nothing focused: left/right only scroll.
  eq('right/nofocus', KbNav.pick(row, -1, 'right', { w: 200, h: 300, canRight: true }, opts),
     { focus: -1, dx: 100, dy: 0 });

  return fails.length ? fails.join('\n') : 'ok';
})();
