#ifndef CAPY_JS_INTERNAL_H
#define CAPY_JS_INTERNAL_H

/* Internal CapyJS lexer, value model, VM state, math, canvas, and bridge. */

#include "capy_js.h"

#define CAPY_JS_LEXEME_MAX 256u
#define CAPY_JS_STR_ARENA_CAP 8192u
#define CAPY_JS_OS_MAX_VARS 48u
#define CAPY_JS_OS_MAX_FUNCS 16u
#define CAPY_JS_OS_MAX_ARRAYS 8u
#define CAPY_JS_OS_ARRAY_CAP 32u
#define CAPY_JS_OS_MAX_OBJECTS 16u
#define CAPY_JS_OS_OBJ_PROPS 12u
#define CAPY_JS_MAX_ARGS 8u
#define CAPY_JS_MAX_SCRIPT_BYTES (64u * 1024u)

enum capy_js_tok_kind {
  TOK_EOF = 0,
  TOK_ERROR,
  TOK_IDENT,
  TOK_INT,
  TOK_FLOAT,
  TOK_STRING,
  TOK_KW_LET,
  TOK_KW_CONST,
  TOK_KW_VAR,
  TOK_KW_IF,
  TOK_KW_ELSE,
  TOK_KW_WHILE,
  TOK_KW_DO,
  TOK_KW_FOR,
  TOK_KW_SWITCH,
  TOK_KW_CASE,
  TOK_KW_DEFAULT,
  TOK_KW_FUNCTION,
  TOK_KW_RETURN,
  TOK_KW_BREAK,
  TOK_KW_CONTINUE,
  TOK_KW_TRUE,
  TOK_KW_FALSE,
  TOK_KW_NULL,
  TOK_KW_UNDEFINED,
  TOK_KW_TYPEOF,
  TOK_LPAREN,
  TOK_RPAREN,
  TOK_LBRACE,
  TOK_RBRACE,
  TOK_LBRACKET,
  TOK_RBRACKET,
  TOK_SEMI,
  TOK_COMMA,
  TOK_DOT,
  TOK_QUESTION,
  TOK_COLON,
  TOK_ARROW,
  TOK_ASSIGN,
  TOK_PLUS_ASSIGN,
  TOK_MINUS_ASSIGN,
  TOK_STAR_ASSIGN,
  TOK_SLASH_ASSIGN,
  TOK_PERCENT_ASSIGN,
  TOK_AMP_ASSIGN,
  TOK_PIPE_ASSIGN,
  TOK_CARET_ASSIGN,
  TOK_LSHIFT_ASSIGN,
  TOK_RSHIFT_ASSIGN,
  TOK_PLUS_PLUS,
  TOK_MINUS_MINUS,
  TOK_EQ,
  TOK_STRICT_EQ,
  TOK_NE,
  TOK_STRICT_NE,
  TOK_LT,
  TOK_LE,
  TOK_GT,
  TOK_GE,
  TOK_PLUS,
  TOK_MINUS,
  TOK_STAR,
  TOK_SLASH,
  TOK_PERCENT,
  TOK_BANG,
  TOK_TILDE,
  TOK_AMP,
  TOK_PIPE,
  TOK_CARET,
  TOK_LSHIFT,
  TOK_RSHIFT,
  TOK_URSHIFT,
  TOK_AND_AND,
  TOK_OR_OR
};

struct capy_js_token {
  enum capy_js_tok_kind kind;
  size_t start;
  size_t len;
  int had_newline;
  int64_t int_val;
  double float_val;
  char text[CAPY_JS_LEXEME_MAX];
};

enum capy_js_native_id {
  NAT_NOOP = 0,
  NAT_PARSE_INT,
  NAT_PARSE_FLOAT,
  NAT_NUMBER,
  NAT_STRING,
  NAT_BOOLEAN,
  NAT_IS_NAN,
  NAT_SET_TIMEOUT,
  NAT_CLEAR_TIMEOUT,
  NAT_SET_INTERVAL,
  NAT_CLEAR_INTERVAL,
  NAT_REQ_ANIM_FRAME,
  NAT_CANCEL_ANIM_FRAME,
  NAT_ADD_EVENT_LISTENER,
  NAT_REMOVE_EVENT_LISTENER
};

enum capy_js_flow {
  FLOW_NONE = 0,
  FLOW_RETURN,
  FLOW_BREAK,
  FLOW_CONTINUE
};

struct capy_js_vm {
  struct capy_dom_doc *doc;
  const struct capy_js_policy *policy;
  struct capy_js_report *report;
  struct capy_js_runtime *rt; /* NULL in one-shot capy_js_eval */
  const char *src;
  size_t src_len;
  size_t src_off; /* offset in rt->script_buf when rt != NULL */
  size_t pos;
  struct capy_js_token cur;

  char *strings;
  size_t str_cap;
  size_t str_used;
  size_t max_str_bytes;

  struct capy_js_var *vars;
  size_t var_cap;
  size_t var_count;

  struct capy_js_func *funcs;
  size_t func_cap;
  size_t func_count;

  struct capy_js_array_hdr *arrays;
  struct capy_js_val *array_elems; /* flat [array_cap * array_elem_cap] */
  size_t array_cap;
  size_t array_elem_cap;

  struct capy_js_object_hdr *objects;
  struct capy_js_prop *obj_props; /* flat [object_cap * obj_prop_cap] */
  size_t object_cap;
  size_t obj_prop_cap;

  uint32_t depth;
  uint32_t expr_depth;
  uint32_t scope_depth;
  int error;
  enum capy_js_flow flow;
  struct capy_js_val return_val;
  uint32_t prng_state;
};

/* Freestanding byte/string helpers (capy_js_lexer.c). */
size_t capy_js_cstr_len(const char *s);
int capy_js_mem_eq(const char *a, size_t alen, const char *b, size_t blen);
int capy_js_str_eq(const char *a, const char *b);
void capy_js_copy_cstr(char *dst, size_t cap, const char *src, size_t len);
char capy_js_ascii_lower(char c);

/* Lexer entry points (capy_js_lexer.c). */
void capy_js_lex_seek(struct capy_js_vm *vm, size_t pos);
void capy_js_lex_next(struct capy_js_vm *vm);

/* Freestanding math helpers (capy_js_vm.c, zero libm). */
int capy_js_isnan(double x);
int capy_js_isinf(double x);
double capy_js_fabs(double x);
double capy_js_floor(double x);
double capy_js_ceil(double x);
double capy_js_round(double x);
double capy_js_fmod(double x, double y);
double capy_js_sqrt(double x);
double capy_js_sin(double x);
double capy_js_cos(double x);
double capy_js_pow(double base, double exp);
double capy_js_prng_next(uint32_t *state);

/* Value, arena, array, and object helpers (capy_js_vm.c). */
void capy_js_val_undef(struct capy_js_val *v);
void capy_js_val_num(struct capy_js_val *v, double d);
int capy_js_val_is_num(const struct capy_js_val *v);
double capy_js_to_double(const struct capy_js_vm *vm,
                         const struct capy_js_val *v);
int64_t capy_js_to_i64(const struct capy_js_vm *vm,
                       const struct capy_js_val *v);
int capy_js_to_bool(const struct capy_js_val *v);
int capy_js_to_string(struct capy_js_vm *vm, const struct capy_js_val *v,
                      struct capy_js_val *out);
int capy_js_val_strict_eq(const struct capy_js_vm *vm,
                          const struct capy_js_val *a,
                          const struct capy_js_val *b);
int capy_js_concat_strings(struct capy_js_vm *vm, const struct capy_js_val *a,
                           const struct capy_js_val *b,
                           struct capy_js_val *out);
int capy_js_apply_num_op(struct capy_js_vm *vm, enum capy_js_tok_kind op,
                         const struct capy_js_val *a,
                         const struct capy_js_val *b,
                         struct capy_js_val *out);
int capy_js_parse_func_literal(
    struct capy_js_vm *vm, int exec, const char *opt_name, size_t opt_len,
    char params[CAPY_JS_MAX_PARAMS][CAPY_JS_IDENT_MAX + 1u], size_t pcount,
    int is_arrow, struct capy_js_val *out);
int capy_js_fail(struct capy_js_vm *vm, int err);
int capy_js_charge_step(struct capy_js_vm *vm);
int capy_js_alloc_string(struct capy_js_vm *vm, const char *bytes, size_t len,
                         struct capy_js_val *out);
const char *capy_js_val_bytes(const struct capy_js_vm *vm,
                              const struct capy_js_val *v, size_t *len_out);
double capy_js_parse_float_str(const char *s, size_t len, int *ok_out);
int64_t capy_js_parse_int_str(const char *s, size_t len, int radix,
                              int *ok_out);

/* Array & Object pool helpers (capy_js_vm.c). */
int capy_js_array_new(struct capy_js_vm *vm, struct capy_js_val *out);
int capy_js_array_get(struct capy_js_vm *vm, size_t arr_id, int64_t index,
                      struct capy_js_val *out);
int capy_js_array_set(struct capy_js_vm *vm, size_t arr_id, int64_t index,
                      const struct capy_js_val *val);
int capy_js_array_push(struct capy_js_vm *vm, size_t arr_id,
                       const struct capy_js_val *val);
int capy_js_obj_new(struct capy_js_vm *vm, struct capy_js_val *out);
int capy_js_obj_get(struct capy_js_vm *vm, size_t obj_id, const char *key,
                    size_t key_len, struct capy_js_val *out);
int capy_js_obj_set(struct capy_js_vm *vm, size_t obj_id, const char *key,
                    size_t key_len, const struct capy_js_val *val);

/* Var & Func table helpers (capy_js_eval.c). */
struct capy_js_var *capy_js_find_var(struct capy_js_vm *vm, const char *name,
                                     size_t len);
struct capy_js_var *capy_js_declare_var(struct capy_js_vm *vm, const char *name,
                                        size_t len, int is_const,
                                        const struct capy_js_val *init);
int capy_js_find_func_idx(struct capy_js_vm *vm, const char *name, size_t len);
int capy_js_call_func_idx(struct capy_js_vm *vm, size_t func_idx,
                          const struct capy_js_val *args, size_t argc,
                          struct capy_js_val *out);
int capy_js_expect(struct capy_js_vm *vm, enum capy_js_tok_kind k);
void capy_js_skip_stmt(struct capy_js_vm *vm);
void capy_js_exec_stmt(struct capy_js_vm *vm);
int capy_js_eval_expr(struct capy_js_vm *vm, int exec, struct capy_js_val *out);

/* One-shot & runtime VM helpers (capy_js_eval.c & capy_js_runtime.c). */
void capy_js_report_reset(struct capy_js_report *r,
                          const struct capy_js_policy *p);
int capy_js_eval_with_report(struct capy_dom_doc *doc, const char *script,
                             size_t script_len,
                             const struct capy_js_policy *policy,
                             struct capy_js_report *report);
int capy_js_rt_add_timer(struct capy_js_runtime *rt, size_t func_idx,
                         uint64_t delay_ms, int repeat, uint32_t *id_out);
void capy_js_rt_clear_timer(struct capy_js_runtime *rt, uint32_t id);
int capy_js_rt_add_raf(struct capy_js_runtime *rt, size_t func_idx,
                       uint32_t *id_out);
void capy_js_rt_cancel_raf(struct capy_js_runtime *rt, uint32_t id);
int capy_js_rt_add_listener(struct capy_js_runtime *rt, const char *type,
                            size_t type_len, size_t target_node,
                            size_t func_idx);
void capy_js_rt_remove_listener(struct capy_js_runtime *rt, const char *type,
                                size_t type_len, size_t target_node,
                                size_t func_idx);

/* Canvas 2D software renderer (capy_js_canvas.c). */
int capy_js_canvas_get_or_create(struct capy_js_vm *vm, size_t dom_node,
                                 size_t *canvas_idx_out);
int capy_js_canvas_get_prop(struct capy_js_vm *vm, size_t canvas_idx,
                            const char *prop, size_t prop_len,
                            struct capy_js_val *out);
int capy_js_canvas_set_prop(struct capy_js_vm *vm, size_t canvas_idx,
                            const char *prop, size_t prop_len,
                            const struct capy_js_val *val);
int capy_js_canvas_call_method(struct capy_js_vm *vm, size_t canvas_idx,
                               const char *method, size_t method_len,
                               const struct capy_js_val *args, size_t argc,
                               struct capy_js_val *out);

/* Sandboxed bridge & builtins (capy_js_bridge.c). */
int capy_js_bridge_is_blocked_ident(const struct capy_js_vm *vm,
                                    const char *name, size_t len);
int capy_js_bridge_is_blocked_prop(const char *name, size_t len);
int capy_js_bridge_resolve_ident(struct capy_js_vm *vm, const char *name,
                                 size_t len, struct capy_js_val *out,
                                 int *handled);
int capy_js_bridge_call_native(struct capy_js_vm *vm,
                               enum capy_js_native_id nat,
                               const struct capy_js_val *args, size_t argc,
                               struct capy_js_val *out);
int capy_js_bridge_get_prop(struct capy_js_vm *vm, const struct capy_js_val *obj,
                            const char *prop, size_t prop_len,
                            struct capy_js_val *out);
int capy_js_bridge_set_prop(struct capy_js_vm *vm, const struct capy_js_val *obj,
                            const char *prop, size_t prop_len,
                            const struct capy_js_val *val);
int capy_js_bridge_call_method(struct capy_js_vm *vm,
                               const struct capy_js_val *obj,
                               const char *method, size_t method_len,
                               const struct capy_js_val *args, size_t argc,
                               struct capy_js_val *out);

/* Built-in stdlib method dispatchers (capy_js_builtins.c). */
int capy_js_builtins_call_math(struct capy_js_vm *vm, const char *m,
                               size_t mlen, const struct capy_js_val *args,
                               size_t argc, struct capy_js_val *out);
int capy_js_builtins_call_array(struct capy_js_vm *vm, size_t aid,
                                const char *m, size_t mlen,
                                const struct capy_js_val *args, size_t argc,
                                struct capy_js_val *out);
int capy_js_builtins_call_string(struct capy_js_vm *vm,
                                 const struct capy_js_val *obj, const char *m,
                                 size_t mlen, const struct capy_js_val *args,
                                 size_t argc, struct capy_js_val *out);

#endif /* CAPY_JS_INTERNAL_H */
