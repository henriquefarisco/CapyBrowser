/*
 * tests/test_js2_bytecode.c — Wave 8 CapyJS 2.0 bytecode compiler & stack VM
 * correctness, short-circuiting, GC safety, fallback, and speedup benchmarks.
 */
#define _POSIX_C_SOURCE 199309L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "capy_js2.h"
#include "capy_js2_bc.h"
#include "dom.h"

static struct capy_dom_doc g_dom;
static struct j2_vm g_vm;
static int g_failures = 0;

#define CHECK(cond, msg)                                                      \
  do {                                                                        \
    if (!(cond)) {                                                            \
      fprintf(stderr, "FAIL: %s (%s:%d)\n", (msg), __FILE__, __LINE__);       \
      g_failures++;                                                           \
    }                                                                         \
  } while (0)

static void *h_alloc(void *ctx, size_t n) { (void)ctx; return calloc(1u, n ? n : 1u); }
static void h_free(void *ctx, void *p, size_t n) { (void)n; (void)ctx; free(p); }

static double now_ms(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1000000.0;
}

static void init_vm(void) {
  struct j2_hooks hk;
  memset(&hk, 0, sizeof(hk));
  hk.alloc = h_alloc;
  hk.free = h_free;
  CHECK(capy_html_parse_mode("<div></div>", 11u, &g_dom, 1) == CAPY_DOM_OK, "dom parse");
  CHECK(j2_init(&g_vm, &g_dom, "https://bc.local/", &hk) == 0, "vm init");
}

static void test_semantics_and_fallback(void) {
  const char *code =
      "let hits = 0;"
      "function boom(v) { hits = hits + 1; return v; }"
      "function logic_test() {"
      "  let r0 = false && boom(1);"
      "  let r1 = true || boom(2);"
      "  let r2 = 0 ?? boom(3);"
      "  let r3 = null ?? boom(4);"
      "  let r4 = true ? boom(5) : boom(6);"
      "  let r5 = false ? boom(7) : boom(8);"
      "  let a = 0; a &&= boom(9);"
      "  let b = 5; b ||= boom(10);"
      "  let c = 0; c ?\?= boom(11);"
      "  let d = 1; d &&= boom(12);"
      "  let e = 0; e ||= boom(13);"
      "  let g = null; g ?\?= boom(14);"
      "  let k = 0; let i = 0;"
      "  while (i < 10) { i = i + 1; if (i === 3) continue; if (i === 8) break; k = k + i; }"
      "  let m = 0; do { m = m + 2; } while (m < 6);"
      "  let outer = 10; { let outer = 99; k = k + outer; }"
      "  return [hits, r0, r1, r2, r3, r4, r5, a, b, c, d, e, g, k, m, outer].join(',');"
      "}"
      "function arr_obj_test(n) {"
      "  let arr = [];"
      "  let obj = { sum: 0, tag: 'ok' };"
      "  for (let i = 0; i < n; i++) {"
      "    arr[i] = (i * 2) + 1;"
      "  }"
      "  for (let i = 0; i < arr.length; i++) {"
      "    obj.sum = obj.sum + arr[i];"
      "  }"
      "  return obj.sum + ':' + obj.tag;"
      "}"
      "function fallback_try(x) {"
      "  try { if (x < 0) throw 'neg'; return x + 1; } catch (e) { return e; }"
      "}"
      "function fallback_label() { let s = 0; outer: for (let i = 0; i < 5; i++) { if (i === 3) break outer; s += i; } return s; }"
      "function bc_regex_tmpl(name, n) {"
      "  let re = /capy[0-9]+/i;"
      "  return `hi ${name}: ${n * 2} match=${re.test(name)} \\n!`;"
      "}"
      "function bc_opt_chain(o) {"
      "  let a = o?.nested?.val;"
      "  let b = o?.arr?.[1];"
      "  let c = o?.fn?.(10);"
      "  let d = o?.missing?.deep?.fn?.();"
      "  return [a, b, c, d].join(',');"
      "}"
      "function bc_modern_lit(x, k, src) {"
      "  let o = { x, [k]: 42, ...src, m(v) { return v + this.x; } };"
      "  let a = [1, ...src.nums, 9];"
      "  let sum3 = (p, q, r) => p + q + r;"
      "  let cs = sum3(...[10, 20, 30]);"
      "  return [o.x, o[k], o.tag, o.m(5), a.join('-'), cs].join('|');"
      "}"
      "function bc_for_in_of_mem() {"
      "  let obj = { a: 1, b: 2 };"
      "  let keys = [];"
      "  for (let k in obj) { keys.push(k); }"
      "  let vals = 0;"
      "  for (const v of [3, 4, 5]) { vals += v; }"
      "  let chars = '';"
      "  for (const ch of 'ok!') { chars += ch; }"
      "  let m = { a: 0, b: 5, c: null };"
      "  m.a &&= 99; m.b ||= 88; m.c ?\?= 77;"
      "  let arr = [0, 2]; arr[0] ||= 11; arr[1] &&= 22;"
      "  let t = (typeof neverDefinedVar) + ':' + (void (vals += 1));"
      "  return [keys.length, vals, chars, m.a, m.b, m.c, arr[0], arr[1], t].join(',');"
      "}"
      "function bc_def_rest(a = 10, b = a + 5, ...rest) {"
      "  return a + ':' + b + ':' + rest.length + ':' + (rest[0] ?? 0);"
      "}"
      "class W10Box {"
      "  constructor(v) { this.v = v; }"
      "  bump(d = 2) { this.v += d; return this.v; }"
      "  static tag() { return 'box'; }"
      "}"
      "function bc_class_test(x) {"
      "  let bx = new W10Box(x);"
      "  return W10Box.tag() + ':' + bx.bump() + ':' + bx.bump(5) + ':' + (bx instanceof W10Box);"
      "}"
      "function bc_try_test(x) {"
      "  let trace = '';"
      "  try {"
      "    trace += 'T';"
      "    if (x < 0) throw 'neg';"
      "    if (x === 0) return trace + ':R';"
      "  } catch (e) {"
      "    trace += ':' + e;"
      "  } finally {"
      "    trace += ':F';"
      "  }"
      "  return trace;"
      "}"
      "function bc_try_nested_ret() {"
      "  let out = 0;"
      "  try { try { return 42; } finally { out += 10; } } finally { out += 5; }"
      "}"
      "function bc_switch_test(v) {"
      "  let r = 0;"
      "  switch (v) {"
      "    case 1: r += 10; break;"
      "    case 2: r += 20;"
      "    case 3: r += 3; break;"
      "    default: r = 99;"
      "  }"
      "  return r;"
      "}"
      "function Counter(init) { this.n = init; }"
      "function bc_ops_test() {"
      "  let c = new Counter(5);"
      "  let a = [10, 20];"
      "  let p1 = c.n++;"
      "  let p2 = ++c.n;"
      "  c.n += 3;"
      "  let a1 = a[0]++;"
      "  let a2 = ++a[1];"
      "  a[0] *= 2;"
      "  c.tmp = 7;"
      "  let delOk = delete c.tmp;"
      "  let hasTmp = ('tmp' in c);"
      "  return [p1, p2, c.n, a1, a2, a[0], a[1], delOk, hasTmp, c instanceof Counter].join(',');"
      "}"
      "function make_adder(base) {"
      "  let n = base;"
      "  return (dx) => { n += dx; return n; };"
      "}"
      "function const_ok(n) { let s = 0; for (let i = 0; i < n; i++) { const c = i * 2; s = s + c; } return s; }"
      "function const_err() { const z = 1; z = 2; return z; }"
      "const arrow_add = x => x + 7;"
      "function fib(n) { if (n <= 1) return n; return fib(n - 1) + fib(n - 2); }";
  struct j2_val fv, rv, arg = j2_v_num(20.0);
  struct j2_fn *fn;

  init_vm();
  CHECK(j2_eval(&g_vm, code, strlen(code), NULL) == 0, "compile tests");

  CHECK(j2_env_get(g_vm.global_env, "logic_test", 10u, &fv) && fv.kind == J2_FN, "get logic_test");
  fn = (struct j2_fn *)fv.u.ptr;
  rv = j2_call(&g_vm, fv, j2_v_undef(), NULL, 0u);
  CHECK(fn->bc != NULL && fn->bc_tried == 1u, "logic_test compiled to bytecode");
  CHECK(rv.kind == J2_STR &&
        strcmp(((struct j2_str *)rv.u.ptr)->data,
               "6,false,true,0,4,5,8,0,5,0,12,13,14,124,6,10") == 0,
        "bytecode matches JS semantics (short-circuit/loops/break/continue/shadow)");

  CHECK(j2_env_get(g_vm.global_env, "arr_obj_test", 12u, &fv) && fv.kind == J2_FN, "get arr_obj_test");
  fn = (struct j2_fn *)fv.u.ptr;
  rv = j2_call(&g_vm, fv, j2_v_undef(), &arg, 1u);
  CHECK(fn->bc != NULL && fn->bc_tried == 1u, "arr_obj_test compiled to bytecode");
  CHECK(rv.kind == J2_STR && strcmp(((struct j2_str *)rv.u.ptr)->data, "400:ok") == 0,
        "array/object bytecode result");

  /* Wave 9b: try/catch/finally + throw compile to bytecode! */
  CHECK(j2_env_get(g_vm.global_env, "bc_try_test", 11u, &fv) && fv.kind == J2_FN, "get bc_try_test");
  fn = (struct j2_fn *)fv.u.ptr;
  arg = j2_v_num(-5.0);
  rv = j2_call(&g_vm, fv, j2_v_undef(), &arg, 1u);
  CHECK(fn->bc != NULL && fn->bc_tried == 1u, "try/catch/finally compiled to bytecode");
  CHECK(rv.kind == J2_STR && strcmp(((struct j2_str *)rv.u.ptr)->data, "T:neg:F") == 0,
        "try throw catch finally result");
  arg = j2_v_num(0.0);
  rv = j2_call(&g_vm, fv, j2_v_undef(), &arg, 1u);
  CHECK(rv.kind == J2_STR && strcmp(((struct j2_str *)rv.u.ptr)->data, "T:R") == 0,
        "try return runs finally without altering return value");
  arg = j2_v_num(1.0);
  rv = j2_call(&g_vm, fv, j2_v_undef(), &arg, 1u);
  CHECK(rv.kind == J2_STR && strcmp(((struct j2_str *)rv.u.ptr)->data, "T:F") == 0,
        "try normal path runs finally");

  CHECK(j2_env_get(g_vm.global_env, "bc_try_nested_ret", 17u, &fv) && fv.kind == J2_FN, "get nested ret");
  rv = j2_call(&g_vm, fv, j2_v_undef(), NULL, 0u);
  CHECK(rv.kind == J2_NUM && rv.u.n == 42.0, "nested try/finally return=42");

  /* switch/case/default/fallthrough compiled to bytecode. */
  CHECK(j2_env_get(g_vm.global_env, "bc_switch_test", 14u, &fv) && fv.kind == J2_FN, "get switch");
  fn = (struct j2_fn *)fv.u.ptr;
  arg = j2_v_num(2.0);
  rv = j2_call(&g_vm, fv, j2_v_undef(), &arg, 1u);
  CHECK(fn->bc != NULL && rv.kind == J2_NUM && rv.u.n == 23.0, "switch fallthrough 2->3 = 23");
  arg = j2_v_num(9.0);
  rv = j2_call(&g_vm, fv, j2_v_undef(), &arg, 1u);
  CHECK(rv.kind == J2_NUM && rv.u.n == 99.0, "switch default = 99");

  /* new, prop/idx compound assign, ++/-- pre/post, delete compiled to bytecode. */
  CHECK(j2_env_get(g_vm.global_env, "bc_ops_test", 11u, &fv) && fv.kind == J2_FN, "get ops");
  fn = (struct j2_fn *)fv.u.ptr;
  rv = j2_call(&g_vm, fv, j2_v_undef(), NULL, 0u);
  CHECK(fn->bc != NULL && rv.kind == J2_STR &&
        strcmp(((struct j2_str *)rv.u.ptr)->data, "5,7,10,10,21,22,21,true,false,true") == 0,
        "new / prop++ / ++prop / += / idx++ / ++idx / *= / delete / instanceof");

  /* Closures & nested arrow functions compiled to bytecode with captured env. */
  CHECK(j2_env_get(g_vm.global_env, "make_adder", 10u, &fv) && fv.kind == J2_FN, "get make_adder");
  fn = (struct j2_fn *)fv.u.ptr;
  arg = j2_v_num(10.0);
  {
    struct j2_val add_fn = j2_call(&g_vm, fv, j2_v_undef(), &arg, 1u);
    struct j2_val d1 = j2_v_num(3.0), d2 = j2_v_num(7.0);
    struct j2_val r1 = j2_call(&g_vm, add_fn, j2_v_undef(), &d1, 1u);
    struct j2_val r2 = j2_call(&g_vm, add_fn, j2_v_undef(), &d2, 1u);
    CHECK(fn->bc != NULL && r1.kind == J2_NUM && r1.u.n == 13.0 &&
          r2.kind == J2_NUM && r2.u.n == 20.0, "closure captures and mutates outer let");
  }

  /* Wave 10: regex, template literal, optional chaining, spread/shorthand/computed/method,
   * for..in/of, member &&=/||=/??=, default/rest params, minimal class, fallback `with`. */
  CHECK(j2_env_get(g_vm.global_env, "bc_regex_tmpl", 13u, &fv) && fv.kind == J2_FN, "get regex_tmpl");
  fn = (struct j2_fn *)fv.u.ptr;
  {
    struct j2_val av[2]; av[0] = j2_v_str(j2_str_c(&g_vm, "Capy9")); av[1] = j2_v_num(21.0);
    rv = j2_call(&g_vm, fv, j2_v_undef(), av, 2u);
    CHECK(fn->bc != NULL && rv.kind == J2_STR &&
          strcmp(((struct j2_str *)rv.u.ptr)->data, "hi Capy9: 42 match=true \n!") == 0,
          "regex literal + template literal bytecode");
  }
  CHECK(j2_env_get(g_vm.global_env, "bc_opt_chain", 12u, &fv) && fv.kind == J2_FN, "get opt_chain");
  fn = (struct j2_fn *)fv.u.ptr;
  {
    struct j2_val ov;
    const char *os = "({ nested: { val: 7 }, arr: [1, 8], fn: x => x + 1 })";
    CHECK(j2_eval(&g_vm, os, strlen(os), &ov) == 0, "opt obj");
    rv = j2_call(&g_vm, fv, j2_v_undef(), &ov, 1u);
    CHECK(fn->bc != NULL && rv.kind == J2_STR &&
          strcmp(((struct j2_str *)rv.u.ptr)->data, "7,8,11,undefined") == 0, "optional chaining hit");
    ov = j2_v_null();
    rv = j2_call(&g_vm, fv, j2_v_undef(), &ov, 1u);
    CHECK(rv.kind == J2_STR &&
          strcmp(((struct j2_str *)rv.u.ptr)->data, "undefined,undefined,undefined,undefined") == 0,
          "optional chaining nullish short-circuit");
  }
  CHECK(j2_env_get(g_vm.global_env, "bc_modern_lit", 13u, &fv) && fv.kind == J2_FN, "get modern_lit");
  fn = (struct j2_fn *)fv.u.ptr;
  {
    struct j2_val av[3];
    const char *ss = "({ tag: 'ok', nums: [2, 3] })";
    av[0] = j2_v_num(3.0); av[1] = j2_v_str(j2_str_c(&g_vm, "dyn"));
    CHECK(j2_eval(&g_vm, ss, strlen(ss), &av[2]) == 0, "src obj");
    rv = j2_call(&g_vm, fv, j2_v_undef(), av, 3u);
    CHECK(fn->bc != NULL && rv.kind == J2_STR &&
          strcmp(((struct j2_str *)rv.u.ptr)->data, "3|42|ok|8|1-2-3-9|60") == 0,
          "shorthand/computed/method/spread obj+arr+call");
  }
  CHECK(j2_env_get(g_vm.global_env, "bc_for_in_of_mem", 16u, &fv) && fv.kind == J2_FN, "get for_in_of_mem");
  fn = (struct j2_fn *)fv.u.ptr;
  rv = j2_call(&g_vm, fv, j2_v_undef(), NULL, 0u);
  CHECK(fn->bc != NULL && rv.kind == J2_STR &&
        strcmp(((struct j2_str *)rv.u.ptr)->data, "2,13,ok!,0,5,77,11,22,undefined:undefined") == 0,
        "for..in/of, member &&=/||=/nullish=, typeof undeclared, void");

  CHECK(j2_env_get(g_vm.global_env, "bc_def_rest", 11u, &fv) && fv.kind == J2_FN, "get def_rest");
  fn = (struct j2_fn *)fv.u.ptr;
  rv = j2_call(&g_vm, fv, j2_v_undef(), NULL, 0u);
  CHECK(fn->bc != NULL && rv.kind == J2_STR && strcmp(((struct j2_str *)rv.u.ptr)->data, "10:15:0:0") == 0,
        "default params omitted");
  {
    struct j2_val av[4] = { j2_v_num(2.0), j2_v_undef(), j2_v_num(9.0), j2_v_num(4.0) };
    rv = j2_call(&g_vm, fv, j2_v_undef(), av, 4u);
    CHECK(rv.kind == J2_STR && strcmp(((struct j2_str *)rv.u.ptr)->data, "2:7:2:9") == 0,
          "default + rest params");
  }
  CHECK(j2_env_get(g_vm.global_env, "bc_class_test", 13u, &fv) && fv.kind == J2_FN, "get class_test");
  fn = (struct j2_fn *)fv.u.ptr;
  arg = j2_v_num(10.0);
  rv = j2_call(&g_vm, fv, j2_v_undef(), &arg, 1u);
  CHECK(fn->bc != NULL && rv.kind == J2_STR && strcmp(((struct j2_str *)rv.u.ptr)->data, "box:12:17:true") == 0,
        "class constructor + method + static + instanceof");

  /* Unsupported labeled break falls back cleanly to interpreter. */
  CHECK(j2_env_get(g_vm.global_env, "fallback_label", 14u, &fv) && fv.kind == J2_FN, "get fallback_label");
  fn = (struct j2_fn *)fv.u.ptr;
  rv = j2_call(&g_vm, fv, j2_v_undef(), NULL, 0u);
  CHECK(fn->bc == NULL && fn->bc_tried == 2u, "labeled break falls back cleanly");
  CHECK(rv.kind == J2_NUM && rv.u.n == 3.0, "fallback labeled break result");

  /* Script-level IIFE combining try/catch, new, switch, closure, obj.prop += */
  {
    const char *spa =
        "(function() {"
        "  function Acc(v) { this.total = v; }"
        "  let acc = new Acc(0);"
        "  let bump = (d) => { acc.total += d; };"
        "  for (let i = 0; i < 6; i++) {"
        "    try {"
        "      switch (i) {"
        "        case 2: throw 5;"
        "        case 4: bump(10); break;"
        "        default: acc.total += i; break;"
        "      }"
        "    } catch (e) { acc.total += e; }"
        "  }"
        "  return acc.total;"
        "})();";
    CHECK(j2_eval(&g_vm, spa, strlen(spa), &rv) == 0, "SPA IIFE eval");
    CHECK(rv.kind == J2_NUM && rv.u.n == 24.0, "SPA IIFE result = 24");
  }

  /* const init succeeds in loops while reassignment throws TypeError. */
  CHECK(j2_env_get(g_vm.global_env, "const_ok", 8u, &fv) && fv.kind == J2_FN, "get const_ok");
  arg = j2_v_num(5.0);
  rv = j2_call(&g_vm, fv, j2_v_undef(), &arg, 1u);
  CHECK(g_vm.has_error == 0 && rv.kind == J2_NUM && rv.u.n == 20.0, "const init in loop ok");
  CHECK(j2_env_get(g_vm.global_env, "const_err", 9u, &fv) && fv.kind == J2_FN, "get const_err");
  g_vm.has_error = 0; g_vm.flow = 0;
  (void)j2_call(&g_vm, fv, j2_v_undef(), NULL, 0u);
  CHECK(g_vm.has_error != 0, "const reassignment throws in bytecode");
  g_vm.has_error = 0; g_vm.flow = 0;

  /* Arrow expression body compiles cleanly. */
  CHECK(j2_env_get(g_vm.global_env, "arrow_add", 9u, &fv) && fv.kind == J2_FN, "get arrow_add");
  fn = (struct j2_fn *)fv.u.ptr;
  arg = j2_v_num(35.0);
  rv = j2_call(&g_vm, fv, j2_v_undef(), &arg, 1u);
  CHECK(fn->bc != NULL && rv.kind == J2_NUM && rv.u.n == 42.0, "arrow expr body bytecode=42");

  /* Recursive bytecode function call + GC inside bytecode. */
  CHECK(j2_env_get(g_vm.global_env, "fib", 3u, &fv) && fv.kind == J2_FN, "get fib");
  fn = (struct j2_fn *)fv.u.ptr;
  arg = j2_v_num(18.0);
  rv = j2_call(&g_vm, fv, j2_v_undef(), &arg, 1u);
  CHECK(fn->bc != NULL && rv.kind == J2_NUM && rv.u.n == 2584.0, "recursive fib(18)=2584");

  /* Wave 11: ternary/chained assign, comma operator, long strings, >24 args, no spin. */
  {
    const char *y14 =
      "var f=this||self;"
      "function g(a,c){a=a.split('.');for(var b=f,d;a.length&&(d=a.shift());)"
      "a.length||c===void 0?b[d]&&b[d]!==Object.prototype[d]?b=b[d]:b=b[d]={}:b[d]=c}"
      "g('yt.config_', { ok: 42 });"
      "window.yt.config_.ok;";
    const char *comma = "var cx = 0, cy = 0; cx = 1, cy = (cx += 2, cx + 10); cy;";
    char long_js[720];
    size_t p;
    strcpy(long_js, "let ls = '");
    p = strlen(long_js);
    memset(long_js + p, 'A', 620u); p += 620u;
    strcpy(long_js + p, "'; ls.length;");
    g_vm.steps = 0u; g_vm.has_error = 0; g_vm.flow = 0; g_vm.max_steps = 10000u;
    CHECK(j2_eval(&g_vm, y14, strlen(y14), &rv) == 0 && rv.kind == J2_NUM && rv.u.n == 42.0 &&
          g_vm.steps < 100u, "ternary chained assign Closure pattern terminates fast with 42");
    CHECK(j2_eval(&g_vm, comma, strlen(comma), &rv) == 0 && rv.kind == J2_NUM && rv.u.n == 13.0,
          "comma operator sequence in bytecode");
    CHECK(j2_eval(&g_vm, long_js, strlen(long_js), &rv) == 0 && rv.kind == J2_NUM && rv.u.n == 620.0,
          "long string literal >= 512B compiles to bytecode");
    g_vm.steps = 0u; g_vm.has_error = 0; g_vm.flow = 0; g_vm.max_steps = 500u;
    (void)j2_eval(&g_vm, "{ = = 42; }", 11u, &rv);
    CHECK(g_vm.steps < 50u, "malformed token in block does not spin to max_steps");
    /* Wave 12: interpreter comma operator + labeled block break + window.Math/globalThis/self + >256KiB BC strbuf. */
    {
      const char *gl_js =
        "(window.Math === Math) && (globalThis.Math === Math) && (self.Math === Math) && (typeof JSON.parse === 'function');";
      const char *ic_js =
        "var H=0,I=10,r=8,n=5; (true&&(true&&(H=1)), n&&r&&r>n&&r<=I&&(I=r,H=r-n)); H*10+I;";
      const char *lb_js =
        "function f(){var x=0; a:{x=7; break a; x=99;} return x;} f();";
      char *big = (char *)malloc(300010u);
      struct j2_lx lx;
      struct j2_bc *big_bc = NULL;
      CHECK(big != NULL, "alloc big script");
      if (big) {
        size_t bl;
        strcpy(big, "var bigs = '"); bl = strlen(big);
        memset(big + bl, 'Z', 290000u); bl += 290000u;
        strcpy(big + bl, "'; bigs.length;"); bl = strlen(big);
        memset(&lx, 0, sizeof(lx)); lx.s = big; lx.len = bl; lx.allow_re = 1; j2_lx_next(&lx);
        big_bc = j2_bc_compile_script(&g_vm, &lx);
        CHECK(big_bc != NULL, "290KB string script compiles to bytecode (BC_MAX_STRBUF=1MiB)");
        free(big);
      }
      g_vm.steps = 0u; g_vm.has_error = 0; g_vm.flow = 0; g_vm.max_steps = 5000u;
      CHECK(j2_eval(&g_vm, gl_js, strlen(gl_js), &rv) == 0 && rv.kind == J2_BOOL && rv.u.b == 1,
            "window/globalThis/self mirror standard globals (Math, JSON)");
      g_vm.steps = 0u; g_vm.has_error = 0; g_vm.flow = 0;
      CHECK(j2_eval_slice(&g_vm, ic_js, strlen(ic_js), &rv) == 0 && rv.kind == J2_NUM && rv.u.n == 38.0 &&
            g_vm.steps < 50u, "interpreter comma operator evaluates without spinning");
      g_vm.steps = 0u; g_vm.has_error = 0; g_vm.flow = 0;
      CHECK(j2_eval_slice(&g_vm, lb_js, strlen(lb_js), &rv) == 0 && rv.kind == J2_NUM && rv.u.n == 7.0,
            "labeled block break exits only labeled block");
      /* Wave 13: 40-level deeply nested JSON/object literal compiles to bytecode (no depth triple-count). */
      {
        char deep[1024];
        size_t p = 0u;
        int d;
        strcpy(deep, "var dn = "); p = strlen(deep);
        for (d = 0; d < 40; ++d) { memcpy(deep + p, "{\"a\":", 5u); p += 5u; }
        memcpy(deep + p, "77", 2u); p += 2u;
        for (d = 0; d < 40; ++d) deep[p++] = '}';
        strcpy(deep + p, "; dn.a.a.a.a.a;"); p = strlen(deep);
        memset(&lx, 0, sizeof(lx)); lx.s = deep; lx.len = p; lx.allow_re = 1; j2_lx_next(&lx);
        CHECK(j2_bc_compile_script(&g_vm, &lx) != NULL, "40-level nested object compiles to bytecode");
      }
      /* Wave 13: for (var t, ...) must not leak outer parameter `t` after the loop (Bing sj_evt pattern). */
      {
        const char *fv_js =
          "function outer(t) { function fire() { var a = arguments; for (var t, i = 0; i < a.length; i++) {} return t; } return fire(); }"
          "outer(999);";
        g_vm.steps = 0u; g_vm.has_error = 0; g_vm.flow = 0;
        CHECK(j2_eval(&g_vm, fv_js, strlen(fv_js), &rv) == 0 && rv.kind == J2_UNDEF,
              "for (var t) shadows outer parameter t after loop exits");
      }
    }
    g_vm.max_steps = J2_MAX_STEPS_DEFAULT; g_vm.has_error = 0; g_vm.flow = 0;
  }

  /* Script-level bytecode return value + edge-case bitwise/index + jump-to-end. */
  {
    const char *s1 = "let t = 0; for (let i = 0; i < 10; i++) { t = t + i; } t;";
    const char *s2 = "let u = 0; if (false) { u = 1; }";
    const char *s3 = "let q = 0; while (true) { q = q + 1; }";
    const char *s4 = "let a = [1]; a[1e30] = 9; ((-1) >> 1) + ((-1) >>> 1) + (1 << 31) + a[1e30];";
    CHECK(j2_eval(&g_vm, s1, strlen(s1), &rv) == 0, "script bytecode eval");
    CHECK(rv.kind == J2_NUM && rv.u.n == 45.0, "script bytecode returns 45");
    CHECK(j2_eval(&g_vm, s2, strlen(s2), &rv) == 0, "script jump-to-end eval");
    CHECK(rv.kind == J2_UNDEF, "script jump-to-end returns undefined");
    CHECK(j2_eval(&g_vm, s4, strlen(s4), &rv) == 0, "script huge-idx/bitwise eval");
    CHECK(rv.kind == J2_NUM && rv.u.n == 7.0, "huge-idx and signed shift semantics");

    /* Cooperative step budget aborts infinite bytecode loop. */
    g_vm.max_steps = 500u; g_vm.steps = 0u; g_vm.has_error = 0; g_vm.flow = 0;
    (void)j2_eval(&g_vm, s3, strlen(s3), NULL);
    CHECK(g_vm.has_error != 0, "bytecode loop respects max_steps abort");
    g_vm.max_steps = J2_MAX_STEPS_DEFAULT; g_vm.has_error = 0; g_vm.flow = 0;
  }

  j2_destroy(&g_vm);
}

static void bench_pair(const char *label, const char *fn_name, double arg_v, int reps) {
  struct j2_val fv, arg = j2_v_num(arg_v), r_bc, r_int;
  struct j2_fn *fn;
  double t0, t1, ms_bc, ms_int;
  int r;

  CHECK(j2_env_get(g_vm.global_env, fn_name, strlen(fn_name), &fv) && fv.kind == J2_FN,
        "bench get fn");
  fn = (struct j2_fn *)fv.u.ptr;
  /* Warm up compilation once. */
  g_vm.steps = 0u; g_vm.has_error = 0; g_vm.flow = 0;
  r_bc = j2_call(&g_vm, fv, j2_v_undef(), &arg, 1u);
  CHECK(fn->bc != NULL && fn->bc_tried == 1u, "bench compiled");

  t0 = now_ms();
  for (r = 0; r < reps; ++r) {
    g_vm.steps = 0u;
    r_bc = j2_call(&g_vm, fv, j2_v_undef(), &arg, 1u);
  }
  t1 = now_ms();
  ms_bc = t1 - t0;

  /* Force AST/tokbuf interpreter path for apples-to-apples comparison. */
  fn->bc_tried = 2u;
  t0 = now_ms();
  for (r = 0; r < reps; ++r) {
    g_vm.steps = 0u;
    r_int = j2_call(&g_vm, fv, j2_v_undef(), &arg, 1u);
  }
  t1 = now_ms();
  ms_int = t1 - t0;
  fn->bc_tried = 1u;

  CHECK(r_bc.kind == J2_NUM && r_int.kind == J2_NUM && r_bc.u.n == r_int.u.n,
        "bytecode and interpreter match exactly");
  printf("[bc_bench] %-10s result=%.0f bc=%.2fms interp=%.2fms speedup=%.2fx\n",
         label, r_bc.u.n, ms_bc, ms_int, ms_bc > 0.001 ? (ms_int / ms_bc) : 0.0);
}

static void test_benchmarks(void) {
  const char *code =
      "function b_loop(n) {"
      "  let s = 0;"
      "  for (let i = 0; i < n; i++) {"
      "    if ((i & 1) === 0) { s += (i * 3) + 1; } else { s += i; }"
      "  }"
      "  return s;"
      "}"
      "function b_arr(n) {"
      "  let a = [];"
      "  let o = { acc: 0 };"
      "  for (let i = 0; i < n; i++) { a[i] = i + 1; }"
      "  for (let i = 0; i < n; i++) { o.acc = o.acc + a[i]; }"
      "  return o.acc;"
      "}"
      "function helper(x, y) { return (x * 2) + y; }"
      "function b_call(n) {"
      "  let s = 0;"
      "  for (let i = 0; i < n; i++) { s = s + helper(i, 3); }"
      "  return s;"
      "}"
      "function b_fib(n) { if (n <= 1) return n; return b_fib(n - 1) + b_fib(n - 2); }"
      "function WItem(v) { this.v = v; }"
      "function b_spa(n) {"
      "  let it = new WItem(0);"
      "  for (let i = 0; i < n; i++) {"
      "    try {"
      "      switch (i & 3) {"
      "        case 0: it.v += 1; break;"
      "        case 1: it.v++; break;"
      "        case 2: throw 3;"
      "        default: it.v += 2; break;"
      "      }"
      "    } catch (e) { it.v += e; }"
      "  }"
      "  return it.v;"
      "}";

  init_vm();
  CHECK(j2_eval(&g_vm, code, strlen(code), NULL) == 0, "bench eval");
  bench_pair("loop40k", "b_loop", 2000.0, 20);
  bench_pair("arr_obj", "b_arr", 300.0, 20);
  bench_pair("call", "b_call", 500.0, 20);
  bench_pair("fib18", "b_fib", 18.0, 5);
  bench_pair("spa_iife", "b_spa", 400.0, 10);
  j2_destroy(&g_vm);
}

struct w12b_blk { size_t sz; int used; struct w12b_blk *next; };
struct w12b_arena { uint8_t *buf; size_t cap, oom_hits; struct w12b_blk *head; };

static void w12b_arena_init(struct w12b_arena *a, uint8_t *buf, size_t cap) {
  struct w12b_blk *h = (struct w12b_blk *)buf;
  memset(a, 0, sizeof(*a));
  a->buf = buf; a->cap = cap; a->head = h;
  h->sz = cap - sizeof(*h); h->used = 0; h->next = NULL;
}
static void *w12b_alloc(void *ctx, size_t n) {
  struct w12b_arena *a = (struct w12b_arena *)ctx;
  struct w12b_blk *b;
  size_t need = (n + 15u) & ~(size_t)15u;
  if (need == 0u) need = 16u;
  for (b = a->head; b; b = b->next) {
    if (!b->used && b->sz >= need) {
      if (b->sz >= need + sizeof(*b) + 16u) {
        struct w12b_blk *sp = (struct w12b_blk *)((uint8_t *)(b + 1) + need);
        sp->sz = b->sz - need - sizeof(*b); sp->used = 0; sp->next = b->next;
        b->sz = need; b->next = sp;
      }
      b->used = 1;
      return (void *)(b + 1);
    }
  }
  a->oom_hits++;
  return NULL;
}
static void w12b_free(void *ctx, void *p, size_t n) {
  struct w12b_arena *a = (struct w12b_arena *)ctx;
  struct w12b_blk *b, *nx;
  (void)n;
  if (!p) return;
  b = ((struct w12b_blk *)p) - 1;
  b->used = 0;
  for (b = a->head; b; b = b->next) {
    while (!b->used && b->next && !b->next->used) {
      nx = b->next;
      b->sz += sizeof(*nx) + nx->sz;
      b->next = nx->next;
    }
  }
}

static void run_w12b_oom_tests(void) {
  static uint8_t buf_a[128u * 1024u];
  static uint8_t buf_b[256u * 1024u];
  struct w12b_arena ar;
  struct j2_hooks hk;
  struct j2_val rv = j2_v_undef();
  int i, ok_after = 0;

  /* (a) 128 KiB bounded arena: force OOM mid-OP_NEW_OBJ / mid-j2_obj_set (no crash/UAF). */
  w12b_arena_init(&ar, buf_a, sizeof(buf_a));
  memset(&hk, 0, sizeof(hk)); hk.user_ctx = &ar; hk.alloc = w12b_alloc; hk.free = w12b_free;
  CHECK(capy_html_parse_mode("<div></div>", 11u, &g_dom, 1) == CAPY_DOM_OK, "w12b dom a");
  CHECK(j2_init(&g_vm, &g_dom, "https://oom.local/", &hk) == 0, "w12b init a");
  {
    const char *oom_js =
      "var root = {}; var cur = root;"
      "for (var i = 0; i < 400; i++) {"
      "  var k = 'long_key_prefix_' + i + '_xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx';"
      "  cur[k] = { nested: [1, 2, 3, { a: k, b: i, c: { d: k } }] };"
      "  cur = { p: cur, v: k };"
      "}"
      "root;";
    (void)j2_eval(&g_vm, oom_js, strlen(oom_js), &rv);
    CHECK(ar.oom_hits > 0u && g_vm.has_error == 1, "128KiB OOM triggers cleanly without crash");
    CHECK(g_vm.gc_lock == 0u, "gc_lock restored to 0 after OOM");
  }
  j2_destroy(&g_vm);

  /* (b) 256 KiB bounded arena: 20 sequential scripts allocating >512 KiB in transients. */
  w12b_arena_init(&ar, buf_b, sizeof(buf_b));
  memset(&hk, 0, sizeof(hk)); hk.user_ctx = &ar; hk.alloc = w12b_alloc; hk.free = w12b_free;
  CHECK(j2_init(&g_vm, &g_dom, "https://gc.local/", &hk) == 0, "w12b init b");
  g_vm.gc_threshold = 64u * 1024u;
  for (i = 0; i < 20; ++i) {
    const char *tr_js =
      "var tmp = []; for (var j = 0; j < 40; j++) { tmp[j] = { k: 'val_' + j + '_aaaaaaaa', n: j }; } tmp.length;";
    rv = j2_v_undef();
    if (j2_eval_slice(&g_vm, tr_js, strlen(tr_js), &rv) == 0 && rv.kind == J2_NUM && rv.u.n == 40.0)
      ok_after++;
  }
  CHECK(ok_after == 20, "256KiB safepoint GC reclaims transients across 20 sequential scripts");
  CHECK(g_vm.gc_lock == 0u, "gc_lock 0 after sequential scripts");
  j2_destroy(&g_vm);
  {
    struct w12b_blk *b;
    int any_used = 0;
    for (b = ar.head; b; b = b->next) if (b->used) any_used = 1;
    CHECK(!any_used, "256KiB arena 100% freed by j2_destroy (0 leaks)");
  }
}

static void run_w14_tests(void) {
  struct j2_hooks hk;
  struct j2_val rv = j2_v_undef();
  memset(&hk, 0, sizeof(hk)); hk.alloc = h_alloc; hk.free = h_free;
  CHECK(capy_html_parse_mode(
            "<html><body><div id='root'><span id='mid'>M</span></div></body></html>",
            71u, &g_dom, 1) == CAPY_DOM_OK, "w14 dom");
  CHECK(j2_init(&g_vm, &g_dom, "https://w14.local/", &hk) == 0, "w14 init");

  /* 1. j2_lx_skip_stmt: unbraced if/for/while over try/catch/finally (Bing 01.js pattern). */
  {
    const char *skip_js =
        "function u(e){var o={};function i(k){return o[k]||(o[k]=[])}function a(f,x){f(x)}"
        "function f(e){for(var t,n=i(e),r=arguments,j=0;j<n.length;j++)"
        "if(n[j].alive)try{a(n[j].func,r);}catch(e){t||(t=e);}if(t)throw t;return 'ok';}"
        "return f(e);}"
        "function w(e){var t=0;while(0)if(1)try{1;}catch(x){t=e;}else t=9;return t;}"
        "function f0(e){var t=0;for(var i=0;i<0;i++)try{1;}catch(x){t=e;}finally{t=8;}return t;}"
        "u('onHTML')+':'+w(7)+':'+f0(5);";
    CHECK(j2_eval(&g_vm, skip_js, strlen(skip_js), &rv) == 0 && rv.kind == J2_STR &&
          strcmp(((struct j2_str *)rv.u.ptr)->data, "ok:0:0") == 0,
          "w14 skip_stmt unbraced try/catch/finally");
  }

  /* 2. Object.* ES APIs (defineProperties, getOwnPropertyDescriptor, getOwnPropertyNames,
   * getPrototypeOf, setPrototypeOf + cycle guard, is(+0/-0/NaN), fromEntries). */
  {
    const char *obj_js =
        "var p = { greet: 42 };"
        "var o = {};"
        "Object.defineProperties(o, { a: { value: 10, writable: true }, b: { value: 20, writable: false } });"
        "var d = Object.getOwnPropertyDescriptor(o, 'b');"
        "var names = Object.getOwnPropertyNames(o);"
        "Object.setPrototypeOf(o, p);"
        "var cyc = false; try { Object.setPrototypeOf(p, o); } catch (e) { cyc = true; }"
        "var fe = Object.fromEntries([['k', 7], ['m', 9]]);"
        "[o.a, o.b, d.value, d.writable, names.length, Object.getPrototypeOf(o)===p, o.greet, cyc,"
        " Object.is(NaN, NaN), Object.is(0, -0), fe.k, fe.m].join(',');";
    CHECK(j2_eval(&g_vm, obj_js, strlen(obj_js), &rv) == 0 && rv.kind == J2_STR &&
          strcmp(((struct j2_str *)rv.u.ptr)->data,
                 "10,20,20,false,2,true,42,true,true,false,7,9") == 0,
          "w14 Object.* APIs");
  }

  /* 3. WeakMap / WeakSet object-keyed, rejects primitive keys, GC-safe pruning. */
  {
    const char *wm_js =
        "var wm = new WeakMap(); var ws = new WeakSet();"
        "var keep = { id: 1 };"
        "wm.set(keep, { v: 'alive' }); ws.add(keep);"
        "var bad = false; try { wm.set('prim', 1); } catch (e) { bad = true; }"
        "(function(){ var dead = { id: 2 }; wm.set(dead, { v: 'gone' }); ws.add(dead); })();"
        "wm.get(keep).v + ':' + ws.has(keep) + ':' + bad;";
    CHECK(j2_eval(&g_vm, wm_js, strlen(wm_js), &rv) == 0 && rv.kind == J2_STR &&
          strcmp(((struct j2_str *)rv.u.ptr)->data, "alive:true:true") == 0,
          "w14 WeakMap/WeakSet basic");
    j2_gc(&g_vm);
    {
      const char *chk = "wm.get(keep).v + ':' + ws.has(keep);";
      CHECK(j2_eval(&g_vm, chk, strlen(chk), &rv) == 0 && rv.kind == J2_STR &&
            strcmp(((struct j2_str *)rv.u.ptr)->data, "alive:true") == 0,
            "w14 WeakMap/WeakSet live entry survives GC");
    }
  }

  /* 4. Promise.allSettled & Promise.any, Array flat/flatMap/at, String.replaceAll. */
  {
    const char *es_js =
        "var res = '';"
        "Promise.allSettled([Promise.resolve(1), Promise.reject('e')]).then(function(a){ res += a[0].status + ',' + a[1].status + ';'; });"
        "Promise.any([Promise.reject('x'), Promise.resolve(99)]).then(function(v){ res += 'any=' + v + ';'; });"
        "Promise.any([Promise.reject('a'), Promise.reject('b')]).catch(function(e){ res += e.name + ':' + e.errors.length; });"
        "var fa = [1, [2, [3]]].flat(2).join('-');"
        "var fm = [1, 2, 3].flatMap(function(x){ return [x, x*2]; }).join(',');"
        "var atv = [10, 20, 30].at(-1) + ':' + [10, 20, 30].at(0) + ':' + [10].at(5);"
        "var ra = 'a-b-a'.replaceAll('a', 'Z');"
        "fa + '|' + fm + '|' + atv + '|' + ra;";
    CHECK(j2_eval(&g_vm, es_js, strlen(es_js), &rv) == 0 && rv.kind == J2_STR &&
          strcmp(((struct j2_str *)rv.u.ptr)->data, "1-2-3|1,2,2,4,3,6|30:10:undefined|Z-b-Z") == 0,
          "w14 Array flat/flatMap/at + String.replaceAll");
    j2_drain_microtasks(&g_vm);
    CHECK(j2_eval(&g_vm, "res;", 4u, &rv) == 0 && rv.kind == J2_STR &&
          strcmp(((struct j2_str *)rv.u.ptr)->data,
                 "fulfilled,rejected;any=99;AggregateError:2") == 0,
          "w14 Promise.allSettled + Promise.any");
  }

  /* 5. URLSearchParams (full CRUD + forEach), CustomEvent.detail, EventTarget. */
  {
    const char *wa_js =
        "var sp = new URLSearchParams('a=1&b=2');"
        "sp.set('c', '3'); sp.append('d', '4'); sp.delete('b');"
        "var fe = 0; sp.forEach(function(v, k){ fe += k.length + v.length; });"
        "var et = new EventTarget(); var det = '';"
        "et.addEventListener('ping', function(ev){ det = ev.detail; });"
        "et.dispatchEvent(new CustomEvent('ping', { detail: 'pong' }));"
        "[sp.get('a'), sp.has('b'), sp.get('c'), sp.get('d'), fe, det].join('|');";
    CHECK(j2_eval(&g_vm, wa_js, strlen(wa_js), &rv) == 0 && rv.kind == J2_STR &&
          strcmp(((struct j2_str *)rv.u.ptr)->data, "1|false|3|4|6|pong") == 0,
          "w14 URLSearchParams + CustomEvent + EventTarget");
  }

  /* 6. Element matches/closest/remove/contains/append/prepend/before/after/replaceWith/insertAdjacentHTML. */
  {
    const char *dom_js =
        "var r = document.getElementById('root');"
        "var m = document.getElementById('mid');"
        "var a = document.createElement('b'); a.id = 'a'; a.textContent = 'A';"
        "var b = document.createElement('i'); b.id = 'b'; b.textContent = 'B';"
        "var p = document.createElement('u'); p.id = 'p'; p.textContent = 'P';"
        "var bf = document.createElement('s'); bf.id = 'bf'; bf.textContent = 'BF';"
        "var af = document.createElement('em'); af.id = 'af'; af.textContent = 'AF';"
        "r.prepend(p); r.append(a); m.before(bf); m.after(af);"
        "var mc = m.matches('#mid'); var cl = m.closest('#root') === r; var ct = r.contains(m);"
        "m.replaceWith(b); var gone = r.contains(m); af.remove();"
        "b.insertAdjacentHTML('beforebegin', '<span>X</span>');"
        "b.insertAdjacentHTML('afterend', '<span>Y</span>');"
        "r.insertAdjacentHTML('afterbegin', '<span>H</span>');"
        "r.insertAdjacentHTML('beforeend', '<span>T</span>');"
        "[mc, cl, ct, gone, r.textContent].join('|');";
    CHECK(j2_eval(&g_vm, dom_js, strlen(dom_js), &rv) == 0 && rv.kind == J2_STR &&
          strcmp(((struct j2_str *)rv.u.ptr)->data, "true|true|true|false|HPBFXBYAT") == 0,
          "w14 Element child mutation + insertAdjacentHTML 4 positions");
  }

  /* Wave 15: lexer single-dot rule for numeric literals (`1.1.toString`, `1..toString`). */
  {
    const char *dot_js =
        "var fn=(e)=>{var n=function(f){return f};var o=n(1.1.toString);e.exports=function(){return typeof o}};"
        "var m={};fn(m);"
        "(2.5).toFixed(1)+':'+1.1.toString(10)+':'+1..toString(16)+':'+m.exports();";
    g_vm.steps = 0; g_vm.has_error = 0; g_vm.flow = 0; g_vm.max_steps = 10000u;
    CHECK(j2_eval(&g_vm, dot_js, strlen(dot_js), &rv) == 0 && rv.kind == J2_STR &&
          strcmp(((struct j2_str *)rv.u.ptr)->data, "2.5:1.1:1:function") == 0 &&
          g_vm.steps < 100u,
          "w15/16 lexer single-dot + Number.prototype.toString");
  }

  /* Wave 16: built-in prototypes + Function.prototype.{call,apply,bind} on natives. */
  {
    const char *pr_js =
        "var uncurry = Function.prototype.bind.bind(Function.prototype.call);"
        "var numToStr = uncurry(1.1.toString);"
        "var hasOwn = Object.prototype.hasOwnProperty;"
        "var sl = [].slice.call([10, 20, 30], 1);"
        "var ts = ({}).toString.call(true);"
        "var ap = Function.prototype.apply.call(Math.max, null, [3, 9, 4]);"
        "var sp = typeof String.prototype.slice + ':' + typeof Number.prototype.toFixed + ':' + typeof Boolean.prototype.toString;"
        "[numToStr(255, 16), hasOwn.call({a:1}, 'a'), hasOwn.call({a:1}, 'b'), sl.join('-'), ts, ap, sp].join('|');";
    g_vm.steps = 0; g_vm.has_error = 0; g_vm.flow = 0; g_vm.max_steps = 10000u;
    CHECK(j2_eval(&g_vm, pr_js, strlen(pr_js), &rv) == 0 && rv.kind == J2_STR &&
          strcmp(((struct j2_str *)rv.u.ptr)->data,
                 "ff|true|false|20-30|true|9|function:function:function") == 0,
          "w16 built-in prototypes + call/apply/bind on natives");
  }
  j2_destroy(&g_vm);
}

int main(void) {
  test_semantics_and_fallback();
  test_benchmarks();
  run_w12b_oom_tests();
  run_w14_tests();
  printf("[test_js2_bytecode] failures=%d\n", g_failures);
  return g_failures ? 1 : 0;
}
