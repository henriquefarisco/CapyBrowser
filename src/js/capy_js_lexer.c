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
      {"for", TOK_KW_FOR},         {"function", TOK_KW_FUNCTION},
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

static void lex_skip_ws_and_comments(struct capy_js_vm *vm) {
  while (vm->pos < vm->src_len) {
    unsigned char c = (unsigned char)vm->src[vm->pos];
    if (lex_is_space(c)) {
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
          vm->pos++;
        }
        if (vm->pos + 1u >= vm->src_len) {
          vm->pos = vm->src_len;
          return;
        }
        vm->pos += 2u;
        continue;
      }
    }
    break;
  }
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
    if (c == '\n' || c == '\r') {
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
      else c = esc;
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
  uint64_t val = 0;
  size_t start = vm->pos;
  while (vm->pos < vm->src_len && lex_is_digit((unsigned char)vm->src[vm->pos])) {
    uint64_t d = (uint64_t)(vm->src[vm->pos] - '0');
    if (val > (9223372036854775807ULL - d) / 10ULL) {
      vm->cur.kind = TOK_ERROR;
      return;
    }
    val = val * 10ULL + d;
    vm->pos++;
  }
  vm->cur.kind = TOK_INT;
  vm->cur.int_val = (int64_t)val;
  vm->cur.len = vm->pos - start;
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
    case ';': return TOK_SEMI;
    case ',': return TOK_COMMA;
    case '.': return TOK_DOT;
    case '?': return TOK_QUESTION;
    case ':': return TOK_COLON;
    case '*': return TOK_STAR;
    case '/': return TOK_SLASH;
    case '%': return TOK_PERCENT;
    case '=':
      if (n1 == '=' && n2 == '=') { vm->pos += 2u; return TOK_STRICT_EQ; }
      if (n1 == '=') { vm->pos++; return TOK_EQ; }
      return TOK_ASSIGN;
    case '!':
      if (n1 == '=' && n2 == '=') { vm->pos += 2u; return TOK_STRICT_NE; }
      if (n1 == '=') { vm->pos++; return TOK_NE; }
      return TOK_BANG;
    case '<':
      if (n1 == '=') { vm->pos++; return TOK_LE; }
      return TOK_LT;
    case '>':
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
      return TOK_ERROR;
    case '|':
      if (n1 == '|') { vm->pos++; return TOK_OR_OR; }
      return TOK_ERROR;
    default: return TOK_ERROR;
  }
}

void capy_js_lex_next(struct capy_js_vm *vm) {
  unsigned char c;
  lex_skip_ws_and_comments(vm);
  vm->cur.start = vm->pos;
  vm->cur.len = 0;
  vm->cur.int_val = 0;
  vm->cur.text[0] = '\0';
  if (vm->pos >= vm->src_len) {
    vm->cur.kind = TOK_EOF;
    return;
  }
  c = (unsigned char)vm->src[vm->pos];
  if (c == '"' || c == '\'') {
    lex_string(vm, (char)c);
    return;
  }
  if (lex_is_digit(c)) {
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
