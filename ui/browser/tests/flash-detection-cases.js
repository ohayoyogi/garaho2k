// SPDX-License-Identifier: GPL-3.0-or-later
// Standalone JavaScriptCore supplies neither the browser DOM nor the URL API.
const base = 'https://example.test/movies/';
if (typeof URL === 'undefined') {
  globalThis.URL = class {
    constructor(value, baseURI) {
      this.href = /^[a-z]+:/i.test(value) ? value : baseURI + value;
      const parts = /^([a-z]+:)\/\/[^/]+([^?#]*)/i.exec(this.href);
      this.protocol = parts?.[1];
      this.pathname = parts?.[2];
    }
  };
}

const Node = { ELEMENT_NODE: 1 };
class Element {
  constructor(localName, attributes = {}) {
    this.nodeType = Node.ELEMENT_NODE;
    this.localName = localName;
    this.attributes = new Map(Object.entries(attributes));
    this.children = [];
    this.style = { setProperty(name, value, priority) { this[name] = [value, priority]; } };
  }

  get isConnected() { return this === body || !!this.parentElement?.isConnected; }
  getAttribute(name) { return this.attributes.get(name) ?? null; }
  setAttribute(name, value) { this.attributes.set(name, value); }
  matches(selector) { return selector.split(', ').includes(this.localName); }
  closest(selector) { return this.matches(selector) ? this : this.parentElement?.closest(selector); }
  querySelectorAll(selector) {
    return this.children.flatMap(child => [
      ...(child.matches(selector) ? [child] : []), ...child.querySelectorAll(selector),
    ]);
  }

  append(child) {
    child.parentElement = this;
    this.children.push(child);
    return child;
  }

  before(sibling) {
    const parent = this.parentElement;
    sibling.parentElement = parent;
    parent.children.splice(parent.children.indexOf(this), 0, sibling);
  }

  remove() {
    const parent = this.parentElement;
    parent.children.splice(parent.children.indexOf(this), 1);
    this.parentElement = null;
  }
}

const body = new Element('body');
const document = {
  nodeType: 9,
  baseURI: base,
  addEventListener() {},
  createElement(name) { return new Element(name); },
  querySelectorAll(selector) { return body.querySelectorAll(selector); },
};
const window = { top: {} };
let observeMutations;
class MutationObserver {
  constructor(handler) { observeMutations = handler; }
  observe() {}
}

const embed = body.append(new Element('embed', { src: 'embed.swf' }));
const object = body.append(new Element('object', { data: 'object.swf?existing=1#marker' }));
object.append(new Element('embed', { src: 'fallback.swf' }));

function add(parent, child) {
  parent.append(child);
  observeMutations([{ addedNodes: [child] }]);
  return child;
}

function testFlash() {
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

  const href = base + 'clip.swf';
  eq('new query', KbNav.flashHref(href, 'a=1&b=%E3%81%82'), href + '?a=1&b=%E3%81%82');
  eq('existing query and fragment', KbNav.flashHref(href + '?a=%20#x', 'b=%82%a0'), href + '?a=%20&b=%82%a0#x');
  eq('fragment with question mark', KbNav.flashHref(href + '#x?y', 'b=%23'), href + '?b=%23#x?y');
  eq('empty query', KbNav.flashHref(href + '?#x', 'a=1'), href + '?a=1#x');
  eq('empty FlashVars', KbNav.flashHref(href + '?a=1#x', ''), href + '?a=1#x');

  function checkLink(name, original, expected) {
    const siblings = original.parentElement.children;
    const link = siblings[siblings.indexOf(original) - 1];
    eq(name + ' tag', link?.localName, 'a');
    eq(name + ' href', link?.getAttribute('href'), base + expected);
    eq(name + ' label', link?.textContent, '▶ Flash を再生');
    eq(name + ' target', link?.getAttribute('target'), null);
    eq(name + ' hidden', original.style.display?.join(' '), 'none important');
  }

  checkLink('embed src', embed, 'embed.swf');
  checkLink('object data', object, 'object.swf?existing=1#marker');
  eq('fallback skipped', object.querySelectorAll('a').length, 0);

  const classid = add(body, new Element('object', {
    classid: 'clsid:D27CDB6E-AE6D-11cf-96B8-444553540000',
  }));
  add(classid, new Element('embed', { src: 'early-fallback.swf' }));
  add(classid, new Element('param', { name: 'movie', value: 'movie' }));
  checkLink('classid and movie param', classid, 'movie');
  eq('early fallback removed', classid.querySelectorAll('a').length, 0);

  add(object, new Element('param', { name: 'FlashVars', value: 'text=%82%A0' }));
  checkLink('late FlashVars param', object, 'object.swf?existing=1&text=%82%A0#marker');
  eq('late FlashVars updates existing link', body.querySelectorAll('a').length, 3);

  const vars = add(body, new Element('embed', { src: 'vars.swf#frame', flashvars: 'text=%E3%81%82' }));
  checkLink('flashvars attribute', vars, 'vars.swf?text=%E3%81%82#frame');

  return fails.length ? fails.join('\n') : 'ok';
}
