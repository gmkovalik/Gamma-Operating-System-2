(function (window, N) {
'use strict';
var document, ready = 'loading';
var str = function (v) { return v === undefined || v === null ? '' : String(v); };
function hide(o, k, v) { Object.defineProperty(o, k, { value: v, writable: true, configurable: true, enumerable: false }); }
function DOMException(message, name) { var e = new Error(message); e.name = name || 'Error'; return e; }
window.DOMException = DOMException;

class Event {
  constructor(type, init) {
    init = init || {};
    this.type = String(type);
    this.bubbles = !!init.bubbles;
    this.cancelable = !!init.cancelable;
    this.composed = !!init.composed;
    this.defaultPrevented = false;
    this.target = this.currentTarget = null;
    this.eventPhase = 0;
    this.isTrusted = false;
    this.timeStamp = performance.now();
    hide(this, '_stop', 0);
  }
  preventDefault() { if (this.cancelable) this.defaultPrevented = true; }
  stopPropagation() { this._stop = Math.max(this._stop, 1); }
  stopImmediatePropagation() { this._stop = 2; }
  initEvent(type, bubbles, cancelable) { this.type = type; this.bubbles = !!bubbles; this.cancelable = !!cancelable; }
  composedPath() { return this.target ? pathOf(this.target) : []; }
  get returnValue() { return !this.defaultPrevented; }
  set returnValue(v) { if (v === false) this.preventDefault(); }
  get srcElement() { return this.target; }
  set cancelBubble(v) { if (v) this.stopPropagation(); }
  get cancelBubble() { return this._stop > 0; }
}
function eventKind(name, base, defaults) {
  var made = class extends base {
    constructor(type, init) {
      super(type, init);
      init = init || {};
      for (var k in defaults) this[k] = init[k] !== undefined ? init[k] : defaults[k];
    }
  };
  Object.defineProperty(made, 'name', { value: name, configurable: true });
  return window[name] = made;
}
window.Event = Event;
var keys = { ctrlKey: false, shiftKey: false, altKey: false, metaKey: false };
eventKind('CustomEvent', Event, { detail: null });
CustomEvent.prototype.initCustomEvent = function (t, b, c, d) { this.initEvent(t, b, c); this.detail = d; };
eventKind('UIEvent', Event, { detail: 0, view: null });
var MouseEvent = eventKind('MouseEvent', window.UIEvent, Object.assign({ clientX: 0, clientY: 0, pageX: 0, pageY: 0, screenX: 0, screenY: 0, offsetX: 0, offsetY: 0, button: 0, buttons: 0, relatedTarget: null }, keys));
eventKind('PointerEvent', MouseEvent, { pointerId: 1, pointerType: 'mouse', isPrimary: true });
eventKind('WheelEvent', MouseEvent, { deltaX: 0, deltaY: 0, deltaMode: 0 });
eventKind('KeyboardEvent', window.UIEvent, Object.assign({ key: '', code: '', keyCode: 0, which: 0, charCode: 0, repeat: false, location: 0 }, keys));
KeyboardEvent.prototype.getModifierState = function (k) { return !!this[k.toLowerCase() + 'Key']; };
eventKind('FocusEvent', window.UIEvent, { relatedTarget: null });
eventKind('InputEvent', window.UIEvent, { data: null, inputType: '' });
eventKind('ErrorEvent', Event, { message: '', filename: '', lineno: 0, colno: 0, error: null });
eventKind('ProgressEvent', Event, { lengthComputable: false, loaded: 0, total: 0 });
eventKind('MessageEvent', Event, { data: null, origin: '', source: null });
eventKind('PopStateEvent', Event, { state: null });
eventKind('HashChangeEvent', Event, { oldURL: '', newURL: '' });
eventKind('StorageEvent', Event, { key: null, newValue: null, oldValue: null });
eventKind('SubmitEvent', Event, { submitter: null });
eventKind('PageTransitionEvent', Event, { persisted: false });

class EventTarget {
  addEventListener(type, fn, how) {
    if (!fn) return;
    if (!this._on) hide(this, '_on', {});
    var list = this._on[type] || (this._on[type] = []), capture = how === true || !!(how && how.capture);
    for (var l of list) if (l.fn === fn && l.capture === capture) return;
    var entry = { fn: fn, capture: capture, once: !!(how && how.once) };
    list.push(entry);
    if (how && how.signal) how.signal.addEventListener('abort', () => this.removeEventListener(type, fn, how));
  }
  removeEventListener(type, fn, how) {
    var list = this._on && this._on[type], capture = how === true || !!(how && how.capture);
    if (list) this._on[type] = list.filter(function (l) { return l.fn !== fn || l.capture !== capture; });
  }
  dispatchEvent(event) {
    event.target = this;
    event._stop = 0;
    var path = pathOf(this);
    for (var i = path.length - 1; i > 0 && !event._stop; i--) { event.eventPhase = 1; deliver(path[i], event, true); }
    if (!event._stop) { event.eventPhase = 2; deliver(this, event, true); if (event._stop < 2) deliver(this, event, false); }
    if (event.bubbles) for (i = 1; i < path.length && !event._stop; i++) { event.eventPhase = 3; deliver(path[i], event, false); }
    event.eventPhase = 0;
    event.currentTarget = null;
    return !event.defaultPrevented;
  }
}
window.EventTarget = EventTarget;

function pathOf(t) {
  var path = [t];
  if (!(t instanceof Node)) return path;
  for (var p = t.parentNode; p; p = p.parentNode) path.push(p);
  if (path[path.length - 1] === document) path.push(window);
  return path;
}
function guarded(target, fn, event) {
  try { return typeof fn === 'function' ? fn.call(target, event) : fn.handleEvent(event); }
  catch (e) { report(e); }
}
function report(e) {
  var message = e && e.message !== undefined ? (e.name || 'Error') + ': ' + e.message : String(e);
  console.error('Uncaught ' + message);
  if (typeof window.onerror === 'function') try { window.onerror(message, location.href, 0, 0, e); } catch (again) {}
}
window.reportError = report;
function inlineHandler(target, type) {
  if (!target.getAttribute) return null;
  var code = target.getAttribute('on' + type);
  if (!code) return null;
  if (target._code !== code) {
    var made = null;
    try { made = new Function('event', code); } catch (e) { report(e); }
    hide(target, '_code', code);
    hide(target, '_made', made);
  }
  return target._made;
}
function deliver(target, event, capture) {
  event.currentTarget = target;
  var list = target._on && target._on[event.type];
  if (list) for (var l of list.slice()) {
    if (l.capture !== capture || target._on[event.type].indexOf(l) < 0) continue;
    if (l.once) target.removeEventListener(event.type, l.fn, l.capture);
    guarded(target, l.fn, event);
    if (event._stop === 2) return;
  }
  if (capture) return;
  var own = target['on' + event.type];
  if (typeof own !== 'function') own = inlineHandler(target, event.type) || (target === document.body && event.type === 'load' ? null : undefined);
  if (typeof own === 'function' && guarded(target, own, event) === false) event.preventDefault();
}

class Node extends EventTarget {
  constructor() { super(); return N.construct(this); }
  get nodeType() { return N.type(this); }
  get nodeName() { return this.nodeType === 1 ? this.tagName : this.nodeType === 3 ? '#text' : this.nodeType === 8 ? '#comment' : this.nodeType === 9 ? '#document' : '#document-fragment'; }
  get parentNode() { return N.parent(this); }
  get parentElement() { var p = N.parent(this); return p && p.nodeType === 1 ? p : null; }
  get firstChild() { return N.first(this); }
  get lastChild() { return N.last(this); }
  get nextSibling() { return N.next(this); }
  get previousSibling() { return N.prev(this); }
  get childNodes() { return listOf(N.kids(this, false)); }
  get ownerDocument() { return document; }
  get isConnected() { return N.contains(document, this); }
  get textContent() { return N.text(this); }
  set textContent(v) { N.setText(this, str(v)); changed(this, 'childList'); }
  get nodeValue() { return this.nodeType === 3 || this.nodeType === 8 ? N.text(this) : null; }
  set nodeValue(v) { if (this.nodeType === 3 || this.nodeType === 8) N.setText(this, str(v)); }
  get baseURI() { return location.href; }
  hasChildNodes() { return !!N.first(this); }
  contains(n) { return !!n && N.contains(this, n); }
  getRootNode() { var n = this; while (n.parentNode) n = n.parentNode; return n; }
  appendChild(n) { return this.insertBefore(n, null); }
  insertBefore(n, before) {
    if (!(n instanceof Node)) throw new TypeError('the new child is not a Node');
    var moved = n.nodeType === 11 ? n.childNodes : [n];
    if (!N.insert(this, n, before || null)) throw DOMException('the node cannot be inserted here', 'HierarchyRequestError');
    changed(this, 'childList', moved, []);
    for (var m of moved) arrived(m);
    return n;
  }
  removeChild(n) {
    if (!n || N.parent(n) !== this) throw DOMException('the node to be removed is not a child of this node', 'NotFoundError');
    N.remove(n);
    changed(this, 'childList', [], [n]);
    return n;
  }
  replaceChild(n, old) { var after = old.nextSibling; if (after === n) after = n.nextSibling; this.removeChild(old); this.insertBefore(n, after); return old; }
  cloneNode(deep) { return N.clone(this, !!deep); }
  normalize() {}
  isSameNode(n) { return this === n; }
  isEqualNode(n) { return !!n && N.html(this, true) === N.html(n, true); }
  compareDocumentPosition(n) {
    if (n === this) return 0;
    if (N.contains(this, n)) return 20;
    if (N.contains(n, this)) return 10;
    return N.before(this, n) ? 4 : 2;
  }
}
window.Node = Node;
var kinds = { ELEMENT_NODE: 1, TEXT_NODE: 3, COMMENT_NODE: 8, DOCUMENT_NODE: 9, DOCUMENT_FRAGMENT_NODE: 11, DOCUMENT_POSITION_PRECEDING: 2, DOCUMENT_POSITION_FOLLOWING: 4, DOCUMENT_POSITION_CONTAINS: 8, DOCUMENT_POSITION_CONTAINED_BY: 16 };
Object.assign(Node, kinds);
Object.assign(Node.prototype, kinds);

class NodeList extends Array {
  item(i) { return this[i] || null; }
  namedItem(name) { for (var n of this) if (n.id === name || n.getAttribute('name') === name) return n; return null; }
}
window.NodeList = window.HTMLCollection = NodeList;
function listOf(a) { Object.setPrototypeOf(a, NodeList.prototype); return a; }

var parentParts = {
  get children() { return listOf(N.kids(this, true)); },
  get childElementCount() { return N.kids(this, true).length; },
  get firstElementChild() { return N.kids(this, true)[0] || null; },
  get lastElementChild() { var k = N.kids(this, true); return k[k.length - 1] || null; },
  querySelector(s) { return N.query(this, String(s), false)[0] || null; },
  querySelectorAll(s) { return listOf(N.query(this, String(s), true)); },
  append(...list) { for (var n of list) this.appendChild(asNode(n)); },
  prepend(...list) { var first = this.firstChild; for (var n of list) this.insertBefore(asNode(n), first); },
  replaceChildren(...list) { N.setText(this, ''); this.append(...list); }
};
var siblingParts = {
  remove() { if (this.parentNode) this.parentNode.removeChild(this); },
  before(...list) { for (var n of list) this.parentNode.insertBefore(asNode(n), this); },
  after(...list) { var next = this.nextSibling, p = this.parentNode; for (var n of list) p.insertBefore(asNode(n), next); },
  replaceWith(...list) { var p = this.parentNode; if (!p) return; for (var n of list) p.insertBefore(asNode(n), this); p.removeChild(this); },
  get nextElementSibling() { for (var n = this.nextSibling; n && n.nodeType !== 1; n = n.nextSibling); return n; },
  get previousElementSibling() { for (var n = this.previousSibling; n && n.nodeType !== 1; n = n.previousSibling); return n; }
};
function asNode(n) { return n instanceof Node ? n : document.createTextNode(String(n)); }
function mix(to, parts) { for (var k of Object.getOwnPropertyNames(parts)) Object.defineProperty(to.prototype, k, Object.assign(Object.getOwnPropertyDescriptor(parts, k), { enumerable: false })); }

class CharacterData extends Node {
  get data() { return N.text(this); }
  set data(v) { N.setText(this, str(v)); changed(this, 'characterData'); }
  get length() { return this.data.length; }
  appendData(s) { this.data += s; }
  substringData(a, n) { return this.data.substr(a, n); }
  deleteData(a, n) { var d = this.data; this.data = d.slice(0, a) + d.slice(a + n); }
  insertData(a, s) { var d = this.data; this.data = d.slice(0, a) + s + d.slice(a); }
}
class Text extends CharacterData {
  constructor(s) { return document.createTextNode(str(s)); }
  get wholeText() { return this.data; }
  splitText(at) { var d = this.data, rest = document.createTextNode(d.slice(at)); this.data = d.slice(0, at); if (this.parentNode) this.parentNode.insertBefore(rest, this.nextSibling); return rest; }
}
class Comment extends CharacterData { constructor(s) { return document.createComment(str(s)); } }
class DocumentFragment extends Node {
  constructor() { return N.make(11, ''); }
  getElementById(id) { return this.querySelector('#' + id); }
}
mix(CharacterData, siblingParts);
mix(DocumentFragment, parentParts);

class DOMTokenList {
  constructor(el, name) { hide(this, '_el', el); hide(this, '_name', name); }
  _all() { return str(this._el.getAttribute(this._name)).split(/\s+/).filter(Boolean); }
  _put(list) { this._el.setAttribute(this._name, list.join(' ')); }
  get length() { return this._all().length; }
  get value() { return str(this._el.getAttribute(this._name)); }
  set value(v) { this._el.setAttribute(this._name, v); }
  item(i) { return this._all()[i] || null; }
  contains(c) { return this._all().indexOf(String(c)) >= 0; }
  add(...names) { var all = this._all(), n = all.length; for (var c of names) if (all.indexOf(String(c)) < 0) all.push(String(c)); if (all.length !== n) this._put(all); }
  remove(...names) { var all = this._all(), left = all.filter(function (c) { return names.indexOf(c) < 0; }); if (left.length !== all.length) this._put(left); }
  toggle(c, force) {
    var has = this.contains(c), want = force === undefined ? !has : !!force;
    if (want && !has) this.add(c); else if (!want && has) this.remove(c);
    return want;
  }
  replace(a, b) { if (!this.contains(a)) return false; this.remove(a); this.add(b); return true; }
  forEach(f, self) { this._all().forEach(f, self); }
  toString() { return this.value; }
  [Symbol.iterator]() { return this._all()[Symbol.iterator](); }
}

function dashed(name) { return name === 'cssFloat' ? 'float' : name.indexOf('-') >= 0 ? name : name.replace(/[A-Z]/g, function (c) { return '-' + c.toLowerCase(); }).replace(/^(webkit|moz|ms)-/, '-$1-'); }
var styleProto = {
  getPropertyValue(name) { return N.decl(this, dashed(name)); },
  setProperty(name, v, how) { N.setDecl(this, dashed(name), str(v)); },
  removeProperty(name) { var old = N.decl(this, dashed(name)); N.setDecl(this, dashed(name), ''); return old; },
  item(i) { return ''; }
};

class Element extends Node {
  get tagName() { return N.name(this).toUpperCase(); }
  get localName() { return N.name(this); }
  get namespaceURI() { return 'http://www.w3.org/1999/xhtml'; }
  get id() { return str(N.attr(this, 'id')); }
  set id(v) { this.setAttribute('id', v); }
  get className() { return str(N.attr(this, 'class')); }
  set className(v) { this.setAttribute('class', v); }
  get classList() { if (!this._classes) hide(this, '_classes', new DOMTokenList(this, 'class')); return this._classes; }
  set classList(v) { this.className = v; }
  get attributes() {
    var self = this, list = N.attrs(this).map(function (n) { return { name: n, nodeName: n, value: N.attr(self, n), specified: true }; });
    for (var a of list) if (!(a.name in list)) list[a.name] = a;
    list.getNamedItem = function (n) { return list.find(function (a) { return a.name === n; }) || null; };
    return list;
  }
  getAttributeNames() { return N.attrs(this); }
  getAttribute(n) { return N.attr(this, String(n).toLowerCase()); }
  setAttribute(n, v) {
    n = String(n).toLowerCase();
    var old = watching ? N.attr(this, n) : null;
    N.setAttr(this, n, String(v));
    changed(this, 'attributes', null, null, n, old);
  }
  removeAttribute(n) { n = String(n).toLowerCase(); var old = N.attr(this, n); if (old === null) return; N.delAttr(this, n); changed(this, 'attributes', null, null, n, old); }
  hasAttribute(n) { return N.attr(this, String(n).toLowerCase()) !== null; }
  hasAttributes() { return N.attrs(this).length > 0; }
  toggleAttribute(n, force) { var want = force === undefined ? !this.hasAttribute(n) : !!force; if (want) this.setAttribute(n, ''); else this.removeAttribute(n); return want; }
  getAttributeNS(ns, n) { return this.getAttribute(n); }
  setAttributeNS(ns, n, v) { this.setAttribute(n, v); }
  getAttributeNode(n) { return this.attributes.getNamedItem(n); }
  get innerHTML() { return N.html(this, false); }
  set innerHTML(v) { N.setHtml(this, str(v)); changed(this, 'childList'); }
  get outerHTML() { return N.html(this, true); }
  set outerHTML(v) { this.insertAdjacentHTML('beforebegin', str(v)); this.remove(); }
  insertAdjacentHTML(where, html) {
    var holder = document.createElement(where === 'beforebegin' || where === 'afterend' ? (this.parentNode.localName || 'div') : this.localName), box = document.createDocumentFragment();
    N.setHtml(holder, str(html));
    while (holder.firstChild) box.appendChild(holder.firstChild);
    this._beside(where, box);
  }
  insertAdjacentElement(where, n) { this._beside(where, n); return n; }
  insertAdjacentText(where, s) { this._beside(where, document.createTextNode(s)); }
  _beside(where, n) {
    where = where.toLowerCase();
    if (where === 'beforebegin') this.parentNode.insertBefore(n, this);
    else if (where === 'afterbegin') this.insertBefore(n, this.firstChild);
    else if (where === 'beforeend') this.appendChild(n);
    else this.parentNode.insertBefore(n, this.nextSibling);
  }
  matches(s) { return N.matches(this, String(s)); }
  closest(s) { for (var n = this; n && n.nodeType === 1; n = n.parentNode) if (N.matches(n, String(s))) return n; return null; }
  getElementsByTagName(t) { return this.querySelectorAll(t); }
  getElementsByClassName(c) { return byClass(this, c); }
  getBoundingClientRect() { var r = N.rect(this); return new DOMRect(r[0] - window.scrollX, r[1] - (r[4] ? 0 : window.scrollY), r[2], r[3]); }
  getClientRects() { var r = this.getBoundingClientRect(); return r.width || r.height ? [r] : []; }
  scrollIntoView() { var r = N.rect(this); window.scrollTo(0, r[1] - 10); }
  get clientWidth() { return this === document.documentElement ? N.view()[0] : N.rect(this)[2]; }
  get clientHeight() { return this === document.documentElement ? N.view()[1] : N.rect(this)[3]; }
  get scrollWidth() { return this.clientWidth; }
  get scrollHeight() { return this === document.documentElement || this === document.body ? N.view()[3] : N.rect(this)[3]; }
  get scrollTop() { return this === document.documentElement ? N.scroll() : 0; }
  set scrollTop(v) { if (this === document.documentElement || this === document.body) window.scrollTo(0, v); }
  get scrollLeft() { return 0; }
  set scrollLeft(v) {}
  get clientTop() { return 0; }
  get clientLeft() { return 0; }
  scrollTo() {}
  scroll() {}
  animate() { return { finished: Promise.resolve(), cancel() {}, play() {}, pause() {}, addEventListener() {} }; }
  getAnimations() { return []; }
  setPointerCapture() {}
  releasePointerCapture() {}
}
mix(Element, parentParts);
mix(Element, siblingParts);

class DOMRect {
  constructor(x, y, w, h) { this.x = this.left = x || 0; this.y = this.top = y || 0; this.width = w || 0; this.height = h || 0; this.right = this.left + this.width; this.bottom = this.top + this.height; }
  toJSON() { return Object.assign({}, this); }
}

class HTMLElement extends Element {
  get style() { return N.style(this, styleProto); }
  set style(v) { this.setAttribute('style', v); }
  get dataset() { return N.data(this); }
  get innerText() { return N.text(this); }
  set innerText(v) {
    N.setText(this, '');
    str(v).split('\n').forEach(function (line, i) { if (i) this.appendChild(document.createElement('br')); if (line) this.appendChild(document.createTextNode(line)); }, this);
  }
  get offsetWidth() { return N.rect(this)[2]; }
  get offsetHeight() { return N.rect(this)[3]; }
  get offsetParent() {
    if (!N.rect(this)[5]) return null;
    for (var p = this.parentElement; p; p = p.parentElement) if (p === document.body || getComputedStyle(p).position !== 'static') return p;
    return null;
  }
  get offsetTop() { var p = this.offsetParent; return N.rect(this)[1] - (p && p !== document.body ? N.rect(p)[1] : 0); }
  get offsetLeft() { var p = this.offsetParent; return N.rect(this)[0] - (p && p !== document.body ? N.rect(p)[0] : 0); }
  click() { if (this.dispatchEvent(new MouseEvent('click', { bubbles: true, cancelable: true }))) N.act(this); }
  focus() { N.focus(this, true); }
  blur() { N.focus(this, false); }
  get isContentEditable() { return false; }
}
window.HTMLElement = HTMLElement;

function text(cls, names) {
  names.split(' ').forEach(function (n) {
    var attr = n === 'htmlFor' ? 'for' : n === 'httpEquiv' ? 'http-equiv' : n === 'defaultValue' ? 'value' : n.toLowerCase();
    Object.defineProperty(cls.prototype, n, { configurable: true, get() { return str(N.attr(this, attr)); }, set(v) { this.setAttribute(attr, v); } });
  });
}
function flag(cls, names) {
  names.split(' ').forEach(function (n) {
    var attr = n === 'defaultChecked' ? 'checked' : n.toLowerCase();
    Object.defineProperty(cls.prototype, n, { configurable: true, get() { return N.attr(this, attr) !== null; }, set(v) { if (v) this.setAttribute(attr, ''); else this.removeAttribute(attr); } });
  });
}
function number(cls, names, none) {
  names.split(' ').forEach(function (n) {
    Object.defineProperty(cls.prototype, n, { configurable: true, get() { var v = parseInt(N.attr(this, n.toLowerCase()), 10); return isNaN(v) ? none : v; }, set(v) { this.setAttribute(n, v); } });
  });
}
function address(cls, name) {
  Object.defineProperty(cls.prototype, name, { configurable: true, get() { var v = N.attr(this, name); return v === null ? '' : N.join(v); }, set(v) { this.setAttribute(name, v); } });
}
text(HTMLElement, 'title lang dir accessKey role slot');
flag(HTMLElement, 'hidden draggable');
number(HTMLElement, 'tabIndex', -1);

var made = {};
function element(name, tags, base) {
  var cls = class extends (base || HTMLElement) {};
  Object.defineProperty(cls, 'name', { value: name, configurable: true });
  window[name] = cls;
  tags.split(' ').forEach(function (t) { if (t) made[t] = cls.prototype; });
  return cls;
}
element('HTMLDivElement', 'div'); element('HTMLSpanElement', 'span'); element('HTMLParagraphElement', 'p'); element('HTMLBodyElement', 'body');
element('HTMLHtmlElement', 'html'); element('HTMLHeadElement', 'head'); element('HTMLUListElement', 'ul'); element('HTMLOListElement', 'ol');
element('HTMLLIElement', 'li'); element('HTMLHeadingElement', 'h1 h2 h3 h4 h5 h6'); element('HTMLPreElement', 'pre'); element('HTMLBRElement', 'br');
element('HTMLUnknownElement', ''); element('HTMLTemplateElement', 'template'); element('SVGElement', 'svg');
Object.defineProperty(HTMLTemplateElement.prototype, 'content', { get() {
  if (!this._box) { hide(this, '_box', document.createDocumentFragment()); while (this.firstChild) this._box.appendChild(this.firstChild); }
  return this._box;
} });
var Meta = element('HTMLMetaElement', 'meta'); text(Meta, 'name content httpEquiv');
var Link = element('HTMLLinkElement', 'link'); text(Link, 'rel type media as'); flag(Link, 'disabled'); address(Link, 'href');
var Style = element('HTMLStyleElement', 'style'); text(Style, 'type media');
Object.defineProperty(Style.prototype, 'sheet', { get() { var s = this; return { cssRules: [], insertRule(r) { s.appendChild(document.createTextNode(r)); return 0; }, deleteRule() {}, addRule(a, b) { this.insertRule(a + '{' + b + '}'); } }; } });
var Script = element('HTMLScriptElement', 'script'); text(Script, 'type charset crossOrigin integrity'); flag(Script, 'async defer noModule'); address(Script, 'src');
Object.defineProperty(Script.prototype, 'text', { get() { return N.text(this); }, set(v) { N.setText(this, str(v)); } });

function urlParts(cls) {
  ['protocol', 'host', 'hostname', 'port', 'pathname', 'search', 'hash', 'origin'].forEach(function (k) {
    Object.defineProperty(cls.prototype, k, { configurable: true, get() { var h = this.href; try { return h ? new URL(h)[k] : ''; } catch (e) { return ''; } }, set(v) { var u = new URL(this.href); u[k] = v; this.href = u.href; } });
  });
}
var Anchor = element('HTMLAnchorElement', 'a area'); text(Anchor, 'target rel type download name'); address(Anchor, 'href'); urlParts(Anchor);
Anchor.prototype.toString = function () { return this.href; };
Object.defineProperty(Anchor.prototype, 'text', { get() { return N.text(this); }, set(v) { this.textContent = v; } });

var Image = element('HTMLImageElement', 'img'); text(Image, 'alt srcset sizes loading useMap crossOrigin decoding'); address(Image, 'src');
Object.defineProperties(Image.prototype, {
  width: { get() { return N.rect(this)[2] || parseInt(N.attr(this, 'width')) || N.natural(this)[0]; }, set(v) { this.setAttribute('width', v); } },
  height: { get() { return N.rect(this)[3] || parseInt(N.attr(this, 'height')) || N.natural(this)[1]; }, set(v) { this.setAttribute('height', v); } },
  naturalWidth: { get() { return N.natural(this)[0]; } }, naturalHeight: { get() { return N.natural(this)[1]; } },
  complete: { get() { return !N.attr(this, 'src') || N.natural(this)[2]; } }, currentSrc: { get() { return this.src; } }
});
Image.prototype.decode = function () { return Promise.resolve(); };
window.Image = function (w, h) { var i = document.createElement('img'); if (w !== undefined) i.width = w; if (h !== undefined) i.height = h; return i; };
window.Image.prototype = Image.prototype;
var Media = element('HTMLMediaElement', 'audio'); address(Media, 'src');
Object.assign(Media.prototype, { paused: true, currentTime: 0, duration: 0, volume: 1, muted: false, play() { return Promise.reject(DOMException('this browser cannot play media', 'NotSupportedError')); }, pause() {}, load() {}, canPlayType() { return ''; } });
element('HTMLVideoElement', 'video', Media);
var Frame = element('HTMLIFrameElement', 'iframe'); text(Frame, 'name allow'); address(Frame, 'src');
Object.assign(Frame.prototype, { contentWindow: null, contentDocument: null });

var Label = element('HTMLLabelElement', 'label'); text(Label, 'htmlFor');
Object.defineProperty(Label.prototype, 'control', { get() { var f = this.htmlFor; return f ? document.getElementById(f) : this.querySelector('input,select,textarea,button'); } });
var Field = element('HTMLFormControl', '');
delete window.HTMLFormControl;
text(Field, 'name placeholder autocomplete pattern'); flag(Field, 'disabled required readOnly autofocus multiple');
Object.defineProperties(Field.prototype, {
  form: { get() { var f = N.attr(this, 'form'); return f ? document.getElementById(f) : this.closest('form'); } },
  value: { get() { return N.value(this); }, set(v) { N.setValue(this, str(v)); } },
  type: { get() { return N.kind(this); }, set(v) { this.setAttribute('type', v); } },
  labels: { get() { var id = this.id, near = this.closest('label'), l = id ? Array.from(document.querySelectorAll('label')).filter(function (x) { return x.htmlFor === id; }) : []; if (near) l.push(near); return l; } },
  validity: { get() { var bad = this.required && !this.value; return { valid: !bad, valueMissing: bad }; } }, willValidate: { get() { return !this.disabled; } }, validationMessage: { get() { return this._why || ''; } }
});
Object.assign(Field.prototype, {
  checkValidity() { var ok = this.validity.valid && !this._why; if (!ok) this.dispatchEvent(new Event('invalid', { cancelable: true })); return ok; },
  reportValidity() { return this.checkValidity(); }, setCustomValidity(s) { hide(this, '_why', str(s)); }, select() { this.focus(); }, setSelectionRange() {}, setRangeText(s) { this.value += s; }
});
Object.defineProperties(Field.prototype, { selectionStart: { get() { return this.value.length; }, set() {} }, selectionEnd: { get() { return this.value.length; }, set() {} } });
var Input = element('HTMLInputElement', 'input', Field); text(Input, 'min max step accept alt defaultValue'); number(Input, 'maxLength size', -1); flag(Input, 'defaultChecked');
address(Input, 'src');
Object.defineProperties(Input.prototype, {
  checked: { get() { return N.checked(this); }, set(v) { N.setChecked(this, !!v); } }, indeterminate: { value: false, writable: true }, files: { get() { return []; } },
  valueAsNumber: { get() { return parseFloat(this.value); }, set(v) { this.value = v; } }, list: { get() { return null; } }
});
Input.prototype.stepUp = function (n) { this.value = (parseFloat(this.value) || 0) + (parseFloat(this.step) || 1) * (n || 1); };
Input.prototype.stepDown = function (n) { this.stepUp(-(n || 1)); };
var Area = element('HTMLTextAreaElement', 'textarea', Field); number(Area, 'rows cols maxLength', -1);
Object.defineProperty(Area.prototype, 'defaultValue', { get() { return N.text(this); }, set(v) { N.setText(this, str(v)); } });
var Button = element('HTMLButtonElement', 'button', Field);
Object.defineProperties(Button.prototype, { value: { get() { return str(N.attr(this, 'value')); }, set(v) { this.setAttribute('value', v); } }, type: { get() { return (N.attr(this, 'type') || 'submit').toLowerCase(); }, set(v) { this.setAttribute('type', v); } } });
var Option = element('HTMLOptionElement', 'option'); flag(Option, 'disabled'); text(Option, 'label');
Object.defineProperties(Option.prototype, {
  value: { get() { var v = N.attr(this, 'value'); return v === null ? N.text(this).trim() : v; }, set(v) { this.setAttribute('value', v); } },
  text: { get() { return N.text(this).trim(); }, set(v) { this.textContent = v; } }, index: { get() { var s = this.closest('select'); return s ? s.options.indexOf(this) : 0; } },
  selected: { get() { var s = this.closest('select'); return s ? N.choice(s) === this.index : this.hasAttribute('selected'); }, set(v) { var s = this.closest('select'); if (s) { if (v) N.setChoice(s, this.index); } else this.toggleAttribute('selected', !!v); } },
  defaultSelected: { get() { return this.hasAttribute('selected'); }, set(v) { this.toggleAttribute('selected', !!v); } }
});
window.Option = function (t, v, d) { var o = document.createElement('option'); if (t !== undefined) o.textContent = t; if (v !== undefined) o.value = v; if (d) o.setAttribute('selected', ''); return o; };
window.Option.prototype = Option.prototype;
var Select = element('HTMLSelectElement', 'select', Field);
Object.defineProperties(Select.prototype, {
  options: { get() { var l = this.querySelectorAll('option'), self = this; hide(l, 'add', function (o) { self.appendChild(o); }); hide(l, 'remove', function (i) { if (l[i]) l[i].remove(); }); return l; } },
  selectedIndex: { get() { return this.options.length ? N.choice(this) : -1; }, set(v) { N.setChoice(this, v); } },
  selectedOptions: { get() { var o = this.options[N.choice(this)]; return o ? [o] : []; } }, length: { get() { return this.options.length; } }
});
Select.prototype.add = function (o, before) { this.insertBefore(o, typeof before === 'number' ? this.options[before] || null : before || null); };
Select.prototype.item = function (i) { return this.options[i] || null; };
var Form = element('HTMLFormElement', 'form'); text(Form, 'name target enctype acceptCharset autocomplete'); flag(Form, 'noValidate');
Object.defineProperties(Form.prototype, {
  action: { get() { return N.join(str(N.attr(this, 'action'))); }, set(v) { this.setAttribute('action', v); } }, method: { get() { return (N.attr(this, 'method') || 'get').toLowerCase(); }, set(v) { this.setAttribute('method', v); } },
  elements: { get() { var l = this.querySelectorAll('input,select,textarea,button'); for (var e of l) { var n = e.name || e.id; if (n && !(n in l)) hide(l, n, e); } return l; } }, length: { get() { return this.elements.length; } }
});
Object.assign(Form.prototype, {
  submit() { N.submit(this, null); },
  requestSubmit(by) { if (this.dispatchEvent(new SubmitEvent('submit', { bubbles: true, cancelable: true, submitter: by || null }))) N.submit(this, by || null); },
  reset() { if (this.dispatchEvent(new Event('reset', { bubbles: true, cancelable: true }))) N.reset(this); },
  checkValidity() { return this.elements.every(function (e) { return !e.checkValidity || e.checkValidity(); }); }, reportValidity() { return this.checkValidity(); }
});
var Table = element('HTMLTableElement', 'table'), Rows = element('HTMLTableSectionElement', 'tbody thead tfoot'), Row = element('HTMLTableRowElement', 'tr'), Cell = element('HTMLTableCellElement', 'td th');
number(Cell, 'colSpan rowSpan', 1);
Object.defineProperty(Cell.prototype, 'cellIndex', { get() { return this.parentNode.cells.indexOf(this); } });
Object.defineProperties(Row.prototype, { cells: { get() { return this.children; } }, rowIndex: { get() { return this.closest('table').rows.indexOf(this); } } });
Row.prototype.insertCell = function (i) { var c = document.createElement('td'); this.insertBefore(c, this.cells[i === undefined || i < 0 ? this.cells.length : i] || null); return c; };
Row.prototype.deleteCell = function (i) { var c = this.cells; c[i < 0 ? c.length - 1 : i].remove(); };
[Table, Rows].forEach(function (c) {
  Object.defineProperty(c.prototype, 'rows', { get() { return this.querySelectorAll('tr'); } });
  c.prototype.insertRow = function (i) { var r = document.createElement('tr'), all = this.rows, at = i === undefined || i < 0 ? null : all[i] || null, box = this; if (c === Table) box = at ? at.parentNode : this.querySelector('tbody') || this.appendChild(document.createElement('tbody')); box.insertBefore(r, at); return r; };
  c.prototype.deleteRow = function (i) { var r = this.rows; r[i < 0 ? r.length - 1 : i].remove(); };
});
Object.defineProperties(Table.prototype, { tBodies: { get() { return this.querySelectorAll('tbody'); } }, tHead: { get() { return this.querySelector('thead'); } } });
var Details = element('HTMLDetailsElement', 'details'); flag(Details, 'open');
var Dialog = element('HTMLDialogElement', 'dialog'); flag(Dialog, 'open');
Object.assign(Dialog.prototype, { returnValue: '', show() { this.open = true; }, showModal() { this.open = true; }, close(v) { if (v !== undefined) this.returnValue = v; if (this.open) { this.open = false; this.dispatchEvent(new Event('close')); } } });

class Context {
  constructor(c) { this.canvas = c; this._keep = []; this._m = [1, 0, 0, 1, 0, 0]; this._path = []; this.fillStyle = this.strokeStyle = '#000000'; this.lineWidth = 1; this.globalAlpha = 1; this.font = '10px sans-serif'; this.textAlign = 'start'; this.textBaseline = 'alphabetic'; this.lineCap = 'butt'; this.lineJoin = 'miter'; }
  save() { this._keep.push([this._m.slice(), this.fillStyle, this.strokeStyle, this.lineWidth, this.globalAlpha, this.font, this.textAlign, this.textBaseline]); }
  restore() { var k = this._keep.pop(); if (k) [this._m, this.fillStyle, this.strokeStyle, this.lineWidth, this.globalAlpha, this.font, this.textAlign, this.textBaseline] = k; }
  transform(a, b, c, d, e, f) { var m = this._m; this._m = [m[0] * a + m[2] * b, m[1] * a + m[3] * b, m[0] * c + m[2] * d, m[1] * c + m[3] * d, m[0] * e + m[2] * f + m[4], m[1] * e + m[3] * f + m[5]]; }
  setTransform(a, b, c, d, e, f) { this._m = a === undefined ? [1, 0, 0, 1, 0, 0] : [a, b, c, d, e, f]; }
  resetTransform() { this.setTransform(); }
  translate(x, y) { this.transform(1, 0, 0, 1, x, y); }
  scale(x, y) { this.transform(x, 0, 0, y, 0, 0); }
  rotate(a) { var c = Math.cos(a), s = Math.sin(a); this.transform(c, s, -s, c, 0, 0); }
  _at(x, y) { var m = this._m; return [m[0] * x + m[2] * y + m[4], m[1] * x + m[3] * y + m[5]]; }
  _box(x, y, w, h) { return [].concat(this._at(x, y), this._at(x + w, y), this._at(x + w, y + h), this._at(x, y + h)); }
  _paint(style) { return typeof style === 'string' ? style : style && style._first ? style._first : '#000000'; }
  fillRect(x, y, w, h) { N.fill(this.canvas, [this._box(x, y, w, h)], this._paint(this.fillStyle), this.globalAlpha); }
  clearRect(x, y, w, h) { N.fill(this.canvas, [this._box(x, y, w, h)], null, 1); }
  strokeRect(x, y, w, h) { var b = this._box(x, y, w, h); this._stroke([b.concat(b[0], b[1])]); }
  beginPath() { this._path = []; }
  _last() { if (!this._path.length) this._path.push([]); return this._path[this._path.length - 1]; }
  moveTo(x, y) { this._path.push(this._at(x, y)); this._x = x; this._y = y; }
  lineTo(x, y) { this._last().push(...this._at(x, y)); this._x = x; this._y = y; }
  closePath() { var p = this._last(); if (p.length > 2) p.push(p[0], p[1]); }
  rect(x, y, w, h) { var b = this._box(x, y, w, h); this._path.push(b.concat(b[0], b[1])); }
  arc(x, y, r, a, b, back) { this.ellipse(x, y, r, r, 0, a, b, back); }
  ellipse(x, y, rx, ry, turn, a, b, back) {
    var full = Math.PI * 2, span = b - a;
    if (back) { if (span <= -full) span = -full; else span = -(((-span) % full + full) % full); } else if (span >= full) span = full; else span = (span % full + full) % full;
    var n = Math.max(8, Math.min(120, Math.ceil(Math.max(rx, ry) / 2))), p = this._last(), c = Math.cos(turn), s = Math.sin(turn);
    for (var i = 0; i <= n; i++) { var t = a + span * i / n, ex = rx * Math.cos(t), ey = ry * Math.sin(t); p.push(...this._at(x + ex * c - ey * s, y + ex * s + ey * c)); }
  }
  bezierCurveTo(a, b, c, d, x, y) { var x0 = this._x || 0, y0 = this._y || 0, p = this._last(); for (var i = 1; i <= 20; i++) { var t = i / 20, u = 1 - t; p.push(...this._at(u * u * u * x0 + 3 * u * u * t * a + 3 * u * t * t * c + t * t * t * x, u * u * u * y0 + 3 * u * u * t * b + 3 * u * t * t * d + t * t * t * y)); } this._x = x; this._y = y; }
  quadraticCurveTo(a, b, x, y) { var x0 = this._x || 0, y0 = this._y || 0; this.bezierCurveTo(x0 + (a - x0) * 2 / 3, y0 + (b - y0) * 2 / 3, x + (a - x) * 2 / 3, y + (b - y) * 2 / 3, x, y); }
  arcTo(a, b, c, d) { this.lineTo(a, b); }
  fill() { N.fill(this.canvas, this._path, this._paint(this.fillStyle), this.globalAlpha); }
  _stroke(path) { var m = this._m; N.stroke(this.canvas, path, this._paint(this.strokeStyle), this.globalAlpha, this.lineWidth * Math.sqrt(Math.abs(m[0] * m[3] - m[1] * m[2]))); }
  stroke() { this._stroke(this._path); }
  clip() {}
  setLineDash() {}
  getLineDash() { return []; }
  fillText(s, x, y) {
    var w = N.textWidth(this.font, str(s)), a = this.textAlign, p = this._at(x, y);
    N.letters(this.canvas, str(s), p[0] - (a === 'center' ? w / 2 : a === 'right' || a === 'end' ? w : 0), p[1], this.font, this.textBaseline, this._paint(this.fillStyle), this.globalAlpha);
  }
  strokeText(s, x, y) { this.fillText(s, x, y); }
  measureText(s) { return { width: N.textWidth(this.font, str(s)) }; }
  drawImage(from, a, b, c, d, e, f, g, h) {
    if (c === undefined) { c = from.naturalWidth || from.width; d = from.naturalHeight || from.height; }
    if (e === undefined) { e = a; f = b; g = c; h = d; a = b = 0; c = from.naturalWidth || from.width; d = from.naturalHeight || from.height; }
    var p = this._at(e, f), q = this._at(e + g, f + h);
    N.picture(this.canvas, from, a, b, c, d, p[0], p[1], q[0] - p[0], q[1] - p[1]);
  }
  createLinearGradient() { return { _first: '', addColorStop(at, c) { if (!this._first || at === 0) this._first = c; } }; }
  createRadialGradient() { return this.createLinearGradient(); }
  createPattern() { return null; }
  getImageData(x, y, w, h) { return { width: w, height: h, data: N.pixels(this.canvas, x, y, w, h) }; }
  createImageData(w, h) { return { width: w, height: h, data: new Array(w * h * 4).fill(0) }; }
  putImageData(d, x, y) { N.putPixels(this.canvas, x, y, d.width, d.height, d.data); }
}
window.CanvasRenderingContext2D = Context;
var Canvas = element('HTMLCanvasElement', 'canvas'); number(Canvas, 'width', 300); number(Canvas, 'height', 150);
Canvas.prototype.getContext = function (kind) { if (kind !== '2d') return null; if (!this._2d) hide(this, '_2d', new Context(this)); return this._2d; };

var watching = 0, watchers = [], queued = false;
function changed(target, type, added, removed, name, old) {
  if (!watching) return;
  for (var w of watchers) {
    for (var t of w._on) {
      var how = t.how;
      if (t.node !== target && !(how.subtree && N.contains(t.node, target))) continue;
      if (type === 'attributes' ? !(how.attributes || how.attributeFilter || how.attributeOldValue) || (how.attributeFilter && how.attributeFilter.indexOf(name) < 0) : !how[type]) continue;
      w._list.push({ type: type, target: target, addedNodes: listOf(added || []), removedNodes: listOf(removed || []), attributeName: name || null, oldValue: old === undefined ? null : old, previousSibling: null, nextSibling: null });
      break;
    }
  }
  if (queued) return;
  queued = true;
  queueMicrotask(function () { queued = false; for (var w of watchers.slice()) if (w._list.length) { var l = w.takeRecords(); try { w._fn.call(w, l, w); } catch (e) { report(e); } } });
}
window.MutationObserver = class MutationObserver {
  constructor(fn) { this._fn = fn; this._on = []; this._list = []; }
  observe(node, how) { this._on.push({ node: node, how: how || {} }); if (watchers.indexOf(this) < 0) watchers.push(this); watching = watchers.length; }
  disconnect() { this._on = []; this._list = []; watchers = watchers.filter(w => w !== this); watching = watchers.length; }
  takeRecords() { var l = this._list; this._list = []; return l; }
};
var viewers = [];
window.IntersectionObserver = class IntersectionObserver {
  constructor(fn, how) { this._fn = fn; this._list = []; this.root = null; this.thresholds = [0]; }
  observe(n) { this._list.push({ node: n, was: null }); if (viewers.indexOf(this) < 0) viewers.push(this); setTimeout(look, 0); }
  unobserve(n) { this._list = this._list.filter(function (e) { return e.node !== n; }); }
  disconnect() { this._list = []; viewers = viewers.filter(v => v !== this); }
  takeRecords() { return []; }
};
function look() {
  for (var v of viewers.slice()) {
    var news = [];
    for (var e of v._list) {
      var r = e.node.getBoundingClientRect(), on = r.bottom >= -200 && r.top <= window.innerHeight + 200 && e.node.isConnected;
      if (on !== e.was) news.push({ target: e.node, isIntersecting: on, intersectionRatio: on ? 1 : 0, boundingClientRect: r, intersectionRect: r, rootBounds: null, time: performance.now() });
      e.was = on;
    }
    if (news.length) try { v._fn.call(v, news, v); } catch (x) { report(x); }
  }
}
window.ResizeObserver = class ResizeObserver {
  constructor(fn) { this._fn = fn; }
  observe(n) { setTimeout(() => { var r = n.getBoundingClientRect(); try { this._fn([{ target: n, contentRect: r, borderBoxSize: [{ inlineSize: r.width, blockSize: r.height }], contentBoxSize: [{ inlineSize: r.width, blockSize: r.height }] }], this); } catch (e) { report(e); } }, 0); }
  unobserve() {}
  disconnect() {}
};

function byClass(top, c) { c = String(c).trim().split(/\s+/); return c[0] ? top.querySelectorAll(c.map(function (n) { return '.' + n; }).join('')) : listOf([]); }
class Document extends Node {
  get documentElement() { return N.root(); }
  get body() { return N.find('body'); }
  get head() { return N.find('head'); }
  get title() { var t = N.find('title'); return t ? N.text(t).trim() : ''; }
  set title(v) { var t = N.find('title'); if (!t) { t = this.createElement('title'); (this.head || this.documentElement).appendChild(t); } t.textContent = v; }
  get readyState() { return ready; }
  get URL() { return location.href; }
  get documentURI() { return location.href; }
  get domain() { return location.hostname; }
  get referrer() { return ''; }
  get cookie() { return N.cookie(); }
  set cookie(v) { N.setCookie(String(v)); }
  get activeElement() { return N.focused() || this.body; }
  get currentScript() { return N.script(); }
  get scrollingElement() { return this.documentElement; }
  get forms() { return this.querySelectorAll('form'); }
  get images() { return this.querySelectorAll('img'); }
  get links() { return this.querySelectorAll('a[href]'); }
  get scripts() { return this.querySelectorAll('script'); }
  get styleSheets() { return this.querySelectorAll('style').map(function (s) { return s.sheet; }); }
  getElementById(id) { return N.byId(String(id)); }
  getElementsByTagName(t) { return this.querySelectorAll(t); }
  getElementsByClassName(c) { return byClass(this, c); }
  getElementsByName(n) { return this.querySelectorAll('[name="' + n + '"]'); }
  createElement(t) { t = String(t).toLowerCase(); if (!/^[a-z][^\s>\/]*$/.test(t)) throw DOMException('"' + t + '" is not a proper tag name', 'InvalidCharacterError'); var C = customs[t]; if (C && !building) return new C.cls(); return N.make(1, t); }
  createElementNS(ns, t) { return this.createElement(t); }
  createTextNode(s) { return N.make(3, String(s)); }
  createComment(s) { return N.make(8, String(s)); }
  createDocumentFragment() { return N.make(11, ''); }
  createAttribute(n) { return { name: n, value: '' }; }
  createEvent() { return new CustomEvent('', { bubbles: false }); }
  createRange() { return { setStart() {}, setEnd() {}, selectNodeContents() {}, collapse() {}, getBoundingClientRect() { return new DOMRect(); }, createContextualFragment(h) { var d = document.createElement('div'), f = document.createDocumentFragment(); d.innerHTML = h; while (d.firstChild) f.appendChild(d.firstChild); return f; } }; }
  createTreeWalker(top, show) { var at = top; return { currentNode: top, nextNode() { var n; do { n = N.after(at, top); if (n) at = this.currentNode = n; } while (n && show && show !== -1 && show !== 4294967295 && !(show >> (n.nodeType - 1) & 1)); return n; } }; }
  importNode(n, deep) { return n.cloneNode(deep); }
  adoptNode(n) { if (n.parentNode) n.parentNode.removeChild(n); return n; }
  write(...s) { N.write(s.join('')); }
  writeln(...s) { N.write(s.join('') + '\n'); }
  open() { return this; }
  close() {}
  hasFocus() { return true; }
  execCommand() { return false; }
  getSelection() { return window.getSelection(); }
  elementFromPoint(x, y) { return N.hit(x, y); }
}
mix(Document, parentParts);
Object.assign(Document.prototype, { hidden: false, visibilityState: 'visible', compatMode: 'CSS1Compat', characterSet: 'UTF-8', charset: 'UTF-8', contentType: 'text/html', defaultView: window, designMode: 'off' });
Document.prototype.implementation = { hasFeature() { return true; }, createHTMLDocument() { var d = document.createElement('div'), b = document.createElement('body'); d.body = b; d.createElement = function (t) { return document.createElement(t); }; return d; } };
Document.prototype.fonts = { ready: Promise.resolve(), load() { return Promise.resolve([]); }, check() { return true; }, addEventListener() {} };
Object.assign(window, { Document: Document, HTMLDocument: Document, Element: Element, Text: Text, Comment: Comment, CharacterData: CharacterData, DocumentFragment: DocumentFragment, DOMTokenList: DOMTokenList, DOMRect: DOMRect, ShadowRoot: class ShadowRoot {}, NodeFilter: { SHOW_ALL: 4294967295, SHOW_ELEMENT: 1, SHOW_TEXT: 4 } });

var customs = {}, waitingFor = {}, building = null;
function upgrade(n) {
  var c = customs[n.localName];
  if (!c || n._custom) return;
  hide(n, '_custom', true);
  Object.setPrototypeOf(n, c.cls.prototype);
  building = n;
  try { new c.cls(); } catch (e) { report(e); }
  building = null;
  for (var a of c.cls.observedAttributes || []) if (n.hasAttribute(a) && n.attributeChangedCallback) n.attributeChangedCallback(a, null, n.getAttribute(a));
}
function arrived(n) {
  if (n.nodeType !== 1 || !n.isConnected) return;
  for (var name in customs) {
    var list = n.localName === name ? [n] : [];
    for (var k of list.concat(n.querySelectorAll(name))) { upgrade(k); if (k.connectedCallback) try { k.connectedCallback(); } catch (e) { report(e); } }
  }
}
window.customElements = {
  define(name, cls) { customs[name] = { cls: cls }; hide(cls.prototype, '_tag', name); if (ready !== 'loading' || document.body) for (var n of document.querySelectorAll(name)) arrived(n); if (waitingFor[name]) waitingFor[name].forEach(function (f) { f(cls); }); },
  get(name) { return customs[name] && customs[name].cls; },
  whenDefined(name) { return customs[name] ? Promise.resolve(customs[name].cls) : new Promise(function (ok) { (waitingFor[name] = waitingFor[name] || []).push(ok); }); },
  upgrade() {}
};
N.construct = function (self) { if (building) return building; var n = N.make(1, self._tag || 'div'); hide(n, '_custom', true); Object.setPrototypeOf(n, Object.getPrototypeOf(self)); return n; };

class URLSearchParams {
  constructor(init) {
    hide(this, '_list', []);
    if (typeof init === 'string') for (var part of init.replace(/^\?/, '').split('&')) { if (!part) continue; var eq = part.indexOf('='), dec = function (s) { s = s.replace(/\+/g, ' '); try { return decodeURIComponent(s); } catch (e) { return s; } }; this._list.push([dec(eq < 0 ? part : part.slice(0, eq)), eq < 0 ? '' : dec(part.slice(eq + 1))]); }
    else if (init && typeof init[Symbol.iterator] === 'function') for (var p of init) this._list.push([String(p[0]), String(p[1])]);
    else if (init) for (var k of Object.keys(init)) this._list.push([k, String(init[k])]);
  }
  _done() { if (this._url) this._url._query(this.toString()); }
  get(k) { for (var p of this._list) if (p[0] === k) return p[1]; return null; }
  getAll(k) { return this._list.filter(function (p) { return p[0] === k; }).map(function (p) { return p[1]; }); }
  has(k) { return this.get(k) !== null; }
  append(k, v) { this._list.push([String(k), String(v)]); this._done(); }
  set(k, v) { for (var p of this._list) if (p[0] === k) { p[1] = String(v); this._list = this._list.filter(function (q) { return q === p || q[0] !== k; }); this._done(); return; } this.append(k, v); }
  delete(k) { this._list = this._list.filter(function (p) { return p[0] !== k; }); this._done(); }
  sort() { this._list.sort(function (a, b) { return a[0] < b[0] ? -1 : a[0] > b[0] ? 1 : 0; }); this._done(); }
  forEach(f) { this._list.forEach(function (p) { f(p[1], p[0], this); }, this); }
  keys() { return this._list.map(function (p) { return p[0]; })[Symbol.iterator](); }
  values() { return this._list.map(function (p) { return p[1]; })[Symbol.iterator](); }
  entries() { return this._list.slice()[Symbol.iterator](); }
  [Symbol.iterator]() { return this.entries(); }
  toString() { return this._list.map(function (p) { return formEncode(p[0]) + '=' + formEncode(p[1]); }).join('&'); }
}
function formEncode(s) { return encodeURIComponent(s).replace(/%20/g, '+').replace(/[!'()~]/g, function (c) { return '%' + c.charCodeAt(0).toString(16).toUpperCase(); }); }
class URL {
  constructor(u, base) { var h = N.join(String(u), base === undefined ? '' : String(base)); if (!/^[a-z][a-z0-9+.-]*:/i.test(h)) throw new TypeError('"' + u + '" is not a proper address'); this._set(h); }
  _set(h) {
    var m = /^([a-z][a-z0-9+.-]*:)(?:\/\/([^\/?#]*))?([^?#]*)(\?[^#]*)?(#.*)?$/i.exec(h), at = m[2] === undefined ? '' : m[2].split('@').pop(), hp = /^(.*?)(?::(\d*))?$/.exec(at);
    hide(this, '_p', { protocol: m[1].toLowerCase(), web: m[2] !== undefined, hostname: hp[1].toLowerCase(), port: hp[2] || '', pathname: m[3] || (m[2] !== undefined ? '/' : ''), search: m[4] === '?' ? '' : m[4] || '', hash: m[5] === '#' ? '' : m[5] || '' });
    if ((this._p.protocol === 'https:' && this._p.port === '443') || (this._p.protocol === 'http:' && this._p.port === '80')) this._p.port = '';
    hide(this, '_s', null);
  }
  _query(q) { this._p.search = q ? '?' + q : ''; }
  get searchParams() { if (!this._s) { this._s = new URLSearchParams(this._p.search); hide(this._s, '_url', this); } return this._s; }
  get host() { return this._p.hostname + (this._p.port ? ':' + this._p.port : ''); }
  set host(v) { var b = String(v).split(':'); this._p.hostname = b[0]; this._p.port = b[1] || ''; }
  get origin() { return this._p.web ? this._p.protocol + '//' + this.host : 'null'; }
  get href() { var p = this._p; return p.protocol + (p.web ? '//' + this.host : '') + p.pathname + p.search + p.hash; }
  set href(v) { this._set(N.join(String(v), '')); }
  get username() { return ''; }
  get password() { return ''; }
  toString() { return this.href; }
  toJSON() { return this.href; }
  static canParse(u, b) { try { new URL(u, b); return true; } catch (e) { return false; } }
  static createObjectURL() { return 'blob:none'; }
  static revokeObjectURL() {}
}
['protocol', 'hostname', 'port', 'pathname', 'search', 'hash'].forEach(function (k) {
  Object.defineProperty(URL.prototype, k, { configurable: true, get() { return this._p[k]; }, set(v) { v = String(v); if (k === 'search') { v = v && v[0] !== '?' ? '?' + v : v; hide(this, '_s', null); } if (k === 'hash') v = v && v[0] !== '#' ? '#' + v : v; if (k === 'protocol' && v.slice(-1) !== ':') v += ':'; if (k === 'pathname' && v[0] !== '/') v = '/' + v; this._p[k] = v; } });
});
window.URL = window.webkitURL = URL;
window.URLSearchParams = URLSearchParams;

var location = { assign(u) { N.go(String(u), false); }, replace(u) { N.go(String(u), true); }, reload() { N.go('', true); }, toString() { return this.href; } };
Object.defineProperty(location, 'href', { enumerable: true, get() { return N.url(); }, set(v) { N.go(String(v), false); } });
['protocol', 'host', 'hostname', 'port', 'pathname', 'search', 'hash', 'origin'].forEach(function (k) {
  Object.defineProperty(location, k, { enumerable: true, get() { return new URL(N.url())[k]; }, set(v) { if (k === 'hash') { N.go('#' + String(v).replace(/^#/, ''), false); return; } var u = new URL(N.url()); u[k] = v; N.go(u.href, false); } });
});
window.location = location;
window.history = {
  scrollRestoration: 'auto', get length() { return N.entries(); }, get state() { var s = N.state(); return s ? JSON.parse(s) : null; },
  pushState(s, t, u) { N.push(JSON.stringify(s === undefined ? null : s), u === undefined || u === null ? '' : String(u), false); },
  replaceState(s, t, u) { N.push(JSON.stringify(s === undefined ? null : s), u === undefined || u === null ? '' : String(u), true); },
  go(n) { N.back(n || 0); }, back() { N.back(-1); }, forward() { N.back(1); }
};

class Headers {
  constructor(init) { hide(this, '_h', {}); if (init instanceof Headers) init.forEach((v, k) => { this._h[k] = v; }); else if (Array.isArray(init)) for (var p of init) this.append(p[0], p[1]); else if (init) for (var k of Object.keys(init)) this.append(k, init[k]); }
  append(k, v) { k = String(k).toLowerCase(); this._h[k] = k in this._h ? this._h[k] + ', ' + v : String(v); }
  set(k, v) { this._h[String(k).toLowerCase()] = String(v); }
  get(k) { k = String(k).toLowerCase(); return k in this._h ? this._h[k] : null; }
  has(k) { return String(k).toLowerCase() in this._h; }
  delete(k) { delete this._h[String(k).toLowerCase()]; }
  forEach(f) { for (var k of Object.keys(this._h)) f(this._h[k], k, this); }
  keys() { return Object.keys(this._h)[Symbol.iterator](); }
  entries() { return Object.entries(this._h)[Symbol.iterator](); }
  [Symbol.iterator]() { return this.entries(); }
}
class AbortSignal extends EventTarget { constructor() { super(); this.aborted = false; this.reason = undefined; this.onabort = null; } throwIfAborted() { if (this.aborted) throw this.reason; } }
class AbortController { constructor() { this.signal = new AbortSignal(); } abort(why) { if (this.signal.aborted) return; this.signal.aborted = true; this.signal.reason = why || DOMException('the request was stopped', 'AbortError'); this.signal.dispatchEvent(new Event('abort')); } }
class Blob { constructor(parts, how) { hide(this, '_t', (parts || []).map(function (p) { return p instanceof Blob ? p._t : String(p); }).join('')); this.type = (how && how.type) || ''; this.size = this._t.length; } text() { return Promise.resolve(this._t); } slice(a, b, t) { return new Blob([this._t.slice(a, b)], { type: t }); } }
class FormData {
  constructor(form, by) { hide(this, '_list', form ? N.fields(form, by || null) : []); }
  append(k, v) { this._list.push([String(k), String(v)]); }
  set(k, v) { this.delete(k); this.append(k, v); }
  get(k) { for (var p of this._list) if (p[0] === k) return p[1]; return null; }
  getAll(k) { return this._list.filter(function (p) { return p[0] === k; }).map(function (p) { return p[1]; }); }
  has(k) { return this.get(k) !== null; }
  delete(k) { this._list = this._list.filter(function (p) { return p[0] !== k; }); }
  forEach(f) { this._list.forEach(function (p) { f(p[1], p[0], this); }, this); }
  entries() { return this._list.slice()[Symbol.iterator](); }
  keys() { return this._list.map(function (p) { return p[0]; })[Symbol.iterator](); }
  [Symbol.iterator]() { return this.entries(); }
}
class Body {
  _take() { this.bodyUsed = true; return Promise.resolve(this._b || ''); }
  text() { return this._take(); }
  json() { return this._take().then(JSON.parse); }
  blob() { return this._take().then(t => new Blob([t], { type: this.headers.get('content-type') || '' })); }
  formData() { return this._take().then(function (t) { var f = new FormData(); new URLSearchParams(t).forEach(function (v, k) { f.append(k, v); }); return f; }); }
}
class Response extends Body {
  constructor(body, how) { super(); how = how || {}; hide(this, '_b', body === undefined || body === null ? '' : String(body)); this.status = how.status === undefined ? 200 : how.status; this.statusText = how.statusText || ''; this.ok = this.status >= 200 && this.status < 300; this.headers = new Headers(how.headers); this.url = how.url || ''; this.redirected = false; this.type = 'basic'; this.bodyUsed = false; this.body = null; }
  clone() { return new Response(this._b, this); }
  static json(v, how) { return new Response(JSON.stringify(v), Object.assign({ headers: { 'content-type': 'application/json' } }, how)); }
  static error() { return new Response('', { status: 0 }); }
}
class Request extends Body {
  constructor(u, how) { super(); how = how || {}; var old = u instanceof Request ? u : null; this.url = old ? old.url : N.join(String(u)); this.method = (how.method || (old && old.method) || 'GET').toUpperCase(); this.headers = new Headers(how.headers || (old && old.headers)); this.signal = how.signal || (old && old.signal) || null; hide(this, '_raw', how.body !== undefined ? how.body : old ? old._raw : null); this.credentials = how.credentials || 'same-origin'; this.mode = how.mode || 'cors'; hide(this, '_b', this._raw === null ? '' : String(this._raw)); }
  clone() { return new Request(this); }
}
Object.assign(window, { Headers: Headers, AbortController: AbortController, AbortSignal: AbortSignal, Blob: Blob, File: Blob, FormData: FormData, Response: Response, Request: Request });

var pending = {}, lastId = 0;
function packBody(body, headers) {
  if (body === null || body === undefined) return null;
  var kind = null;
  if (body instanceof URLSearchParams) { body = body.toString(); kind = 'application/x-www-form-urlencoded;charset=UTF-8'; }
  else if (body instanceof FormData) {
    var mark = '----GammaForm' + Math.random().toString(36).slice(2);
    kind = 'multipart/form-data; boundary=' + mark;
    body = body._list.map(function (p) { return '--' + mark + '\r\nContent-Disposition: form-data; name="' + p[0].replace(/"/g, '%22') + '"\r\n\r\n' + p[1] + '\r\n'; }).join('') + '--' + mark + '--\r\n';
  }
  else if (body instanceof Blob) { kind = body.type || null; body = body._t; }
  else { body = String(body); kind = 'text/plain;charset=UTF-8'; }
  if (kind && !headers.has('content-type')) headers.set('content-type', kind);
  return body;
}
function send(method, url, headers, body, done) {
  var id = ++lastId, lines = '', type = '';
  headers.forEach(function (v, k) { if (k === 'content-type') type = v; else if (!/^(host|cookie|origin|connection|content-length|transfer-encoding|referer|user-agent|accept-encoding)$/.test(k) && /^[\w-]+$/.test(k)) lines += k + ': ' + String(v).replace(/[\r\n]/g, ' ') + '\r\n'; });
  pending[id] = done;
  N.send(id, method, N.join(url), lines, type, body);
  return id;
}
window.fetch = function (u, how) {
  return new Promise(function (ok, fail) {
    var r = new Request(u, how);
    if (r.signal && r.signal.aborted) { fail(r.signal.reason); return; }
    var body = packBody(r._raw, r.headers), id = send(r.method, r.url, r.headers, body, function (status, url, type, text) {
      if (!status) { fail(new TypeError('Failed to fetch: ' + text)); return; }
      ok(new Response(text, { status: status, url: url, headers: { 'content-type': type } }));
    });
    if (r.signal) r.signal.addEventListener('abort', function () { if (pending[id]) { delete pending[id]; fail(r.signal.reason); } });
  });
};
class XMLHttpRequest extends EventTarget {
  constructor() { super(); this.readyState = 0; this.status = 0; this.statusText = ''; this.responseText = ''; this.responseType = ''; this.responseURL = ''; this.timeout = 0; this.withCredentials = false; this.upload = new EventTarget(); hide(this, '_h', new Headers()); }
  open(method, url, async) { if (async === false) throw DOMException('this browser only does asynchronous requests', 'NotSupportedError'); this._method = String(method).toUpperCase(); this._url = String(url); this._h = new Headers(); this._state(1); }
  setRequestHeader(k, v) { this._h.append(k, v); }
  getResponseHeader(k) { return String(k).toLowerCase() === 'content-type' ? this._type || null : null; }
  getAllResponseHeaders() { return this._type ? 'content-type: ' + this._type + '\r\n' : ''; }
  overrideMimeType() {}
  _state(n) { this.readyState = n; this.dispatchEvent(new Event('readystatechange')); }
  send(body) {
    this._id = send(this._method, this._url, this._h, packBody(body, this._h), (status, url, type, text) => {
      this.status = status; this.statusText = status === 200 ? 'OK' : ''; this.responseURL = url; this._type = type; this.responseText = status ? text : '';
      if (status) { this._state(2); this._state(3); }
      this._state(4);
      this.dispatchEvent(new ProgressEvent(status ? 'load' : 'error', { loaded: this.responseText.length }));
      this.dispatchEvent(new ProgressEvent('loadend'));
    });
  }
  abort() { if (pending[this._id]) { delete pending[this._id]; this.readyState = 0; this.dispatchEvent(new ProgressEvent('abort')); } }
  get response() { if (this.responseType === 'json') { try { return JSON.parse(this.responseText); } catch (e) { return null; } } if (this.responseType === 'blob') return new Blob([this.responseText]); return this.responseText; }
  get responseXML() { return null; }
}
Object.assign(XMLHttpRequest, { UNSENT: 0, OPENED: 1, HEADERS_RECEIVED: 2, LOADING: 3, DONE: 4 });
Object.assign(XMLHttpRequest.prototype, { UNSENT: 0, OPENED: 1, HEADERS_RECEIVED: 2, LOADING: 3, DONE: 4 });
window.XMLHttpRequest = XMLHttpRequest;

Object.setPrototypeOf(window, EventTarget.prototype);
['addEventListener', 'removeEventListener', 'dispatchEvent'].forEach(function (k) { hide(window, k, EventTarget.prototype[k].bind(window)); });
window.window = window.self = window.top = window.parent = window.frames = window;
document = window.document = N.document(Document.prototype);
window.name = '';
window.localStorage = N.storage(0, { getItem(k) { return N.item(0, String(k)); }, setItem(k, v) { if (!N.setItem(0, String(k), String(v))) throw DOMException('the storage for this site is full', 'QuotaExceededError'); }, removeItem(k) { N.setItem(0, String(k), null); }, clear() { N.setItem(0, null, null); }, key(i) { return N.itemKeys(0)[i] || null; }, get length() { return N.itemKeys(0).length; } });
window.sessionStorage = N.storage(1, { getItem(k) { return N.item(1, String(k)); }, setItem(k, v) { if (!N.setItem(1, String(k), String(v))) throw DOMException('the storage for this site is full', 'QuotaExceededError'); }, removeItem(k) { N.setItem(1, String(k), null); }, clear() { N.setItem(1, null, null); }, key(i) { return N.itemKeys(1)[i] || null; }, get length() { return N.itemKeys(1).length; } });
var started = Date.now();
window.performance = { now() { return Date.now() - started; }, timeOrigin: started, timing: { navigationStart: started }, mark() {}, measure() {}, getEntriesByType() { return []; }, getEntriesByName() { return []; } };
window.navigator = { userAgent: 'Mozilla/5.0 (Gamma 2) Gamma2/1.0', appName: 'Netscape', appVersion: '5.0 (Gamma 2)', platform: 'Gamma 2', vendor: '', product: 'Gecko', language: 'en-US', languages: ['en-US', 'en'], onLine: true, cookieEnabled: true, hardwareConcurrency: 1, maxTouchPoints: 0, doNotTrack: '1', plugins: [], mimeTypes: [], javaEnabled() { return false; }, sendBeacon() { return false; } };
Object.defineProperties(window, {
  innerWidth: { configurable: true, get() { return N.view()[0]; } }, innerHeight: { configurable: true, get() { return N.view()[1]; } }, outerWidth: { configurable: true, get() { return N.view()[0]; } }, outerHeight: { configurable: true, get() { return N.view()[1]; } },
  scrollY: { configurable: true, get() { return N.scroll(); } }, pageYOffset: { configurable: true, get() { return N.scroll(); } }, scrollX: { configurable: true, value: 0 }, pageXOffset: { configurable: true, value: 0 }
});
var view = N.view();
window.screen = { width: view[4], height: view[5], availWidth: view[4], availHeight: view[5], colorDepth: 24, pixelDepth: 24, orientation: { type: 'landscape-primary', angle: 0, addEventListener() {} } };
window.devicePixelRatio = 1;
window.scrollTo = window.scroll = function (x, y) { if (x && typeof x === 'object') y = x.top; if (y !== undefined) N.setScroll(Number(y) || 0); };
window.scrollBy = function (x, y) { if (x && typeof x === 'object') y = x.top || 0; window.scrollTo(0, N.scroll() + (Number(y) || 0)); };
window.alert = function (s) { N.alert(str(s)); };
window.confirm = function (s) { N.alert('The page asked: ' + str(s) + ' (answered No: this browser cannot stop a script to ask)'); return false; };
window.prompt = function () { return null; };
window.print = window.focus = window.blur = window.stop = window.close = function () {};
window.open = function (u) { if (u) N.open(N.join(String(u))); return null; };
window.postMessage = function (data) { setTimeout(function () { window.dispatchEvent(new MessageEvent('message', { data: data, origin: location.origin, source: window })); }, 0); };
window.requestAnimationFrame = function (f) { return setTimeout(function () { f(performance.now()); }, 16); };
window.cancelAnimationFrame = window.cancelIdleCallback = function (id) { clearTimeout(id); };
window.requestIdleCallback = function (f) { return setTimeout(function () { f({ didTimeout: false, timeRemaining() { return 10; } }); }, 1); };
window.getSelection = function () { return { rangeCount: 0, isCollapsed: true, toString() { return ''; }, removeAllRanges() {}, addRange() {}, getRangeAt() { return document.createRange(); } }; };
window.matchMedia = function (q) { var m = new EventTarget(); m.media = String(q); m.matches = N.media(m.media); m.addListener = m.removeListener = function () {}; return m; };
window.getComputedStyle = function (n) { return N.computed(n, { getPropertyValue(k) { return N.css(n, dashed(k)); } }); };
window.CSS = { supports(a, b) { return false; }, escape(s) { return String(s).replace(/[^\w-]/g, '\\$&'); } };
window.structuredClone = window.structuredClone || function (v) { return v === undefined ? v : JSON.parse(JSON.stringify(v)); };
window.crypto = { getRandomValues(a) { for (var i = 0; i < a.length; i++) a[i] = N.random(); return a; }, randomUUID() { var h = ''; for (var i = 0; i < 16; i++) { var b = N.random() & 255; if (i === 6) b = b & 15 | 64; if (i === 8) b = b & 63 | 128; h += (b + 256).toString(16).slice(1) + (i === 3 || i === 5 || i === 7 || i === 9 ? '-' : ''); } return h; } };
window.DOMParser = class DOMParser { parseFromString(s) { var d = document.createElement('div'); d.innerHTML = s; d.body = d; d.documentElement = d; d.getElementById = function (id) { return d.querySelector('#' + id); }; return d; } };
window.XMLSerializer = class XMLSerializer { serializeToString(n) { return N.html(n, true); } };

N.protos = { 1: HTMLElement.prototype, 3: Text.prototype, 8: Comment.prototype, 9: Document.prototype, 11: DocumentFragment.prototype, tags: made };
N.fire = function (target, type, kind, init) {
  var C = window[kind] || Event, e = new C(type, init);
  e.isTrusted = true;
  return target.dispatchEvent(e);
};
N.tell = function (what, a, b) {
  if (what === 'ready') { ready = 'interactive'; document.dispatchEvent(new Event('readystatechange')); document.dispatchEvent(new Event('DOMContentLoaded', { bubbles: true })); window.dispatchEvent(new Event('DOMContentLoaded')); for (var t in customs) for (var n of document.querySelectorAll(t)) arrived(n); }
  else if (what === 'load') { ready = 'complete'; document.dispatchEvent(new Event('readystatechange')); window.dispatchEvent(new Event('load')); var b0 = document.body, f = b0 && inlineHandler(b0, 'load'); if (f) guarded(window, f, new Event('load')); window.dispatchEvent(new PageTransitionEvent('pageshow')); }
  else if (what === 'scroll') { document.dispatchEvent(new Event('scroll', { bubbles: true })); look(); }
  else if (what === 'resize') { window.dispatchEvent(new Event('resize')); look(); }
  else if (what === 'hash') window.dispatchEvent(new HashChangeEvent('hashchange', { oldURL: a, newURL: b }));
  else if (what === 'pop') window.dispatchEvent(new PopStateEvent('popstate', { state: window.history.state }));
};
N.done = function (id, status, url, type, body) { var f = pending[id]; delete pending[id]; if (f) f(status, url, type, body); };
})(globalThis, __native);
delete globalThis.__native;
