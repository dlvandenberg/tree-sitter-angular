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
  EMPTY_ATTRIBUTE_VALUE,
  DOUBLE_QUOTED_VALUE_TEXT,
  SINGLE_QUOTED_VALUE_TEXT,
  UNQUOTED_VALUE_TEXT,
  BRACE_BEFORE_ENTITY,
  UNQUOTED_VALUE_END,
  REFERENCE_STRING,
  REFERENCE_TEMPLATE_STRING,
  ESCAPABLE_RAW_TEXT,
  TEXT_RUN,
  AFTER_NUL,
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

// Angular's tag name runs to whitespace, `>`, `<`, `/`, a quote, `=` or the end (isNameEnd in
// ml_parser/lexer.ts). The scanner stores it in UTF-8 with ASCII letters upper-cased.
static String scan_tag_name(TSLexer *lexer) {
  String tag_name = array_new();

  for (;;) {
    int32_t c = lexer->lookahead;
    if ((c >= '\t' && c <= ' ') || c == 0xA0 || c == '>' || c == '<' || c == '/' || c == '\'' ||
        c == '"' || c == '=' || c == 0) {
      break;
    }
    if (c < 0x80) {
      array_push(&tag_name, (char)(c >= 'a' && c <= 'z' ? c - 'a' + 'A' : c));
    } else {
      int extra = c < 0x800 ? 1 : c < 0x10000 ? 2 : 3;
      array_push(&tag_name, (char)(((0xFF << (7 - extra)) & 0xFF) | (c >> (6 * extra))));
      for (int shift = 6 * (extra - 1); shift >= 0; shift -= 6) {
        array_push(&tag_name, (char)(0x80 | ((c >> shift) & 0x3F)));
      }
    }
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
  while (!lexer->eof(lexer)) {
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

// Angular's chars.isWhitespace: tab through space, and no-break space.
static inline bool is_end_tag_space(int32_t c) { return (c >= '\t' && c <= ' ') || c == 0xA0; }

// After `<`, Angular ends raw text only at `/`, optional whitespace, the element's own name in any
// ASCII case, optional whitespace and `>` (_consumeRawTextWithTagClose in ml_parser/lexer.ts).
static bool raw_text_end_follows(TSLexer *lexer, const char *name) {
  if (lexer->lookahead != '/') {
    return false;
  }
  advance(lexer);
  while (is_end_tag_space(lexer->lookahead)) {
    advance(lexer);
  }
  for (const char *n = name; *n; n++) {
    int32_t c = lexer->lookahead;
    if ((c >= 'a' && c <= 'z' ? c - 'a' + 'A' : c) != *n) {
      return false;
    }
    advance(lexer);
  }
  while (is_end_tag_space(lexer->lookahead)) {
    advance(lexer);
  }
  return lexer->lookahead == '>';
}

static bool scan_raw_text(Scanner *scanner, TSLexer *lexer) {
  if (scanner->tags.size == 0) {
    return false;
  }

  const char *name = array_back(&scanner->tags)->type == SCRIPT ? "SCRIPT" : "STYLE";

  while (!lexer->eof(lexer)) {
    if (lexer->lookahead == '<') {
      lexer->mark_end(lexer);
      advance(lexer);
      if (raw_text_end_follows(lexer, name)) {
        lexer->result_symbol = RAW_TEXT;
        return true;
      }
    } else {
      advance(lexer);
    }
  }

  lexer->mark_end(lexer);
  lexer->result_symbol = RAW_TEXT;
  return true;
}

// Angular reads textarea and title content as escapable raw text: only the element's end tag
// ends it, character references are decoded, and the template parser then finds interpolations
// in it (TagContentType.ESCAPABLE_RAW_TEXT and _consumeRawText in ml_parser/lexer.ts). This
// token stops before an end tag, a `{{` or a `&`. The lexer ends its token at every `&`, and a `&`
// that starts no reference that ends in `;` is a token of its own (_consumeEntity). The parser joins
// no two of these tokens (_consumeText in ml_parser/parser.ts), so such a `&` is a text node.
static bool reference_follows(TSLexer *lexer) {
  bool numeric = lexer->lookahead == '#';
  if (numeric) {
    advance(lexer);
    if (lexer->lookahead == 'x' || lexer->lookahead == 'X') {
      advance(lexer);
    }
  } else if (!((lexer->lookahead | 0x20) >= 'a' && (lexer->lookahead | 0x20) <= 'z')) {
    return false;
  }
  unsigned length = 0;
  for (;; length++) {
    int32_t c = lexer->lookahead;
    bool hex = (c >= '0' && c <= '9') || ((c | 0x20) >= 'a' && (c | 0x20) <= 'f');
    bool letter = (c | 0x20) >= 'a' && (c | 0x20) <= 'z';
    if (!(numeric ? hex : hex || letter)) {
      break;
    }
    advance(lexer);
  }
  return length > 0 && lexer->lookahead == ';';
}

static bool in_escapable_raw_text(Scanner *scanner, const bool *valid_symbols) {
  if (!valid_symbols[ESCAPABLE_RAW_TEXT] || valid_symbols[RAW_TEXT] || scanner->tags.size == 0) {
    return false;
  }
  TagType type = array_back(&scanner->tags)->type;
  return type == TEXTAREA || type == TITLE;
}

// Reads text up to the element's end tag, a `{{` or a `&`, or a `&` that starts no reference.
// `has_text` says that the caller already consumed a character of it.
static bool scan_escapable_raw_text(Scanner *scanner, TSLexer *lexer, bool has_text) {
  const char *name = array_back(&scanner->tags)->type == TEXTAREA ? "TEXTAREA" : "TITLE";
  lexer->result_symbol = ESCAPABLE_RAW_TEXT;
  if (!has_text && lexer->lookahead == '&') {
    advance(lexer);
    lexer->mark_end(lexer);
    return !reference_follows(lexer);
  }
  while (!lexer->eof(lexer) && lexer->lookahead != '&') {
    int32_t c = lexer->lookahead;
    advance(lexer);
    if ((c == '<' && raw_text_end_follows(lexer, name)) || (c == '{' && lexer->lookahead == '{')) {
      break;
    }
    if (!iswspace(c)) {
      has_text = true;
      lexer->mark_end(lexer);
    }
  }
  return has_text;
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
        // Angular closes every open element at the end of the input.
        (parent->type != INTERPOLATION && lexer->eof(lexer))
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

static const char *const SUPPORTED_BLOCKS[] = {
    "if",    "else",        "for",     "switch",   "case",  "default", "empty",
    "defer", "placeholder", "loading", "boundary", "error", "content", "let",
};

static bool block_name_follows(TSLexer *lexer) {
  char name[12];
  unsigned length = 0;
  while (length < sizeof(name) && lexer->lookahead >= 'a' &&
         lexer->lookahead <= 'z') {
    name[length++] = (char)lexer->lookahead;
    advance(lexer);
  }

  for (unsigned i = 0; i < sizeof(SUPPORTED_BLOCKS) / sizeof(SUPPORTED_BLOCKS[0]); i++) {
    size_t block_length = strlen(SUPPORTED_BLOCKS[i]);
    if (block_length <= length &&
        strncmp(name, SUPPORTED_BLOCKS[i], block_length) == 0) {
      return true;
    }
  }
  return false;
}

// chars.isWhitespace in Angular's packages/compiler/src/chars.ts, which its HTML lexer uses.
static bool is_html_whitespace(int32_t c) { return (c >= '\t' && c <= ' ') || c == 0xA0; }

// isNameEnd in packages/compiler/src/ml_parser/lexer.ts.
static bool is_unquoted_value_end(int32_t c) {
  return is_html_whitespace(c) || c == '>' || c == '<' || c == '/' || c == '\'' || c == '"' ||
         c == '=' || c == '\0';
}

// Reads the next character of an attribute value as read_character does, and says whether it is a
// character reference that the lexer makes an entity of: one outside an interpolation token.
static int32_t read_value_character(TemplateLexer *raw, Context context, TSLexer *lexer,
                                    bool *entity) {
  *entity = false;
  if (raw->interpolation || raw->step != RAW_CHECK || lexer->lookahead != '&') {
    return read_character(raw, context, lexer);
  }
  advance(lexer);
  Reference reference = read_reference(lexer, false);
  *entity = reference.entity;
  return reference.character;
}

// A part of an attribute value. Angular's lexer reads the value up to its end with interpolations
// and entities in it (_consumeAttributeValue and _consumeWithInterpolation in
// packages/compiler/src/ml_parser/lexer.ts), and the binding parser splits the decoded value. Text
// ends before a "{{" that the parser closes within the value, and before an entity, which the
// grammar's entity reads. After a "{{" without an end, the rest of the value is text. After an
// interpolation whose interpolation token goes on, such as "{{ a //}}", the lexer reads on in that
// token, where a backslash hides the next character from the end of the value.
//
// A '{' that an entity follows is text up to the entity, unless the entity is a '{' and the two
// start an interpolation that the parser closes. Only the text after the entity tells, so the
// scanner reads on, ends the text before the '{' or returns an empty BRACE_BEFORE_ENTITY there,
// and keeps what it found for the next token. The grammar joins the text on both sides of that
// end, as Angular's lexer joins neighboring text tokens (mergeTextTokens).
static bool scan_attribute_value(Scanner *scanner, TSLexer *lexer, Context context,
                                 enum TokenType text_symbol, PendingText pending) {
  lexer->result_symbol = text_symbol;
  lexer->mark_end(lexer);
  TemplateLexer raw = pending.kind == IN_INTERPOLATION_TOKEN ? pending.lexer : (TemplateLexer){0};
  bool text = false;
  for (;;) {
    TemplateLexer before = raw;
    bool entity;
    int32_t c = read_value_character(&raw, context, lexer, &entity);
    if (c == END_OF_TEXT) {
      return text;
    }
    if (c == '{' && may_be_brace(lexer)) {
      if (pending.kind == BRACE_TEXT) {
        lexer->mark_end(lexer);
        return true;
      }
      bool second_entity;
      c = read_value_character(&raw, context, lexer, &second_entity);
      if (!entity && second_entity && pending.kind != BRACE_INTERPOLATION) {
        uint32_t literal_strings;
        bool closes = c == '{' && interpolation_closes(&raw, context, lexer, &literal_strings);
        scanner->text = (PendingText){closes ? BRACE_INTERPOLATION : BRACE_TEXT};
        if (!text) {
          lexer->result_symbol = BRACE_BEFORE_ENTITY;
        }
        return true;
      }
      if (c == '{') {
        if (!text) {
          lexer->mark_end(lexer);
        }
        uint32_t literal_strings;
        if (interpolation_closes(&raw, context, lexer, &literal_strings)) {
          if (text && before.interpolation) {
            scanner->text = (PendingText){IN_INTERPOLATION_TOKEN, before};
          } else if (!text) {
            array_push(&scanner->tags, ((Tag){INTERPOLATION, {0}}));
            if (raw.interpolation) {
              scanner->text = (PendingText){AFTER_EXPRESSION, raw};
            }
            scanner->literal_strings = literal_strings;
            lexer->result_symbol = INTERPOLATION_START;
          }
          return true;
        }
        if (entity) {
          return text;
        }
        // Only a "{{" written as itself starts an interpolation token, which takes the rest.
        lexer->mark_end(lexer);
        return true;
      }
    }
    if (entity) {
      return text;
    }
    lexer->mark_end(lexer);
    text = true;
    if (c == END_OF_TEXT) {
      return true;
    }
  }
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

// Angular reads `<` as text unless an ASCII letter, `/`, `!` or `?` follows (_isTagStart in
// ml_parser/lexer.ts).
static bool less_than_starts_tag(int32_t c) {
  return ((c | 0x20) >= 'a' && (c | 0x20) <= 'z') || c == '/' || c == '!' || c == '?';
}

// After a `<` that starts no tag, marks the end after it. The text rule reads such a `<` only with
// a text character after the whitespace that follows it, so returns whether none follows.
static bool lone_less_than(TSLexer *lexer) {
  lexer->mark_end(lexer);
  while (iswspace(lexer->lookahead) || lexer->lookahead == 0xA0) {
    advance(lexer);
  }
  int32_t c = lexer->lookahead;
  return c == '\0' || c == '<' || c == '{' || c == '}' || c == '@' || c == '&';
}

// Angular reads a run of text up to a tag start, `{`, `}`, a block start, `@let`, a character
// reference or the end as one text node (_isTextEnd and _consumeWithInterpolation in
// ml_parser/lexer.ts). The text rule stops before every `@` and `&`, and before a lone `<`. So a run
// that holds a lone `<`, `@` or `&` is this token, the whole run. A run without one is left to the
// text rule. With `lone`, the caller has read a lone character at the start of the run.
static bool scan_text_run(TSLexer *lexer, bool lone) {
  for (;;) {
    int32_t c = lexer->lookahead;
    if (c == '\0' || c == '{' || c == '}') {
      break;
    }
    advance(lexer);
    if (c == '<') {
      if (less_than_starts_tag(lexer->lookahead)) {
        break;
      }
      lone = lone_less_than(lexer) || lone;
    } else if (c == '@' || c == '&') {
      if (c == '@' ? block_follows(lexer) : reference_follows(lexer)) {
        break;
      }
      lone = true;
      lexer->mark_end(lexer);
    } else if (!iswspace(c) && c != 0xA0) {
      lexer->mark_end(lexer);
    }
  }
  if (!lone) {
    return false;
  }
  lexer->result_symbol = TEXT_RUN;
  return true;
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

  if (valid_symbols[DOUBLE_QUOTED_VALUE_TEXT] && !valid_symbols[RAW_TEXT]) {
    return scan_attribute_value(scanner, lexer, IN_DOUBLE_QUOTED_VALUE, DOUBLE_QUOTED_VALUE_TEXT,
                                pending);
  }

  if (valid_symbols[SINGLE_QUOTED_VALUE_TEXT] && !valid_symbols[RAW_TEXT]) {
    return scan_attribute_value(scanner, lexer, IN_SINGLE_QUOTED_VALUE, SINGLE_QUOTED_VALUE_TEXT,
                                pending);
  }

  // U+00A0 is whitespace in the extras too, so a token after it, such as the `@` of a block, still
  // comes from this scanner.
  while (iswspace(lexer->lookahead) || lexer->lookahead == 0xA0) {
    skip(lexer);
  }

  // An `=` followed by a character that ends a name has an empty value (_consumeAttributeValue and
  // isNameEnd in packages/compiler/src/ml_parser/lexer.ts).
  if (valid_symbols[EMPTY_ATTRIBUTE_VALUE] && !valid_symbols[RAW_TEXT] &&
      (lexer->eof(lexer) || lexer->lookahead == '>' || lexer->lookahead == '/' ||
       lexer->lookahead == '<' || lexer->lookahead == '=')) {
    lexer->result_symbol = EMPTY_ATTRIBUTE_VALUE;
    return true;
  }

  if (valid_symbols[UNQUOTED_VALUE_TEXT] && !valid_symbols[RAW_TEXT]) {
    // Before the first part, Angular skips whitespace after the `=`, U+00A0 included
    // (_consumeAttribute in packages/compiler/src/ml_parser/lexer.ts).
    while (!valid_symbols[UNQUOTED_VALUE_END] && is_html_whitespace(lexer->lookahead)) {
      skip(lexer);
    }
    return scan_attribute_value(scanner, lexer, IN_UNQUOTED_VALUE, UNQUOTED_VALUE_TEXT, pending);
  }

  if (valid_symbols[INTERPOLATION_END] && lexer->lookahead == '&') {
    return scan_interpolation_end(scanner, lexer, pending);
  }

  if ((valid_symbols[REFERENCE_STRING] || valid_symbols[REFERENCE_TEMPLATE_STRING]) &&
      !valid_symbols[INTERPOLATION_END] && in_interpolation(scanner) &&
      (is_quote(lexer->lookahead) || lexer->lookahead == '&')) {
    return scan_reference_string(scanner, lexer, valid_symbols);
  }

  // A `{` may start an interpolation, so the switch reads it first.
  if (in_escapable_raw_text(scanner, valid_symbols) && lexer->lookahead != '{') {
    return scan_escapable_raw_text(scanner, lexer, false);
  }

  // Text that starts with `<`, `@` or `&` comes through the switch.
  if (valid_symbols[TEXT_RUN] && !valid_symbols[RAW_TEXT] && lexer->lookahead != '<' &&
      lexer->lookahead != '@' && lexer->lookahead != '&' && lexer->lookahead != '\0' &&
      lexer->lookahead != '{' && lexer->lookahead != '}') {
    return scan_text_run(lexer, false);
  }

  switch (lexer->lookahead) {
  case '<':
    lexer->mark_end(lexer);
    advance(lexer);

    if (lexer->lookahead == '!') {
      advance(lexer);
      return scan_comment(lexer);
    }

    if (valid_symbols[TEXT_RUN] && !valid_symbols[RAW_TEXT] &&
        !((lexer->lookahead | 0x20) >= 'a' && (lexer->lookahead | 0x20) <= 'z') &&
        lexer->lookahead != '/' && lexer->lookahead != '?') {
      return scan_text_run(lexer, lone_less_than(lexer));
    }

    if (valid_symbols[IMPLICIT_END_TAG]) {
      return scan_implicit_end_tag(scanner, lexer);
    }
    break;

  case '\0':
    // Angular's lexer reads a NUL character as the end of the input and ignores what follows.
    if (valid_symbols[AFTER_NUL] && !valid_symbols[RAW_TEXT] && !lexer->eof(lexer)) {
      while (!lexer->eof(lexer)) {
        advance(lexer);
      }
      lexer->mark_end(lexer);
      lexer->result_symbol = AFTER_NUL;
      return true;
    }
    if (valid_symbols[IMPLICIT_END_TAG]) {
      return scan_implicit_end_tag(scanner, lexer);
    }
    break;

  case '/':
    if (valid_symbols[SELF_CLOSING_TAG_DELIMITER]) {
      return scan_self_closing_tag_delimiter(scanner, lexer);
    }
    break;

  case '{':
    if (valid_symbols[INTERPOLATION_START]) {
      lexer->mark_end(lexer);
      advance(lexer);

      if (lexer->lookahead == '{') {
        advance(lexer);
        lexer->mark_end(lexer);
        Tag tag = (Tag){INTERPOLATION, {0}};
        array_push(&scanner->tags, tag);
        lexer->result_symbol = INTERPOLATION_START;
        return true;
      }
    }
    break;

  case '}':
    if (valid_symbols[INTERPOLATION_END]) {
      return scan_interpolation_end(scanner, lexer, pending);
    }
    break;

  case '&':
    if (valid_symbols[TEXT_RUN] && !valid_symbols[RAW_TEXT]) {
      advance(lexer);
      if (reference_follows(lexer)) {
        return false;
      }
      lexer->mark_end(lexer);
      return scan_text_run(lexer, true);
    }
    break;

  case '@':
    if (valid_symbols[CONTROL_FLOW_START]) {
      advance(lexer);
      lexer->mark_end(lexer);
      lexer->result_symbol = CONTROL_FLOW_START;
      if (block_name_follows(lexer)) {
        return true;
      }
      if (valid_symbols[TEXT_RUN] && !valid_symbols[RAW_TEXT]) {
        lexer->mark_end(lexer);
        return scan_text_run(lexer, true);
      }
      return false;
    }
    break;

  case '"':
    if (valid_symbols[EMPTY_QUOTED_STRING]) {
      lexer->mark_end(lexer);
      advance(lexer);
      if (lexer->lookahead == '"') {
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

  // The switch consumed a `{` that starts no interpolation, which is text here.
  if (in_escapable_raw_text(scanner, valid_symbols) && valid_symbols[INTERPOLATION_START]) {
    lexer->mark_end(lexer);
    return scan_escapable_raw_text(scanner, lexer, true);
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
