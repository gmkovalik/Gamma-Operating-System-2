let passed = 0, failed = 0;
function same(a, b) {
  if (Object.is(a, b)) return true;
  if (typeof a !== 'object' || typeof b !== 'object' || !a || !b) return false;
  if (Array.isArray(a) !== Array.isArray(b)) return false;
  const ka = Object.keys(a), kb = Object.keys(b);
  return ka.length === kb.length && ka.every(k => same(a[k], b[k]));
}
function eq(name, got, want) {
  if (same(got, want)) { passed++; return; }
  failed++;
  console.log('FAIL', name, 'got', got, 'want', want);
}
function throws(name, fn, type) {
  try { fn(); } catch (e) { if (e instanceof type) { passed++; return; } failed++; console.log('FAIL', name, 'threw', String(e)); return; }
  failed++;
  console.log('FAIL', name, 'did not throw');
}

eq('arith', 1 + 2 * 3 - 4 / 2, 5);
eq('exp', 2 ** 3 ** 2, 512);
eq('mod', [-5 % 3, 5.5 % 2], [-2, 1.5]);
eq('bits', [5 & 3, 5 | 3, 5 ^ 3, ~5, 1 << 31, -1 >>> 0, -8 >> 1], [1, 7, 6, -6, -2147483648, 4294967295, -4]);
eq('concat', 1 + '2' + 3, '123');
eq('coerce', ['5' * '2', +'', +' 12 ', +'x', null + 1, undefined + 1, true + 1], [10, 0, 12, NaN, 1, NaN, 2]);
eq('loose', [1 == '1', null == undefined, null == 0, NaN == NaN, [1] == 1], [true, true, false, false, true]);
eq('typeof', [typeof 1, typeof 'a', typeof undefined, typeof null, typeof {}, typeof eq, typeof Symbol(), typeof nope], ['number', 'string', 'undefined', 'object', 'object', 'function', 'symbol', 'undefined']);
eq('nullish', [null ?? 1, 0 ?? 1, 0 || 1, 1 && 2], [1, 0, 1, 2]);
eq('opt', [undefined?.x, ({ a: { b: 2 } }).a?.b, null?.x.y.z, ({}).f?.()], [undefined, 2, undefined, undefined]);
{ let a = null; a ??= 5; let b = 1; b ||= 7; let c = 1; c &&= 9; eq('logassign', [a, b, c], [5, 1, 9]); }

{ const [a, , b = 7, ...r] = [1, 2, undefined, 4, 5]; eq('arrpat', [a, b, r], [1, 7, [4, 5]]); }
{ const { x, y: { z = 3 } = {}, ...rest } = { x: 1, p: 5, q: 6 }; eq('objpat', [x, z, rest], [1, 3, { p: 5, q: 6 }]); }
{ let a = 1, b = 2; [a, b] = [b, a]; eq('swap', [a, b], [2, 1]); }
eq('defaults', ((a, b = a + 1, ...c) => [a, b, c])(1), [1, 2, []]);
eq('spread', [...'abc', ...[1, 2], ...new Set([3, 3, 4])], ['a', 'b', 'c', 1, 2, 3, 4]);
eq('objspread', { a: 1, ...{ a: 2, b: 3 }, ['c' + 1]: 4 }, { a: 2, b: 3, c1: 4 });
eq('template', `a${1 + 1}b${`n${'x'}`}`, 'a2bnx');
function tag(s, ...v) { return s.raw.join('|') + v.join(','); }
eq('tagged', tag`a${1}\n${2}c`, 'a|\\n|c1,2');

{ const fs = []; for (let i = 0; i < 3; i++) fs.push(() => i); eq('letloop', fs.map(f => f()), [0, 1, 2]); }
{ var fs2 = []; for (var i = 0; i < 3; i++) fs2.push(() => i); eq('varloop', fs2.map(f => f()), [3, 3, 3]); }
{ const r = []; outer: for (let i = 0; i < 3; i++) for (let j = 0; j < 3; j++) { if (j == 1) continue outer; if (i == 2) break outer; r.push(i * 10 + j); } eq('labels', r, [0, 10]); }
{ const r = []; for (const k in { a: 1, b: 2 }) r.push(k); for (const v of [7, 8]) r.push(v); eq('forin/of', r, ['a', 'b', 7, 8]); }
{ let n = 0; do { n++; if (n == 3) continue; } while (n < 5); eq('dowhile', n, 5); }
function sw(x) { switch (x) { case 1: return 'one'; case 2: case 3: x += 10; default: return 'd' + x; case 9: return 'nine'; } }
eq('switch', [1, 2, 9, 5].map(sw), ['one', 'd12', 'nine', 'd5']);
eq('hoist', hoisted(), 'ok'); function hoisted() { return 'ok'; }
throws('tdz', () => { zz; let zz = 1; }, ReferenceError);
throws('const', () => { const q = 1; q = 2; }, TypeError);
throws('undef', () => missingVariable, ReferenceError);
throws('nullprop', () => null.x, TypeError);
throws('notfn', () => ({}).f(), TypeError);
throws('recursion', () => { (function f() { f(); })(); }, RangeError);

function fin() { try { return 'try'; } finally { fin.ran = true; } }
eq('finally', [fin(), fin.ran], ['try', true]);
function fin2() { for (;;) { try { return 1; } finally { break; } } return 2; }
eq('finally override', fin2(), 2);
eq('catch', (() => { try { throw { a: 1 }; } catch ({ a }) { return a; } })(), 1);
eq('rethrow', (() => { try { try { throw 1; } finally { } } catch (e) { return e; } })(), 1);

class A { #p = 1; static s = 5; x = this.#p + 1; constructor(v) { this.v = v; } get p() { return this.#p; } set p(v) { this.#p = v; } m() { return 'A' + this.v; } static make() { return new this(9); } }
class B extends A { y = this.x * 2; constructor() { super(3); } m() { return 'B' + super.m(); } get [Symbol.toStringTag]() { return 'Bee'; } }
{ const b = new B(); b.p = 42; eq('class', [b.m(), b.x, b.y, b.p, A.s, B.s, B.make().v, b instanceof A, String(b)], ['BA3', 2, 4, 42, 5, 5, 3, true, '[object Bee]']); eq('private hidden', Object.keys(b), ['x', 'v', 'y']); }
throws('ctor call', () => A(), TypeError);
class E2 extends Error { constructor(m) { super(m); this.name = 'E2'; } }
{ const e = new E2('hi'); eq('error subclass', [e instanceof E2, e instanceof Error, String(e), e.message], [true, true, 'E2: hi', 'hi']); }
class L extends Array { last() { return this[this.length - 1]; } }
{ const l = new L(); l.push(1, 2); eq('array subclass', [l.last(), l.length, Array.isArray(l)], [2, 2, true]); }
eq('accessor', (() => { const o = { _v: 1, get v() { return this._v; }, set v(x) { this._v = x * 2; } }; o.v = 4; return o.v; })(), 8);
eq('new.target', (() => { function F() { this.t = new.target === F; } return new F().t; })(), true);
eq('arguments', (function () { return arguments.length + arguments[1]; })(1, 5, 3), 8);
eq('bind', (function (a, b) { return this.q + a + b; }).bind({ q: 1 }, 2)(3), 6);
eq('closure', (() => { let c = 0; const inc = () => ++c; inc(); inc(); return c; })(), 2);
eq('comma', (1, 2, 3), 3);
eq('in/delete', (() => { const o = { a: 1 }; const r = ['a' in o]; delete o.a; r.push('a' in o); return r; })(), [true, false]);
eq('asi', (() => { let a = 1
  let b = a
  ++b
  return [a, b] })(), [1, 2]);
eq('numbers', [0x1f, 0b101, 0o17, 1_000, .5, 5., 1e3], [31, 5, 15, 1000, 0.5, 5, 1000]);
eq('escapes', ['\x41B\u{43}\n'.length, '\u{1F600}'.length], [4, 2]);

function* g() { const x = yield 1; try { yield x * 2; } finally { g.done = true; } return 5; }
{ const it = g(); eq('gen', [it.next(), it.next(21), it.return(7), it.next()], [{ value: 1, done: false }, { value: 42, done: false }, { value: 7, done: true }, { value: undefined, done: true }]); eq('gen finally', g.done, true); }
function* d() { const r = yield* inner(); yield r; } function* inner() { yield 'a'; return 'b'; }
eq('yield*', [...d()], ['a', 'b']);
{ const it = g(); it.next(); let e; try { it.throw(new Error('x')); } catch (x) { e = x.message; } eq('gen throw', e, 'x'); }
{ const o = { *[Symbol.iterator]() { for (let i = 0; i < 3; i++) yield i; } }; eq('iterable', [...o], [0, 1, 2]); }
{ let closed = false; const o = { [Symbol.iterator]() { return { next: () => ({ value: 1, done: false }), return() { closed = true; return {}; } }; } }; for (const x of o) break; eq('iter close', closed, true); }
eq('getter in destructure', (() => { const { length } = 'hello'; return length; })(), 5);
eq('eval', [eval('1+1'), new Function('a', 'b', 'return a*b')(3, 4)], [2, 12]);
throws('syntax', () => eval('let let = 1 +'), SyntaxError);

const log = [];
setTimeout(() => log.push('t2'), 10);
setTimeout((a) => log.push('t1' + a), 0, 'x');
Promise.resolve().then(() => log.push('m1')).then(() => log.push('m2'));
(async () => { log.push('a1'); await null; log.push('a2'); try { await Promise.reject(new Error('r')); } catch (e) { log.push(e.message); } return 'ret'; })().then(v => log.push(v));
log.push('sync');
const wait = (ms, v) => new Promise(r => setTimeout(r, ms, v));
(async () => {
  eq('all', await Promise.all([1, wait(5, 2), Promise.resolve(3)]), [1, 2, 3]);
  eq('race', await Promise.race([wait(20, 'slow'), wait(2, 'fast')]), 'fast');
  eq('settled', await Promise.allSettled([1, Promise.reject(2)]), [{ status: 'fulfilled', value: 1 }, { status: 'rejected', reason: 2 }]);
  eq('any', await Promise.any([Promise.reject(1), wait(1, 'ok')]), 'ok');
  eq('any fails', await Promise.any([Promise.reject(1)]).catch(e => [e.constructor.name, e.errors]), ['AggregateError', [1]]);
  eq('finally p', await Promise.resolve(4).finally(() => 9), 4);
  eq('thenable', await { then(r) { r('T'); } }, 'T');
  let sum = 0; for await (const x of [wait(1, 1), 2]) sum += x; eq('for await', sum, 3);
  await wait(30);
  eq('order', log, ['a1', 'sync', 'm1', 'a2', 'm2', 'r', 'ret', 't1x', 't2']);
  console.log(`language: ${passed} passed, ${failed} failed`);
})();
(function () {
  var t = `a${1}b`; console.log('a b'.split(/\s+/).length, /[)(]/.test('('), (x => x + 1)(2), ((a, b = /\)/) => b.test(a))(')'));
  new Promise(function (ok) { ok(/^x$/.test('x') + ' ' + (/a/ instanceof RegExp)); }).then(v => console.log('regex in promise', v));
  try { new Map(5); } catch (e) { console.log(/q/.test('q'), Object.getPrototypeOf(/q/) === RegExp.prototype); }
})();
