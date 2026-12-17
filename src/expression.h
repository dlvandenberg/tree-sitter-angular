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

// How the characters of an expression are read: as written, with references decoded, decoded in an
// unquoted value, where a character that ends a name as written ends the value too
// (_consumeAttributeValue in ml_parser/lexer.ts), or decoded in an interpolation, where the parser
// decodes fewer references than the lexer does in a value: `&#43a;` is no `+` there (decodeEntity in
// ml_parser/parser.ts against _consumeEntity in ml_parser/lexer.ts).
enum { AS_WRITTEN, DECODED, DECODED_UNQUOTED, DECODED_INTERPOLATION };

static inline int expression_reading(const Scanner *scanner) {
  if (in_interpolation((Scanner *)scanner) && !in_verbatim_interpolation((Scanner *)scanner)) {
    return DECODED_INTERPOLATION;
  }
  return scanner->attr_mode == ATTR_UNQUOTED ? DECODED_UNQUOTED : in_decoded_expr(scanner);
}

// Consumes one character (decoding a character reference when `decode` is true).
// Sets *is_ref to true if a valid terminated reference was decoded (not OTHER_CHARACTER).
// Returns END_OF_TEXT on EOF.
// Note: when decode && lookahead == '&' and no valid reference follows, returns '&' only if
// no characters after '&' were consumed (so caller's mark_end stays valid for backtracking).
static int32_t read_expr_char_cut(TSLexer *lexer, int decode, bool *is_ref, bool *cut) {
  *is_ref = false;
  if (lexer->eof(lexer) ||
      (decode == DECODED_UNQUOTED && is_unquoted_value_end(lexer->lookahead))) {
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
  Reference ref = read_reference(lexer, decode == DECODED_INTERPOLATION);
  if (!ref.terminated || ref.character == OTHER_CHARACTER) {
    // An unterminated or unknown '&...' is not a decoded ASCII character.
    // Signal OTHER_CHARACTER so callers stop at their last mark_end.
    return OTHER_CHARACTER;
  }
  *is_ref = true;
  *cut = ref.cut;
  return unwrap_ref_char(ref.character);
}

static int32_t read_expr_char(TSLexer *lexer, int decode, bool *is_ref) {
  bool cut = false;
  return read_expr_char_cut(lexer, decode, is_ref, &cut);
}

// Whether `valid_symbols` has at least one token handled by scan_expression_token.
static bool any_expr_token_valid(const bool *valid_symbols) {
  for (unsigned t = EXPR_TOKEN_FIRST; t <= EXPR_TOKEN_LAST; t++) {
    if (valid_symbols[t]) {
      return true;
    }
  }
  return valid_symbols[EXPRESSION_COMMENT] || valid_symbols[STRING_START] ||
         valid_symbols[EXPR_END];
}

// Scans a number matching:
//   (\d+(_\d+)*|\.\d+(_\d+)*)(\.(\d+(_\d+)*)?|[eE][+-]?\d+(_\d+)*)*
// Called after consuming the first decoded character `first` (a digit or '.').
static bool scan_expr_number(TSLexer *lexer, int decode, int32_t first) {
  // Set before any return: a number that ends where an exponent or a fraction has no digit, as in
  // `1e`, is the number up to there (scanNumber in expression_parser/lexer.ts reports the rest).
  lexer->result_symbol = EXPR_NUMBER;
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
  return true;
}

// Reads on from `c`, the character after a `(`, `[`, `{` or quote, to the end of that group or
// string, and returns the character after it. A quote hides the brackets up to the next one.
static int32_t skip_expr_group(TSLexer *lexer, int decode, int32_t open) {
  bool is_ref;
  int depth = is_quote(open) ? 0 : 1;
  int32_t quote = depth ? 0 : open;
  while (depth > 0 || quote) {
    int32_t c = read_expr_char(lexer, decode, &is_ref);
    if (c == END_OF_TEXT) {
      return c;
    }
    if (quote) {
      if (c == '\\') {
        read_expr_char(lexer, decode, &is_ref);
      } else if (c == quote) {
        quote = 0;
      }
    } else if (is_quote(c)) {
      quote = c;
    } else if (c == '(' || c == '[' || c == '{') {
      depth++;
    } else if (c == ')' || c == ']' || c == '}') {
      depth--;
    }
  }
  return read_expr_char(lexer, decode, &is_ref);
}

// Whether `**` follows the operand of a unary operator. Called after `+`, `-`, `!`, `typeof` or
// `void` where an operand starts, with `c` the character after it. Angular reads the operand as
// more of these operators, a primary and its call chain, and reports a `**` right after it
// (parseExponentiation, parsePrefix and parseCallChain in expression_parser/parser.ts). Text that
// is no such operand gives false or an error of its own.
static bool unary_operand_before_exponent(TSLexer *lexer, int decode, int32_t c) {
  bool is_ref;
  for (;;) {
    while ((c >= 0 && c <= ' ') || c == 0xA0 || c == WHITESPACE_REFERENCE || c == '+' ||
           c == '-' || c == '!') {
      c = read_expr_char(lexer, decode, &is_ref);
    }
    if (c == '(' || c == '[' || c == '{' || is_quote(c)) {
      c = skip_expr_group(lexer, decode, c);
      break;
    }
    if (!is_identifier_part(c) && c != '.') {
      return false;
    }
    // A name, or a number with its fraction and exponent. After `typeof` or `void` the operand
    // goes on.
    char word[6] = {0};
    unsigned length = 0;
    int32_t last = c;
    while (is_identifier_part(c) ||
           (is_digit(word[0]) && (c == '.' || ((last | 0x20) == 'e' && (c == '+' || c == '-'))))) {
      if (length < sizeof(word)) {
        word[length] = (char)c;
      }
      length++;
      last = c;
      c = read_expr_char(lexer, decode, &is_ref);
    }
    if (!(length == 6 && memcmp(word, "typeof", 6) == 0) &&
        !(length == 4 && memcmp(word, "void", 4) == 0)) {
      break;
    }
  }
  for (;;) {
    while ((c >= 0 && c <= ' ') || c == 0xA0 || c == WHITESPACE_REFERENCE) {
      c = read_expr_char(lexer, decode, &is_ref);
    }
    if (c == '(' || c == '[' || c == '`') {
      c = skip_expr_group(lexer, decode, c);
    } else if (c == '.' || c == '?' || c == '!') {
      int32_t operator = c;
      c = read_expr_char(lexer, decode, &is_ref);
      if (operator == '?' ? c != '.' : operator == '!' && c == '=') {
        return false;
      }
      if (operator == '?') {
        c = read_expr_char(lexer, decode, &is_ref);
      }
      while (operator != '!' && is_identifier_part(c)) {
        c = read_expr_char(lexer, decode, &is_ref);
      }
    } else {
      break;
    }
  }
  return c == '*' && read_expr_char(lexer, decode, &is_ref) == '*' &&
         read_expr_char(lexer, decode, &is_ref) != '=';
}

// Whether a name, a number and the quote that opens a string are their tokens also where the parser
// takes none of them, as after a whole operand: in an interpolation. The parser then goes back to
// the nearest state that takes the token, which the state after the "{{" does, with what it read
// since then as the error, and reads on from this token. In `{{ i"key" | translate }}` the error is
// the `i`, and the string and its pipe keep their tree.
static inline bool operand_is_token(Scanner *scanner) { return in_interpolation(scanner); }

static enum TokenType match_expr_keyword(const Scanner *scanner, const char *word, unsigned len,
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
      {"track", 5, EXPR_TRACK},
      {"typeof", 6, EXPR_TYPEOF},
      {"context", 7, EXPR_CONTEXT},
      {"instanceof", 10, EXPR_INSTANCEOF},
  };
  for (unsigned i = 0; i < sizeof(KW) / sizeof(KW[0]); i++) {
    if (KW[i].len == len && memcmp(KW[i].text, word, len) == 0 && valid_symbols[KW[i].sym]) {
      if (scanner->attr_mode == ATTR_UNQUOTED &&
          (KW[i].sym == EXPR_LET || KW[i].sym == EXPR_AS)) {
        continue;
      }
      return KW[i].sym;
    }
  }
  return (enum TokenType)0;
}

// Scans identifier, keyword, or _hyphenated_key after consuming `first`.
static bool scan_expr_word(Scanner *scanner, TSLexer *lexer, int decode, int32_t first,
                           const bool *valid_symbols) {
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

  // Check _hyphenated_key: name (\s*-\s* name)+ (no raw spaces in unquoted structural directives)
  if (valid_symbols[EXPR_HYPHENATED_KEY]) {
    bool hyphenated = false;
    int32_t cur = c;
    bool cur_is_ref = is_ref;
    bool allow_ws = scanner->attr_mode != ATTR_UNQUOTED;
    for (;;) {
      while (allow_ws && !cur_is_ref && is_ascii_space(cur)) {
        cur = read_expr_char(lexer, decode, &cur_is_ref);
      }
      if (cur != '-') {
        break;
      }
      cur = read_expr_char(lexer, decode, &cur_is_ref);
      while (allow_ws && !cur_is_ref && is_ascii_space(cur)) {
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

  enum TokenType kw = match_expr_keyword(scanner, word, len, valid_symbols);
  if (kw) {
    bool unary = kw == EXPR_TYPEOF || kw == EXPR_VOID;
    scanner->operand_follows = unary && unary_operand_before_exponent(lexer, decode, c);
    lexer->result_symbol = scanner->operand_follows ? INVALID_EXPRESSION_CHARACTER : kw;
    return true;
  }
  // Where a value starts, which is where a number can stand, these keywords are no value
  // (parsePrimary). A property, a pipe and a key take them as names. Here the keyword is an error
  // token, and an empty name takes its place (name_follows).
  static const char *const NO_VALUE[] = {"as", "if", "in", "let", "var", "else", "instanceof"};
  for (unsigned i = 0; valid_symbols[EXPR_NUMBER] && i < sizeof(NO_VALUE) / sizeof(NO_VALUE[0]); i++) {
    if (strlen(NO_VALUE[i]) == len && memcmp(NO_VALUE[i], word, len) == 0) {
      if (!valid_symbols[EXPR_IDENTIFIER]) {
        return false;
      }
      // Before a name, a number or a string that is its token also after a name (operand_is_token),
      // no name takes the keyword's place, and the parser reads that operand where the keyword
      // stood (operand_follows). After an empty name the operand would be an error at the place
      // the parser came back to for the name, and a parser goes back to no state at the place it
      // is at, so it would skip the rest of the expression.
      while ((c >= 0 && c <= ' ') || c == 0xA0 || c == WHITESPACE_REFERENCE) {
        c = read_expr_char(lexer, decode, &is_ref);
      }
      if (operand_is_token(scanner) && (is_id_start(c) || is_digit(c) || c == '"' || c == '\'')) {
        scanner->operand_follows = true;
        lexer->result_symbol = INVALID_EXPRESSION_CHARACTER;
        return true;
      }
      scanner->name_follows = true;
      lexer->result_symbol = INVALID_EXPRESSION_CHARACTER;
      return true;
    }
  }
  if (valid_symbols[EXPR_IDENTIFIER] || operand_is_token(scanner)) {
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

static bool skip_comment_quoted(TSLexer *lexer, int32_t q) {
  advance(lexer);
  while (!lexer->eof(lexer) && lexer->lookahead != 0) {
    int32_t qc = lexer->lookahead;
    advance(lexer);
    if (qc == '\\') {
      if (lexer->eof(lexer) || lexer->lookahead == 0) {
        return false;
      }
      advance(lexer);
    } else if (qc == q) {
      return true;
    }
  }
  return false;
}

static bool scan_let_comment_rest(TSLexer *lexer, enum TokenType sym) {
  lexer->mark_end(lexer);
  while (!lexer->eof(lexer) && lexer->lookahead != 0) {
    int32_t c = lexer->lookahead;
    if (c == ';') {
      break;
    }
    if (c == '\'' || c == '"' || c == '`') {
      if (!skip_comment_quoted(lexer, c)) {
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
      if (!skip_comment_quoted(lexer, c)) {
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
static bool scan_plain_string_piece(Scanner *scanner, TSLexer *lexer) {
  int32_t quote = scanner->piece;
  if (quote != '"' && quote != '\'') {
    return false;
  }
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
    // A value ends at its closing quote as written, or where an unquoted value ends, also inside a
    // string that a reference to a quote opened (_consumeAttributeValue in ml_parser/lexer.ts).
    if ((scanner->attr_mode == ATTR_UNQUOTED && is_unquoted_value_end(raw_c)) ||
        (scanner->attr_mode == ATTR_DOUBLE_QUOTED && raw_c == '"') ||
        (scanner->attr_mode == ATTR_SINGLE_QUOTED && raw_c == '\'')) {
      lexer->result_symbol = STRING_CHARS;
      return has_chars;
    }
    if (raw_c == quote) {
      if (has_chars) {
        lexer->result_symbol = STRING_CHARS;
        return true;
      }
      advance(lexer);
      lexer->mark_end(lexer);
      scanner->piece = 0;
      scanner->piece_is_ref = false;
      lexer->result_symbol = quote == '"' ? STRING_DOUBLE_QUOTE : STRING_SINGLE_QUOTE;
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
          scanner->piece = 0;
          scanner->piece_is_ref = false;
          lexer->result_symbol = quote == '"' ? STRING_DOUBLE_QUOTE : STRING_SINGLE_QUOTE;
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
  int decode = expression_reading(scanner);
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
  int decode = expression_reading(scanner);
  // Skip any remaining chars in [\t-\x20\xA0] (extras includes 0x0E..0x1F, not in iswspace). In a
  // block parameter, a `@let` value and an interpolation that Angular reads as written, the
  // expression lexer skips U+0001 to U+0008 as it skips a space (scanToken). The value of an ICU
  // expression ends at its first comma, which a closer's token would read past with these.
  bool skips_controls = decode == AS_WRITTEN &&
                        (scanner->attr_mode != ATTR_NONE || in_interpolation(scanner));
  while (is_html_whitespace(lexer->lookahead) ||
         (skips_controls && lexer->lookahead >= 1 && lexer->lookahead <= 8)) {
    skip(lexer);
    after_whitespace = true;
  }
  if (lexer->eof(lexer)) {
    return false;
  }

  bool had_ws_prefix = false;
  bool refs_only = false;
  bool unquoted_end = valid_symbols[EXPR_END] && scanner->attr_mode == ATTR_UNQUOTED;
  bool first_is_ref = false;
  bool first_cut = false;
  int32_t first = END_OF_TEXT;
  bool raw_quote_start = false;
  bool operand = operand_is_token(scanner);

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
        Reference ref = read_reference(lexer, decode == DECODED_INTERPOLATION);
        if (ref.terminated && ref.character == WHITESPACE_REFERENCE) {
          had_ws_prefix = true;
          refs_only = true;
          lexer->mark_end(lexer);
        } else if (ref.terminated && ref.character != OTHER_CHARACTER) {
          first = unwrap_ref_char(ref.character);
          first_is_ref = true;
          first_cut = ref.cut;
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
        // After references alone, an unquoted value ends before whitespace as written.
        if (refs_only && unquoted_end && is_unquoted_value_end(la)) {
          first = la;
          break;
        }
        if ((la >= 0 && la <= ' ') || la == 0xA0) {
          refs_only = false;
          advance(lexer);
          lexer->mark_end(lexer);
          continue;
        }
        if (la == '&') {
          advance(lexer);
          int32_t next = lexer->lookahead;
          if (next == '#' || ((next | 0x20) >= 'a' && (next | 0x20) <= 'z')) {
            Reference ref = read_reference(lexer, decode == DECODED_INTERPOLATION);
            if (ref.terminated && ref.character == WHITESPACE_REFERENCE) {
              lexer->mark_end(lexer);
              continue;
            }
            if (ref.terminated && ref.character != OTHER_CHARACTER) {
              first = unwrap_ref_char(ref.character);
              first_is_ref = true;
              first_cut = ref.cut;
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
  if (had_ws_prefix && unquoted_end && !first_is_ref &&
      (first == END_OF_TEXT || is_unquoted_value_end(first))) {
    scanner->attr_mode = ATTR_NONE;
    lexer->result_symbol = EXPR_END;
    return true;
  }
  // Whitespace that references write keeps the value going, and a character that ends a name as
  // written still ends it there.
  if (decode == DECODED_UNQUOTED && !first_is_ref && first != END_OF_TEXT &&
      is_unquoted_value_end(first)) {
    return false;
  }

  // Step 2: Check closing raw quote of binding / structural directive (wins over string start!).
  if (raw_quote_start &&
      ((scanner->attr_mode == ATTR_DOUBLE_QUOTED && first == '"') ||
       (scanner->attr_mode == ATTR_SINGLE_QUOTED && first == '\''))) {
    if (had_ws_prefix) {
      // The quote after whitespace that references or U+0000 to U+0008 write is one hidden token
      // with it, which an empty token follows (quotedEnd in grammar.js).
      if (!valid_symbols[EXPR_END]) {
        goto fallback_ws;
      }
      lexer->mark_end(lexer);
      scanner->attr_mode = ATTR_VALUE_ENDED;
      lexer->result_symbol = EXPR_END;
      return true;
    }
    // Angular's lexer ends the value at this quote whatever it holds (_consumeAttributeValue in
    // ml_parser/lexer.ts), so the quote ends it also where the expression is unfinished.
    lexer->mark_end(lexer);
    scanner->attr_mode = ATTR_NONE;
    lexer->result_symbol = EXPR_END;
    return true;
  }

  // Step 3: Check string start (including interpolation reference strings that contain '&').
  if ((first == '"' || first == '\'') && (valid_symbols[STRING_START] || operand)) {
    lexer->mark_end(lexer);
    bool is_ref_str = false;
    if (!valid_symbols[STRING_START]) {
      // Only a string that ends before a "}}": the parser reads it again where it goes back to, and
      // one that does not end, as the last quote of `{{ 'a&apos;' }}`, would hold the "}}" that ends
      // the interpolation.
      TemplateLexer raw = {.interpolation = true, .verbatim = in_verbatim_interpolation(scanner)};
      bool escaped = false;
      for (int32_t last = 0;;) {
        if (lexer->eof(lexer)) {
          return false;
        }
        int32_t c = decode_character(&raw, lexer);
        if (!escaped && c == first) {
          break;
        }
        if (c == '}' && last == '}') {
          return false;
        }
        escaped = !escaped && c == '\\';
        last = c;
      }
    } else if (!valid_symbols[EXPR_END] && in_interpolation(scanner) &&
               !in_verbatim_interpolation(scanner)) {
      // Check if this interpolation string contains any '&' (or started with a reference quote).
      TemplateLexer raw = {.interpolation = true, .literal = scanner->literal_strings & 1};
      bool literal = raw.literal;
      StringLiteral sl = read_string_literal(&raw, lexer, first, first_is_ref);
      if (sl.quote && sl.ampersand) {
        scanner->literal_strings >>= 1;
        scanner->piece_literal = literal;
        is_ref_str = true;
      }
    }
    scanner->piece = first;
    scanner->piece_is_ref = is_ref_str;
    lexer->result_symbol =
        is_ref_str ? STRING_START : first == '"' ? STRING_DOUBLE_QUOTE : STRING_SINGLE_QUOTE;
    return true;
  }

  // Step 4: Check interpolation close "}}" (only without leading whitespace prefix!). Angular's
  // lexer ends the interpolation at its first "}}" outside quotes before the expression is parsed
  // (_consumeInterpolation in ml_parser/lexer.ts), so the "}}" ends it also where the expression is
  // unfinished, as in `{{ a. }}`, or has a `{` open, as in `{{ {a: 1}}}`.
  if (first == '}' && !had_ws_prefix && (valid_symbols[EXPR_END] || !scanner->in_backticks) &&
      in_interpolation(scanner)) {
    bool verbatim = in_verbatim_interpolation(scanner);
    return scan_interpolation_end(scanner, lexer, pending, verbatim);
  }

  // Step 4b: Immediate regular_expression_flags right after closing '/'.
  if (!after_whitespace && !had_ws_prefix && valid_symbols[EXPR_REGEX_FLAGS] &&
      is_regex_flag(first)) {
    lexer->mark_end(lexer);
    bool is_ref = false;
    // A flag stands once (parseRegularExpressionLiteral).
    uint32_t seen = 1u << (first - 'a');
    for (;;) {
      int32_t c = read_expr_char(lexer, decode, &is_ref);
      if (!is_regex_flag(c)) {
        break;
      }
      if (seen & (1u << (c - 'a'))) {
        return false;
      }
      seen |= 1u << (c - 'a');
      lexer->mark_end(lexer);
    }
    lexer->result_symbol = EXPR_REGEX_FLAGS;
    return true;
  }

  // Step 5: Identifier / keyword / hyphenated key.
  if (is_id_start(first)) {
    return scan_expr_word(scanner, lexer, decode, first, valid_symbols);
  }

  // Step 6: Number starting with digit.
  if (is_digit(first)) {
    return (valid_symbols[EXPR_NUMBER] || operand) && scan_expr_number(lexer, decode, first);
  }

  // Step 7: Operators and punctuation (maximal munch over valid_symbols).
  bool is_ref = false;
  switch (first) {
  case '.': {
    bool have_dot = valid_symbols[EXPR_DOT];
    // Where a name starts, a `.` that starts no number is an error token, and the expression goes
    // on after it (parsePrimary reports the `.`).
    bool stray = !have_dot && valid_symbols[EXPR_IDENTIFIER];
    if (have_dot || stray) {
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
    if (have_dot || stray) {
      scanner->operand_follows = stray;
      lexer->result_symbol = have_dot ? EXPR_DOT : INVALID_EXPRESSION_CHARACTER;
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
    bool cut = first_cut;
    int32_t c2 = read_expr_char_cut(lexer, decode, &is_ref, &cut);
    // The binding parser finds an interpolation's comment in text where it decodes no "&#47a;".
    if (c2 == '/' && valid_symbols[EXPRESSION_COMMENT] && !(cut && in_interpolation(scanner))) {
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
      // After the `;` of a `@for` parameter, where `let` can follow and no expression goes on, the
      // grammar takes a comment that Angular reads none of (for_declaration in grammar.js).
      if (scanner->attr_mode == EXPR_RAW_BLOCK &&
          (!valid_symbols[EXPR_LET] || valid_symbols[EXPR_PIPE] || valid_symbols[EXPR_IDENTIFIER])) {
        return scan_block_param_comment_rest(lexer, EXPRESSION_COMMENT);
      }
      if (scanner->attr_mode == ATTR_NONE) {
        return scan_icu_comment_rest(lexer, EXPRESSION_COMMENT);
      }
    }
    if (c2 == '=' && valid_symbols[EXPR_DIV_ASSIGN]) {
      lexer->mark_end(lexer);
      lexer->result_symbol = EXPR_DIV_ASSIGN;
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

  case '&': {
    // Handle &&, &&=, &amp;&amp;, &&b (second '&' may be literal '&' before identifier 'b'!).
    if (!lexer->eof(lexer) && lexer->lookahead == '&') {
      advance(lexer);
      bool have_and = valid_symbols[EXPR_AND];
      if (have_and) {
        lexer->mark_end(lexer);
      }
      bool skip_c3 = false;
      if (decode && (lexer->lookahead == '#' || ((lexer->lookahead | 0x20) >= 'a' &&
                                                 (lexer->lookahead | 0x20) <= 'z'))) {
        Reference ref = read_reference(lexer, decode == DECODED_INTERPOLATION);
        if (ref.terminated && unwrap_ref_char(ref.character) == '&') {
          if (have_and) {
            lexer->mark_end(lexer);
          }
        } else {
          skip_c3 = true;
        }
      }
      if (!skip_c3 && read_expr_char(lexer, decode, &is_ref) == '=' &&
          valid_symbols[EXPR_AND_ASSIGN]) {
        lexer->mark_end(lexer);
        lexer->result_symbol = EXPR_AND_ASSIGN;
        return true;
      }
      if (have_and) {
        lexer->result_symbol = EXPR_AND;
        return true;
      }
    }
    break;
  }

  default: {
    if (first == '<' && !first_is_ref && !had_ws_prefix && lexer->lookahead == '!' &&
        valid_symbols[COMMENT]) {
      if (valid_symbols[EXPR_LT]) {
        lexer->mark_end(lexer);
      }
      advance(lexer);
      if (scan_comment(lexer)) {
        return true;
      }
      if (valid_symbols[EXPR_LT]) {
        lexer->result_symbol = EXPR_LT;
        return true;
      }
      break;
    }
    // Single-char openers with no multi-char continuations.
    static const struct {
      uint8_t ch, sym;
    } SINGLE_OPS[] = {
        {'(', EXPR_LPAREN},
        {'[', EXPR_LBRACK},
        {'{', EXPR_LBRACE},
        {'`', EXPR_BACKTICK},
    };
    for (unsigned i = 0; i < sizeof(SINGLE_OPS) / sizeof(SINGLE_OPS[0]); i++) {
      if (first == SINGLE_OPS[i].ch) {
        if (valid_symbols[SINGLE_OPS[i].sym] &&
            !(first == '{' && valid_symbols[ARROW_FUNCTION_BLOCK])) {
          lexer->mark_end(lexer);
          lexer->result_symbol = SINGLE_OPS[i].sym;
          return true;
        }
        goto fallback_ws;
      }
    }
    // Maximal-munch table for 1-to-3 char operators: (c1, s1, c2a, s2a, c3a, s3a, c2b, s2b).
    static const struct {
      uint8_t c1, s1, c2a, s2a, c3a, s3a, c2b, s2b;
    } MULTI_OPS[] = {
        {'=', EXPR_ASSIGN, '=', EXPR_EQ2, '=', EXPR_EQ3, '>', EXPR_ARROW},
        {'!', EXPR_BANG, '=', EXPR_NEQ, '=', EXPR_NEQ2, 0, 0},
        {'+', EXPR_PLUS, '+', EXPR_INC, 0, 0, '=', EXPR_ADD_ASSIGN},
        {'-', EXPR_MINUS, '-', EXPR_DEC, 0, 0, '=', EXPR_SUB_ASSIGN},
        {'*', EXPR_STAR, '*', EXPR_EXP_OP, '=', EXPR_EXP_ASSIGN, '=', EXPR_MUL_ASSIGN},
        {'%', EXPR_PERCENT, '=', EXPR_MOD_ASSIGN, 0, 0, 0, 0},
        {'<', EXPR_LT, '=', EXPR_LE, 0, 0, 0, 0},
        {'>', EXPR_GT, '=', EXPR_GE, 0, 0, 0, 0},
        {'?', EXPR_QMARK, '?', EXPR_QQ, '=', EXPR_QQ_ASSIGN, '.', EXPR_QDOT},
        {'|', EXPR_PIPE, '|', EXPR_OR, '=', EXPR_OR_ASSIGN, 0, 0},
    };
    for (unsigned i = 0; i < sizeof(MULTI_OPS) / sizeof(MULTI_OPS[0]); i++) {
      if (first != MULTI_OPS[i].c1) {
        continue;
      }
      bool have1 = valid_symbols[MULTI_OPS[i].s1];
      if (have1) {
        lexer->mark_end(lexer);
      }
      int32_t c2 = read_expr_char(lexer, decode, &is_ref);
      if (c2 == MULTI_OPS[i].c2a) {
        bool have2 = valid_symbols[MULTI_OPS[i].s2a];
        if (have2) {
          lexer->mark_end(lexer);
        } else if (first == '+' || first == '-') {
          // Two of these are always one `++` or `--` token (scanPlusOrMinus).
          return false;
        }
        if (MULTI_OPS[i].c3a && read_expr_char(lexer, decode, &is_ref) == MULTI_OPS[i].c3a &&
            valid_symbols[MULTI_OPS[i].s3a]) {
          lexer->mark_end(lexer);
          lexer->result_symbol = MULTI_OPS[i].s3a;
          return true;
        }
        if (have2) {
          lexer->result_symbol = MULTI_OPS[i].s2a;
          return true;
        }
      } else if (MULTI_OPS[i].c2b && c2 == MULTI_OPS[i].c2b && valid_symbols[MULTI_OPS[i].s2b]) {
        lexer->mark_end(lexer);
        lexer->result_symbol = MULTI_OPS[i].s2b;
        return true;
      }
      if (have1) {
        // A unary operator stands where a number can, and one right before `**` is an error.
        bool unary = (first == '+' || first == '-' || first == '!') && valid_symbols[EXPR_NUMBER];
        scanner->operand_follows = unary && unary_operand_before_exponent(lexer, decode, c2);
        lexer->result_symbol =
            scanner->operand_follows ? INVALID_EXPRESSION_CHARACTER : MULTI_OPS[i].s1;
        return true;
      }
      break;
    }
    break;
  }
  }

fallback_ws:
  if (had_ws_prefix && valid_symbols[RAW_EXPRESSION_SPACE] &&
      (first == '"' || first == '\'' || first == END_OF_TEXT ||
       (first == '}' && valid_symbols[EXPR_END]))) {
    // The mark is at the end of the whitespace, which stays apart from the quote or the "}}" that
    // ends the expression. Before any other closer it is part of that closer's token.
    lexer->result_symbol = RAW_EXPRESSION_SPACE;
    return true;
  }
  // Where Angular reads the text as written, a '&' outside "&&" and U+0000 to U+0008 start no
  // token. The closers' own tokens take references and those characters, for the values Angular
  // decodes, so the scanner keeps them from reading these.
  if (!decode && (first == '&' || (first >= 0 && first <= 8))) {
    lexer->mark_end(lexer);
    lexer->result_symbol = INVALID_EXPRESSION_CHARACTER;
    return true;
  }
  return false;
}

#endif // TREE_SITTER_ANGULAR_EXPRESSION_H_
