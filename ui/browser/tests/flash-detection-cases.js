// SPDX-License-Identifier: GPL-3.0-or-later
// Standalone JavaScriptCore has no URL constructor. Supply the fields used by the detector.
(function () {
  const fails = [];
  const url = (pathname, protocol = 'https:') => ({ protocol, pathname });
  const swf = url('/clip.SwF');
  const other = url('/movie');
  const file = url('/clip.swf', 'file:');
  function eq(name, got, want) {
    if (got !== want) fails.push(name);
  }

  eq('Flash MIME', KbNav.flashUrl('Application/X-Shockwave-Flash', '', [other]), other);
  eq('FutureSplash MIME', KbNav.flashUrl('application/futuresplash', '', [other]), other);
  eq('Flash classid', KbNav.flashUrl('', 'CLSID:D27CDB6E-AE6D-11cf-96B8-444553540000', [other]), other);
  eq('path suffix', KbNav.flashUrl('', '', [other, swf]), swf);
  eq('no Flash marker', KbNav.flashUrl('image/png', '', [other]), undefined);
  eq('path segment', KbNav.flashUrl('', '', [url('/clip.swf/preview')]), undefined);
  eq('missing URL', KbNav.flashUrl('application/futuresplash', '', [null]), undefined);
  eq('non-HTTP schemes', KbNav.flashUrl('application/futuresplash', '', [
    file, url('/clip.swf', 'data:'), url('/clip.swf', 'javascript:'),
  ]), undefined);
  eq('HTTP fallback', KbNav.flashUrl('', '', [null, file, url('/clip.swf', 'http:')])?.protocol, 'http:');

  return fails.length ? fails.join('\n') : 'ok';
})();
