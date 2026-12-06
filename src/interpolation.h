#ifndef TREE_SITTER_ANGULAR_INTERPOLATION_H_
#define TREE_SITTER_ANGULAR_INTERPOLATION_H_

#include "tree_sitter/parser.h"

#include <string.h>

// How Angular 22 finds interpolations in text and attribute values. Three steps take part:
// - its template lexer reads the raw characters and ends the text, the value and each
//   interpolation token (_consumeWithInterpolation, _consumeInterpolation and _isTextEnd in
//   packages/compiler/src/ml_parser/lexer.ts),
// - character references are decoded, by the lexer outside interpolation tokens (_consumeEntity) and
//   by the HTML parser inside them (_consumeText, _consumeAttr and decodeEntity in
//   packages/compiler/src/ml_parser/parser.ts),
// - the binding parser splits the decoded text at "{{" and "}}" (splitInterpolation,
//   _getInterpolationEndIndex and _forEachUnquotedChar in
//   packages/compiler/src/expression_parser/parser.ts).

static inline void consume(TSLexer *lexer) { lexer->advance(lexer, false); }

static bool is_quote(int32_t c) { return c == '"' || c == '\'' || c == '`'; }

// Whether '<' and this character start a tag (_isTagStart).
static bool is_tag_start(int32_t c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '/' || c == '!' || c == '?';
}

// The end of an attribute name or an unquoted value (isNameEnd and chars.isWhitespace).
static bool is_name_end(int32_t c) {
  return (c >= '\t' && c <= ' ') || c == 0xA0 || c == '>' || c == '<' || c == '/' || c == '\'' ||
         c == '"' || c == '=';
}

// "@" and the name of a block or "@let" end text (_isBlockStart and _isLetStart compare a prefix).
// Called after the "@".
static bool block_follows(TSLexer *lexer) {
  static const char *const names[] = {
      "if",    "else",        "for",     "switch",   "case",  "default", "empty",
      "defer", "placeholder", "loading", "boundary", "error", "content", "let",
  };
  char name[sizeof("placeholder") - 1];
  unsigned length = 0;
  while (length < sizeof(name) && lexer->lookahead >= 'a' && lexer->lookahead <= 'z') {
    name[length++] = (char)lexer->lookahead;
    consume(lexer);
  }
  for (unsigned i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
    size_t name_length = strlen(names[i]);
    if (name_length <= length && strncmp(name, names[i], name_length) == 0) {
      return true;
    }
  }
  return false;
}

// ---------- Character references ----------

// What a reference stands for when it is none of the characters below.
#define OTHER_CHARACTER 0xFFFD

// The references that matter here: the braces, the quotes, the backslash before a quote and the
// slash of a comment. These are every name in Angular's NAMED_ENTITIES for those characters.
static const struct {
  const char *name;
  int32_t character;
} SIGNIFICANT_REFERENCES[] = {
    {"lbrace", '{'}, {"lcub", '{'}, {"rbrace", '}'},  {"rcub", '}'},  {"quot", '"'},
    {"QUOT", '"'},   {"apos", '\''}, {"grave", '`'},  {"DiacriticalGrave", '`'},
    {"bsol", '\\'},  {"sol", '/'},
};

static int32_t significant_character(uint32_t code_point) {
  return code_point == '{' || code_point == '}' || is_quote((int32_t)code_point) ||
                 code_point == '\\' || code_point == '/'
             ? (int32_t)code_point
             : OTHER_CHARACTER;
}

static int hex_value(int32_t c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

typedef struct {
  int32_t character;
  // Whether ';' ended the name or the digits.
  bool terminated;
  // Whether the grammar's entity matches it: a name that starts with a letter, "#x" and hex digits,
  // or '#', a decimal digit and hex digits, then ';'. Where Angular reads one without an error, it
  // makes an entity of it (_consumeEntity).
  bool entity;
} Reference;

// Reads a character reference after its '&': a name, or '#', an optional 'x' and digits, then ';'.
// The lexer decodes "&#" and hex digits, read as decimal digits after "&#" alone (parseInt), and
// a known name (_consumeEntity). Inside an interpolation the parser decodes a known name, "#x" and
// hex digits, or '#' and decimal digits (decodeEntity).
static Reference read_reference(TSLexer *lexer, bool in_interpolation) {
  Reference reference = {OTHER_CHARACTER, false};
  bool numeric = lexer->lookahead == '#';
  bool hex = false;
  if (numeric) {
    consume(lexer);
    hex = lexer->lookahead == 'x' || lexer->lookahead == 'X';
    if (hex) consume(lexer);
  }

  char name[sizeof("DiacriticalGrave")];
  unsigned length = 0;
  bool fits = true;
  bool hex_digits = true;
  while ((lexer->lookahead >= 'a' && lexer->lookahead <= 'z') ||
         (lexer->lookahead >= 'A' && lexer->lookahead <= 'Z') ||
         (lexer->lookahead >= '0' && lexer->lookahead <= '9')) {
    hex_digits = hex_digits && hex_value(lexer->lookahead) >= 0;
    if (length < sizeof(name) - 1) {
      name[length++] = (char)lexer->lookahead;
    } else {
      fits = false;
    }
    consume(lexer);
  }
  name[length] = '\0';
  if (lexer->lookahead != ';') {
    return reference;
  }
  consume(lexer);
  reference.terminated = true;
  // A name holds letters and digits, and digits sort before letters.
  reference.entity = length > 0 && (numeric ? hex_digits && (hex || name[0] <= '9') : name[0] > '9');
  if (!fits) {
    return reference;
  }

  if (!numeric) {
    for (unsigned i = 0; i < sizeof(SIGNIFICANT_REFERENCES) / sizeof(SIGNIFICANT_REFERENCES[0]);
         i++) {
      if (strcmp(name, SIGNIFICANT_REFERENCES[i].name) == 0) {
        reference.character = SIGNIFICANT_REFERENCES[i].character;
      }
    }
    return reference;
  }

  uint32_t code_point = 0;
  unsigned digits = 0;
  for (unsigned i = 0; i < length; i++) {
    int value = hex_value(name[i]);
    if (value < 0) return reference;
    if (!hex && value > 9) {
      // The parser takes decimal digits only. The lexer takes hex digits and parseInt stops at the
      // first one that is not decimal.
      if (in_interpolation) return reference;
      break;
    }
    code_point = code_point > 0x10FFFF ? code_point : code_point * (hex ? 16 : 10) + value;
    digits++;
  }
  if (digits > 0) {
    reference.character = significant_character(code_point);
  }
  return reference;
}

// ---------- The template lexer ----------

// Where the lexer is in _consumeInterpolation. Each step starts with the checks for a tag start,
// "}}" and "//", then consumes one character, and one more after a backslash. The character after
// "//" is consumed without the checks.
typedef enum {
  RAW_CHECK,
  // The character after "//".
  RAW_BLIND,
  // The character after a backslash.
  RAW_ESCAPED,
  // The second '}' of the "}}" that ends the interpolation token.
  RAW_CLOSING_BRACE,
  // The second '/' of "//".
  RAW_SECOND_SLASH,
  // The second '{' of the "{{" that starts an interpolation token.
  RAW_OPENING_BRACE,
} RawStep;

typedef struct {
  // Inside an interpolation token, which runs from a "{{" to a "}}" outside quotes, a tag start,
  // the end of the value or the end of input.
  bool interpolation;
  int32_t quote;
  bool comment;
  RawStep step;
  // Inside an interpolation token after a '&' that ';' does not follow at once: the parser's
  // /&([^;]+);/ reads up to the next ';' and decodes nothing there.
  bool literal;
} TemplateLexer;

typedef enum {
  IN_TEXT,
  IN_UNQUOTED_VALUE,
  IN_DOUBLE_QUOTED_VALUE,
  IN_SINGLE_QUOTED_VALUE,
} Context;

static bool at_value_end(Context context, int32_t c) {
  switch (context) {
  case IN_UNQUOTED_VALUE:
    return is_name_end(c);
  case IN_DOUBLE_QUOTED_VALUE:
    return c == '"';
  case IN_SINGLE_QUOTED_VALUE:
    return c == '\'';
  default:
    return false;
  }
}

#define END_OF_TEXT (-1)

// Consumes the character at the lexer and returns the character the binding parser sees for it.
static int32_t decode_character(TemplateLexer *raw, TSLexer *lexer) {
  int32_t c = lexer->lookahead;
  consume(lexer);
  if (!raw->interpolation) {
    return c == '&' ? read_reference(lexer, false).character : c;
  }
  if (c == ';') {
    raw->literal = false;
  }
  if (c != '&' || raw->literal) {
    return c;
  }
  Reference reference = read_reference(lexer, true);
  raw->literal = !reference.terminated;
  return reference.character;
}

// A character inside an interpolation token, at a step with the checks.
static int32_t read_interpolation_character(TemplateLexer *raw, Context context, TSLexer *lexer) {
  int32_t c = lexer->lookahead;
  if (c == '<') {
    consume(lexer);
    if (is_tag_start(lexer->lookahead)) {
      // The token ends before the '<'. Text ends there too, while a value goes on with it.
      *raw = (TemplateLexer){0};
      return context == IN_TEXT ? END_OF_TEXT : '<';
    }
    return '<';
  }
  if (!raw->quote && (c == '}' || c == '/')) {
    consume(lexer);
    if (lexer->lookahead == c) {
      raw->comment = raw->comment || c == '/';
      raw->step = c == '}' ? RAW_CLOSING_BRACE : RAW_SECOND_SLASH;
    }
    return c;
  }
  if (c == '\\') {
    raw->step = RAW_ESCAPED;
  } else if (c == raw->quote) {
    raw->quote = 0;
  } else if (!raw->comment && !raw->quote && is_quote(c)) {
    raw->quote = c;
  }
  return decode_character(raw, lexer);
}

// A character outside interpolation tokens. Text ends at a tag start, a '}', a '{' that starts an
// ICU message and a block start, as _isTextEnd says.
static int32_t read_text_character(TemplateLexer *raw, Context context, TSLexer *lexer) {
  int32_t c = lexer->lookahead;
  if (c == '{') {
    consume(lexer);
    if (lexer->lookahead == '{') {
      raw->step = RAW_OPENING_BRACE;
      return '{';
    }
    return context == IN_TEXT ? END_OF_TEXT : '{';
  }
  if (context == IN_TEXT) {
    if (c == '}') {
      return END_OF_TEXT;
    }
    if (c == '<') {
      consume(lexer);
      return is_tag_start(lexer->lookahead) ? END_OF_TEXT : '<';
    }
    if (c == '@') {
      consume(lexer);
      return block_follows(lexer) ? END_OF_TEXT : '@';
    }
  }
  return decode_character(raw, lexer);
}

// Reads the next character of text or of an attribute value as the template lexer does, and
// returns the character the binding parser sees, or END_OF_TEXT where the text or value ends.
// END_OF_TEXT may come after the lexer has moved past a '<', '{' or '@' and a block name.
static int32_t read_character(TemplateLexer *raw, Context context, TSLexer *lexer) {
  if (lexer->eof(lexer)) {
    return END_OF_TEXT;
  }
  int32_t c = lexer->lookahead;
  switch (raw->step) {
  case RAW_OPENING_BRACE:
    consume(lexer);
    *raw = (TemplateLexer){.interpolation = true};
    return '{';
  case RAW_CLOSING_BRACE:
    consume(lexer);
    *raw = (TemplateLexer){0};
    return '}';
  case RAW_SECOND_SLASH:
    consume(lexer);
    raw->step = RAW_BLIND;
    return '/';
  case RAW_BLIND:
  case RAW_ESCAPED:
    // Consumed without the checks, so even the quote that ends a value can be part of the token.
    raw->step = raw->step == RAW_BLIND && c == '\\' ? RAW_ESCAPED : RAW_CHECK;
    return decode_character(raw, lexer);
  case RAW_CHECK:
    break;
  }
  if (at_value_end(context, c)) {
    return END_OF_TEXT;
  }
  return raw->interpolation ? read_interpolation_character(raw, context, lexer)
                            : read_text_character(raw, context, lexer);
}

// ---------- The binding parser ----------

// Where the parser is in its search for the end of an interpolation, after the "{{". It ends at
// the first "}}" outside quotes, or after a "//" outside quotes, at the next "}}". A quote after an
// odd number of backslashes neither opens nor closes a string.
typedef struct {
  int32_t quote;
  bool escaped;
  bool comment;
  // The last character, when the parser checked it for "}}" and "//".
  int32_t previous;
} ExpressionEnd;

// Takes the next decoded character and says whether it completes the "}}" that ends the expression.
static bool expression_ends_with(ExpressionEnd *end, int32_t c) {
  int32_t previous = end->previous;
  end->previous = 0;
  if (end->comment) {
    end->previous = c;
    return previous == '}' && c == '}';
  }
  bool toggles_quote = is_quote(c) && (!end->quote || end->quote == c) && !end->escaped;
  end->escaped = c == '\\' && !end->escaped;
  if (toggles_quote) {
    end->quote = end->quote ? 0 : c;
    return false;
  }
  if (end->quote) {
    return false;
  }
  if (previous == '}' && c == '}') {
    return true;
  }
  end->comment = previous == '/' && c == '/';
  end->previous = c;
  return false;
}

// After a "{{": whether the parser finds the end of the interpolation before the text or the value
// ends. On true the template lexer is where it is right after that end, and bit i of
// *literal_strings says whether the i-th string literal in single or double quotes that holds a '&'
// starts where the parser decodes no references, as in "{{ a && 'b&apos;' }}".
static bool interpolation_closes(TemplateLexer *raw, Context context, TSLexer *lexer,
                                 uint32_t *literal_strings) {
  ExpressionEnd end = {0};
  *literal_strings = 0;
  unsigned strings = 0;
  bool literal_string = false;
  bool ampersand = false;
  for (;;) {
    bool literal = raw->literal;
    bool at_ampersand = lexer->lookahead == '&';
    int32_t quote = end.quote;
    int32_t c = read_character(raw, context, lexer);
    if (c == END_OF_TEXT) {
      return false;
    }
    if (expression_ends_with(&end, c)) {
      return true;
    }
    if (!quote && end.quote) {
      literal_string = literal;
      ampersand = false;
    }
    ampersand = ampersand || at_ampersand;
    if (quote && !end.quote && quote != '`' && ampersand) {
      if (strings < 32) {
        *literal_strings |= (uint32_t)literal_string << strings;
      }
      strings++;
    }
  }
}

// ---------- String literals ----------

// A string literal in an interpolation. The expression lexer reads the decoded text, where a
// reference is the character it stands for (scanString in
// packages/compiler/src/expression_parser/lexer.ts), so a reference can open, close or escape the
// string, as in &quot;a&quot; or 'a&apos;. With `literal` the string starts where the parser decodes
// no references.
typedef struct {
  // The quote, or 0 when no string literal starts here or it doesn't end.
  int32_t quote;
  // Whether a '&' takes part, as itself or as the start of a reference.
  bool ampersand;
  // Whether a reference stands for a quote or a backslash.
  bool reference;
} StringLiteral;

static StringLiteral scan_string_literal(TSLexer *lexer, bool literal) {
  TemplateLexer raw = {.interpolation = true, .literal = literal};
  bool ampersand = lexer->lookahead == '&';
  int32_t quote = decode_character(&raw, lexer);
  if (!is_quote(quote)) {
    return (StringLiteral){0};
  }
  bool reference = ampersand;
  bool escaped = false;
  while (!lexer->eof(lexer)) {
    bool at_ampersand = lexer->lookahead == '&';
    int32_t c = decode_character(&raw, lexer);
    ampersand = ampersand || at_ampersand;
    reference = reference || (at_ampersand && (is_quote(c) || c == '\\'));
    if (escaped) {
      escaped = false;
    } else if (c == '\\') {
      escaped = true;
    } else if (c == quote) {
      return (StringLiteral){quote, ampersand, reference};
    }
  }
  return (StringLiteral){0};
}

// Whether the next character can be a '{' for the parser, written as itself or as a reference.
static bool may_be_brace(TSLexer *lexer) {
  return lexer->lookahead == '{' || lexer->lookahead == '&';
}

// Reads a '}', written as itself or as a reference.
static bool read_closing_brace(TSLexer *lexer) {
  int32_t c = lexer->lookahead;
  if (c != '}' && c != '&') {
    return false;
  }
  consume(lexer);
  if (c == '}') {
    return true;
  }
  Reference reference = read_reference(lexer, true);
  return reference.terminated && reference.character == '}';
}

// ---------- Pending text ----------

// Text or value text that Angular reads together with the interpolation or the "{{" before it, or
// what the scanner found past the next '{' of a value.
typedef enum {
  NO_PENDING_TEXT,
  // Inside an interpolation whose interpolation token goes on after the end of the expression.
  // The template lexer holds its state right after that end.
  AFTER_EXPRESSION,
  // After that end: the text still belongs to the interpolation token.
  IN_INTERPOLATION_TOKEN,
  // After a "{{" in text that the parser finds no end for: the rest of the text is text.
  AFTER_UNCLOSED_START,
  // Before a '{' that an entity follows in a value: the '{' is text.
  BRACE_TEXT,
  // Before a '{' that an entity for '{' follows in a value: the two start an interpolation that the
  // parser closes.
  BRACE_INTERPOLATION,
} PendingTextKind;

typedef struct {
  PendingTextKind kind;
  TemplateLexer lexer;
} PendingText;

static const int32_t PACKED_QUOTES[] = {0, '"', '\'', '`'};

// The pending text in ten bits. A pending step is always one of the first four.
static uint16_t pack_text(PendingText text) {
  unsigned quote = 0;
  while (PACKED_QUOTES[quote] != text.lexer.quote) {
    quote++;
  }
  return text.kind | text.lexer.interpolation << 3 | text.lexer.comment << 4 | quote << 5 |
         (text.lexer.step & 3) << 7 | text.lexer.literal << 9;
}

static PendingText unpack_text(uint16_t bits) {
  return (PendingText){
      .kind = bits & 7,
      .lexer = {.interpolation = bits >> 3 & 1,
                .comment = bits >> 4 & 1,
                .quote = PACKED_QUOTES[bits >> 5 & 3],
                .step = bits >> 7 & 3,
                .literal = bits >> 9 & 1},
  };
}

#endif // TREE_SITTER_ANGULAR_INTERPOLATION_H_
