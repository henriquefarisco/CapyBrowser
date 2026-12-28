/*
 * CapyJS 2.0 (Wave 8/9b/10): Compact bytecode compiler & flat-locals stack VM.
 * Pure C11 freestanding (uses vm->hooks.alloc/free, zero libc malloc/stdio).
 * Falls back cleanly to the AST/tokbuf interpreter for unsupported syntax.
 */
#ifndef CAPY_JS2_BC_H
#define CAPY_JS2_BC_H

#include "capy_js2_eval_internal.h"

#define BC_MAX_DEPTH   64
#define BC_MAX_LOCALS  256u
#define BC_MAX_LOOPS   16u
#define BC_MAX_PATCH   32u
#define BC_MAX_CODE    262144u
#define BC_MAX_CONST   32768u
#define BC_MAX_STRBUF  1048576u
#define BC_MAX_TRIES   8u
#define BC_MAX_ITERS   8u
#define BC_MAX_FNS     512u
#define BC_MAX_PARAMS  16u
#define BC_MAX_ENVS    14u

enum j2_bc_op {
  OP_NOP = 0,
  OP_PUSH_UNDEF,
  OP_PUSH_NULL,
  OP_PUSH_BOOL,          /* a = 0/1 */
  OP_PUSH_NUM,           /* b = num const idx */
  OP_PUSH_STR,           /* b = str const idx */
  OP_PUSH_THIS,
  OP_POP,
  OP_NIP,                /* [a, b] -> [b] */
  OP_DUP,
  OP_DUP2,
  OP_GET_LOC,            /* a = local slot */
  OP_SET_LOC,            /* a = local slot (keeps value on stack) */
  OP_SET_LOC_POP,        /* a = local slot, aux = 1(init)/0(reassign) */
  OP_INC_LOC,            /* a = local slot, aux = bit0(dec)|bit1(pre) */
  OP_GET_G,              /* b = str const idx */
  OP_SET_G,              /* b = str const idx (keeps value on stack) */
  OP_DEF_G,              /* b = str const idx, aux = bit0(const)|bit1(var->base_env) */
  OP_INC_G,              /* b = str const idx, aux = bit0(dec)|bit1(pre) */
  OP_GET_PROP,           /* b = str const idx */
  OP_SET_PROP,           /* b = str const idx ([obj, val] -> [val]) */
  OP_INC_PROP,           /* b = str const idx, aux = bit0(dec)|bit1(pre) */
  OP_DELETE_PROP,        /* b = str const idx ([obj] -> [bool]) */
  OP_GET_IDX,            /* [obj, idx] -> [val] */
  OP_SET_IDX,            /* [obj, idx, val] -> [val] */
  OP_INC_IDX,            /* aux = bit0(dec)|bit1(pre), [obj, idx] -> [res] */
  OP_DELETE_IDX,         /* [obj, idx] -> [bool] */
  OP_NEW_ARR,            /* a = element count */
  OP_ARR_PUSH,           /* [arr, val] -> [arr] */
  OP_ARR_SPREAD,         /* [arr, src] -> [arr] */
  OP_NEW_OBJ,            /* a = pair count */
  OP_OBJ_SET_DYN,        /* [obj, key, val] -> [obj] */
  OP_OBJ_SPREAD,         /* [obj, src] -> [obj] */
  OP_NEW_REGEX,          /* a = flags str idx, b = pattern str idx */
  OP_NEG,
  OP_POS,
  OP_NOT,
  OP_BIT_NOT,
  OP_TYPEOF,
  OP_ADD,
  OP_SUB,
  OP_MUL,
  OP_DIV,
  OP_MOD,
  OP_POW,
  OP_BAND,
  OP_BOR,
  OP_BXOR,
  OP_SHL,
  OP_SHR,
  OP_USHR,
  OP_LT,
  OP_LE,
  OP_GT,
  OP_GE,
  OP_EQ,
  OP_NE,
  OP_EEE,
  OP_NEE,
  OP_INSTANCEOF,
  OP_IN,
  OP_JMP,                /* b = target pc */
  OP_JMP_IF_FALSE,       /* b = target pc (pops cond) */
  OP_JMP_IF_TRUE,        /* b = target pc (pops cond) */
  OP_JMP_IF_FALSE_K,     /* b = target pc (falsy -> keep & jmp, else pop) */
  OP_JMP_IF_TRUE_K,      /* b = target pc (truthy -> keep & jmp, else pop) */
  OP_JMP_IF_NN_K,        /* b = target pc (non-nullish -> keep & jmp, else pop) */
  OP_JMP_IF_NULLISH_U,   /* b = target pc (nullish -> push undef & jmp, else keep) */
  OP_CALL,               /* a = argc ([callee, args...]) */
  OP_CALL_SPREAD,        /* [callee, args_arr] -> [res] */
  OP_CALL_METHOD,        /* a = argc, b = str const idx ([obj, args...]) */
  OP_CALL_METHOD_SPREAD, /* b = str const idx ([obj, args_arr] -> [res]) */
  OP_NEW,                /* a = argc ([ctor, args...]) */
  OP_NEW_SPREAD,         /* [ctor, args_arr] -> [inst] */
  OP_TRY_PUSH,           /* b = try table idx */
  OP_TRY_POP,
  OP_FIN_ENTER,          /* transition top handler into finally */
  OP_FIN_END,            /* finish finally, resume pending return/throw */
  OP_THROW,              /* pops exception value and throws */
  OP_CATCH_VAL,          /* pushes active caught exception value */
  OP_ITER_PUSH,          /* aux = 0(for..in)/1(for..of), pops iterable */
  OP_ITER_NEXT,          /* b = end pc (done -> pop & jmp, else push next) */
  OP_ITER_POP,           /* pops active iterator */
  OP_PUSH_ENV,           /* creates child j2_env for block scope in closure mode */
  OP_POP_ENV,
  OP_MAKE_FN,            /* b = fn_tmpl idx -> pushes struct j2_fn closure */
  OP_MAKE_CLASS,         /* aux = has_super, b = ctor_tmpl idx (or UINT32_MAX) */
  OP_CLASS_METHOD,       /* aux = is_static, b = name str idx ([ctor, fn] -> [ctor]) */
  OP_CHARGE,             /* cooperative step/yield/abort check */
  OP_RET,                /* pops return value */
  OP_RET_UNDEF
};

struct j2_bc_ins {
  uint8_t op;
  uint8_t aux;
  uint16_t a;
  uint32_t b;
};

struct j2_bc_str {
  uint32_t off;
  uint32_t len;
};

struct j2_bc_try {
  uint32_t catch_pc;
  uint32_t finally_pc;
  uint16_t sp;
  uint8_t has_catch;
  uint8_t has_finally;
};

struct j2_bc_fn_tmpl {
  uint32_t name_idx;  /* UINT32_MAX if anonymous */
  uint32_t param_idx[BC_MAX_PARAMS];
  const char *def_src[BC_MAX_PARAMS];
  size_t def_len[BC_MAX_PARAMS];
  uint16_t param_count;
  int16_t rest_idx;
  uint8_t is_arrow;
  uint8_t is_async;
  uint8_t is_expr_body;
  uint8_t pad;
  const char *body_src;
  size_t body_len;
  const struct j2_tokbuf *body_tb;
  size_t body_tpos;
  size_t body_tend;
  struct j2_bc *sub_bc;
};

struct j2_bc {
  struct j2_bc_ins *code;
  uint32_t code_len;
  uint32_t code_cap;
  double *nums;
  uint32_t num_len;
  uint32_t num_cap;
  struct j2_bc_str *strs;
  uint32_t str_len;
  uint32_t str_cap;
  char *str_buf;
  uint32_t sbuf_len;
  uint32_t sbuf_cap;
  struct j2_bc_try *tries;
  uint32_t try_len;
  uint32_t try_cap;
  struct j2_bc_fn_tmpl *fns;
  uint32_t fn_len;
  uint32_t fn_cap;
  uint32_t param_str_idx[BC_MAX_PARAMS];
  uint8_t *loc_const;
  uint16_t nlocals;
  uint16_t nparams;
  int16_t rest_idx;
  uint16_t max_stack;
  uint8_t is_script;
  uint8_t has_closures;
  struct j2_bc *next;
};

struct bc_local {
  const char *name;
  uint16_t len;
  uint16_t slot;
  uint8_t is_const;
  uint8_t depth;
};

struct bc_loop {
  uint32_t brk_pcs[BC_MAX_PATCH];
  uint32_t brk_len;
  uint32_t cnt_pcs[BC_MAX_PATCH];
  uint32_t cnt_len;
  uint8_t scope_depth;
  uint8_t is_switch;
  uint8_t is_iter;
  uint8_t iter_depth;
  uint8_t try_depth;
  uint8_t env_depth;
};

struct bc_comp {
  struct j2_vm *vm;
  struct j2_bc *bc;
  struct j2_lx *lx;
  int failed;
  int is_script;
  int use_env;
  struct bc_local locs[BC_MAX_LOCALS];
  uint16_t loc_len;
  uint8_t scope_depth;
  uint8_t env_depth;
  uint8_t try_depth;
  uint8_t try_fin_depth;
  uint8_t iter_depth;
  struct bc_loop loops[BC_MAX_LOOPS];
  uint32_t loop_len;
  uint32_t cur_stack;
  uint32_t max_stack;
  uint32_t max_jmp_target;
  uint32_t last_pop_pc;
  int has_last_pop;
};

/* Core helpers (capy_js2_bc_emit.c). */
int bc_fail(struct bc_comp *c);
uint32_t bc_emit(struct bc_comp *c, uint8_t op, uint8_t aux, uint16_t a, uint32_t b);
void bc_patch(struct bc_comp *c, uint32_t pc, uint32_t target);
void bc_stk(struct bc_comp *c, int delta);
uint32_t bc_add_num(struct bc_comp *c, double v);
uint32_t bc_add_str(struct bc_comp *c, const char *s, size_t len);
uint32_t bc_add_unesc(struct bc_comp *c, const char *s, size_t len);
uint32_t bc_add_try(struct bc_comp *c, struct j2_bc_try tr);
uint32_t bc_add_fn(struct bc_comp *c, const struct j2_bc_fn_tmpl *ft);
int bc_find_loc(const struct bc_comp *c, const char *s, size_t len);
int bc_decl_loc(struct bc_comp *c, const char *s, size_t len, uint8_t is_const, int is_var);
void bc_pop_scope(struct bc_comp *c, uint8_t target_depth);
void bc_expr(struct bc_comp *c, int min_prec, int depth);
int bc_parse_fn_tmpl(struct bc_comp *c, int is_async, int is_decl, int is_method,
                     struct j2_bc_fn_tmpl *ft);
int bc_emit_fn_lit(struct bc_comp *c, int is_async, int is_decl, uint32_t *out_name_idx);

/* Modern syntax helpers (capy_js2_bc_ext.c). */
void bc_emit_tmpl(struct bc_comp *c, const char *s, size_t len, int depth);
void bc_emit_arr_lit(struct bc_comp *c, int depth);
void bc_emit_obj_lit(struct bc_comp *c, int depth);
uint16_t bc_emit_args_ex(struct bc_comp *c, int depth, int *is_spread);
int bc_emit_class(struct bc_comp *c, int bind_env, int depth);
void bc_stmt_for_iter(struct bc_comp *c, int depth);

/* Statement compiler (capy_js2_bc_stmt.c). */
void bc_push_loop(struct bc_comp *c, int is_switch, int is_iter);
void bc_pop_loop(struct bc_comp *c, uint32_t brk_t, uint32_t cnt_t);
void bc_var_decl(struct bc_comp *c, int is_const, int is_var, int depth);
void bc_emit_expr_pop(struct bc_comp *c, int depth);
void bc_stmt(struct bc_comp *c, int depth);

/* Entry points (capy_js2_bc_emit.c). */
struct j2_bc *j2_bc_compile_fn(struct j2_vm *vm, struct j2_fn *f);
struct j2_bc *j2_bc_compile_script(struct j2_vm *vm, struct j2_lx *lx);

/* Stack VM runner & lifecycle (capy_js2_bc_run.c). */
int j2_bc_run(struct j2_vm *vm, const struct j2_bc *bc, struct j2_env *outer_env,
              struct j2_val this_v, const struct j2_val *args, size_t argc,
              struct j2_val *out);
int j2_bc_call_fn(struct j2_vm *vm, struct j2_fn *f, struct j2_val this_v,
                  const struct j2_val *args, size_t argc, struct j2_val *out);
int j2_bc_eval_script(struct j2_vm *vm, struct j2_script_chunk *sc,
                      struct j2_val *out);
void j2_bc_gc_mark(struct j2_vm *vm, void (*mark_val)(struct j2_val));
void j2_bc_free_all(struct j2_vm *vm);

#endif /* CAPY_JS2_BC_H */
