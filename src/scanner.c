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
  UNQUOTED_VALUE_START,
  UNQUOTED_VALUE_END,
  DOUBLE_QUOTED_BINDING_START,
  SINGLE_QUOTED_BINDING_START,
};

typedef struct {
  Array(Tag) tags;
} Scanner;

#define MAX(a, b) ((a) > (b) ? (a) : (b))

static inline void advance(TSLexer *lexer) { lexer->advance(lexer, false); }

static inline void skip(TSLexer *lexer) { lexer->advance(lexer, true); }

static unsigned serialize(Scanner *scanner, char *buffer) {
  uint16_t tag_count =
      scanner->tags.size > UINT16_MAX ? UINT16_MAX : scanner->tags.size;
  uint16_t serialized_tag_count = 0;

  unsigned size = sizeof(tag_count);
  memcpy(&buffer[size], &tag_count, sizeof(tag_count));
  size += sizeof(tag_count);

  for (; serialized_tag_count < tag_count; serialized_tag_count++) {
    Tag tag = scanner->tags.contents[serialized_tag_count];

    if (tag.type == CUSTOM) {
      unsigned name_length = tag.custom_tag_name.size;
      if (name_length > UINT8_MAX) {
        name_length = UINT8_MAX;
      }

      if (size + 2 + name_length >= TREE_SITTER_SERIALIZATION_BUFFER_SIZE) {
        break;
      }

      // TODO try to cast to char
      buffer[size++] =
          (unsigned char)tag.type; // <-- This is because otherwise it is read
                                   // as a negative value
      buffer[size++] = (unsigned char)name_length;
      strncpy(&buffer[size], tag.custom_tag_name.contents, name_length);
      size += name_length;
    } else {
      if (size + 1 >= TREE_SITTER_SERIALIZATION_BUFFER_SIZE) {
        break;
      }
      buffer[size++] = (char)tag.type;
    }
  }

  memcpy(&buffer[0], &serialized_tag_count, sizeof(serialized_tag_count));
  return size;
}

static void deserialize(Scanner *scanner, const char *buffer, unsigned length) {
  for (unsigned i = 0; i < scanner->tags.size; i++) {
    tag_free(&scanner->tags.contents[i]);
  }

  array_clear(&scanner->tags);

  if (length > 0) {
    unsigned size = 0;
    uint16_t tag_count = 0;
    uint16_t serialized_tag_count = 0;

    memcpy(&serialized_tag_count, &buffer[size], sizeof(serialized_tag_count));
    size += sizeof(serialized_tag_count);

    memcpy(&tag_count, &buffer[size], sizeof(tag_count));
    size += sizeof(tag_count);

    array_reserve(&scanner->tags, tag_count);

    if (tag_count > 0) {
      unsigned iter = 0;

      for (iter = 0; iter < serialized_tag_count; iter++) {
        Tag tag = tag_new();

        // Try to cast to char
        tag.type =
            (unsigned char)buffer[size++]; // <-- This is because otherwise it
                                           // is read as a negative value
        if (tag.type == CUSTOM) {
          uint16_t name_length = (uint8_t)buffer[size++];
          array_reserve(&tag.custom_tag_name, name_length);
          tag.custom_tag_name.size = name_length;
          memcpy(tag.custom_tag_name.contents, &buffer[size], name_length);
          size += name_length;
        }
        array_push(&scanner->tags, tag);
      }
      // add zero tags if we didn't read enough, this is because the
      // buffer had no more room but we held more tags.
      for (; iter < tag_count; iter++) {
        array_push(&scanner->tags, tag_new());
      }
    }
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
      lexer->mark_end(lexer);
      advance(lexer);

    if (lexer->lookahead == '}' &&
        scanner->tags.size > 0 &&
        array_back(&scanner->tags)->type == INTERPOLATION) {
        advance(lexer);
        lexer->mark_end(lexer);
        // VEC_POP(scanner->tags);
        pop_tag(scanner);
        lexer->result_symbol = INTERPOLATION_END;
        return true;
      }
    }

    break;

  case '@':
    if (valid_symbols[CONTROL_FLOW_START]) {
      advance(lexer);
      lexer->mark_end(lexer);
      lexer->result_symbol = CONTROL_FLOW_START;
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
