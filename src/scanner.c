#include "interpolation.h"
#include "tag.h"
#include "tree_sitter/parser.h"

#include <wctype.h>

enum TokenType {
  START_TAG_NAME,
  SCRIPT_START_TAG_NAME,
  STYLE_START_TAG_NAME,
  END_TAG_NAME,
  ERRONEOUS_END_TAG_NAME,
  SELF_CLOSING_TAG_DELIMITER,
  IMPLICIT_END_TAG,
  RAW_TEXT,
  COMMENT,
  INTERPOLATION_START,
  INTERPOLATION_END,
  CONTROL_FLOW_START,
  EMPTY_QUOTED_STRING,
  INTERPOLATION_COMMENT,
  INTERPOLATION_TEXT,
  UNCLOSED_INTERPOLATION_START,
  REFERENCE_STRING,
  REFERENCE_TEMPLATE_STRING,
  UNQUOTED_VALUE_START,
  UNQUOTED_VALUE_END,
  DOUBLE_QUOTED_BINDING_START,
  SINGLE_QUOTED_BINDING_START,
};

typedef struct {
  Array(Tag) tags;
  PendingText text;
  // Bit i says whether the i-th string literal in single or double quotes that holds a '&' in the
  // open interpolation starts where Angular decodes no references (interpolation_closes).
  uint32_t literal_strings;
} Scanner;

#define MAX(a, b) ((a) > (b) ? (a) : (b))

static inline void advance(TSLexer *lexer) { lexer->advance(lexer, false); }

static inline void skip(TSLexer *lexer) { lexer->advance(lexer, true); }

static bool in_interpolation(Scanner *scanner) {
  return scanner->tags.size > 0 && array_back(&scanner->tags)->type == INTERPOLATION;
}

// ---------- Serialized state ----------
//
// The pending text in two bytes, then a varint that holds the number of tags shifted left by two,
// a bit for an open interpolation, whose tag is always the last one, and a bit for the
// literal_strings that follow in four bytes. Then one record per tag from the bottom of the stack,
// until the buffer is full:
// - a tag type up to END_, other than CUSTOM, in one byte,
// - CUSTOM, the name's length in a byte, or 0 and the length in two bytes, then the name,
// - END_ + n, a custom tag with the same name as the one n levels below it.
// Tags that don't fit come back as END_, which matches no end tag.

#define MAX_NAME_DISTANCE (UINT8_MAX - END_)

static unsigned write_varint(unsigned char *buffer, unsigned size, uint32_t value) {
  for (; value > 0x7F; value >>= 7) {
    buffer[size++] = (unsigned char)(value | 0x80);
  }
  buffer[size++] = (unsigned char)value;
  return size;
}

static uint32_t read_varint(const unsigned char *buffer, unsigned *size) {
  uint32_t value = 0;
  for (unsigned shift = 0;; shift += 7) {
    unsigned char byte = buffer[(*size)++];
    value |= (uint32_t)(byte & 0x7F) << shift;
    if (byte < 0x80) {
      return value;
    }
  }
}

// How many levels below the tag at `index` the nearest tag with the same custom name is, or 0 when
// no record can say so.
static unsigned same_name_distance(Scanner *scanner, unsigned index) {
  Tag *tag = &scanner->tags.contents[index];
  for (unsigned distance = 1; distance <= MAX_NAME_DISTANCE && distance <= index; distance++) {
    if (tag_eq(&scanner->tags.contents[index - distance], tag)) {
      return distance;
    }
  }
  return 0;
}

static unsigned serialize(Scanner *scanner, char *buffer) {
  unsigned char *bytes = (unsigned char *)buffer;
  bool interpolation = in_interpolation(scanner);
  bool literal_strings = scanner->literal_strings != 0;
  unsigned tag_count = scanner->tags.size - interpolation;
  uint16_t text = pack_text(scanner->text);
  bytes[0] = (unsigned char)text;
  bytes[1] = (unsigned char)(text >> 8);
  unsigned size = write_varint(bytes, 2, tag_count << 2 | interpolation << 1 | literal_strings);
  if (literal_strings) {
    memcpy(&bytes[size], &scanner->literal_strings, sizeof(scanner->literal_strings));
    size += sizeof(scanner->literal_strings);
  }

  for (unsigned i = 0; i < tag_count; i++) {
    Tag *tag = &scanner->tags.contents[i];
    unsigned distance = tag->type == CUSTOM ? same_name_distance(scanner, i) : 0;
    unsigned name_length = tag->custom_tag_name.size;
    bool long_name = name_length > UINT8_MAX;
    unsigned record_size = tag->type != CUSTOM || distance ? 1 : 2 + 2 * long_name + name_length;
    if (size + record_size > TREE_SITTER_SERIALIZATION_BUFFER_SIZE) {
      break;
    }
    if (distance) {
      bytes[size++] = (unsigned char)(END_ + distance);
    } else if (tag->type != CUSTOM) {
      bytes[size++] = (unsigned char)tag->type;
    } else {
      bytes[size++] = CUSTOM;
      if (long_name) {
        bytes[size++] = 0;
        bytes[size++] = (unsigned char)name_length;
        bytes[size++] = (unsigned char)(name_length >> 8);
      } else {
        bytes[size++] = (unsigned char)name_length;
      }
      memcpy(&bytes[size], tag->custom_tag_name.contents, name_length);
      size += name_length;
    }
  }
  return size;
}

static void deserialize(Scanner *scanner, const char *buffer, unsigned length) {
  for (unsigned i = 0; i < scanner->tags.size; i++) {
    tag_free(&scanner->tags.contents[i]);
  }
  array_clear(&scanner->tags);
  scanner->text = (PendingText){0};
  scanner->literal_strings = 0;
  if (length == 0) {
    return;
  }

  const unsigned char *bytes = (const unsigned char *)buffer;
  scanner->text = unpack_text(bytes[0] | bytes[1] << 8);
  unsigned size = 2;
  uint32_t header = read_varint(bytes, &size);
  if (header & 1) {
    memcpy(&scanner->literal_strings, &bytes[size], sizeof(scanner->literal_strings));
    size += sizeof(scanner->literal_strings);
  }
  bool interpolation = header >> 1 & 1;
  unsigned tag_count = header >> 2;
  array_reserve(&scanner->tags, tag_count + interpolation);

  while (size < length) {
    Tag tag = tag_new();
    unsigned type = bytes[size++];
    unsigned name_length = 0;
    const char *name = NULL;
    if (type > END_) {
      String *same = &scanner->tags.contents[scanner->tags.size - (type - END_)].custom_tag_name;
      name_length = same->size;
      name = same->contents;
    } else if (type == CUSTOM) {
      name_length = bytes[size++];
      if (name_length == 0) {
        name_length = bytes[size] | bytes[size + 1] << 8;
        size += 2;
      }
      name = (const char *)&bytes[size];
      size += name_length;
    }
    if (name) {
      tag.type = CUSTOM;
      array_reserve(&tag.custom_tag_name, name_length);
      tag.custom_tag_name.size = name_length;
      memcpy(tag.custom_tag_name.contents, name, name_length);
    } else {
      tag.type = type;
    }
    array_push(&scanner->tags, tag);
  }
  while (scanner->tags.size < tag_count) {
    array_push(&scanner->tags, tag_new());
  }
  if (interpolation) {
    array_push(&scanner->tags, ((Tag){INTERPOLATION, {0}}));
  }
}

static String scan_tag_name(TSLexer *lexer) {
  String tag_name = array_new();

  while (iswalnum(lexer->lookahead) || lexer->lookahead == '-' ||
         lexer->lookahead == ':') {
    array_push(&tag_name, towupper(lexer->lookahead));
    advance(lexer);
  }

  return tag_name;
}

static bool scan_comment(TSLexer *lexer) {
  if (lexer->lookahead != '-') {
    return false;
  }
  advance(lexer);

  if (lexer->lookahead != '-') {
    return false;
  }
  advance(lexer);

  unsigned dashes = 0;
  while (lexer->lookahead) {
    switch (lexer->lookahead) {
    case '-':
      ++dashes;
      break;
    case '>':
      if (dashes >= 2) {
        lexer->result_symbol = COMMENT;
        advance(lexer);
        lexer->mark_end(lexer);
        return true;
      }
    default:
      dashes = 0;
    }
    advance(lexer);
  }
  return false;
}

static bool scan_raw_text(Scanner *scanner, TSLexer *lexer) {
  if (scanner->tags.size == 0) {
    return false;
  }

  lexer->mark_end(lexer);

  const char *end_delimiter = array_back(&scanner->tags)->type == SCRIPT ? "</SCRIPT" : "</STYLE";

  unsigned delimiter_index = 0;
  while (lexer->lookahead) {
    if (towupper(lexer->lookahead) == end_delimiter[delimiter_index]) {
      delimiter_index++;
      if (delimiter_index == strlen(end_delimiter)) {
        break;
      }
      advance(lexer);
    } else {
      delimiter_index = 0;
      advance(lexer);
      lexer->mark_end(lexer);
    }
  }

  lexer->result_symbol = RAW_TEXT;
  return true;
}

static void pop_tag(Scanner *scanner) {
  Tag popped_tag = array_pop(&scanner->tags);
  tag_free(&popped_tag);
}

static bool scan_implicit_end_tag(Scanner *scanner, TSLexer *lexer) {
  Tag *parent = scanner->tags.size == 0 ? NULL : array_back(&scanner->tags);

  bool is_closing_tag = false;
  if (lexer->lookahead == '/') {
    is_closing_tag = true;
    advance(lexer);
  } else {
    if (parent && tag_is_void(parent)) {
      pop_tag(scanner);
      lexer->result_symbol = IMPLICIT_END_TAG;
      return true;
    }
  }

  String tag_name = scan_tag_name(lexer);
  if (tag_name.size == 0 && !lexer->eof(lexer)) {
    array_delete(&tag_name);
    return false;
  }

  Tag next_tag = tag_for_name(tag_name);

  if (is_closing_tag) {
    // The tag correctly closes the topmost element on the stack
    if (scanner->tags.size > 0 && tag_eq(array_back(&scanner->tags), &next_tag)) {
      tag_free(&next_tag);
      return false;
    }

    // Otherwise, dig deeper and queue implicit end tags (to be nice in
    // the case of malformed HTML)
    for (unsigned i = scanner->tags.size; i > 0; i--) {
      if (scanner->tags.contents[i - 1].type == next_tag.type) {
        pop_tag(scanner);
        lexer->result_symbol = IMPLICIT_END_TAG;
        tag_free(&next_tag);
        return true;
      }
    }
  } else if (
      parent &&
      (
        !tag_can_contain(parent, &next_tag) ||
        ((parent->type == HTML || parent->type == HEAD || parent->type == BODY) && lexer->eof(lexer))
      )
  ) {
    pop_tag(scanner);
    lexer->result_symbol = IMPLICIT_END_TAG;
    tag_free(&next_tag);
    return true;
  }

  tag_free(&next_tag);
  return false;
}

static bool scan_start_tag_name(Scanner *scanner, TSLexer *lexer) {
  String tag_name = scan_tag_name(lexer);
  if (tag_name.size == 0) {
    array_delete(&tag_name);
    return false;
  }

  Tag tag = tag_for_name(tag_name);
  array_push(&scanner->tags, tag);

  switch (tag.type) {
  case SCRIPT:
    lexer->result_symbol = SCRIPT_START_TAG_NAME;
    break;
  case STYLE:
    lexer->result_symbol = STYLE_START_TAG_NAME;
    break;
  default:
    lexer->result_symbol = START_TAG_NAME;
    break;
  }
  return true;
}

static bool scan_end_tag_name(Scanner *scanner, TSLexer *lexer) {
  String tag_name = scan_tag_name(lexer);

  if (tag_name.size == 0) {
    array_delete(&tag_name);
    return false;
  }

  Tag tag = tag_for_name(tag_name);
  if (scanner->tags.size > 0 && tag_eq(array_back(&scanner->tags), &tag)) {
    pop_tag(scanner);
    lexer->result_symbol = END_TAG_NAME;
  } else {
    lexer->result_symbol = ERRONEOUS_END_TAG_NAME;
  }

  tag_free(&tag);
  return true;
}

static bool scan_self_closing_tag_delimiter(Scanner *scanner, TSLexer *lexer) {
  advance(lexer);
  if (lexer->lookahead == '>') {
    advance(lexer);
    if (scanner->tags.size > 0) {
      pop_tag(scanner);
      lexer->result_symbol = SELF_CLOSING_TAG_DELIMITER;
    }
    return true;
  }
  return false;
}

// After a "{{" in text: an interpolation when the parser finds its end, otherwise the start of text
// that runs to where the text ends.
static bool scan_text_interpolation(Scanner *scanner, TSLexer *lexer, TemplateLexer raw,
                                    const bool *valid_symbols) {
  lexer->mark_end(lexer);
  TemplateLexer after_start = raw;
  uint32_t literal_strings;
  if (interpolation_closes(&raw, IN_TEXT, lexer, &literal_strings)) {
    Tag tag = (Tag){INTERPOLATION, {0}};
    array_push(&scanner->tags, tag);
    if (raw.interpolation) {
      scanner->text = (PendingText){AFTER_EXPRESSION, raw};
    }
    scanner->literal_strings = literal_strings;
    lexer->result_symbol = INTERPOLATION_START;
    return true;
  }
  scanner->text = (PendingText){AFTER_UNCLOSED_START, after_start};
  lexer->result_symbol = UNCLOSED_INTERPOLATION_START;
  return valid_symbols[UNCLOSED_INTERPOLATION_START];
}

// A "{{" in text, each brace written as itself or as a character reference.
static bool scan_text_interpolation_start(Scanner *scanner, TSLexer *lexer,
                                          const bool *valid_symbols) {
  TemplateLexer raw = {0};
  if (read_character(&raw, IN_TEXT, lexer) != '{' || read_character(&raw, IN_TEXT, lexer) != '{') {
    return false;
  }
  return scan_text_interpolation(scanner, lexer, raw, valid_symbols);
}

// After text and a "{{" that the parser finds no end for: Angular keeps the text, the "{{" and the
// rest of the text as one text node. The text so far becomes the start of that node, and the rest
// follows from `before`, the template lexer before the "{{".
static bool scan_unclosed_start_after_text(Scanner *scanner, TSLexer *lexer, TemplateLexer raw,
                                           TemplateLexer before, const bool *valid_symbols) {
  uint32_t literal_strings;
  if (!valid_symbols[UNCLOSED_INTERPOLATION_START] ||
      interpolation_closes(&raw, IN_TEXT, lexer, &literal_strings)) {
    return false;
  }
  scanner->text = (PendingText){AFTER_UNCLOSED_START, before};
  lexer->result_symbol = UNCLOSED_INTERPOLATION_START;
  return true;
}

// Whether text starts at this character and no other token does.
static bool starts_plain_text(int32_t c) {
  return c != '<' && c != '{' && c != '}' && c != '&' && c != '@' && c != '\0';
}

// Text before a "{{" without an end. Other text is the grammar's own token, which ends at a
// reference, so this text ends there too, unless the reference is a brace of the "{{".
static bool scan_text_before_unclosed_start(Scanner *scanner, TSLexer *lexer,
                                            const bool *valid_symbols) {
  TemplateLexer raw = {0};
  for (;;) {
    TemplateLexer before = raw;
    bool reference = lexer->lookahead == '&';
    int32_t c = read_character(&raw, IN_TEXT, lexer);
    if (c == '{' && may_be_brace(lexer)) {
      reference = lexer->lookahead == '&';
      c = read_character(&raw, IN_TEXT, lexer);
      if (c == '{') {
        return scan_unclosed_start_after_text(scanner, lexer, raw, before, valid_symbols);
      }
    }
    if (c == END_OF_TEXT || (reference && c != '{')) {
      return false;
    }
    if (!iswspace(c)) {
      lexer->mark_end(lexer);
    }
  }
}

// A character of text outside an interpolation token, as read_character reads it, except that a NUL
// character and a character reference end the text there, because the grammar makes them nodes of
// their own. A reference to a brace that may start a "{{" is that brace.
static int32_t read_plain_text_character(TemplateLexer *raw, TSLexer *lexer) {
  if (lexer->lookahead == '\0') {
    return END_OF_TEXT;
  }
  if (lexer->lookahead != '&') {
    return read_character(raw, IN_TEXT, lexer);
  }
  advance(lexer);
  int32_t c = lexer->lookahead;
  Reference reference = {0};
  if (c == '#' || ((c | 0x20) >= 'a' && (c | 0x20) <= 'z')) {
    reference = read_reference(lexer, false);
  }
  if (!reference.terminated) {
    return '&';
  }
  return reference.character == '{' && may_be_brace(lexer) ? '{' : END_OF_TEXT;
}

// Text after an interpolation that the template lexer still reads as part of the interpolation
// token, for example after "{{ a //}}". The parser joins the text after the token into the same text
// node, so this text goes on to where the text ends, or to a "{{" where the parser starts the next
// interpolation. A "{{" at its start is that interpolation.
static bool scan_interpolation_token_text(Scanner *scanner, TSLexer *lexer, TemplateLexer raw,
                                          const bool *valid_symbols, bool text) {
  lexer->result_symbol = INTERPOLATION_TEXT;
  for (;;) {
    TemplateLexer before = raw;
    int32_t c = raw.interpolation ? read_character(&raw, IN_TEXT, lexer)
                                  : read_plain_text_character(&raw, lexer);
    if (c == '{' && may_be_brace(lexer)) {
      c = read_character(&raw, IN_TEXT, lexer);
      if (c == '{' && !text && valid_symbols[INTERPOLATION_START]) {
        return scan_text_interpolation(scanner, lexer, raw, valid_symbols);
      }
      if (c == '{') {
        if (text && scan_unclosed_start_after_text(scanner, lexer, raw, before, valid_symbols)) {
          return true;
        }
        scanner->text = (PendingText){IN_INTERPOLATION_TOKEN, before};
        return text;
      }
      if (!before.interpolation) {
        return text;
      }
      lexer->mark_end(lexer);
      text = true;
    }
    if (c == END_OF_TEXT) {
      return text;
    }
    if (!iswspace(c)) {
      lexer->mark_end(lexer);
      text = true;
    }
  }
}

// The text after a "{{" that the parser finds no end for. The parser leaves the rest of the text as
// text.
static bool scan_unclosed_text(TSLexer *lexer, TemplateLexer raw, bool text) {
  lexer->result_symbol = INTERPOLATION_TEXT;
  for (int32_t c = read_character(&raw, IN_TEXT, lexer); c != END_OF_TEXT;
       c = read_character(&raw, IN_TEXT, lexer)) {
    if (!iswspace(c)) {
      lexer->mark_end(lexer);
      text = true;
    }
  }
  return text;
}

static bool scan_pending_text(Scanner *scanner, TSLexer *lexer, PendingText pending,
                              const bool *valid_symbols, bool text) {
  return pending.kind == AFTER_UNCLOSED_START
             ? scan_unclosed_text(lexer, pending.lexer, text)
             : scan_interpolation_token_text(scanner, lexer, pending.lexer, valid_symbols, text);
}

// Whether the pending text may end at the next character, before a tag, a comment, a block or the
// end of input, which other tokens read.
static bool may_end_text(TemplateLexer *raw, TSLexer *lexer) {
  return lexer->eof(lexer) || lexer->lookahead == '<' ||
         (!raw->interpolation && lexer->lookahead == '@');
}

// A comment in an interpolation, from "//" to the "}}" where the parser ends the expression.
static bool scan_interpolation_comment(TSLexer *lexer) {
  advance(lexer);
  if (lexer->lookahead != '/') {
    return false;
  }
  advance(lexer);

  lexer->result_symbol = INTERPOLATION_COMMENT;
  while (!lexer->eof(lexer)) {
    if (lexer->lookahead != '}' && lexer->lookahead != '&') {
      advance(lexer);
      continue;
    }
    lexer->mark_end(lexer);
    if (read_closing_brace(lexer) && read_closing_brace(lexer)) {
      return true;
    }
  }
  return false;
}

// The "}}" that ends an interpolation, each brace written as itself or as a character reference.
static bool scan_interpolation_end(Scanner *scanner, TSLexer *lexer, PendingText pending) {
  if (!in_interpolation(scanner) || !read_closing_brace(lexer) || !read_closing_brace(lexer)) {
    return false;
  }
  lexer->mark_end(lexer);
  pop_tag(scanner);
  scanner->literal_strings = 0;
  if (pending.kind == AFTER_EXPRESSION) {
    scanner->text = (PendingText){IN_INTERPOLATION_TOKEN, pending.lexer};
  }
  lexer->result_symbol = INTERPOLATION_END;
  return true;
}

// A string literal in an interpolation that holds a '&', where the grammar's own rules can't tell how
// Angular decodes it, or a template literal that a reference opens, closes or escapes. A string in
// single or double quotes takes its start state from literal_strings.
static bool scan_reference_string(Scanner *scanner, TSLexer *lexer, const bool *valid_symbols) {
  bool template_literal = lexer->lookahead == '`';
  StringLiteral string =
      scan_string_literal(lexer, !template_literal && (scanner->literal_strings & 1));
  if (string.quote == '`') {
    lexer->result_symbol = REFERENCE_TEMPLATE_STRING;
    return string.reference && valid_symbols[REFERENCE_TEMPLATE_STRING];
  }
  lexer->result_symbol = REFERENCE_STRING;
  if (!string.quote || !string.ampersand || !valid_symbols[REFERENCE_STRING]) {
    return false;
  }
  scanner->literal_strings >>= 1;
  return true;
}

// chars.isWhitespace in Angular's packages/compiler/src/chars.ts, which its HTML lexer uses.
static bool is_html_whitespace(int32_t c) { return (c >= '\t' && c <= ' ') || c == 0xA0; }

// isNameEnd in packages/compiler/src/ml_parser/lexer.ts.
static bool is_unquoted_value_end(int32_t c) {
  return is_html_whitespace(c) || c == '>' || c == '<' || c == '/' || c == '\'' || c == '"' ||
         c == '=' || c == '\0';
}

// Angular's HTML lexer ends a quoted attribute value at the next quote of its kind
// (_consumeAttributeValue in packages/compiler/src/ml_parser/lexer.ts). The expression lexer then
// reads the decoded value (packages/compiler/src/expression_parser/lexer.ts). If that quote falls in
// a string, a template literal or a regular expression, the expression has no end there.

// Reads one character of the value, decoding a numeric character reference and a named one to a
// quote, a backslash or a slash as _consumeEntity does. It never reads the quote that ends the value.
static int32_t read_value_char(TSLexer *lexer) {
  int32_t c = lexer->lookahead;
  advance(lexer);
  if (c != '&') {
    return c;
  }
  char name[17];
  unsigned length = 0;
  while (length < sizeof(name) - 1 && (iswalnum(lexer->lookahead) || lexer->lookahead == '#')) {
    name[length++] = (char)lexer->lookahead;
    advance(lexer);
  }
  name[length] = '\0';
  if (lexer->lookahead != ';') {
    return '&';
  }
  advance(lexer);
  if (name[0] == '#') {
    bool hex = name[1] == 'x' || name[1] == 'X';
    int32_t code = 0;
    for (const char *digit = name + (hex ? 2 : 1); *digit && code <= 0x10FFFF; digit++) {
      int value = *digit <= '9' ? *digit - '0' : (*digit | 0x20) - 'a' + 10;
      code = code * (hex ? 16 : 10) + value;
    }
    return code;
  }
  static const struct {
    const char *name;
    int32_t c;
  } REFERENCES[] = {{"quot", '"'}, {"QUOT", '"'},  {"apos", '\''},
                    {"grave", '`'}, {"DiacriticalGrave", '`'}, {"bsol", '\\'}, {"sol", '/'}};
  for (unsigned i = 0; i < sizeof(REFERENCES) / sizeof(REFERENCES[0]); i++) {
    if (strcmp(name, REFERENCES[i].name) == 0) {
      return REFERENCES[i].c;
    }
  }
  return '&';
}

static bool is_operator_char(int32_t c) {
  static const char OPERATORS[] = "+-*/%^?=!<>&|";
  return c > 0 && c < 128 && memchr(OPERATORS, (int)c, sizeof(OPERATORS) - 1) != NULL;
}

static bool is_operand_end(int32_t c) {
  return iswalnum(c) || c == '_' || c == '$' || c == ')' || c == ']';
}

// isStartOfRegex: a regular expression starts first, after an operator, '(', '[', ',' or ':', and
// after a '!' that negates.
static bool regex_can_start(int32_t previous, int32_t before_previous) {
  if (previous == '!') {
    return !is_operand_end(before_previous);
  }
  return previous == 0 || is_operator_char(previous) || previous == '(' || previous == '[' ||
         previous == ',' || previous == ':';
}

enum ValueLexMode { IN_CODE, IN_STRING, IN_TEMPLATE, IN_REGEX, IN_REGEX_CLASS, IN_COMMENT };

#define MAX_TEMPLATE_DEPTH 8

// Whether the value from here ends at `quote` outside every string, template literal and regular
// expression. A "//" outside quotes starts a comment up to the end (_commentStart in
// packages/compiler/src/expression_parser/parser.ts).
static bool value_ends_in_code(TSLexer *lexer, int32_t quote) {
  enum ValueLexMode mode = IN_CODE;
  int32_t string_quote = 0;
  bool escaped = false;
  // Open "${" substitutions, and the '{' still open in each.
  unsigned braces[MAX_TEMPLATE_DEPTH];
  unsigned depth = 0;
  int32_t previous = 0;
  int32_t before_previous = 0;
  // _commentStart's own quote tracking.
  int32_t comment_quote = 0;
  bool comment_escaped = false;

  while (!lexer->eof(lexer) && lexer->lookahead != quote) {
    int32_t c = read_value_char(lexer);

    if (comment_escaped) {
      comment_escaped = false;
    } else if (c == '\\') {
      comment_escaped = true;
    } else if (!comment_quote && c == '/' && lexer->lookahead == '/') {
      mode = IN_COMMENT;
    } else if (comment_quote == c) {
      comment_quote = 0;
    } else if (!comment_quote && (c == '"' || c == '\'' || c == '`')) {
      comment_quote = c;
    }

    if (mode == IN_COMMENT) {
      continue;
    }
    if (escaped) {
      escaped = false;
      continue;
    }
    switch (mode) {
    case IN_STRING:
      if (c == '\\') {
        escaped = true;
      } else if (c == string_quote) {
        mode = IN_CODE;
        before_previous = previous;
        previous = c;
      }
      break;
    case IN_TEMPLATE:
      if (c == '\\') {
        escaped = true;
      } else if (c == '`') {
        mode = IN_CODE;
        before_previous = previous;
        previous = c;
      } else if (c == '$' && lexer->lookahead == '{') {
        if (depth == MAX_TEMPLATE_DEPTH) {
          return true;
        }
        advance(lexer);
        braces[depth++] = 0;
        mode = IN_CODE;
        previous = '(';
      }
      break;
    case IN_REGEX:
    case IN_REGEX_CLASS:
      if (c == '\\') {
        escaped = true;
      } else if (c == '[') {
        mode = IN_REGEX_CLASS;
      } else if (c == ']') {
        mode = IN_REGEX;
      } else if (c == '/' && mode == IN_REGEX) {
        mode = IN_CODE;
        before_previous = previous;
        previous = 'a';
      }
      break;
    default:
      if (c <= ' ' || c == 0xA0) {
        break;
      }
      if (c == '"' || c == '\'') {
        mode = IN_STRING;
        string_quote = c;
      } else if (c == '`') {
        mode = IN_TEMPLATE;
      } else if (c == '/' && regex_can_start(previous, before_previous)) {
        mode = IN_REGEX;
      } else if (c == '{' && depth > 0) {
        braces[depth - 1]++;
      } else if (c == '}' && depth > 0 && braces[depth - 1] == 0) {
        depth--;
        mode = IN_TEMPLATE;
      } else if (c == '}' && depth > 0) {
        braces[depth - 1]--;
      }
      if (mode == IN_CODE) {
        before_previous = previous;
        previous = c;
      }
    }
  }
  return lexer->lookahead == quote && ((mode == IN_CODE && depth == 0) || mode == IN_COMMENT);
}

// The opening quote of a binding value. A value with nothing in it is an empty quoted string.
static bool scan_quoted_binding_start(TSLexer *lexer, const bool *valid_symbols) {
  int32_t quote = lexer->lookahead;
  advance(lexer);
  lexer->mark_end(lexer);
  if (lexer->lookahead == quote && valid_symbols[EMPTY_QUOTED_STRING]) {
    advance(lexer);
    lexer->mark_end(lexer);
    lexer->result_symbol = EMPTY_QUOTED_STRING;
    return true;
  }
  lexer->result_symbol = quote == '"' ? DOUBLE_QUOTED_BINDING_START : SINGLE_QUOTED_BINDING_START;
  return value_ends_in_code(lexer, quote);
}

static bool scan(Scanner *scanner, TSLexer *lexer, const bool *valid_symbols) {
  PendingText pending = scanner->text;
  if (pending.kind != AFTER_EXPRESSION) {
    scanner->text = (PendingText){0};
  }

  if (valid_symbols[RAW_TEXT] && !valid_symbols[START_TAG_NAME] &&
      !valid_symbols[END_TAG_NAME]) {
    return scan_raw_text(scanner, lexer);
  }

  if (valid_symbols[UNQUOTED_VALUE_END] && !valid_symbols[RAW_TEXT] &&
      is_unquoted_value_end(lexer->lookahead)) {
    lexer->result_symbol = UNQUOTED_VALUE_END;
    return true;
  }

  while (iswspace(lexer->lookahead)) {
    skip(lexer);
  }

  bool pending_text =
      (pending.kind == IN_INTERPOLATION_TOKEN || pending.kind == AFTER_UNCLOSED_START) &&
      valid_symbols[INTERPOLATION_TEXT];
  if (pending_text && !may_end_text(&pending.lexer, lexer)) {
    return scan_pending_text(scanner, lexer, pending, valid_symbols, false);
  }

  if ((valid_symbols[REFERENCE_STRING] || valid_symbols[REFERENCE_TEMPLATE_STRING]) &&
      !valid_symbols[INTERPOLATION_END] && in_interpolation(scanner) &&
      (is_quote(lexer->lookahead) || lexer->lookahead == '&')) {
    return scan_reference_string(scanner, lexer, valid_symbols);
  }

  if (valid_symbols[INTERPOLATION_START] && valid_symbols[UNCLOSED_INTERPOLATION_START] &&
      !valid_symbols[RAW_TEXT] && starts_plain_text(lexer->lookahead)) {
    return scan_text_before_unclosed_start(scanner, lexer, valid_symbols);
  }

  if (valid_symbols[UNQUOTED_VALUE_START] && !valid_symbols[RAW_TEXT] &&
      !is_unquoted_value_end(lexer->lookahead)) {
    lexer->result_symbol = UNQUOTED_VALUE_START;
    return true;
  }

  if (((lexer->lookahead == '"' && valid_symbols[DOUBLE_QUOTED_BINDING_START]) ||
       (lexer->lookahead == '\'' && valid_symbols[SINGLE_QUOTED_BINDING_START])) &&
      !valid_symbols[RAW_TEXT]) {
    return scan_quoted_binding_start(lexer, valid_symbols);
  }

  switch (lexer->lookahead) {
  case '<':
    lexer->mark_end(lexer);
    advance(lexer);

    if (pending_text && !is_tag_start(lexer->lookahead)) {
      // The '<' is text, and the template lexer reads it without changing its state.
      lexer->mark_end(lexer);
      return scan_pending_text(scanner, lexer, pending, valid_symbols, true);
    }

    if (lexer->lookahead == '!') {
      advance(lexer);
      return scan_comment(lexer);
    }

    if (valid_symbols[IMPLICIT_END_TAG]) {
      return scan_implicit_end_tag(scanner, lexer);
    }
    break;

  case '\0':
    if (valid_symbols[IMPLICIT_END_TAG]) {
      return scan_implicit_end_tag(scanner, lexer);
    }
    break;

  case '/':
    if (valid_symbols[INTERPOLATION_COMMENT] && !valid_symbols[INTERPOLATION_START]) {
      return scan_interpolation_comment(lexer);
    }
    if (valid_symbols[SELF_CLOSING_TAG_DELIMITER]) {
      return scan_self_closing_tag_delimiter(scanner, lexer);
    }
    break;

  case '{':
    if (valid_symbols[INTERPOLATION_START]) {
      return scan_text_interpolation_start(scanner, lexer, valid_symbols);
    }
    break;

  case '}':
    if (valid_symbols[INTERPOLATION_END]) {
      return scan_interpolation_end(scanner, lexer, pending);
    }
    break;

  case '&':
    if (valid_symbols[INTERPOLATION_END]) {
      return scan_interpolation_end(scanner, lexer, pending);
    }
    if (valid_symbols[INTERPOLATION_START]) {
      return scan_text_interpolation_start(scanner, lexer, valid_symbols);
    }
    break;

  case '@':
    if (valid_symbols[CONTROL_FLOW_START]) {
      advance(lexer);
      lexer->mark_end(lexer);
      lexer->result_symbol = CONTROL_FLOW_START;
      if (pending_text && !block_follows(lexer)) {
        lexer->mark_end(lexer);
        return scan_pending_text(scanner, lexer, pending, valid_symbols, true);
      }
      return true;
    }
    break;


  case '"':
  case '\'':
    if (valid_symbols[EMPTY_QUOTED_STRING]) {
      int32_t quote = lexer->lookahead;
      lexer->mark_end(lexer);
      advance(lexer);
      if (lexer->lookahead == quote) {
        advance(lexer);
        lexer->mark_end(lexer);
        lexer->result_symbol = EMPTY_QUOTED_STRING;
        return true;
      }
    }
    break;

  default:
    if ((valid_symbols[START_TAG_NAME] || valid_symbols[END_TAG_NAME]) &&
        !valid_symbols[RAW_TEXT]) {
      return valid_symbols[START_TAG_NAME] ? scan_start_tag_name(scanner, lexer)
                                           : scan_end_tag_name(scanner, lexer);
    }
  }

  return false;
}

void *tree_sitter_angular_external_scanner_create() {
  Scanner *scanner = (Scanner *)ts_calloc(1, sizeof(Scanner));
  return scanner;
}

bool tree_sitter_angular_external_scanner_scan(void *payload, TSLexer *lexer, const bool *valid_symbols) {
  Scanner *scanner = (Scanner *)payload;
  return scan(scanner, lexer, valid_symbols);
}

unsigned tree_sitter_angular_external_scanner_serialize(void *payload, char *buffer) {
  Scanner *scanner = (Scanner *)payload;
  return serialize(scanner, buffer);
}

void tree_sitter_angular_external_scanner_deserialize(void *payload, const char *buffer, unsigned length) {
  Scanner *scanner = (Scanner *)payload;
  deserialize(scanner, buffer, length);
}

void tree_sitter_angular_external_scanner_destroy(void *payload) {
  Scanner *scanner = (Scanner *)payload;
  for (unsigned i = 0; i < scanner->tags.size; i++) {
    tag_free(&scanner->tags.contents[i]);
  }
  array_delete(&scanner->tags);
  ts_free(scanner);
}
