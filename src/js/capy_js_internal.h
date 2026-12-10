#ifndef CAPY_JS_INTERNAL_H
#define CAPY_JS_INTERNAL_H

/* Internal CapyJS lexer, value model, VM state, and bridge contracts. */

#include "capy_js.h"

#define CAPY_JS_IDENT_MAX 32u
#define CAPY_JS_LEXEME_MAX 256u
#define CAPY_JS_STR_ARENA_CAP 8192u
#define CAPY_JS_MAX_VARS 32u
#define CAPY_JS_MAX_FUNCS 12u
#define CAPY_JS_MAX_PARAMS 4u
#define CAPY_JS_MAX_ARGS 6u
#define CAPY_JS_MAX_SCRIPT_BYTES (64u * 1024u)

enum capy_js_tok_kind {
  TOK_EOF = 0,
  TOK_ERROR,
  TOK_IDENT,
  TOK_INT,
  TOK_STRING,
  TOK_KW_LET,
  TOK_KW_CONST,
  TOK_KW_VAR,
  TOK_KW_IF,
  TOK_KW_ELSE,
  TOK_KW_WHILE,
  TOK_KW_FOR,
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
  TOK_SEMI,
  TOK_COMMA,
  TOK_DOT,
  TOK_QUESTION,
  TOK_COLON,
  TOK_ASSIGN,
  TOK_PLUS_ASSIGN,
  TOK_MINUS_ASSIGN,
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
  TOK_AND_AND,
  TOK_OR_OR
};

struct capy_js_token {
  enum capy_js_tok_kind kind;
  size_t start;
  size_t len;
  int64_t int_val;
  char text[CAPY_JS_LEXEME_MAX];
};

enum capy_js_val_kind {
  VAL_UNDEFINED = 0,
  VAL_NULL,
  VAL_BOOL,
  VAL_INT,
  VAL_STRING,
  VAL_DOCUMENT,
  VAL_CONSOLE,
  VAL_ELEMENT
};

struct capy_js_val {
  enum capy_js_val_kind kind;
  int64_t num;
  size_t off;
  size_t len;
  size_t node_idx;
};

struct capy_js_var {
  char name[CAPY_JS_IDENT_MAX + 1u];
  uint32_t scope_depth;
  int is_const;
  struct capy_js_val val;
};

struct capy_js_func {
  char name[CAPY_JS_IDENT_MAX + 1u];
  size_t param_count;
  char params[CAPY_JS_MAX_PARAMS][CAPY_JS_IDENT_MAX + 1u];
  size_t body_pos;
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
  const char *src;
  size_t src_len;
  size_t pos;
  struct capy_js_token cur;

  char strings[CAPY_JS_STR_ARENA_CAP];
  size_t str_used;
  size_t max_str_bytes;

  struct capy_js_var vars[CAPY_JS_MAX_VARS];
  size_t var_count;
  struct capy_js_func funcs[CAPY_JS_MAX_FUNCS];
  size_t func_count;

  uint32_t depth;
  uint32_t expr_depth;
  uint32_t scope_depth;
  int error;
  enum capy_js_flow flow;
  struct capy_js_val return_val;
};

/* Tiny freestanding byte helpers (no libc dependency). */
size_t capy_js_cstr_len(const char *s);
int capy_js_mem_eq(const char *a, size_t alen, const char *b, size_t blen);
int capy_js_str_eq(const char *a, const char *b);
void capy_js_copy_cstr(char *dst, size_t cap, const char *src, size_t len);
char capy_js_ascii_lower(char c);

/* Lexer entry points. */
void capy_js_lex_seek(struct capy_js_vm *vm, size_t pos);
void capy_js_lex_next(struct capy_js_vm *vm);

/* VM arena & accounting helpers. */
int capy_js_fail(struct capy_js_vm *vm, int err);
int capy_js_charge_step(struct capy_js_vm *vm);
int capy_js_alloc_string(struct capy_js_vm *vm, const char *bytes, size_t len,
                         struct capy_js_val *out);
const char *capy_js_val_bytes(const struct capy_js_vm *vm,
                              const struct capy_js_val *v, size_t *len_out);
int capy_js_to_bool(const struct capy_js_val *v);
int capy_js_to_string(struct capy_js_vm *vm, const struct capy_js_val *v,
                      struct capy_js_val *out);

/* Sandboxed DOM bridge entry points (capy_js_bridge.c). */
int capy_js_bridge_is_blocked_ident(const char *name, size_t len);
int capy_js_bridge_is_blocked_prop(const char *name, size_t len);
int capy_js_bridge_resolve_ident(struct capy_js_vm *vm, const char *name,
                                 size_t len, struct capy_js_val *out,
                                 int *handled);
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

#endif /* CAPY_JS_INTERNAL_H */
