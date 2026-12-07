#ifndef TREE_SITTER_ANGULAR_EXPRESSION_H_
#define TREE_SITTER_ANGULAR_EXPRESSION_H_

// Expression token scanner shared by raw and reference-decoded Angular contexts.
// Included from scanner.c after TokenType, Scanner, and interpolation helpers.

static inline int32_t unwrap_ref_char(int32_t c) {
  return c >= CODE_REFERENCE ? c - CODE_REFERENCE : c;
}

static inline bool is_id_start(int32_t c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || c == '$';
}

static inline bool is_digit(int32_t c) { return c >= '0' && c <= '9'; }

static inline bool is_regex_flag(int32_t c) {
  return c == 'd' || c == 'g' || c == 'i' || c == 'm' || c == 's' || c == 'u' || c == 'v' ||
         c == 'y';
}

static inline bool in_decoded_expr(const Scanner *scanner) {
  return (scanner->attr_mode >= ATTR_UNQUOTED && scanner->attr_mode <= ATTR_SINGLE_QUOTED) ||
         (in_interpolation((Scanner *)scanner) && !in_verbatim_interpolation((Scanner *)scanner));
}

// Consumes one character (decoding a character reference when `decode` is true).
// Sets *is_ref to true if a valid terminated reference was decoded (not OTHER_CHARACTER).
// Returns END_OF_TEXT on EOF.
// Note: when decode && lookahead == '&' and no valid reference follows, returns '&' only if
// no characters after '&' were consumed (so caller's mark_end stays valid for backtracking).
static int32_t read_expr_char(TSLexer *lexer, bool decode, bool *is_ref) {
  *is_ref = false;
  if (lexer->eof(lexer)) {
    return END_OF_TEXT;
  }
  int32_t c = lexer->lookahead;
  advance(lexer);
  if (!decode || c != '&') {
    return c;
  }
  int32_t next = lexer->lookahead;
  if (next != '#' && !((next | 0x20) >= 'a' && (next | 0x20) <= 'z')) {
    return '&';
  }
  Reference ref = read_reference(lexer, false);
  if (!ref.terminated || ref.character == OTHER_CHARACTER) {
    // An unterminated or unknown '&...' is not a decoded ASCII character.
    // Signal OTHER_CHARACTER so callers stop at their last mark_end.
    return OTHER_CHARACTER;
  }
  *is_ref = true;
  return unwrap_ref_char(ref.character);
}

// Whether `valid_symbols` has at least one token handled by scan_expression_token.
static bool any_expr_token_valid(const bool *valid_symbols) {
  for (unsigned t = EXPR_TOKEN_FIRST; t <= EXPR_TOKEN_LAST; t++) {
    if (valid_symbols[t]) {
      return true;
    }
  }
  return valid_symbols[EXPRESSION_COMMENT] || valid_symbols[STRING_START_DQ] ||
         valid_symbols[STRING_START_SQ] || valid_symbols[REFERENCE_STRING_START] ||
         valid_symbols[INTERPOLATION_END];
}

// Scans a number matching:
//   (\d+(_\d+)*|\.\d+(_\d+)*)(\.(\d+(_\d+)*)?|[eE][+-]?\d+(_\d+)*)*
// Called after consuming the first decoded character `first` (a digit or '.').
static bool scan_expr_number(TSLexer *lexer, bool decode, int32_t first) {
  bool is_ref = false;
  int32_t c = first;
  if (c == '.') {
    c = read_expr_char(lexer, decode, &is_ref);
    if (!is_digit(c)) {
      return false;
    }
  }
  // Consume remaining integer/fractional digits with '_' separators.
  lexer->mark_end(lexer);
  for (;;) {
    int32_t next = read_expr_char(lexer, decode, &is_ref);
    if (is_digit(next)) {
      lexer->mark_end(lexer);
      continue;
    }
    if (next == '_') {
      int32_t after = read_expr_char(lexer, decode, &is_ref);
      if (is_digit(after)) {
        lexer->mark_end(lexer);
        continue;
      }
      break;
    }
    // Check suffix: '.' optional(digits) or [eE][+-]?digits
    while (next == '.' || next == 'e' || next == 'E') {
      if (next == '.') {
        lexer->mark_end(lexer);
        next = read_expr_char(lexer, decode, &is_ref);
        if (is_digit(next)) {
          lexer->mark_end(lexer);
          for (;;) {
            next = read_expr_char(lexer, decode, &is_ref);
            if (is_digit(next)) {
              lexer->mark_end(lexer);
            } else if (next == '_') {
              int32_t after = read_expr_char(lexer, decode, &is_ref);
              if (is_digit(after)) {
                lexer->mark_end(lexer);
              } else {
                return true;
              }
            } else {
              break;
            }
          }
        }
      } else {
        int32_t sign_or_d = read_expr_char(lexer, decode, &is_ref);
        if (sign_or_d == '+' || sign_or_d == '-') {
          sign_or_d = read_expr_char(lexer, decode, &is_ref);
        }
        if (!is_digit(sign_or_d)) {
          return true;
        }
        lexer->mark_end(lexer);
        for (;;) {
          next = read_expr_char(lexer, decode, &is_ref);
          if (is_digit(next)) {
            lexer->mark_end(lexer);
          } else if (next == '_') {
            int32_t after = read_expr_char(lexer, decode, &is_ref);
            if (is_digit(after)) {
              lexer->mark_end(lexer);
            } else {
              return true;
            }
          } else {
            break;
          }
        }
      }
    }
    break;
  }
  lexer->result_symbol = EXPR_NUMBER;
  return true;
}

static enum TokenType match_expr_keyword(const char *word, unsigned len,
                                         const bool *valid_symbols) {
  static const struct {
    const char *text;
    unsigned len;
    enum TokenType sym;
  } KW[] = {
      {"as", 2, EXPR_AS},
      {"in", 2, EXPR_IN},
      {"let", 3, EXPR_LET},
      {"else", 4, EXPR_ELSE},
      {"then", 4, EXPR_THEN},
      {"void", 4, EXPR_VOID},
      {"when", 4, EXPR_WHEN},
      {"typeof", 6, EXPR_TYPEOF},
      {"context", 7, EXPR_CONTEXT},
      {"instanceof", 10, EXPR_INSTANCEOF},
  };
  for (unsigned i = 0; i < sizeof(KW) / sizeof(KW[0]); i++) {
    if (KW[i].len == len && memcmp(KW[i].text, word, len) == 0 && valid_symbols[KW[i].sym]) {
      return KW[i].sym;
    }
  }
  return (enum TokenType)0;
}

// Scans identifier, keyword, _hyphenated_key, or _template_binding_key after consuming `first`.
static bool scan_expr_word(TSLexer *lexer, bool decode, int32_t first, const bool *valid_symbols) {
  char word[12];
  unsigned len = 0;
  word[len++] = (char)first;
  lexer->mark_end(lexer);

  bool is_ref = false;
  int32_t c;
  for (;;) {
    c = read_expr_char(lexer, decode, &is_ref);
    if (!is_identifier_part(c)) {
      break;
    }
    if (len < sizeof(word)) {
      word[len] = (char)c;
    }
    if (len <= sizeof(word)) {
      len++;
    }
    lexer->mark_end(lexer);
  }

  // Check _hyphenated_key: name (\s*-\s* name)+
  if (valid_symbols[EXPR_HYPHENATED_KEY]) {
    bool hyphenated = false;
    int32_t cur = c;
    bool cur_is_ref = is_ref;
    for (;;) {
      while (!cur_is_ref && iswspace(cur)) {
        cur = read_expr_char(lexer, decode, &cur_is_ref);
      }
      if (cur != '-') {
        break;
      }
      cur = read_expr_char(lexer, decode, &cur_is_ref);
      while (!cur_is_ref && iswspace(cur)) {
        cur = read_expr_char(lexer, decode, &cur_is_ref);
      }
      if (!is_id_start(cur)) {
        break;
      }
      lexer->mark_end(lexer);
      hyphenated = true;
      for (;;) {
        cur = read_expr_char(lexer, decode, &cur_is_ref);
        if (!is_identifier_part(cur)) {
          break;
        }
        lexer->mark_end(lexer);
      }
    }
    if (hyphenated) {
      lexer->result_symbol = EXPR_HYPHENATED_KEY;
      return true;
    }
  }

  // Check _template_binding_key: name (- name)* (unquoted structural directive)
  if (valid_symbols[EXPR_TEMPLATE_BINDING_KEY]) {
    bool hyphenated = false;
    int32_t cur = c;
    for (;;) {
      if (cur != '-') {
        break;
      }
      cur = read_expr_char(lexer, decode, &is_ref);
      if (!is_id_start(cur)) {
        break;
      }
      lexer->mark_end(lexer);
      hyphenated = true;
      for (;;) {
        cur = read_expr_char(lexer, decode, &is_ref);
        if (!is_identifier_part(cur)) {
          break;
        }
        lexer->mark_end(lexer);
      }
    }
    if (hyphenated) {
      lexer->result_symbol = EXPR_TEMPLATE_BINDING_KEY;
      return true;
    }
    // Single word: then/else/context win over _template_binding_key
    enum TokenType kw = match_expr_keyword(word, len, valid_symbols);
    if (kw) {
      lexer->result_symbol = kw;
      return true;
    }
    lexer->result_symbol = EXPR_TEMPLATE_BINDING_KEY;
    return true;
  }

  enum TokenType kw = match_expr_keyword(word, len, valid_symbols);
  if (kw) {
    lexer->result_symbol = kw;
    return true;
  }
  if (valid_symbols[EXPR_IDENTIFIER]) {
    lexer->result_symbol = EXPR_IDENTIFIER;
    return true;
  }
  return false;
}

// Scans a double- or single-quoted binding comment after its opening "//" has been consumed.
// Mirrors 1a6b99db: stops before a trailing run of [\x00-\x08] + whitespace right before `quote`,
// which the quote's whitespace prefix consumed instead of the comment.
static bool scan_binding_comment_rest(TSLexer *lexer, int32_t quote, enum TokenType sym) {
  lexer->mark_end(lexer);
  while (!lexer->eof(lexer) && lexer->lookahead != quote) {
    if (lexer->lookahead == 0) {
      // Matches 1a6b99db: ts_lex's [^"] stops at NUL, so a trailing NUL + whitespace before `quote`
      // is consumed by the quote's whitespace prefix rather than the comment.
      while (!lexer->eof(lexer) && lexer->lookahead != quote &&
             ((lexer->lookahead >= 0 && lexer->lookahead <= ' ') || lexer->lookahead == 0xA0)) {
        advance(lexer);
      }
      if (lexer->lookahead == quote) {
        break;
      }
      if (!lexer->eof(lexer)) {
        advance(lexer);
        lexer->mark_end(lexer);
      }
      continue;
    }
    advance(lexer);
    lexer->mark_end(lexer);
  }
  lexer->result_symbol = sym;
  return true;
}

static bool scan_let_comment_rest(TSLexer *lexer, enum TokenType sym) {
  lexer->mark_end(lexer);
  while (!lexer->eof(lexer) && lexer->lookahead != 0) {
    int32_t c = lexer->lookahead;
    if (c == ';') {
      break;
    }
    if (c == '\'' || c == '"' || c == '`') {
      int32_t q = c;
      advance(lexer);
      bool closed = false;
      while (!lexer->eof(lexer) && lexer->lookahead != 0) {
        int32_t qc = lexer->lookahead;
        advance(lexer);
        if (qc == '\\') {
          if (lexer->eof(lexer) || lexer->lookahead == 0) {
            break;
          }
          advance(lexer);
        } else if (qc == q) {
          closed = true;
          break;
        }
      }
      if (!closed) {
        break;
      }
      lexer->mark_end(lexer);
      continue;
    }
    advance(lexer);
    lexer->mark_end(lexer);
  }
  lexer->result_symbol = sym;
  return true;
}

static bool scan_block_param_comment_rest(TSLexer *lexer, enum TokenType sym) {
  lexer->mark_end(lexer);
  unsigned depth = 0;
  while (!lexer->eof(lexer) && lexer->lookahead != 0) {
    int32_t c = lexer->lookahead;
    if (c == ';') {
      break;
    }
    if (c == ')') {
      if (depth == 0) {
        break;
      }
      advance(lexer);
      depth--;
      if (depth == 0) {
        lexer->mark_end(lexer);
      }
      continue;
    }
    if (c == '(') {
      advance(lexer);
      depth++;
      continue;
    }
    if (c == '\\') {
      advance(lexer);
      if (lexer->eof(lexer) || lexer->lookahead == 0) {
        break;
      }
      advance(lexer);
      if (depth == 0) {
        lexer->mark_end(lexer);
      }
      continue;
    }
    if (c == '\'' || c == '"' || c == '`') {
      int32_t q = c;
      advance(lexer);
      bool closed = false;
      while (!lexer->eof(lexer) && lexer->lookahead != 0) {
        int32_t qc = lexer->lookahead;
        advance(lexer);
        if (qc == '\\') {
          if (lexer->eof(lexer) || lexer->lookahead == 0) {
            break;
          }
          advance(lexer);
        } else if (qc == q) {
          closed = true;
          break;
        }
      }
      if (!closed) {
        break;
      }
      if (depth == 0) {
        lexer->mark_end(lexer);
      }
      continue;
    }
    advance(lexer);
    if (depth == 0) {
      lexer->mark_end(lexer);
    }
  }
  lexer->result_symbol = sym;
  return true;
}

static bool scan_icu_comment_rest(TSLexer *lexer, enum TokenType sym) {
  lexer->mark_end(lexer);
  while (!lexer->eof(lexer) && lexer->lookahead != 0 && lexer->lookahead != ',') {
    advance(lexer);
    lexer->mark_end(lexer);
  }
  lexer->result_symbol = sym;
  return true;
}

// Scans string contents, escape, or closing quote inside a plain/decoded string literal
// (not an interpolation string containing '&', which scan_reference_string_piece handles).
static bool scan_plain_string_piece(Scanner *scanner, TSLexer *lexer, const bool *valid_symbols) {
  bool dq = valid_symbols[STRING_END_DQ];
  int32_t quote = dq ? '"' : '\'';
  enum TokenType end_sym = dq ? STRING_END_DQ : STRING_END_SQ;
  bool decode = in_decoded_expr(scanner);

  if (lexer->eof(lexer) || lexer->lookahead == 0) {
    return false;
  }

  bool has_chars = false;
  for (;;) {
    if (lexer->eof(lexer) || lexer->lookahead == 0) {
      if (has_chars) {
        lexer->result_symbol = STRING_CHARS;
        return true;
      }
      return false;
    }
    int32_t raw_c = lexer->lookahead;
    if (raw_c == quote) {
      if (has_chars) {
        lexer->result_symbol = STRING_CHARS;
        return true;
      }
      advance(lexer);
      lexer->mark_end(lexer);
      lexer->result_symbol = end_sym;
      return true;
    }
    if (raw_c == '\\') {
      if (has_chars) {
        lexer->result_symbol = STRING_CHARS;
        return true;
      }
      TemplateLexer raw = {.interpolation = in_interpolation(scanner), .verbatim = !decode};
      advance(lexer);
      if (!read_escape(&raw, lexer, NULL)) {
        return false;
      }
      lexer->mark_end(lexer);
      lexer->result_symbol = ESCAPE;
      return true;
    }
    if (decode && raw_c == '&') {
      // Mark before '&' in case it decodes to quote or '\\' after some chars.
      advance(lexer);
      int32_t next = lexer->lookahead;
      if (next == '#' || ((next | 0x20) >= 'a' && (next | 0x20) <= 'z')) {
        Reference ref = read_reference(lexer, false);
        int32_t dc = ref.terminated ? unwrap_ref_char(ref.character) : OTHER_CHARACTER;
        if (dc == quote) {
          if (has_chars) {
            lexer->result_symbol = STRING_CHARS;
            return true;
          }
          lexer->mark_end(lexer);
          lexer->result_symbol = end_sym;
          return true;
        }
        if (dc == '\\') {
          if (has_chars) {
            lexer->result_symbol = STRING_CHARS;
            return true;
          }
          TemplateLexer raw = {.interpolation = in_interpolation(scanner), .verbatim = false};
          if (!read_escape(&raw, lexer, NULL)) {
            return false;
          }
          lexer->mark_end(lexer);
          lexer->result_symbol = ESCAPE;
          return true;
        }
      }
      lexer->mark_end(lexer);
      has_chars = true;
      continue;
    }
    advance(lexer);
    lexer->mark_end(lexer);
    has_chars = true;
  }
}

// Scans immediate regex closing '/'.
static bool scan_immediate_regex_close(Scanner *scanner, TSLexer *lexer) {
  bool decode = in_decoded_expr(scanner);
  bool is_ref = false;
  int32_t c = read_expr_char(lexer, decode, &is_ref);
  if (c == '/') {
    lexer->mark_end(lexer);
    lexer->result_symbol = EXPR_REGEX_CLOSE;
    return true;
  }
  return false;
}

// Unified expression token scanner (handles both raw and reference-decoded expressions).
// Caller has already skipped standard HTML whitespace (`after_whitespace` records whether any was
// skipped so immediate tokens such as regular_expression_flags require adjacency).
static bool scan_expression_token(Scanner *scanner, TSLexer *lexer, PendingText pending,
                                  bool after_whitespace, const bool *valid_symbols) {
  // Skip any remaining chars in [\t-\x20\xA0] (extras includes 0x0E..0x1F, not in iswspace).
  while (is_html_whitespace(lexer->lookahead)) {
    skip(lexer);
    after_whitespace = true;
  }
  if (lexer->eof(lexer)) {
    return false;
  }

  bool decode = in_decoded_expr(scanner);
  bool had_ws_prefix = false;
  bool first_is_ref = false;
  int32_t first = END_OF_TEXT;
  bool raw_quote_start = false;

  // Step 1: Consume optional WHITESPACE_PREFIX in decoded mode:
  //   (WHITESPACE_REFERENCE | [\x00-\x08]) ([\x00-\x20\xA0] | WHITESPACE_REFERENCE)*
  if (decode) {
    if (lexer->lookahead >= 0 && lexer->lookahead <= 8) {
      had_ws_prefix = true;
      advance(lexer);
      lexer->mark_end(lexer);
    } else if (lexer->lookahead == '&') {
      // Save whether this starts an interpolation reference string or interpolation close.
      advance(lexer);
      int32_t next = lexer->lookahead;
      if (next == '#' || ((next | 0x20) >= 'a' && (next | 0x20) <= 'z')) {
        Reference ref = read_reference(lexer, false);
        if (ref.terminated && ref.character == WHITESPACE_REFERENCE) {
          had_ws_prefix = true;
          lexer->mark_end(lexer);
        } else if (ref.terminated && ref.character != OTHER_CHARACTER) {
          first = unwrap_ref_char(ref.character);
          first_is_ref = true;
        } else {
          // Unknown or unterminated '&...': cannot start a decoded expression token.
          return false;
        }
      } else {
        first = '&';
      }
    }
    if (had_ws_prefix) {
      for (;;) {
        if (lexer->eof(lexer)) {
          first = END_OF_TEXT;
          break;
        }
        int32_t la = lexer->lookahead;
        if ((la >= 0 && la <= ' ') || la == 0xA0) {
          advance(lexer);
          lexer->mark_end(lexer);
          continue;
        }
        if (la == '&') {
          advance(lexer);
          int32_t next = lexer->lookahead;
          if (next == '#' || ((next | 0x20) >= 'a' && (next | 0x20) <= 'z')) {
            Reference ref = read_reference(lexer, false);
            if (ref.terminated && ref.character == WHITESPACE_REFERENCE) {
              lexer->mark_end(lexer);
              continue;
            }
            if (ref.terminated && ref.character != OTHER_CHARACTER) {
              first = unwrap_ref_char(ref.character);
              first_is_ref = true;
              break;
            }
            // Unknown/unterminated '&...' after whitespace prefix.
            first = OTHER_CHARACTER;
            break;
          }
          first = '&';
          break;
        }
        // Raw non-whitespace character after whitespace prefix.
        raw_quote_start = (la == '"' || la == '\'');
        first = la;
        advance(lexer);
        break;
      }
    }
  }

  if (!had_ws_prefix && first == END_OF_TEXT) {
    raw_quote_start = (lexer->lookahead == '"' || lexer->lookahead == '\'');
    first = lexer->lookahead;
    advance(lexer);
  }

  // Step 2a: Check unquoted value end after whitespace references (raw delimiter wins over operators!).
  if (had_ws_prefix && valid_symbols[UNQUOTED_VALUE_END] && !first_is_ref &&
      (first == END_OF_TEXT || is_unquoted_value_end(first))) {
    scanner->attr_mode = 0;
    lexer->result_symbol = UNQUOTED_VALUE_END;
    return true;
  }

  // Step 2: Check closing raw quote of binding / structural directive (wins over string start!).
  // Yield to the internal closing quote token (emitting any whitespace prefix via RAW_EXPRESSION_SPACE).
  if (raw_quote_start &&
      ((scanner->attr_mode == ATTR_DOUBLE_QUOTED && first == '"') ||
       (scanner->attr_mode == ATTR_SINGLE_QUOTED && first == '\''))) {
    goto fallback_ws;
  }

  // Step 3: Check string start (including interpolation reference strings that contain '&').
  if ((first == '"' || first == '\'') &&
      (valid_symbols[REFERENCE_STRING_START] ||
       (first == '"' ? valid_symbols[STRING_START_DQ] : valid_symbols[STRING_START_SQ]))) {
    lexer->mark_end(lexer);
    if (valid_symbols[REFERENCE_STRING_START] && !valid_symbols[INTERPOLATION_END] &&
        in_interpolation(scanner) && !in_verbatim_interpolation(scanner)) {
      // Check if this interpolation string contains any '&' (or started with a reference quote).
      TemplateLexer raw = {.interpolation = true, .literal = scanner->literal_strings & 1};
      bool literal = raw.literal;
      StringLiteral sl = read_string_literal(&raw, lexer, first, first_is_ref);
      if (sl.quote && sl.ampersand) {
        scanner->literal_strings >>= 1;
        scanner->piece = first;
        scanner->piece_literal = literal;
        lexer->result_symbol = REFERENCE_STRING_START;
        return true;
      }
    }
    enum TokenType ssym = first == '"' ? STRING_START_DQ : STRING_START_SQ;
    if (valid_symbols[ssym]) {
      lexer->result_symbol = ssym;
      return true;
    }
  }

  // Step 4: Check interpolation close "}}" (only without leading whitespace prefix!).
  if (first == '}' && !had_ws_prefix && valid_symbols[INTERPOLATION_END] &&
      in_interpolation(scanner)) {
    bool verbatim = in_verbatim_interpolation(scanner);
    return scan_interpolation_end(scanner, lexer, pending, verbatim);
  }

  // Step 4b: Immediate regular_expression_flags right after closing '/'.
  if (!after_whitespace && !had_ws_prefix && valid_symbols[EXPR_REGEX_FLAGS] &&
      is_regex_flag(first)) {
    lexer->mark_end(lexer);
    bool is_ref = false;
    for (;;) {
      int32_t c = read_expr_char(lexer, decode, &is_ref);
      if (!is_regex_flag(c)) {
        break;
      }
      lexer->mark_end(lexer);
    }
    lexer->result_symbol = EXPR_REGEX_FLAGS;
    return true;
  }

  // Step 5: Identifier / keyword / hyphenated key / template binding key.
  if (is_id_start(first)) {
    return scan_expr_word(lexer, decode, first, valid_symbols);
  }

  // Step 6: Number starting with digit.
  if (is_digit(first)) {
    return valid_symbols[EXPR_NUMBER] && scan_expr_number(lexer, decode, first);
  }

  // Step 7: Operators and punctuation (maximal munch over valid_symbols).
  bool is_ref = false;
  switch (first) {
  case '.': {
    bool have_dot = valid_symbols[EXPR_DOT];
    if (have_dot) {
      lexer->mark_end(lexer);
    }
    int32_t c2 = read_expr_char(lexer, decode, &is_ref);
    if (is_digit(c2) && valid_symbols[EXPR_NUMBER]) {
      // Finish number starting with '.' + c2!
      lexer->mark_end(lexer);
      if (scan_expr_number(lexer, decode, c2)) {
        return true;
      }
    }
    if (c2 == '.' && valid_symbols[EXPR_SPREAD]) {
      int32_t c3 = read_expr_char(lexer, decode, &is_ref);
      if (c3 == '.') {
        lexer->mark_end(lexer);
        lexer->result_symbol = EXPR_SPREAD;
        return true;
      }
    }
    if (have_dot) {
      lexer->result_symbol = EXPR_DOT;
      return true;
    }
    break;
  }

  case '/': {
    // Check for comment "//", "/=", division "/", or regex start "/".
    bool have_slash = valid_symbols[EXPR_SLASH];
    bool have_regex = valid_symbols[EXPR_REGEX_START] && !scanner->after_word_op;
    if (have_slash || have_regex) {
      lexer->mark_end(lexer);
    }
    // Peek second decoded char for "//" or "/=".
    int32_t c2 = read_expr_char(lexer, decode, &is_ref);
    if (c2 == '/' && valid_symbols[EXPRESSION_COMMENT]) {
      if (in_interpolation(scanner) && !valid_symbols[INTERPOLATION_START]) {
        // Consume rest of interpolation comment up to "}}".
        TemplateLexer raw = {.interpolation = true,
                             .literal = scanner->literal_strings & 1,
                             .verbatim = in_verbatim_interpolation(scanner)};
        lexer->result_symbol = EXPRESSION_COMMENT;
        bool brace = false;
        while (!lexer->eof(lexer)) {
          if (!brace) {
            lexer->mark_end(lexer);
          }
          bool closing = decode_character(&raw, lexer) == '}';
          if (brace && closing) {
            scanner->literal_strings = 0;
            return true;
          }
          brace = closing;
        }
        return false;
      }
      if (scanner->attr_mode == ATTR_DOUBLE_QUOTED) {
        return scan_binding_comment_rest(lexer, '"', EXPRESSION_COMMENT);
      }
      if (scanner->attr_mode == ATTR_SINGLE_QUOTED) {
        return scan_binding_comment_rest(lexer, '\'', EXPRESSION_COMMENT);
      }
      if (scanner->attr_mode == EXPR_RAW_LET) {
        return scan_let_comment_rest(lexer, EXPRESSION_COMMENT);
      }
      if (scanner->attr_mode == EXPR_RAW_BLOCK) {
        return scan_block_param_comment_rest(lexer, EXPRESSION_COMMENT);
      }
      if (scanner->attr_mode == ATTR_NONE) {
        return scan_icu_comment_rest(lexer, EXPRESSION_COMMENT);
      }
    }
    if (c2 == '=' && valid_symbols[EXPR_COMP_ASSIGN_OP]) {
      lexer->mark_end(lexer);
      lexer->result_symbol = EXPR_COMP_ASSIGN_OP;
      return true;
    }
    if (have_slash) {
      lexer->result_symbol = EXPR_SLASH;
      return true;
    }
    if (have_regex) {
      lexer->result_symbol = EXPR_REGEX_START;
      return true;
    }
    break;
  }

  case '=': {
    bool have_assign = valid_symbols[EXPR_ASSIGN];
    if (have_assign) {
      lexer->mark_end(lexer);
    }
    int32_t c2 = read_expr_char(lexer, decode, &is_ref);
    if (c2 == '>' && valid_symbols[EXPR_ARROW]) {
      lexer->mark_end(lexer);
      lexer->result_symbol = EXPR_ARROW;
      return true;
    }
    if (c2 == '=') {
      bool have_eq2 = valid_symbols[EXPR_EQ2];
      if (have_eq2) {
        lexer->mark_end(lexer);
      }
      int32_t c3 = read_expr_char(lexer, decode, &is_ref);
      if (c3 == '=' && valid_symbols[EXPR_EQ3]) {
        lexer->mark_end(lexer);
        lexer->result_symbol = EXPR_EQ3;
        return true;
      }
      if (have_eq2) {
        lexer->result_symbol = EXPR_EQ2;
        return true;
      }
    }
    if (have_assign) {
      lexer->result_symbol = EXPR_ASSIGN;
      return true;
    }
    break;
  }

  case '!': {
    bool have_bang = valid_symbols[EXPR_BANG];
    if (have_bang) {
      lexer->mark_end(lexer);
    }
    int32_t c2 = read_expr_char(lexer, decode, &is_ref);
    if (c2 == '=') {
      bool have_neq = valid_symbols[EXPR_NEQ];
      if (have_neq) {
        lexer->mark_end(lexer);
      }
      int32_t c3 = read_expr_char(lexer, decode, &is_ref);
      if (c3 == '=' && valid_symbols[EXPR_NEQ2]) {
        lexer->mark_end(lexer);
        lexer->result_symbol = EXPR_NEQ2;
        return true;
      }
      if (have_neq) {
        lexer->result_symbol = EXPR_NEQ;
        return true;
      }
    }
    if (have_bang) {
      lexer->result_symbol = EXPR_BANG;
      return true;
    }
    break;
  }

  case '+': {
    bool have_plus = valid_symbols[EXPR_PLUS];
    if (have_plus) {
      lexer->mark_end(lexer);
    }
    int32_t c2 = read_expr_char(lexer, decode, &is_ref);
    if (c2 == '+' && valid_symbols[EXPR_UPDATE_OP]) {
      lexer->mark_end(lexer);
      lexer->result_symbol = EXPR_UPDATE_OP;
      return true;
    }
    if (c2 == '=' && valid_symbols[EXPR_COMP_ASSIGN_OP]) {
      lexer->mark_end(lexer);
      lexer->result_symbol = EXPR_COMP_ASSIGN_OP;
      return true;
    }
    if (have_plus) {
      lexer->result_symbol = EXPR_PLUS;
      return true;
    }
    break;
  }

  case '-': {
    bool have_minus = valid_symbols[EXPR_MINUS];
    if (have_minus) {
      lexer->mark_end(lexer);
    }
    int32_t c2 = read_expr_char(lexer, decode, &is_ref);
    if (c2 == '-' && valid_symbols[EXPR_UPDATE_OP]) {
      lexer->mark_end(lexer);
      lexer->result_symbol = EXPR_UPDATE_OP;
      return true;
    }
    if (c2 == '=' && valid_symbols[EXPR_COMP_ASSIGN_OP]) {
      lexer->mark_end(lexer);
      lexer->result_symbol = EXPR_COMP_ASSIGN_OP;
      return true;
    }
    if (have_minus) {
      lexer->result_symbol = EXPR_MINUS;
      return true;
    }
    break;
  }

  case '*': {
    bool have_star = valid_symbols[EXPR_STAR];
    if (have_star) {
      lexer->mark_end(lexer);
    }
    int32_t c2 = read_expr_char(lexer, decode, &is_ref);
    if (c2 == '*') {
      bool have_exp = valid_symbols[EXPR_EXP_OP];
      if (have_exp) {
        lexer->mark_end(lexer);
      }
      int32_t c3 = read_expr_char(lexer, decode, &is_ref);
      if (c3 == '=' && valid_symbols[EXPR_COMP_ASSIGN_OP]) {
        lexer->mark_end(lexer);
        lexer->result_symbol = EXPR_COMP_ASSIGN_OP;
        return true;
      }
      if (have_exp) {
        lexer->result_symbol = EXPR_EXP_OP;
        return true;
      }
    }
    if (c2 == '=' && valid_symbols[EXPR_COMP_ASSIGN_OP]) {
      lexer->mark_end(lexer);
      lexer->result_symbol = EXPR_COMP_ASSIGN_OP;
      return true;
    }
    if (have_star) {
      lexer->result_symbol = EXPR_STAR;
      return true;
    }
    break;
  }

  case '%': {
    bool have_pct = valid_symbols[EXPR_PERCENT];
    if (have_pct) {
      lexer->mark_end(lexer);
    }
    int32_t c2 = read_expr_char(lexer, decode, &is_ref);
    if (c2 == '=' && valid_symbols[EXPR_COMP_ASSIGN_OP]) {
      lexer->mark_end(lexer);
      lexer->result_symbol = EXPR_COMP_ASSIGN_OP;
      return true;
    }
    if (have_pct) {
      lexer->result_symbol = EXPR_PERCENT;
      return true;
    }
    break;
  }

  case '<': {
    bool have_lt = valid_symbols[EXPR_LT];
    if (have_lt) {
      lexer->mark_end(lexer);
    }
    if (!first_is_ref && !had_ws_prefix && lexer->lookahead == '!' && valid_symbols[COMMENT]) {
      advance(lexer);
      if (scan_comment(lexer)) {
        return true;
      }
      if (have_lt) {
        lexer->result_symbol = EXPR_LT;
        return true;
      }
      break;
    }
    int32_t c2 = read_expr_char(lexer, decode, &is_ref);
    if (c2 == '=' && valid_symbols[EXPR_LE]) {
      lexer->mark_end(lexer);
      lexer->result_symbol = EXPR_LE;
      return true;
    }
    if (have_lt) {
      lexer->result_symbol = EXPR_LT;
      return true;
    }
    break;
  }

  case '>': {
    bool have_gt = valid_symbols[EXPR_GT];
    if (have_gt) {
      lexer->mark_end(lexer);
    }
    int32_t c2 = read_expr_char(lexer, decode, &is_ref);
    if (c2 == '=' && valid_symbols[EXPR_GE]) {
      lexer->mark_end(lexer);
      lexer->result_symbol = EXPR_GE;
      return true;
    }
    if (have_gt) {
      lexer->result_symbol = EXPR_GT;
      return true;
    }
    break;
  }

  case '?': {
    bool have_q = valid_symbols[EXPR_QMARK];
    if (have_q) {
      lexer->mark_end(lexer);
    }
    int32_t c2 = read_expr_char(lexer, decode, &is_ref);
    if (c2 == '.' && valid_symbols[EXPR_QDOT]) {
      lexer->mark_end(lexer);
      lexer->result_symbol = EXPR_QDOT;
      return true;
    }
    if (c2 == '?') {
      bool have_qq = valid_symbols[EXPR_QQ];
      if (have_qq) {
        lexer->mark_end(lexer);
      }
      int32_t c3 = read_expr_char(lexer, decode, &is_ref);
      if (c3 == '=' && valid_symbols[EXPR_COMP_ASSIGN_OP]) {
        lexer->mark_end(lexer);
        lexer->result_symbol = EXPR_COMP_ASSIGN_OP;
        return true;
      }
      if (have_qq) {
        lexer->result_symbol = EXPR_QQ;
        return true;
      }
    }
    if (have_q) {
      lexer->result_symbol = EXPR_QMARK;
      return true;
    }
    break;
  }

  case '|': {
    bool have_pipe = valid_symbols[EXPR_PIPE];
    if (have_pipe) {
      lexer->mark_end(lexer);
    }
    int32_t c2 = read_expr_char(lexer, decode, &is_ref);
    if (c2 == '|') {
      bool have_or = valid_symbols[EXPR_OR];
      if (have_or) {
        lexer->mark_end(lexer);
      }
      int32_t c3 = read_expr_char(lexer, decode, &is_ref);
      if (c3 == '=' && valid_symbols[EXPR_COMP_ASSIGN_OP]) {
        lexer->mark_end(lexer);
        lexer->result_symbol = EXPR_COMP_ASSIGN_OP;
        return true;
      }
      if (have_or) {
        lexer->result_symbol = EXPR_OR;
        return true;
      }
    }
    if (have_pipe) {
      lexer->result_symbol = EXPR_PIPE;
      return true;
    }
    break;
  }

  case '&': {
    // Handle &&, &&=, &amp;&amp;, &&b (second '&' may be literal '&' before identifier 'b'!).
    if (!lexer->eof(lexer) && lexer->lookahead == '&') {
      advance(lexer);
      bool have_and = valid_symbols[EXPR_AND];
      if (have_and) {
        lexer->mark_end(lexer);
      }
      // Check if this second '&' is actually a reference to '&' (e.g. "&&amp;"), or if '=' follows.
      if (decode && (lexer->lookahead == '#' || ((lexer->lookahead | 0x20) >= 'a' &&
                                                 (lexer->lookahead | 0x20) <= 'z'))) {
        Reference ref = read_reference(lexer, false);
        if (ref.terminated && unwrap_ref_char(ref.character) == '&') {
          if (have_and) {
            lexer->mark_end(lexer);
          }
          int32_t c3 = read_expr_char(lexer, decode, &is_ref);
          if (c3 == '=' && valid_symbols[EXPR_COMP_ASSIGN_OP]) {
            lexer->mark_end(lexer);
            lexer->result_symbol = EXPR_COMP_ASSIGN_OP;
            return true;
          }
          if (have_and) {
            lexer->result_symbol = EXPR_AND;
            return true;
          }
          break;
        }
        // Not a reference to '&'; mark_end is already right after the second '&'!
        if (have_and) {
          lexer->result_symbol = EXPR_AND;
          return true;
        }
        break;
      }
      int32_t c3 = read_expr_char(lexer, decode, &is_ref);
      if (c3 == '=' && valid_symbols[EXPR_COMP_ASSIGN_OP]) {
        lexer->mark_end(lexer);
        lexer->result_symbol = EXPR_COMP_ASSIGN_OP;
        return true;
      }
      if (have_and) {
        lexer->result_symbol = EXPR_AND;
        return true;
      }
    }
    break;
  }

  case '(':
    if (valid_symbols[EXPR_LPAREN]) {
      lexer->mark_end(lexer);
      lexer->result_symbol = EXPR_LPAREN;
      return true;
    }
    break;
  case '[':
    if (valid_symbols[EXPR_LBRACK]) {
      lexer->mark_end(lexer);
      lexer->result_symbol = EXPR_LBRACK;
      return true;
    }
    break;
  case '{':
    if (valid_symbols[EXPR_LBRACE]) {
      lexer->mark_end(lexer);
      lexer->result_symbol = EXPR_LBRACE;
      return true;
    }
    break;
  case '`':
    if (valid_symbols[EXPR_BACKTICK]) {
      lexer->mark_end(lexer);
      lexer->result_symbol = EXPR_BACKTICK;
      return true;
    }
    break;
  default:
    break;
  }

fallback_ws:
  if (had_ws_prefix && valid_symbols[RAW_EXPRESSION_SPACE] &&
      (first == ')' || first == ']' || first == '}' || first == ',' ||
       first == ';' || first == '"' || first == '\'' || first == END_OF_TEXT)) {
    // mark_end was set at the end of the whitespace prefix; extras skips it before internal delimiters.
    lexer->result_symbol = RAW_EXPRESSION_SPACE;
    return true;
  }
  return false;
}

#endif // TREE_SITTER_ANGULAR_EXPRESSION_H_
