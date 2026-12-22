#include "capy_js_internal.h"

size_t capy_js_cstr_len(const char *s) {
  size_t n = 0;
  if (!s) return 0;
  while (s[n] != '\0') n++;
  return n;
}

int capy_js_mem_eq(const char *a, size_t alen, const char *b, size_t blen) {
  size_t i;
  if (alen != blen) return 0;
  for (i = 0; i < alen; i++) {
    if (a[i] != b[i]) return 0;
  }
  return 1;
}

int capy_js_str_eq(const char *a, const char *b) {
  size_t i = 0;
  if (!a || !b) return 0;
  while (a[i] != '\0' && b[i] != '\0') {
    if (a[i] != b[i]) return 0;
    i++;
  }
  return a[i] == b[i];
}

void capy_js_copy_cstr(char *dst, size_t cap, const char *src, size_t len) {
  size_t i;
  size_t take;
  if (!dst || cap == 0) return;
  take = len < cap - 1u ? len : cap - 1u;
  for (i = 0; i < take; i++) dst[i] = src[i];
  dst[take] = '\0';
}

char capy_js_ascii_lower(char c) {
  if (c >= 'A' && c <= 'Z') return (char)(c - 'A' + 'a');
  return c;
}

static int lex_is_space(unsigned char c) {
  return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' ||
         c == '\v';
}

static int lex_is_digit(unsigned char c) { return c >= '0' && c <= '9'; }

static int lex_hex_val(unsigned char c) {
  if (c >= '0' && c <= '9') return (int)(c - '0');
  if (c >= 'a' && c <= 'f') return (int)(c - 'a' + 10);
  if (c >= 'A' && c <= 'F') return (int)(c - 'A' + 10);
  return -1;
}

static int lex_is_ident_start(unsigned char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' ||
         c == '$';
}

static int lex_is_ident_cont(unsigned char c) {
  return lex_is_ident_start(c) || lex_is_digit(c);
}

static enum capy_js_tok_kind lex_keyword(const char *s, size_t len) {
  struct kw {
    const char *word;
    enum capy_js_tok_kind kind;
  };
  static const struct kw kws[] = {
      {"let", TOK_KW_LET},         {"const", TOK_KW_CONST},
      {"var", TOK_KW_VAR},         {"if", TOK_KW_IF},
      {"else", TOK_KW_ELSE},       {"while", TOK_KW_WHILE},
      {"do", TOK_KW_DO},           {"for", TOK_KW_FOR},
      {"switch", TOK_KW_SWITCH},   {"case", TOK_KW_CASE},
      {"default", TOK_KW_DEFAULT}, {"function", TOK_KW_FUNCTION},
      {"return", TOK_KW_RETURN},   {"break", TOK_KW_BREAK},
      {"continue", TOK_KW_CONTINUE}, {"true", TOK_KW_TRUE},
      {"false", TOK_KW_FALSE},     {"null", TOK_KW_NULL},
      {"undefined", TOK_KW_UNDEFINED}, {"typeof", TOK_KW_TYPEOF}};
  size_t i;
  for (i = 0; i < sizeof(kws) / sizeof(kws[0]); i++) {
    size_t klen = capy_js_cstr_len(kws[i].word);
    if (capy_js_mem_eq(s, len, kws[i].word, klen)) return kws[i].kind;
  }
  return TOK_IDENT;
}

static int lex_skip_ws_and_comments(struct capy_js_vm *vm) {
  int saw_nl = 0;
  while (vm->pos < vm->src_len) {
    unsigned char c = (unsigned char)vm->src[vm->pos];
    if (lex_is_space(c)) {
      if (c == '\n' || c == '\r') saw_nl = 1;
      vm->pos++;
      continue;
    }
    if (c == '/' && vm->pos + 1u < vm->src_len) {
      char next = vm->src[vm->pos + 1u];
      if (next == '/') {
        vm->pos += 2u;
        while (vm->pos < vm->src_len && vm->src[vm->pos] != '\n') vm->pos++;
        continue;
      }
      if (next == '*') {
        vm->pos += 2u;
        while (vm->pos + 1u < vm->src_len &&
               !(vm->src[vm->pos] == '*' && vm->src[vm->pos + 1u] == '/')) {
          if (vm->src[vm->pos] == '\n' || vm->src[vm->pos] == '\r') saw_nl = 1;
          vm->pos++;
        }
        if (vm->pos + 1u >= vm->src_len) {
          vm->pos = vm->src_len;
          return saw_nl;
        }
        vm->pos += 2u;
        continue;
      }
    }
    break;
  }
  return saw_nl;
}

static void lex_string(struct capy_js_vm *vm, char quote) {
  size_t out = 0;
  vm->pos++; /* skip opening quote */
  while (vm->pos < vm->src_len) {
    char c = vm->src[vm->pos++];
    if (c == quote) {
      vm->cur.kind = TOK_STRING;
      vm->cur.len = out;
      vm->cur.text[out] = '\0';
      return;
    }
    if (quote != '`' && (c == '\n' || c == '\r')) {
      vm->cur.kind = TOK_ERROR;
      return;
    }
    if (c == '\\') {
      char esc;
      if (vm->pos >= vm->src_len) {
        vm->cur.kind = TOK_ERROR;
        return;
      }
      esc = vm->src[vm->pos++];
      if (esc == 'n') c = '\n';
      else if (esc == 't') c = '\t';
      else if (esc == 'r') c = '\r';
      else if (esc == '0') c = '\0';
      else if (esc == 'x' && vm->pos + 1u < vm->src_len) {
        int h0 = lex_hex_val((unsigned char)vm->src[vm->pos]);
        int h1 = lex_hex_val((unsigned char)vm->src[vm->pos + 1u]);
        if (h0 >= 0 && h1 >= 0) {
          c = (char)((h0 << 4) | h1);
          vm->pos += 2u;
        } else {
          c = esc;
        }
      } else {
        c = esc;
      }
    }
    if (out + 1u >= CAPY_JS_LEXEME_MAX) {
      vm->cur.kind = TOK_ERROR;
      return;
    }
    vm->cur.text[out++] = c;
  }
  vm->cur.kind = TOK_ERROR;
}

static void lex_number(struct capy_js_vm *vm) {
  size_t start = vm->pos;
  uint64_t ival = 0;
  int int_overflow = 0;
  int is_float = 0;

  /* Hex integer literal: 0x... / 0X... */
  if (vm->src[vm->pos] == '0' && vm->pos + 1u < vm->src_len &&
      (vm->src[vm->pos + 1u] == 'x' || vm->src[vm->pos + 1u] == 'X')) {
    int digits = 0;
    vm->pos += 2u;
    while (vm->pos < vm->src_len) {
      int hv = lex_hex_val((unsigned char)vm->src[vm->pos]);
      if (hv < 0) break;
      digits = 1;
      if (ival > (9223372036854775807ULL - (uint64_t)hv) / 16ULL) {
        int_overflow = 1;
      } else {
        ival = (ival << 4) | (uint64_t)hv;
      }
      vm->pos++;
    }
    if (!digits || int_overflow) {
      vm->cur.kind = TOK_ERROR;
      return;
    }
    vm->cur.kind = TOK_INT;
    vm->cur.int_val = (int64_t)ival;
    vm->cur.float_val = (double)ival;
    vm->cur.len = vm->pos - start;
    return;
  }

  while (vm->pos < vm->src_len && lex_is_digit((unsigned char)vm->src[vm->pos])) {
    uint64_t d = (uint64_t)(vm->src[vm->pos] - '0');
    if (ival > (9223372036854775807ULL - d) / 10ULL) {
      int_overflow = 1;
    } else {
      ival = ival * 10ULL + d;
    }
    vm->pos++;
  }
  if (vm->pos < vm->src_len && vm->src[vm->pos] == '.' &&
      (vm->pos > start || (vm->pos + 1u < vm->src_len &&
                           lex_is_digit((unsigned char)vm->src[vm->pos + 1u])))) {
    is_float = 1;
    vm->pos++;
    while (vm->pos < vm->src_len &&
           lex_is_digit((unsigned char)vm->src[vm->pos])) {
      vm->pos++;
    }
  }
  if (vm->pos < vm->src_len &&
      (vm->src[vm->pos] == 'e' || vm->src[vm->pos] == 'E')) {
    size_t ep = vm->pos + 1u;
    if (ep < vm->src_len && (vm->src[ep] == '+' || vm->src[ep] == '-')) ep++;
    if (ep < vm->src_len && lex_is_digit((unsigned char)vm->src[ep])) {
      is_float = 1;
      vm->pos = ep;
      while (vm->pos < vm->src_len &&
             lex_is_digit((unsigned char)vm->src[vm->pos])) {
        vm->pos++;
      }
    }
  }
  vm->cur.len = vm->pos - start;
  if (!is_float && !int_overflow) {
    vm->cur.kind = TOK_INT;
    vm->cur.int_val = (int64_t)ival;
    vm->cur.float_val = (double)ival;
  } else {
    int ok = 0;
    double dv = capy_js_parse_float_str(vm->src + start, vm->cur.len, &ok);
    if (!ok) {
      vm->cur.kind = TOK_ERROR;
      return;
    }
    vm->cur.kind = TOK_FLOAT;
    vm->cur.float_val = dv;
    vm->cur.int_val = (int64_t)dv;
  }
}

static enum capy_js_tok_kind lex_punct(struct capy_js_vm *vm, char c) {
  char n1 = (vm->pos + 1u < vm->src_len) ? vm->src[vm->pos + 1u] : '\0';
  char n2 = (vm->pos + 2u < vm->src_len) ? vm->src[vm->pos + 2u] : '\0';
  vm->pos++;
  switch (c) {
    case '(': return TOK_LPAREN;
    case ')': return TOK_RPAREN;
    case '{': return TOK_LBRACE;
    case '}': return TOK_RBRACE;
    case '[': return TOK_LBRACKET;
    case ']': return TOK_RBRACKET;
    case ';': return TOK_SEMI;
    case ',': return TOK_COMMA;
    case '.': return TOK_DOT;
    case '?': return TOK_QUESTION;
    case ':': return TOK_COLON;
    case '~': return TOK_TILDE;
    case '^':
      if (n1 == '=') { vm->pos++; return TOK_CARET_ASSIGN; }
      return TOK_CARET;
    case '*':
      if (n1 == '=') { vm->pos++; return TOK_STAR_ASSIGN; }
      return TOK_STAR;
    case '/':
      if (n1 == '=') { vm->pos++; return TOK_SLASH_ASSIGN; }
      return TOK_SLASH;
    case '%':
      if (n1 == '=') { vm->pos++; return TOK_PERCENT_ASSIGN; }
      return TOK_PERCENT;
    case '=':
      if (n1 == '=' && n2 == '=') { vm->pos += 2u; return TOK_STRICT_EQ; }
      if (n1 == '=') { vm->pos++; return TOK_EQ; }
      if (n1 == '>') { vm->pos++; return TOK_ARROW; }
      return TOK_ASSIGN;
    case '!':
      if (n1 == '=' && n2 == '=') { vm->pos += 2u; return TOK_STRICT_NE; }
      if (n1 == '=') { vm->pos++; return TOK_NE; }
      return TOK_BANG;
    case '<':
      if (n1 == '<' && n2 == '=') { vm->pos += 2u; return TOK_LSHIFT_ASSIGN; }
      if (n1 == '<') { vm->pos++; return TOK_LSHIFT; }
      if (n1 == '=') { vm->pos++; return TOK_LE; }
      return TOK_LT;
    case '>':
      if (n1 == '>' && n2 == '>') { vm->pos += 2u; return TOK_URSHIFT; }
      if (n1 == '>' && n2 == '=') { vm->pos += 2u; return TOK_RSHIFT_ASSIGN; }
      if (n1 == '>') { vm->pos++; return TOK_RSHIFT; }
      if (n1 == '=') { vm->pos++; return TOK_GE; }
      return TOK_GT;
    case '+':
      if (n1 == '=') { vm->pos++; return TOK_PLUS_ASSIGN; }
      if (n1 == '+') { vm->pos++; return TOK_PLUS_PLUS; }
      return TOK_PLUS;
    case '-':
      if (n1 == '=') { vm->pos++; return TOK_MINUS_ASSIGN; }
      if (n1 == '-') { vm->pos++; return TOK_MINUS_MINUS; }
      return TOK_MINUS;
    case '&':
      if (n1 == '&') { vm->pos++; return TOK_AND_AND; }
      if (n1 == '=') { vm->pos++; return TOK_AMP_ASSIGN; }
      return TOK_AMP;
    case '|':
      if (n1 == '|') { vm->pos++; return TOK_OR_OR; }
      if (n1 == '=') { vm->pos++; return TOK_PIPE_ASSIGN; }
      return TOK_PIPE;
    default: return TOK_ERROR;
  }
}

void capy_js_lex_next(struct capy_js_vm *vm) {
  unsigned char c;
  int saw_nl = lex_skip_ws_and_comments(vm);
  vm->cur.start = vm->pos;
  vm->cur.len = 0;
  vm->cur.had_newline = saw_nl;
  vm->cur.int_val = 0;
  vm->cur.float_val = 0.0;
  vm->cur.text[0] = '\0';
  if (vm->pos >= vm->src_len) {
    vm->cur.kind = TOK_EOF;
    return;
  }
  c = (unsigned char)vm->src[vm->pos];
  if (c == '"' || c == '\'' || c == '`') {
    lex_string(vm, (char)c);
    return;
  }
  if (lex_is_digit(c) ||
      (c == '.' && vm->pos + 1u < vm->src_len &&
       lex_is_digit((unsigned char)vm->src[vm->pos + 1u]))) {
    lex_number(vm);
    return;
  }
  if (lex_is_ident_start(c)) {
    size_t start = vm->pos;
    size_t len;
    while (vm->pos < vm->src_len &&
           lex_is_ident_cont((unsigned char)vm->src[vm->pos])) {
      vm->pos++;
    }
    len = vm->pos - start;
    if (len >= CAPY_JS_LEXEME_MAX) {
      vm->cur.kind = TOK_ERROR;
      return;
    }
    capy_js_copy_cstr(vm->cur.text, sizeof(vm->cur.text), vm->src + start, len);
    vm->cur.len = len;
    vm->cur.kind = lex_keyword(vm->cur.text, len);
    return;
  }
  vm->cur.kind = lex_punct(vm, (char)c);
  vm->cur.len = vm->pos - vm->cur.start;
}

void capy_js_lex_seek(struct capy_js_vm *vm, size_t pos) {
  vm->pos = pos <= vm->src_len ? pos : vm->src_len;
  capy_js_lex_next(vm);
}
