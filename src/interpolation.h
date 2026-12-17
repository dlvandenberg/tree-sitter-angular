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
// Called after the "@". Returns NO_BLOCK, or the block whose name the text starts with, and sets
// `length` to the number of lowercase letters read.
enum { NO_BLOCK, BLOCK_ELSE = 2, BLOCK_DEFAULT = 6, BLOCK_ERROR = 12, BLOCK_LET = 14 };

static int block_name_follows(TSLexer *lexer, unsigned *length) {
  static const char *const names[] = {
      "if",    "else",        "for",     "switch",   "case",  "default", "empty",
      "defer", "placeholder", "loading", "boundary", "error", "content", "let",
  };
  char name[sizeof("placeholder") - 1];
  *length = 0;
  while (*length < sizeof(name) && lexer->lookahead >= 'a' && lexer->lookahead <= 'z') {
    name[(*length)++] = (char)lexer->lookahead;
    consume(lexer);
  }
  for (unsigned i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
    size_t name_length = strlen(names[i]);
    if (name_length <= *length && strncmp(name, names[i], name_length) == 0) {
      return (int)i + 1;
    }
  }
  return NO_BLOCK;
}

// Whether the block's name, read by block_name_follows, makes no block: `@let` without whitespace
// after it (_consumeLetDeclaration), or `else` and `if`, or `default` and `never`, on two lines,
// which Angular joins into one name only on one line (ELSE_IF_PATTERN and DEFAULT_NEVER_PATTERN
// in ml_parser/lexer.ts).
static bool block_name_is_broken(TSLexer *lexer, int block, unsigned length) {
  if (block == BLOCK_LET) {
    return length != 3 || !((lexer->lookahead >= '\t' && lexer->lookahead <= ' ') || lexer->lookahead == 0xA0);
  }
  const char *second = block == BLOCK_ELSE && length == 4      ? "if"
                       : block == BLOCK_DEFAULT && length == 7 ? "never"
                                                               : NULL;
  if (!second) {
    return false;
  }
  bool new_line = false;
  while ((lexer->lookahead >= '\t' && lexer->lookahead <= ' ') || lexer->lookahead == 0xA0) {
    new_line = new_line || lexer->lookahead == '\n' || lexer->lookahead == '\r';
    consume(lexer);
  }
  for (; new_line && *second; second++) {
    if (lexer->lookahead != *second) {
      return false;
    }
    consume(lexer);
  }
  int32_t c = lexer->lookahead;
  return new_line && !((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_');
}

static bool block_follows(TSLexer *lexer) {
  unsigned length;
  return block_name_follows(lexer, &length) != NO_BLOCK;
}

// ---------- Character references ----------

// What a reference stands for when it is none of the characters below.
#define OTHER_CHARACTER 0xFFFD

// What a reference to whitespace stands for: a character that the expression lexer skips, any up to
// a space and U+00A0 (scanToken in packages/compiler/src/expression_parser/lexer.ts). It is not
// whitespace where the template lexer reads it.
#define WHITESPACE_REFERENCE 0xFFFE

// What a reference to any other ASCII character stands for: CODE_REFERENCE plus the character.
// Only the tokens of the expression lexer read it as that character (pieces_step), as in
// "a &amp;&amp; /'/". The value lies past Unicode, so no character of the input and no other check
// takes it for one.
#define CODE_REFERENCE 0x110000

// Every name in Angular's NAMED_ENTITIES for an ASCII character or for U+00A0
// (significant_character tells what each stands for here).
static const struct {
  const char *name;
  int32_t character;
} SIGNIFICANT_REFERENCES[] = {
    {"Tab", '\t'},     {"NewLine", '\n'},  {"excl", '!'},          {"quot", '"'},
    {"QUOT", '"'},     {"num", '#'},       {"dollar", '$'},        {"percnt", '%'},
    {"amp", '&'},      {"AMP", '&'},       {"apos", '\''},         {"lpar", '('},
    {"rpar", ')'},     {"ast", '*'},       {"midast", '*'},        {"plus", '+'},
    {"comma", ','},    {"period", '.'},    {"sol", '/'},           {"colon", ':'},
    {"semi", ';'},     {"lt", '<'},        {"LT", '<'},            {"equals", '='},
    {"gt", '>'},       {"GT", '>'},        {"quest", '?'},         {"commat", '@'},
    {"lbrack", '['},   {"lsqb", '['},      {"bsol", '\\'},         {"rbrack", ']'},
    {"rsqb", ']'},     {"Hat", '^'},       {"lowbar", '_'},        {"UnderBar", '_'},
    {"grave", '`'},    {"DiacriticalGrave", '`'}, {"lbrace", '{'}, {"lcub", '{'},
    {"verbar", '|'},   {"vert", '|'},      {"VerticalLine", '|'},  {"rbrace", '}'},
    {"rcub", '}'},     {"nbsp", 0xA0},     {"NonBreakingSpace", 0xA0},
};

static int hex_value(int32_t c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

// What a reference to the code point stands for. The braces, the quotes, the backslash of an
// escape, the slash of a comment, the `$` of a template substitution, the brackets of a class in a
// regular expression, and the `u` and the hex digits of a unicode escape stand for themselves.
static int32_t significant_character(uint32_t code_point) {
  int32_t c = (int32_t)code_point;
  if (code_point <= ' ' || code_point == 0xA0) {
    return WHITESPACE_REFERENCE;
  }
  if (c == '{' || c == '}' || is_quote(c) || c == '\\' || c == '/' || c == '$' || c == '[' ||
      c == ']' || c == 'u' || hex_value(c) >= 0) {
    return c;
  }
  return code_point < 128 ? CODE_REFERENCE + c : OTHER_CHARACTER;
}

typedef struct {
  int32_t character;
  // Whether ';' ended the name or the digits.
  bool terminated;
  // Whether the grammar's entity matches it: a name that starts with a letter, "#x" and hex digits,
  // or '#', a decimal digit and hex digits, then ';'. Where Angular reads one without an error, it
  // makes an entity of it (_consumeEntity).
  bool entity;
  // Where ';' doesn't end it: the letters and digits after the '&' and any '#' or "#x", as far as
  // they fit. An attribute value's '&' that no ';' ends is text, and the template lexer goes back to
  // read them after it (_consumeEntity).
  char name[sizeof("DiacriticalGrave")];
  // Whether a digit that is not decimal follows the decimal digits after "&#", where the lexer
  // decodes the reference and the parser, inside an interpolation, does not.
  bool cut;
  // Whether Angular's lexer reports an error for it (_consumeEntity): "&#" that hex digits and a
  // ';' don't follow, digits that give no code point, or a name before a ';' that it doesn't know.
  // The parser reports none for a reference inside an interpolation.
  bool invalid;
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

  // The name, and the value of the digits as parseInt reads them: up to the first digit that is
  // not decimal after "&#", which the parser does not decode.
  char name[sizeof("DiacriticalGrave")];
  unsigned length = 0;
  bool fits = true;
  bool hex_digits = true;
  uint32_t code_point = 0;
  unsigned digits = 0;
  bool cut = false;
  while ((lexer->lookahead >= 'a' && lexer->lookahead <= 'z') ||
         (lexer->lookahead >= 'A' && lexer->lookahead <= 'Z') ||
         (lexer->lookahead >= '0' && lexer->lookahead <= '9')) {
    int value = hex_value(lexer->lookahead);
    hex_digits = hex_digits && value >= 0;
    cut = cut || (!hex && value > 9);
    if (numeric && hex_digits && !cut) {
      code_point = code_point > 0x10FFFF ? code_point : code_point * (hex ? 16 : 10) + value;
      digits++;
    }
    if (length < sizeof(name) - 1) {
      name[length++] = (char)lexer->lookahead;
    } else {
      fits = false;
    }
    consume(lexer);
  }
  name[length] = '\0';
  if (lexer->lookahead != ';') {
    memcpy(reference.name, name, length + 1);
    reference.invalid = numeric && !in_interpolation;
    return reference;
  }
  consume(lexer);
  reference.terminated = true;
  reference.cut = cut;
  // The digits end at the first character that is no hex digit, and parseInt reads the decimal
  // digits at their start.
  reference.invalid =
      !in_interpolation &&
      (numeric ? !hex_digits || digits == 0 || code_point > 0x10FFFF : length == 0);
  // A name holds letters and digits, and digits sort before letters.
  reference.entity = length > 0 && (numeric ? hex_digits && (hex || name[0] <= '9') : name[0] > '9');

  if (!numeric) {
    for (unsigned i = 0;
         fits && i < sizeof(SIGNIFICANT_REFERENCES) / sizeof(SIGNIFICANT_REFERENCES[0]); i++) {
      if (strcmp(name, SIGNIFICANT_REFERENCES[i].name) == 0) {
        reference.character = significant_character(SIGNIFICANT_REFERENCES[i].character);
      }
    }
    return reference;
  }
  if (hex_digits && digits > 0 && !(cut && in_interpolation)) {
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
  // In a block parameter or a `@let` value, which Angular reads as written.
  bool verbatim;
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
  if (raw->verbatim) {
    return c;
  }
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

// Whether a '&' that may start a reference comes next.
static bool at_reference(TemplateLexer *raw, TSLexer *lexer) {
  return !raw->verbatim && lexer->lookahead == '&';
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
  // Angular's lexer reads a NUL as the end of the input (chars.$EOF), which ends text and the
  // interpolation token in it. A value goes on after it.
  if (at_value_end(context, c) || (context == IN_TEXT && c == '\0')) {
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

// ---------- Pieces that start where the parser may decode nothing ----------

// Inside an interpolation token, the parser decodes with .replace(/&([^;]+);/g, decodeEntity):
// from a '&' that a known name, "#x" and hex digits, or '#' and decimal digits and a ';' don't
// follow, it decodes nothing up to the next ';' (decode_character's `literal`). Such a span can
// start before a string literal or template characters and run into them, as in
// "{{ a && `b&grave;` }}". So interpolation_closes queues the start state of each piece, in order:
// a string literal in single or double quotes that holds a '&', the characters of a template
// literal between a backtick, "${" and "}" that hold a '&', the pattern of a regular expression
// that holds a '&', its closing '/' included, and last a comment whose characters or closing "}}"
// hold a '&', as in "{{ a && b // &rcub;&rcub; }}", where the parser decodes only the second
// reference. Bit i of the queue is the state of the i-th piece.

#define MAX_QUEUED_PIECES 32
#define MAX_SUBSTITUTION_DEPTH 8

typedef enum {
  SEGMENT_CHARACTER,
  // A '$' that may start a "${".
  SEGMENT_DOLLAR,
  // The backslash that starts an escape.
  SEGMENT_ESCAPE,
  SEGMENT_END_BACKTICK,
  SEGMENT_END_SUBSTITUTION,
} SegmentStep;

// The characters of a template literal up to a backtick or "${", as scanTemplateLiteralPart in
// packages/compiler/src/expression_parser/lexer.ts reads them in the decoded text.
typedef struct {
  bool escaped;
  // After a '$', which is a character unless a '{' follows.
  bool dollar;
  // Whether that '$' starts with a '&'.
  bool dollar_ampersand;
  // Whether a character of the segment starts with a '&'.
  bool ampersand;
} TemplateSegment;

static SegmentStep template_segment_step(TemplateSegment *segment, int32_t c, bool at_ampersand) {
  // The backtick or "${" that ends the segment counts too: a reference there decodes only where the
  // parser decodes.
  segment->ampersand = segment->ampersand || at_ampersand;
  bool dollar = segment->dollar;
  segment->dollar = false;
  if (dollar && c == '{') {
    return SEGMENT_END_SUBSTITUTION;
  }
  if (segment->escaped) {
    segment->escaped = false;
  } else if (c == '`') {
    return SEGMENT_END_BACKTICK;
  } else if (c == '\\') {
    segment->escaped = true;
    return SEGMENT_ESCAPE;
  } else if (c == '$') {
    segment->dollar = true;
    segment->dollar_ampersand = at_ampersand;
    return SEGMENT_DOLLAR;
  }
  return SEGMENT_CHARACTER;
}

// The rest of an escape after its backslash, as scanStringBackslash in
// packages/compiler/src/expression_parser/lexer.ts reads the decoded text: 'u' and four hex digits,
// or any other one character. A 'u' without four hex digits is an error. Each character also goes
// through `segment` when there is one.
static bool read_escape(TemplateLexer *raw, TSLexer *lexer, TemplateSegment *segment) {
  for (unsigned i = 0; i < 5; i++) {
    if (lexer->eof(lexer)) {
      return false;
    }
    bool at_ampersand = at_reference(raw, lexer);
    int32_t c = decode_character(raw, lexer);
    if (segment) {
      template_segment_step(segment, c, at_ampersand);
    }
    if (i == 0 && c != 'u') {
      return true;
    }
    if (i > 0 && hex_value(c) < 0) {
      return false;
    }
  }
  return true;
}

#define MAX_KEYWORD_LENGTH 10

// Where code is for a '/': isStartOfRegex in packages/compiler/src/expression_parser/lexer.ts starts
// a regular expression first, after an operator, '(', '[', ',' or ':', and after a '!' that
// negates, which is one that follows no identifier, ')' or ']'.
typedef enum {
  BEFORE_OPERAND,
  // After an identifier, ')' or ']'.
  AFTER_NAME,
  // After any other token, such as a keyword, a number, a string or a regular expression.
  AFTER_OTHER,
} CodePosition;

// The tokens of code as the expression lexer reads them, as far as a '/' needs them.
typedef struct {
  CodePosition position;
  // In an identifier, a keyword, a number, a private name or regular expression flags, of which
  // only the first two start with a name character.
  bool in_word;
  bool name_start;
  unsigned word_length;
  char word[MAX_KEYWORD_LENGTH];
  // The '.' characters just before, for "...".
  unsigned dots;
} CodeTokens;

static bool is_identifier_part(int32_t c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' ||
         c == '$';
}

// KEYWORDS in packages/compiler/src/expression_parser/lexer.ts.
static bool is_keyword(const CodeTokens *code) {
  static const char *const KEYWORDS[] = {"var",    "let",  "as", "null",      "undefined",
                                         "true",   "false", "if", "else",      "this",
                                         "typeof", "void",  "in", "instanceof"};
  for (unsigned i = 0; i < sizeof(KEYWORDS) / sizeof(KEYWORDS[0]); i++) {
    if (strlen(KEYWORDS[i]) == code->word_length &&
        memcmp(KEYWORDS[i], code->word, code->word_length) == 0) {
      return true;
    }
  }
  return false;
}

static void start_word(CodeTokens *code, bool name_start) {
  code->in_word = true;
  code->name_start = name_start;
  code->word_length = 0;
}

// Takes the next character of code and says whether it starts a regular expression. A string or
// template literal that a quote starts counts as one token after it.
static bool code_step(CodeTokens *code, int32_t c) {
  if (code->in_word && is_identifier_part(c)) {
    if (code->word_length < MAX_KEYWORD_LENGTH) {
      code->word[code->word_length] = (char)c;
    }
    if (code->word_length <= MAX_KEYWORD_LENGTH) {
      code->word_length++;
    }
    return false;
  }
  if (code->in_word) {
    code->in_word = false;
    code->position = code->name_start && !is_keyword(code) ? AFTER_NAME : AFTER_OTHER;
  }
  code->dots = c == '.' ? code->dots + 1 : 0;
  if (c <= ' ' || c == 0xA0 || c == WHITESPACE_REFERENCE) {
    return false;
  }
  if (is_identifier_part(c) || c == '#') {
    start_word(code, c != '#' && !(c >= '0' && c <= '9'));
    if (c != '#') {
      code->word[code->word_length++] = (char)c;
    }
    return false;
  }
  CodePosition before = code->position;
  if (c == '/' && before == BEFORE_OPERAND) {
    return true;
  }
  if (c == '!') {
    code->position = before == AFTER_NAME ? AFTER_OTHER : BEFORE_OPERAND;
  } else if (c == ')' || c == ']') {
    code->position = AFTER_NAME;
  } else if (c == '.') {
    code->position = code->dots == 3 ? BEFORE_OPERAND : AFTER_OTHER;
  } else {
    code->position = c < 128 && strchr("+-*/%^?<>=&|([,:", (int)c) ? BEFORE_OPERAND : AFTER_OTHER;
  }
  return false;
}

// Finds the pieces in the decoded characters of an expression, as the expression lexer reads them:
// strings, template literals and their substitutions, apart from regular expressions.
typedef struct {
  // The quote of the open string literal, '`' in template characters, '/' in a regular expression,
  // 0 in code, or -1 past the deepest substitution, where the rest queues nothing.
  int32_t quote;
  bool escaped;
  // In a character class of the regular expression.
  bool in_class;
  CodeTokens code;
  // Whether the open string literal or regular expression holds a '&'.
  bool ampersand;
  // The start state of the open piece.
  bool literal;
  TemplateSegment segment;
  unsigned depth;
  // The '{' still open in each open substitution.
  unsigned braces[MAX_SUBSTITUTION_DEPTH];
  unsigned count;
  uint32_t queue;
} Pieces;

static void queue_piece(Pieces *pieces) {
  if (pieces->count < MAX_QUEUED_PIECES) {
    pieces->queue |= (uint32_t)pieces->literal << pieces->count;
  }
  pieces->count++;
}

static void open_segment(Pieces *pieces, bool literal) {
  pieces->quote = '`';
  pieces->segment = (TemplateSegment){0};
  pieces->literal = literal;
}

// Takes the next decoded character, whether a '&' starts it, and the parser's state before and
// after it.
static void pieces_step(Pieces *pieces, int32_t c, bool at_ampersand, bool literal_before,
                        bool literal_after) {
  if (c >= CODE_REFERENCE) {
    c -= CODE_REFERENCE;
  }
  if (pieces->quote == '`') {
    SegmentStep step = template_segment_step(&pieces->segment, c, at_ampersand);
    if (step == SEGMENT_END_BACKTICK || step == SEGMENT_END_SUBSTITUTION) {
      if (pieces->segment.ampersand) {
        queue_piece(pieces);
      }
      pieces->quote = 0;
    }
    if (step == SEGMENT_END_SUBSTITUTION) {
      // "${" is an operator token.
      pieces->code.position = BEFORE_OPERAND;
      if (pieces->depth == MAX_SUBSTITUTION_DEPTH) {
        pieces->quote = -1;
      } else {
        pieces->braces[pieces->depth++] = 0;
      }
    }
  } else if (pieces->quote == '/') {
    // scanRegex, with the flags after it as a word.
    pieces->ampersand = pieces->ampersand || at_ampersand;
    if (pieces->escaped) {
      pieces->escaped = false;
    } else if (c == '\\') {
      pieces->escaped = true;
    } else if (c == '[' || c == ']') {
      pieces->in_class = c == '[';
    } else if (c == '/' && !pieces->in_class) {
      if (pieces->ampersand) {
        queue_piece(pieces);
      }
      pieces->quote = 0;
      start_word(&pieces->code, false);
    }
  } else if (pieces->quote > 0) {
    pieces->ampersand = pieces->ampersand || at_ampersand;
    if (pieces->escaped) {
      pieces->escaped = false;
    } else if (c == '\\') {
      pieces->escaped = true;
    } else if (c == pieces->quote) {
      if (pieces->ampersand) {
        queue_piece(pieces);
      }
      pieces->quote = 0;
    }
  } else if (pieces->quote == 0) {
    if (code_step(&pieces->code, c)) {
      // The pattern starts after the '/'.
      pieces->quote = '/';
      pieces->escaped = false;
      pieces->in_class = false;
      pieces->ampersand = false;
      pieces->literal = literal_after;
    } else if (c == '"' || c == '\'') {
      pieces->quote = c;
      pieces->escaped = false;
      pieces->ampersand = at_ampersand;
      pieces->literal = literal_before;
    } else if (c == '`') {
      open_segment(pieces, literal_after);
    } else if (c == '{' && pieces->depth > 0) {
      pieces->braces[pieces->depth - 1]++;
    } else if (c == '}' && pieces->depth > 0) {
      if (pieces->braces[pieces->depth - 1] == 0) {
        pieces->depth--;
        open_segment(pieces, literal_after);
      } else {
        pieces->braces[pieces->depth - 1]--;
      }
    }
  }
}

// After a "{{": whether the parser finds the end of the interpolation before the text or the value
// ends. On true the template lexer is where it is right after that end, and *queue holds the start
// states of the pieces in the expression.
static bool interpolation_closes(TemplateLexer *raw, Context context, TSLexer *lexer,
                                 uint32_t *queue) {
  ExpressionEnd end = {0};
  Pieces pieces = {0};
  // The state before the last character and whether a '&' started it, then the same for the
  // comment, which starts at its first '/'.
  bool previous_literal = false;
  bool previous_ampersand = false;
  bool comment_literal = false;
  bool comment_ampersand = false;
  for (;;) {
    bool literal = raw->literal;
    bool at_ampersand = lexer->lookahead == '&';
    int32_t c = read_character(raw, context, lexer);
    if (c == END_OF_TEXT) {
      *queue = 0;
      return false;
    }
    bool in_comment = end.comment;
    bool ends = expression_ends_with(&end, c);
    if (end.comment && !in_comment) {
      comment_literal = previous_literal;
      comment_ampersand = previous_ampersand;
    }
    comment_ampersand = comment_ampersand || (end.comment && at_ampersand);
    if (ends) {
      if (comment_ampersand && pieces.quote != -1) {
        pieces.literal = comment_literal;
        queue_piece(&pieces);
      }
      *queue = pieces.queue;
      return true;
    }
    // The grammar reads a comment as one token.
    if (!end.comment) {
      pieces_step(&pieces, c, at_ampersand, literal, raw->literal);
    }
    previous_literal = literal;
    previous_ampersand = at_ampersand;
  }
}

// ---------- String literals ----------

// A string literal in an interpolation. The expression lexer reads the decoded text, where a
// reference is the character it stands for (scanString in
// packages/compiler/src/expression_parser/lexer.ts), so a reference can open, close or escape the
// string, as in &quot;a&quot; or 'a&apos;.
typedef struct {
  // The quote, or 0 when no string literal starts here or it doesn't end.
  int32_t quote;
  // Whether a '&' takes part, as itself or as the start of a reference.
  bool ampersand;
} StringLiteral;

// The rest of the string literal after its opening quote, up to the closing one.
static StringLiteral read_string_literal(TemplateLexer *raw, TSLexer *lexer, int32_t quote,
                                         bool ampersand) {
  bool escaped = false;
  while (!lexer->eof(lexer)) {
    bool at_ampersand = lexer->lookahead == '&';
    int32_t c = decode_character(raw, lexer);
    ampersand = ampersand || at_ampersand;
    if (escaped) {
      escaped = false;
    } else if (c == '\\') {
      escaped = true;
    } else if (c == quote) {
      return (StringLiteral){quote, ampersand};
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
// what the scanner found past the next '{' of a value. AFTER_EXPRESSION lasts to the end of its
// interpolation, and every other kind only to the next token (scan_pending).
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

// The pending text in eleven bits. The step takes three, because the text after a "{{" without an
// end can start inside the lexer's own "{{", as in "&lbrace;{{ a".
_Static_assert(RAW_OPENING_BRACE < 8, "pack_text keeps three bits of the step");

static uint16_t pack_text(PendingText text) {
  unsigned quote = 0;
  while (PACKED_QUOTES[quote] != text.lexer.quote) {
    quote++;
  }
  return text.kind | text.lexer.interpolation << 3 | text.lexer.comment << 4 | quote << 5 |
         text.lexer.step << 7 | text.lexer.literal << 10;
}

static PendingText unpack_text(uint16_t bits) {
  return (PendingText){
      .kind = bits & 7,
      .lexer = {.interpolation = bits >> 3 & 1,
                .comment = bits >> 4 & 1,
                .quote = PACKED_QUOTES[bits >> 5 & 3],
                .step = bits >> 7 & 7,
                .literal = bits >> 10 & 1},
  };
}

#endif // TREE_SITTER_ANGULAR_INTERPOLATION_H_
