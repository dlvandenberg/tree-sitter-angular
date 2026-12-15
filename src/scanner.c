#include "interpolation.h"
#include "tag.h"
#include "tree_sitter/parser.h"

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
  EXPR_END,
  CONTROL_FLOW_START,
  EMPTY_QUOTED_STRING,
  EXPRESSION_COMMENT,
  INTERPOLATION_TEXT,
  UNCLOSED_INTERPOLATION_START,
  TEMPLATE_CHARS,
  UNQUOTED_VALUE_START,
  UNQUOTED_VALUE_END,
  DOUBLE_QUOTED_BINDING_START,
  SINGLE_QUOTED_BINDING_START,
  EMPTY_ATTRIBUTE_VALUE,
  DOUBLE_QUOTED_VALUE_TEXT,
  SINGLE_QUOTED_VALUE_TEXT,
  UNQUOTED_VALUE_TEXT,
  BRACE_BEFORE_ENTITY,
  ESCAPABLE_RAW_TEXT,
  TEXT_RUN,
  AFTER_NUL,
  ESCAPE,
  DECODED_REGULAR_EXPRESSION_PATTERN,
  UNBOUND_ATTRIBUTE_NAME,
  PENDING_END,
  ICU_CASE_START,
  BLOCK_START,
  CDATA,
  DECLARATION_TEXT,
  PROCESSING_INSTRUCTION,
  RAW_EXPRESSION_SPACE,
  RAW_EMPTY_EXPRESSION,
  DOUBLE_QUOTED_STRUCTURAL_START,
  SINGLE_QUOTED_STRUCTURAL_START,
  STRING_START,
  STRING_CHARS,
  STRING_END,
  STRING_DOUBLE_QUOTE,
  STRING_SINGLE_QUOTE,
  EXPR_EQ2,
  EXPR_EQ3,
  EXPR_NEQ,
  EXPR_NEQ2,
  EXPR_LT,
  EXPR_LE,
  EXPR_GT,
  EXPR_GE,
  EXPR_STAR,
  EXPR_PERCENT,
  EXPR_EXP_OP,
  EXPR_ADD_ASSIGN,
  EXPR_SUB_ASSIGN,
  EXPR_MUL_ASSIGN,
  EXPR_DIV_ASSIGN,
  EXPR_MOD_ASSIGN,
  EXPR_EXP_ASSIGN,
  EXPR_AND_ASSIGN,
  EXPR_OR_ASSIGN,
  EXPR_QQ_ASSIGN,
  EXPR_INC,
  EXPR_DEC,
  EXPR_PLUS,
  EXPR_MINUS,
  EXPR_SLASH,
  EXPR_REGEX_START,
  EXPR_BANG,
  EXPR_QMARK,
  EXPR_QDOT,
  EXPR_QQ,
  EXPR_OR,
  EXPR_AND,
  EXPR_PIPE,
  EXPR_ASSIGN,
  EXPR_ARROW,
  EXPR_DOT,
  EXPR_SPREAD,
  EXPR_LPAREN,
  EXPR_LBRACK,
  EXPR_LBRACE,
  EXPR_BACKTICK,
  EXPR_TEMPLATE_SUB,
  EXPR_REGEX_CLOSE,
  EXPR_REGEX_FLAGS,
  EXPR_IN,
  EXPR_INSTANCEOF,
  EXPR_TYPEOF,
  EXPR_VOID,
  EXPR_AS,
  EXPR_LET,
  EXPR_THEN,
  EXPR_ELSE,
  EXPR_CONTEXT,
  EXPR_WHEN,
  EXPR_TRACK,
  EXPR_IDENTIFIER,
  EXPR_NUMBER,
  EXPR_HYPHENATED_KEY,
  BINDING_IDENTIFIER,
  STYLE_UNIT,
  CLASS_NAME,
  BINDING_STYLE,
  BINDING_CLASS,
  CANONICAL_IDENTIFIER,
  CANONICAL_STYLE_UNIT,
  CANONICAL_CLASS_NAME,
  CANONICAL_DOT,
  CANONICAL_COLON,
  INVALID_EXPRESSION_CHARACTER,
  AFTER_SPACED_EXPR_END,
  ARROW_FUNCTION_BLOCK,
  UNEXPECTED_END_TAG_NAME,
  BLOCK_CLOSED_END_TAG,
};

#define EXPR_TOKEN_FIRST EXPR_EQ2
#define EXPR_TOKEN_LAST EXPR_HYPHENATED_KEY

enum AttrMode {
  ATTR_NONE = 0,
  ATTR_UNQUOTED = 1,
  ATTR_DOUBLE_QUOTED = 2,
  ATTR_SINGLE_QUOTED = 3,
  EXPR_RAW_LET = 4,
  EXPR_RAW_BLOCK = 5,
  EXPR_RAW_NO_COMMENT = 6,
  // A quoted value has just ended: the last token was its closing quote with whitespace that
  // references write before it, or the whole value as an error (scan_invalid_quoted_value).
  ATTR_VALUE_ENDED = 7,
};

typedef struct {
  Array(Tag) tags;
  PendingText text;
  // Bit i says whether the i-th piece in the open interpolation, a string literal or template
  // characters that hold a '&', starts where Angular decodes no references (interpolation_closes).
  uint32_t literal_strings;
  // The piece whose first token the scanner has read: the quote of a string literal that holds a
  // '&' (scan_reference_string_start), '`' for the characters of a template literal up to a backtick
  // or "${" (scan_template_piece), or 0. Its next token starts in the parser's state piece_literal.
  int32_t piece;
  bool piece_literal;
  // Whether the last token closed an element before a `<`. A start tag closes at most one element
  // (_pushContainer in ml_parser/parser.ts), so the tag that follows closes no other. Before an end
  // tag, it says that the end tag closed an element that its parent does not close.
  bool closed_before_tag;
  // Whether the next start tag's element has no namespace: a `constructor` that closed its parent,
  // which Angular named against that parent.
  bool no_namespace_start;
  // Enclosing decoded attribute expression mode (0=none, 1=unquoted, 2=double-quoted, 3=single-quoted).
  // Packed into existing header bits 5..7 when !interpolation (mutually exclusive with closed_before_tag
  // and no_namespace_start, which are only set in HTML text between tags).
  uint8_t attr_mode;
  // Whether the immediately preceding expression token was a keyword operator (`in`, `instanceof`,
  // `typeof`, `void`), after which Angular reads `/` as division rather than a regex literal.
  // Packed into bit 2 of the header varint when `piece == 0`.
  bool after_word_op;
  // Whether `piece` ('"' or '\'') is a reference-containing interpolation string (bit 15 of bytes[0..1]).
  bool piece_is_ref;
  // Whether the last token was an error token where a value starts, after which the operand of the
  // value follows: a unary operator that is an error for the `**` after its operand, a `.` that
  // starts no number, or a keyword that is no value before a name, a number or a string in an
  // interpolation. The parser skips that token and asks for every token, and an empty name takes
  // it back to the state where the token stood, so the expression goes on there.
  bool operand_follows;
  // Whether the last token was a keyword that is no value where a value starts, as in `in.a` while
  // `input.a` is typed. As after operand_follows, the parser goes back to the state where the
  // keyword stood, and there an empty name takes the keyword's place, so that what follows reads as
  // it does after a name.
  bool name_follows;
  // Whether the last token was a `{` that the scanner gave as BLOCK_START to a parser that had just
  // met an error. The block's barrier goes on the stack at the next token if the parser took it.
  bool block_start_pending;
  // Whether the scanner gave the last token to a parser that recovers from an error.
  bool recovering;
  // Whether the open interpolation holds an odd number of backticks so far. Angular's lexer reads
  // the text after one as quoted, where a "}}" does not end the interpolation (_consumeInterpolation
  // in ml_parser/lexer.ts).
  bool in_backticks;
} Scanner;

// The pieces in the serialized state, by their number there.
static const int32_t PIECES[] = {0, '"', '\'', '`'};

#define MAX(a, b) ((a) > (b) ? (a) : (b))

static inline void advance(TSLexer *lexer) { lexer->advance(lexer, false); }

static inline void skip(TSLexer *lexer) { lexer->advance(lexer, true); }

// POSIX C-locale ASCII whitespace; avoids locale/libc divergence (e.g. U+0085 in WASI musl iswspace).
static inline bool is_ascii_space(int32_t c) { return (c >= '\t' && c <= '\r') || c == ' '; }

static inline bool is_line_break(int32_t c) { return c == '\n' || c == '\r'; }

// chars.isWhitespace in Angular's packages/compiler/src/chars.ts, which its HTML lexer uses.
static bool is_html_whitespace(int32_t c) { return (c >= '\t' && c <= ' ') || c == 0xA0; }

static bool in_interpolation(Scanner *scanner) {
  if (scanner->tags.size == 0) {
    return false;
  }
  TagType type = array_back(&scanner->tags)->type;
  return type == INTERPOLATION || type == RAW_INTERPOLATION;
}

// In an interpolation in the text of a style element, which only svg or math has: Angular reads
// that text as written, so the binding parser decodes no references there (preparseElement in
// template_parser/template_preparser.ts). An interpolation in an attribute of the style element
// decodes them, as any attribute value does.
static bool in_verbatim_interpolation(Scanner *scanner) {
  return scanner->tags.size > 0 && array_back(&scanner->tags)->type == RAW_INTERPOLATION;
}

// ---------- Serialized state ----------
//
// The pending text in two bytes, then a varint that holds the number of tags shifted left by 11, a
// bit for recovering, two bits for operand_follows (1), block_start_pending (2) or name_follows
// (3), which only the last token sets, so that one at most is true, a bit for
// no_namespace_start, a bit for an open interpolation in style text, a bit for closed_before_tag,
// the piece's number in PIECES in two bits, a bit for piece_literal, a bit for an open
// interpolation, whose tag is always the last one, and a bit for the literal_strings that follow in
// four bytes. In an open interpolation, the bit for closed_before_tag, which is false there, is
// in_backticks. Then one record per tag from the bottom of the stack, until the buffer is full:
// - a tag type up to END_, other than CUSTOM, in one byte,
// - CUSTOM, the name's length in a byte, or 0 and the length in two bytes, then the name,
// - END_ + n, a custom tag with the same name as the one n levels below it,
// - CASED_RECORD, a tag type and two bytes with a bit for each character that is no lower case
//   letter: an HTML name that is not in lower case, such as `DiV`, which is a custom tag in memory
//   (tag_for_name).
// A record for a tag with no_namespace starts with NO_NAMESPACE_RECORD.
// Tags that don't fit come back as END_, which matches no end tag.

#define NO_NAMESPACE_RECORD UINT8_MAX
#define CASED_RECORD (NO_NAMESPACE_RECORD - 1)
#define MAX_NAME_DISTANCE (CASED_RECORD - 1 - END_)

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
  uint16_t text = pack_text(scanner->text) | ((uint16_t)(scanner->attr_mode & 7) << 11) |
                  ((uint16_t)(scanner->after_word_op ? 1 : 0) << 14) |
                  ((uint16_t)(scanner->piece_is_ref ? 1 : 0) << 15);
  bytes[0] = (unsigned char)text;
  bytes[1] = (unsigned char)(text >> 8);
  unsigned piece = 0;
  while (PIECES[piece] != scanner->piece) {
    piece++;
  }
  unsigned last_token =
      scanner->name_follows ? 3 : scanner->block_start_pending << 1 | scanner->operand_follows;
  unsigned size = write_varint(
      bytes, 2,
      tag_count << 11 | scanner->recovering << 10 | last_token << 8 |
          scanner->no_namespace_start << 7 | in_verbatim_interpolation(scanner) << 6 |
          (interpolation ? scanner->in_backticks : scanner->closed_before_tag) << 5 | piece << 3 |
          scanner->piece_literal << 2 | interpolation << 1 | literal_strings);
  if (literal_strings) {
    memcpy(&bytes[size], &scanner->literal_strings, sizeof(scanner->literal_strings));
    size += sizeof(scanner->literal_strings);
  }

  for (unsigned i = 0; i < tag_count; i++) {
    Tag *tag = &scanner->tags.contents[i];
    unsigned distance = tag->type == CUSTOM ? same_name_distance(scanner, i) : 0;
    unsigned name_length = tag->custom_tag_name.size;
    bool long_name = name_length > UINT8_MAX;
    TagType cased = distance ? CUSTOM : html_type(tag);
    unsigned record_size = tag->no_namespace + (tag->type != CUSTOM || distance ? 1
                                                : cased != CUSTOM            ? 4
                                                                             : 2 + 2 * long_name + name_length);
    if (size + record_size > TREE_SITTER_SERIALIZATION_BUFFER_SIZE) {
      break;
    }
    if (tag->no_namespace) {
      bytes[size++] = NO_NAMESPACE_RECORD;
    }
    if (distance) {
      bytes[size++] = (unsigned char)(END_ + distance);
    } else if (tag->type != CUSTOM) {
      bytes[size++] = (unsigned char)tag->type;
    } else if (cased != CUSTOM) {
      unsigned upper_case = 0;
      for (unsigned j = 0; j < name_length; j++) {
        upper_case |= (unsigned)(tag->custom_tag_name.contents[j] < 'a') << j;
      }
      bytes[size++] = CASED_RECORD;
      bytes[size++] = (unsigned char)cased;
      bytes[size++] = (unsigned char)upper_case;
      bytes[size++] = (unsigned char)(upper_case >> 8);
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
  scanner->closed_before_tag = false;
  scanner->no_namespace_start = false;
  scanner->attr_mode = ATTR_NONE;
  scanner->text = (PendingText){0};
  scanner->literal_strings = 0;
  scanner->piece = 0;
  scanner->piece_literal = false;
  scanner->after_word_op = false;
  scanner->piece_is_ref = false;
  scanner->operand_follows = false;
  scanner->name_follows = false;
  scanner->block_start_pending = false;
  scanner->recovering = false;
  scanner->in_backticks = false;
  if (length == 0) {
    return;
  }

  const unsigned char *bytes = (const unsigned char *)buffer;
  uint16_t text_bits = (uint16_t)(bytes[0] | (bytes[1] << 8));
  scanner->text = unpack_text(text_bits);
  scanner->attr_mode = (text_bits >> 11) & 7;
  scanner->after_word_op = (text_bits >> 14) & 1;
  scanner->piece_is_ref = (text_bits >> 15) & 1;
  unsigned size = 2;
  uint32_t header = read_varint(bytes, &size);
  if (header & 1) {
    memcpy(&scanner->literal_strings, &bytes[size], sizeof(scanner->literal_strings));
    size += sizeof(scanner->literal_strings);
  }
  bool interpolation = header >> 1 & 1;
  scanner->piece_literal = header >> 2 & 1;
  scanner->piece = PIECES[header >> 3 & 3];
  TagType interpolation_type = header >> 6 & 1 ? RAW_INTERPOLATION : INTERPOLATION;
  scanner->no_namespace_start = header >> 7 & 1;
  unsigned last_token = header >> 8 & 3;
  scanner->operand_follows = last_token == 1;
  scanner->block_start_pending = last_token == 2;
  scanner->name_follows = last_token == 3;
  scanner->recovering = header >> 10 & 1;
  scanner->in_backticks = interpolation && header >> 5 & 1;
  scanner->closed_before_tag = !interpolation && header >> 5 & 1;
  unsigned tag_count = header >> 11;
  array_reserve(&scanner->tags, tag_count + interpolation);

  while (size < length) {
    Tag tag = tag_new();
    tag.no_namespace = bytes[size] == NO_NAMESPACE_RECORD;
    size += tag.no_namespace;
    unsigned type = bytes[size++];
    unsigned name_length = 0;
    const char *name = NULL;
    char cased[sizeof(TAG_TYPES_BY_TAG_NAME[0].tag_name)];
    if (type == CASED_RECORD) {
      const char *upper = tag_name_for_type(bytes[size]);
      unsigned upper_case = bytes[size + 1] | bytes[size + 2] << 8;
      size += 3;
      for (; upper[name_length]; name_length++) {
        cased[name_length] = upper_case >> name_length & 1 ? upper[name_length]
                                                           : (char)(upper[name_length] | 0x20);
      }
      name = cased;
    } else if (type > END_) {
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
    array_push(&scanner->tags, ((Tag){.type = interpolation_type}));
  }
}

// Angular's tag name runs to whitespace, `>`, `<`, `/`, a quote, `=` or the end (isNameEnd in
// ml_parser/lexer.ts). The scanner stores it in UTF-8 with its case kept, as Angular does: only
// `foreignObject` in that case stops namespace inheritance, and Angular matches an end tag to its
// element by the exact name (_popContainer in ml_parser/parser.ts).
static String scan_tag_name(TSLexer *lexer) {
  String tag_name = array_new();

  for (;;) {
    int32_t c = lexer->lookahead;
    if ((c >= '\t' && c <= ' ') || c == 0xA0 || c == '>' || c == '<' || c == '/' || c == '\'' ||
        c == '"' || c == '=' || c == 0) {
      break;
    }
    if (c < 0x80) {
      array_push(&tag_name, (char)c);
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

// After `<!`: Angular reads `<!-` as a comment, `<![CDATA[` up to the first `]]>` as text, and
// any other `<![` as an error (tokenize, _consumeComment and _consumeCdata in ml_parser/lexer.ts).
// Its CDATA reader stops only at `]]>`, so a NUL character in CDATA is text.
static bool scan_markup_declaration(TSLexer *lexer, const bool *valid_symbols) {
  if (lexer->lookahead == '-') {
    return scan_comment(lexer);
  }
  if (lexer->lookahead != '[' || !valid_symbols[CDATA]) {
    return false;
  }
  advance(lexer);
  for (const char *c = "CDATA["; *c; c++) {
    if (lexer->lookahead != *c) {
      return false;
    }
    advance(lexer);
  }
  unsigned brackets = 0;
  while (!lexer->eof(lexer)) {
    int32_t c = lexer->lookahead;
    advance(lexer);
    if (c == '>' && brackets >= 2) {
      lexer->mark_end(lexer);
      lexer->result_symbol = CDATA;
      return true;
    }
    brackets = c == ']' ? brackets + 1 : 0;
  }
  return false;
}

// The text of a doctype, after its `<!` and up to its `>`, which can't start with `[` or `-`. Angular
// reads it up to the first `>` (_consumeDocType in ml_parser/lexer.ts), NUL characters included.
static bool scan_declaration_text(TSLexer *lexer) {
  if (lexer->lookahead == '[' || lexer->lookahead == '-') {
    return false;
  }
  bool has_text = false;
  while (!lexer->eof(lexer) && lexer->lookahead != '>') {
    advance(lexer);
    has_text = true;
  }
  lexer->result_symbol = DECLARATION_TEXT;
  return has_text;
}

// After `<?`: Angular reads up to the first `?` or `>` outside quotes, where a backslash escapes the
// next character, and a `?` must precede `>` (_consumeProcessingInstruction and
// _attemptUntilIgnoreQuotes in ml_parser/lexer.ts). It takes a NUL character outside quotes for the
// end of input, so the instruction ends after it and the rest is text.
static bool scan_processing_instruction(TSLexer *lexer) {
  advance(lexer);
  while (!lexer->eof(lexer) && lexer->lookahead != '?' && lexer->lookahead != '>' &&
         lexer->lookahead != 0) {
    int32_t c = lexer->lookahead;
    advance(lexer);
    if (c == '"' || c == '\'' || c == '`') {
      while (!lexer->eof(lexer) && lexer->lookahead != c) {
        if (lexer->lookahead == '\\') {
          advance(lexer);
        }
        advance(lexer);
      }
      if (lexer->eof(lexer)) {
        return false;
      }
      advance(lexer);
    }
  }
  if (lexer->eof(lexer)) {
    return false;
  }
  bool question = lexer->lookahead == '?';
  advance(lexer);
  if (question) {
    if (lexer->lookahead != '>') {
      return false;
    }
    advance(lexer);
  }
  lexer->mark_end(lexer);
  lexer->result_symbol = PROCESSING_INSTRUCTION;
  return true;
}

static bool scan_raw_text(Scanner *scanner, TSLexer *lexer) {
  if (scanner->tags.size == 0) {
    return false;
  }

  const char *name = tag_content_type(array_back(&scanner->tags)) == SCRIPT ? "SCRIPT" : "STYLE";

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
// A style element is a style_element with raw text only outside a namespace (see
// scan_start_tag_name), so a style element here is one in svg or math. Angular reads its content
// as raw text too (TagContentType.RAW_TEXT in ml_parser/html_tags.ts), but compiles it as an
// element, so the template parser finds interpolations in that text.
static bool in_escapable_raw_text(Scanner *scanner, const bool *valid_symbols) {
  if (!valid_symbols[ESCAPABLE_RAW_TEXT] || valid_symbols[RAW_TEXT] || scanner->tags.size == 0) {
    return false;
  }
  TagType type = tag_content_type(array_back(&scanner->tags));
  return type == TEXTAREA || type == TITLE || type == STYLE;
}

// After a "{{" in textarea, title or svg style content: whether the parser finds the end of the
// interpolation in the same piece, which ends before a `&` or after the reference that the `&`
// starts. Raw text in a style element decodes no references, so there a `&` ends no piece.
static bool piece_interpolation_closes(TSLexer *lexer, const char *name, bool decodes) {
  ExpressionEnd end = {0};
  while (!lexer->eof(lexer)) {
    int32_t c = lexer->lookahead;
    advance(lexer);
    if (c == '&' && decodes) {
      Reference reference = read_reference(lexer, false);
      return reference.terminated && expression_ends_with(&end, reference.character);
    }
    if (c == '<' && raw_text_end_follows(lexer, name)) {
      return false;
    }
    if (expression_ends_with(&end, c)) {
      return true;
    }
  }
  return false;
}

// Reads text up to the element's end tag, a "{{" or a `&`, or a `&` that starts no reference. Raw
// text in a style element decodes no references, so a `&` there is text. A "{{" whose
// interpolation ends in its piece is INTERPOLATION_START. Any other "{{" is
// UNCLOSED_INTERPOLATION_START, with the text before it, and with `unclosed` the rest of its piece
// is the INTERPOLATION_TEXT that follows.
static bool scan_escapable_raw_text(Scanner *scanner, TSLexer *lexer, const bool *valid_symbols,
                                    bool unclosed) {
  TagType type = tag_content_type(array_back(&scanner->tags));
  const char *name = type == TEXTAREA ? "TEXTAREA" : type == TITLE ? "TITLE" : "STYLE";
  bool decodes = type != STYLE;
  lexer->result_symbol = ESCAPABLE_RAW_TEXT;
  if (decodes && lexer->lookahead == '&') {
    advance(lexer);
    lexer->mark_end(lexer);
    Reference reference = read_reference(lexer, false);
    if (reference.invalid) {
      lexer->mark_end(lexer);
      lexer->result_symbol = INVALID_EXPRESSION_CHARACTER;
      return true;
    }
    return !reference.entity;
  }
  if (unclosed) {
    lexer->result_symbol = INTERPOLATION_TEXT;
  }
  bool has_text = false;
  while (!lexer->eof(lexer) && (!decodes || lexer->lookahead != '&')) {
    int32_t c = lexer->lookahead;
    advance(lexer);
    if (c == '<' && raw_text_end_follows(lexer, name)) {
      break;
    }
    if (c == '{' && lexer->lookahead == '{' && !unclosed) {
      advance(lexer);
      if (!has_text) {
        lexer->mark_end(lexer);
      }
      bool closes = piece_interpolation_closes(lexer, name, decodes);
      TSSymbol symbol = closes ? INTERPOLATION_START : UNCLOSED_INTERPOLATION_START;
      if (has_text && (closes || !valid_symbols[symbol])) {
        return true;
      }
      if (!valid_symbols[symbol]) {
        return false;
      }
      if (closes) {
        Tag tag = (Tag){.type = decodes ? INTERPOLATION : RAW_INTERPOLATION};
        array_push(&scanner->tags, tag);
        scanner->literal_strings = 0;
      } else {
        scanner->text = (PendingText){AFTER_UNCLOSED_START, {0}};
      }
      lexer->result_symbol = symbol;
      return true;
    }
    if (!is_ascii_space(c)) {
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

// Whether the tag's local name is `foreignObject`, the only name whose tag definition stops
// namespace inheritance (getHtmlTagDefinition in ml_parser/html_tags.ts).
static bool is_foreign_object(const Tag *tag) {
  if (tag->type != CUSTOM) {
    return false;
  }
  String local = local_name(tag);
  return local.size == 13 && memcmp(local.contents, "foreignObject", 13) == 0;
}

// Whether two tags have the same local name as written. A tag with an HTML type has that type's
// name in lower case, so a custom one matches it only with a local name in lower case.
static bool same_local_name(const Tag *a, const Tag *b) {
  if (a->type == CUSTOM && b->type == CUSTOM) {
    String x = local_name(a);
    String y = local_name(b);
    return x.size == y.size && memcmp(x.contents, y.contents, x.size) == 0;
  }
  if (local_type(a) != local_type(b)) {
    return false;
  }
  const Tag *custom = a->type == CUSTOM ? a : b->type == CUSTOM ? b : NULL;
  if (custom) {
    String name = local_name(custom);
    for (unsigned i = 0; i < name.size; i++) {
      if (name.contents[i] >= 'A' && name.contents[i] <= 'Z') {
        return false;
      }
    }
  }
  return true;
}

typedef struct {
  const char *contents;
  unsigned size;
} Prefix;

// The prefix that a tag's name gives it: the one written before its colon, or the implicit one of
// svg, math and foreignObject (implicitNamespacePrefix in ml_parser/html_tags.ts).
static Prefix own_prefix(const Tag *tag) {
  const char *colon = prefix_colon(tag);
  if (colon) {
    return (Prefix){tag->custom_tag_name.contents,
                    (unsigned)(colon - tag->custom_tag_name.contents)};
  }
  // `svg` and `math` in any case, which only a name of their length can be.
  TagType type = tag->type != CUSTOM || tag->custom_tag_name.size <= 4 ? html_type(tag) : CUSTOM;
  if (type == SVG || is_foreign_object(tag)) {
    return (Prefix){"svg", 3};
  }
  if (type == MATH) {
    return (Prefix){"math", 4};
  }
  return (Prefix){NULL, 0};
}

// The namespace prefix Angular gives a tag whose closest element is the one below `below` on the
// stack: its own, or else that element's, unless that element is foreignObject (_getPrefix in
// ml_parser/parser.ts). An element at the top of an ICU case has no parent (_parseExpansionCase).
static Prefix resolve_prefix(const Scanner *scanner, const Tag *tag, unsigned below) {
  for (;;) {
    Prefix prefix = own_prefix(tag);
    if (prefix.size > 0 || tag->no_namespace || below == 0) {
      return prefix;
    }
    tag = &scanner->tags.contents[--below];
    if (tag->type == ICU_CASE || is_foreign_object(tag)) {
      return (Prefix){NULL, 0};
    }
  }
}

// Whether the element at `index` is in a namespace, where no HTML tag definition applies.
static bool in_namespace(const Scanner *scanner, unsigned index) {
  return resolve_prefix(scanner, &scanner->tags.contents[index], index).size > 0;
}

// Whether an end tag closes the element at `index`. Angular resolves the end tag's prefix as a
// start tag's in the same place, and closes the element with the same prefix and local name
// (_consumeElementEndTag, _getElementFullName and _popContainer in ml_parser/parser.ts). So
// `</g>` closes `<svg:g>` in svg, and `</foreignObject>` closes `<svg:foreignObject>`.
static bool end_tag_closes(const Scanner *scanner, const Tag *end_tag, unsigned index) {
  const Tag *tag = &scanner->tags.contents[index];
  // The end tag that ends raw text is found in any case, and Angular gives it the name of its start
  // tag (_consumeRawTextWithTagClose in ml_parser/lexer.ts).
  TagType content = tag_content_type(tag);
  bool raw_text = content == SCRIPT || content == STYLE || content == TEXTAREA || content == TITLE;
  if (raw_text ? local_type(tag) != local_type(end_tag) : !same_local_name(tag, end_tag)) {
    return false;
  }
  Prefix element = resolve_prefix(scanner, tag, index);
  Prefix end = resolve_prefix(scanner, end_tag, scanner->tags.size);
  return element.size == end.size &&
         (end.size == 0 || memcmp(element.contents, end.contents, end.size) == 0);
}

static bool void_element_open(const Scanner *scanner) {
  return scanner->tags.size > 0 && tag_is_void(array_back(&scanner->tags)) &&
         !in_namespace(scanner, scanner->tags.size - 1);
}

// Whether a child that starts in the open element `parent` closes it. Angular looks up the child's
// full name in the parent's closedByChildren (_consumeStartTag in ml_parser/parser.ts). An element
// in a namespace has the default definition, whose table holds no tag names. Every table holds
// `constructor`, which is a child's full name when it has no namespace, so it closes any element,
// a foreignObject too.
static bool closed_by_child(const Scanner *scanner, Tag *parent, const Tag *child) {
  if (tag_is_constructor(child)) {
    return resolve_prefix(scanner, child, scanner->tags.size).size == 0;
  }
  return !in_namespace(scanner, scanner->tags.size - 1) && !tag_can_contain(parent, child);
}

// Whether an end tag or the end of a block further out closes the element at `index` without an
// error: Angular reports one for every element in between whose tag definition is not
// closedByParent (_popContainer in ml_parser/parser.ts and getHtmlTagDefinition in
// ml_parser/html_tags.ts). A void element is, and an element in a namespace has the default
// definition, which is not.
static bool closed_by_parent(const Scanner *scanner, unsigned index) {
  if (in_namespace(scanner, index)) {
    return false;
  }
  switch (html_type(&scanner->tags.contents[index])) {
  case P:
  case TBODY:
  case TFOOT:
  case TR:
  case TD:
  case TH:
  case LI:
  case DD:
  case RB:
  case RT:
  case RTC:
  case RP:
  case OPTGROUP:
  case OPTION:
    return true;
  default:
    return tag_is_void(&scanner->tags.contents[index]);
  }
}

// Whether `/>` may end the start tag of the element at the top: a void element, an element in a
// namespace, or one whose name Angular's element schema does not know (_consumeElementStartTag in
// ml_parser/parser.ts, and canSelfClose in getHtmlTagDefinition). The schema knows every HTML name
// that has a tag type here, and the names below.
static bool can_self_close(const Scanner *scanner) {
  static const char *const KNOWN[] = {
      "content", "search", "media",           "dir",     "font",   "frame",    "frameset",
      "listing", "marquee", "selectedcontent", "unknown", "keygen", "menuitem", "geolocation",
  };
  unsigned index = scanner->tags.size - 1;
  const Tag *tag = &scanner->tags.contents[index];
  if (tag_is_void(tag) || in_namespace(scanner, index)) {
    return true;
  }
  if (html_type(tag) != CUSTOM) {
    return false;
  }
  for (unsigned i = 0; i < sizeof(KNOWN) / sizeof(KNOWN[0]); i++) {
    unsigned j = 0;
    while (j < tag->custom_tag_name.size && KNOWN[i][j] &&
           (tag->custom_tag_name.contents[j] | 0x20) == KNOWN[i][j]) {
      j++;
    }
    if (j == tag->custom_tag_name.size && !KNOWN[i][j]) {
      return false;
    }
  }
  return true;
}

static bool can_implicit_end(const Scanner *scanner) {
  if (scanner->tags.size == 0) {
    return false;
  }
  TagType t = array_back(&scanner->tags)->type;
  return t != ICU_CASE && t != CONTROL_FLOW;
}

static bool scan_implicit_end_tag(Scanner *scanner, TSLexer *lexer, bool closed_before_tag) {
  if (!can_implicit_end(scanner)) {
    return false;
  }
  // A tag in an ICU case or statement block closes no element outside it.
  Tag *parent = array_back(&scanner->tags);

  bool is_closing_tag = false;
  if (lexer->lookahead == '/') {
    is_closing_tag = true;
    advance(lexer);
    // Angular skips whitespace between `</` and the name (_consumeTagClose in ml_parser/lexer.ts).
    while ((lexer->lookahead >= '\t' && lexer->lookahead <= ' ') || lexer->lookahead == 0xA0) {
      advance(lexer);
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
    if (scanner->tags.size > 0 && end_tag_closes(scanner, &next_tag, scanner->tags.size - 1)) {
      tag_free(&next_tag);
      return false;
    }

    // Otherwise, dig deeper and queue implicit end tags (to be nice in
    // the case of malformed HTML)
    for (unsigned i = scanner->tags.size;
         i > 0 && scanner->tags.contents[i - 1].type != ICU_CASE &&
         scanner->tags.contents[i - 1].type != CONTROL_FLOW;
         i--) {
      if (end_tag_closes(scanner, &next_tag, i - 1)) {
        // The end tag is unexpected when it closes an element that its parent does not close.
        scanner->closed_before_tag =
            closed_before_tag || !closed_by_parent(scanner, scanner->tags.size - 1);
        pop_tag(scanner);
        lexer->result_symbol = IMPLICIT_END_TAG;
        tag_free(&next_tag);
        return true;
      }
    }
  } else if (
      parent &&
      (
        (!closed_before_tag && closed_by_child(scanner, parent, &next_tag)) ||
        // Angular closes every open element at the end of the input.
        (!in_interpolation(scanner) && lexer->eof(lexer))
      )
  ) {
    pop_tag(scanner);
    scanner->closed_before_tag = !lexer->eof(lexer);
    scanner->no_namespace_start = tag_is_constructor(&next_tag);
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
  if (prefix_colon(&tag) && local_name(&tag).size == 0) {
    // A prefix needs a name after its `:` (_consumePrefixAndName in ml_parser/lexer.ts).
    tag_free(&tag);
    lexer->result_symbol = INVALID_EXPRESSION_CHARACTER;
    return true;
  }
  tag.no_namespace = scanner->no_namespace_start;
  scanner->no_namespace_start = false;
  array_push(&scanner->tags, tag);

  switch (tag_content_type(&tag)) {
  case SCRIPT:
    lexer->result_symbol = SCRIPT_START_TAG_NAME;
    break;
  case STYLE:
    // Angular compiles a style element as a stylesheet only when its name is `style` with no
    // namespace (preparseElement in template_parser/template_preparser.ts).
    lexer->result_symbol =
        in_namespace(scanner, scanner->tags.size - 1) ? START_TAG_NAME : STYLE_START_TAG_NAME;
    break;
  default:
    lexer->result_symbol = START_TAG_NAME;
    break;
  }
  return true;
}

static bool scan_end_tag_name(Scanner *scanner, TSLexer *lexer, bool unexpected) {
  String tag_name = scan_tag_name(lexer);

  if (tag_name.size == 0) {
    array_delete(&tag_name);
    return false;
  }

  Tag tag = tag_for_name(tag_name);
  if (scanner->tags.size > 0 && end_tag_closes(scanner, &tag, scanner->tags.size - 1)) {
    pop_tag(scanner);
    lexer->result_symbol = unexpected ? UNEXPECTED_END_TAG_NAME : END_TAG_NAME;
  } else {
    lexer->result_symbol = ERRONEOUS_END_TAG_NAME;
  }

  tag_free(&tag);
  return true;
}

static bool scan_self_closing_tag_delimiter(Scanner *scanner, TSLexer *lexer) {
  if (scanner->tags.size > 0 &&
      (html_type(array_back(&scanner->tags)) == SCRIPT ||
       html_type(array_back(&scanner->tags)) == STYLE) &&
      !in_namespace(scanner, scanner->tags.size - 1)) {
    return false;
  }
  advance(lexer);
  if (lexer->lookahead == '>') {
    TagType content = scanner->tags.size > 0 ? tag_content_type(array_back(&scanner->tags)) : CUSTOM;
    if (content == SCRIPT || content == STYLE || content == TITLE || content == TEXTAREA) {
      // Angular's lexer reads raw text after a start tag however the tag ends (_consumeTagOpen in
      // ml_parser/lexer.ts), so the `/` closes nothing. It is an error, and the content follows.
      lexer->mark_end(lexer);
      lexer->result_symbol = INVALID_EXPRESSION_CHARACTER;
      return true;
    }
    if (scanner->tags.size > 0 && !can_self_close(scanner)) {
      // The `/` is an error, and the element ends with its start tag, as a void element does.
      lexer->mark_end(lexer);
      tag_free(array_back(&scanner->tags));
      array_back(&scanner->tags)->type = BR;
      lexer->result_symbol = INVALID_EXPRESSION_CHARACTER;
      return true;
    }
    advance(lexer);
    if (scanner->tags.size > 0) {
      pop_tag(scanner);
      lexer->result_symbol = SELF_CLOSING_TAG_DELIMITER;
    }
    return true;
  }
  return false;
}

// Reads an attribute name that starts with `:` to its end, as an error: Angular rejects it by its
// spelling (_consumeAttr in ml_parser/parser.ts). The names that parseReference and parseVariable in
// render3/r3_template_transform.ts reject, such as `#a-b` and `let-`, stay plain attributes, since
// that pass runs after parsing and skips ngNonBindable and the elements Angular drops.
static bool scan_invalid_attribute_name(TSLexer *lexer) {
  while (!lexer->eof(lexer) && lexer->lookahead != 0 && !is_name_end(lexer->lookahead)) {
    advance(lexer);
  }
  lexer->mark_end(lexer);
  lexer->result_symbol = INVALID_EXPRESSION_CHARACTER;
  return true;
}

// After a "{{" in text: an interpolation when the parser finds its end, otherwise the start of text
// that runs to where the text ends.
static bool scan_text_interpolation(Scanner *scanner, TSLexer *lexer, TemplateLexer raw,
                                    const bool *valid_symbols) {
  lexer->mark_end(lexer);
  TemplateLexer after_start = raw;
  uint32_t literal_strings;
  if (interpolation_closes(&raw, IN_TEXT, lexer, &literal_strings)) {
    Tag tag = (Tag){.type = INTERPOLATION};
    array_push(&scanner->tags, tag);
    if (raw.interpolation) {
      scanner->text = (PendingText){AFTER_EXPRESSION, raw};
    }
    scanner->literal_strings = literal_strings;
    scanner->piece = 0;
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
  if (c == '#' || c == ';' || ((c | 0x20) >= 'a' && (c | 0x20) <= 'z')) {
    reference = read_reference(lexer, false);
  }
  // A reference that is an error ends the run, and is a token of its own.
  if (reference.invalid) {
    return END_OF_TEXT;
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
    if (!is_ascii_space(c)) {
      lexer->mark_end(lexer);
      text = true;
    }
  }
}

// The text after a "{{" that the parser finds no end for. The parser leaves the rest of the text up
// to the next tag as text, and reports the first `}` of a block in it. Here that text ends at the
// end of the line of the "{{", so the lines below keep their blocks and elements while the
// interpolation is unfinished.
static bool scan_unclosed_text(TSLexer *lexer, TemplateLexer raw, bool text) {
  lexer->result_symbol = INTERPOLATION_TEXT;
  while (!(raw.interpolation && is_line_break(lexer->lookahead))) {
    int32_t c = read_character(&raw, IN_TEXT, lexer);
    if (c == END_OF_TEXT) {
      break;
    }
    if (!is_ascii_space(c)) {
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

// The rest of the "}}" that ends an interpolation after its first '}'. A reference can write
// either brace, unless the interpolation reads references as written.
static bool scan_interpolation_end(Scanner *scanner, TSLexer *lexer, PendingText pending,
                                   bool verbatim) {
  if (verbatim && lexer->lookahead == '}') {
    advance(lexer);
  } else if (verbatim || !read_closing_brace(lexer)) {
    return false;
  }
  lexer->mark_end(lexer);
  pop_tag(scanner);
  scanner->literal_strings = 0;
  scanner->piece = 0;
  if (pending.kind == AFTER_EXPRESSION) {
    scanner->text = (PendingText){IN_INTERPOLATION_TOKEN, pending.lexer};
  }
  lexer->result_symbol = EXPR_END;
  return true;
}

// A token for a parser that recovers from an error in an interpolation. Angular's lexer ends an
// interpolation at its first "}}" outside quotes before the expression is parsed
// (_consumeInterpolation in ml_parser/lexer.ts), so the parser gets that "}}" here too: it goes back
// to the interpolation, and the scanner leaves the interpolation where the text does. What a quote
// or a backtick opens is one error token up to the next one, so that a "}}" in it ends nothing. The
// '&' of a reference is an error token too, because the parser takes a reference for one in text
// and would leave the interpolation there. The parser skips every other character by itself.
static bool scan_interpolation_recovery(Scanner *scanner, TSLexer *lexer, PendingText pending) {
  while (is_ascii_space(lexer->lookahead) || lexer->lookahead == 0xA0) {
    skip(lexer);
  }
  bool verbatim = in_verbatim_interpolation(scanner);
  int32_t quote = scanner->in_backticks                             ? '`'
                  : scanner->piece == '"' || scanner->piece == '\'' ? scanner->piece
                                                                     : 0;
  lexer->result_symbol = INVALID_EXPRESSION_CHARACTER;
  if (quote || is_quote(lexer->lookahead)) {
    if (!quote) {
      quote = lexer->lookahead;
      advance(lexer);
    }
    TemplateLexer raw = {.interpolation = true, .verbatim = verbatim};
    if (!read_string_literal(&raw, lexer, quote, false).quote) {
      return false;
    }
    lexer->mark_end(lexer);
    scanner->in_backticks = false;
    scanner->piece = 0;
    scanner->piece_is_ref = false;
    return true;
  }
  // The first '}' of the end, written as itself or, where Angular decodes, as a reference.
  bool reference = lexer->lookahead == '&';
  if (!reference && lexer->lookahead != '}') {
    return false;
  }
  advance(lexer);
  if (reference) {
    lexer->mark_end(lexer);
    if (verbatim) {
      return true;
    }
    Reference brace = read_reference(lexer, true);
    if (!brace.terminated || brace.character != '}') {
      return true;
    }
  }
  if (scan_interpolation_end(scanner, lexer, pending, verbatim)) {
    return true;
  }
  return reference;
}

// The characters up to a backslash or the closing quote, an escape or the closing quote of a
// reference-containing interpolation string.
static bool scan_reference_string_piece(Scanner *scanner, TSLexer *lexer) {
  int32_t quote = scanner->piece;
  if ((quote != '"' && quote != '\'') || lexer->eof(lexer)) {
    return false;
  }
  TemplateLexer raw = {.interpolation = true, .literal = scanner->piece_literal};
  int32_t c = decode_character(&raw, lexer);
  if (c == quote) {
    lexer->mark_end(lexer);
    scanner->piece = 0;
    scanner->piece_is_ref = false;
    lexer->result_symbol = STRING_END;
    return true;
  }
  if (c == '\\') {
    if (!read_escape(&raw, lexer, NULL)) {
      return false;
    }
    lexer->mark_end(lexer);
    scanner->piece_literal = raw.literal;
    lexer->result_symbol = ESCAPE;
    return true;
  }
  bool literal = raw.literal;
  for (;;) {
    lexer->mark_end(lexer);
    literal = raw.literal;
    if (lexer->eof(lexer)) {
      break;
    }
    c = decode_character(&raw, lexer);
    if (c == quote || c == '\\') {
      break;
    }
  }
  scanner->piece_literal = literal;
  lexer->result_symbol = STRING_CHARS;
  return true;
}

// The pattern of a regular expression where Angular decodes references, up to the '/' that ends it
// outside a class. The expression lexer reads the decoded text, where a reference can write any
// character (scanRegex in packages/compiler/src/expression_parser/lexer.ts), and a line break
// doesn't end the pattern. In an interpolation the pattern can't hold the "}}" that ends it, and a
// pattern that holds a '&' takes the parser's state at its start from literal_strings. With
// `verbatim`, in an interpolation that reads references as written, nothing decodes, and the token
// ends before a "}}", so the expression has no closing '/' where Angular ends the interpolation.
// Otherwise the grammar's own pattern, which a block parameter uses, would read on past it.
static bool scan_regular_expression_pattern(Scanner *scanner, TSLexer *lexer) {
  bool interpolation = in_interpolation(scanner);
  bool decoded_attr = scanner->attr_mode >= ATTR_UNQUOTED && scanner->attr_mode <= ATTR_SINGLE_QUOTED;
  bool verbatim = !decoded_attr && (!interpolation || in_verbatim_interpolation(scanner));
  bool stop_at_semi = verbatim && !interpolation;
  TemplateLexer raw = {.interpolation = interpolation,
                       .literal = interpolation && !verbatim && (scanner->literal_strings & 1),
                       .verbatim = verbatim};
  bool ampersand = false;
  bool escaped = false;
  bool in_class = false;
  int32_t previous = 0;
  lexer->result_symbol = DECODED_REGULAR_EXPRESSION_PATTERN;
  for (;;) {
    if (!verbatim || previous != '}' || lexer->lookahead != '}') {
      lexer->mark_end(lexer);
    }
    if (lexer->eof(lexer)) {
      return false;
    }
    if (verbatim && lexer->lookahead == '\0') {
      // Matches 1a6b99db in verbatim interpolation where regular_expression_pattern stopped before NUL
      // and RAW_EXPRESSION_SPACE skipped NUL before the closing '/'.
      return interpolation && previous != 0;
    }
    if (stop_at_semi && !escaped && lexer->lookahead == ';') {
      return false;
    }
    ampersand = ampersand || at_reference(&raw, lexer);
    int32_t c = decode_character(&raw, lexer);
    if (interpolation && previous == '}' && c == '}') {
      return verbatim;
    }
    if (escaped) {
      escaped = false;
    } else if (c == '\\') {
      escaped = true;
    } else if (c == '[') {
      in_class = true;
    } else if (c == ']') {
      in_class = false;
    } else if (c == '/' && !in_class) {
      if (previous == 0) {
        return false;
      }
      if (interpolation && !verbatim && ampersand) {
        scanner->literal_strings >>= 1;
      }
      return true;
    }
    previous = c;
  }
}

// Whitespace to the expression lexer: every character up to a space, and U+00A0, after which it
// skips chars.isWhitespace (scanToken in packages/compiler/src/expression_parser/lexer.ts).
static bool is_expression_space(int32_t c) { return c <= ' ' || c == 0xA0; }

// Whitespace in an interpolation in style text, which keeps every character, that the grammar's
// whitespace doesn't take. The internal lexer can't read U+0000 to U+0008, and after U+000E to
// U+001F it would read the "}}" as two braces, so this takes a run of whitespace that holds one of
// them. Right after the "{{", such a run before the "}}" or a comment is an empty expression, which
// Angular accepts, because JavaScript's trim keeps those characters. Only a blank expression is an
// error (splitInterpolation in expression_parser/parser.ts).
static bool scan_raw_expression_space(TSLexer *lexer, const bool *valid_symbols) {
  while ((lexer->lookahead >= '\t' && lexer->lookahead <= '\r') || lexer->lookahead == ' ' ||
         lexer->lookahead == 0xA0) {
    skip(lexer);
  }
  if (lexer->eof(lexer) || lexer->lookahead > 0x1F ||
      (lexer->lookahead > 8 && lexer->lookahead < 0x0E)) {
    return false;
  }
  while (!lexer->eof(lexer) && is_expression_space(lexer->lookahead)) {
    advance(lexer);
  }
  lexer->mark_end(lexer);
  lexer->result_symbol = RAW_EXPRESSION_SPACE;
  if (valid_symbols[RAW_EMPTY_EXPRESSION]) {
    int32_t first = lexer->lookahead;
    if (first == '}' || first == '/') {
      advance(lexer);
      if (lexer->lookahead == first) {
        lexer->result_symbol = RAW_EMPTY_EXPRESSION;
      }
    }
  }
  return true;
}

// The characters of a template literal up to a backtick, a "${", a backslash or the end, or an
// escape, where a reference can write any of them. The expression lexer reads the decoded text
// (scanTemplateLiteralPart in packages/compiler/src/expression_parser/lexer.ts). Whether a '$'
// starts a "${" shows only after it. When a reference follows a '$' that the token's end can no
// longer come right after, and that reference ends the characters, the token ends before the '$'
// and the next one starts there. A "${" that a reference writes is a token of its own, so the
// segment's last token comes from here even when the segment has no characters. So is a closing
// backtick that a reference writes, because whether it decodes depends on the parser's state, which
// only these tokens track. In an interpolation, the segment's first token takes the parser's state
// from literal_strings when the segment holds a '&', and each later token goes on from where the
// last one ended.
static bool scan_template_piece(Scanner *scanner, TSLexer *lexer, const bool *valid_symbols,
                                bool verbatim) {
  bool interpolation = in_interpolation(scanner);
  bool first = scanner->piece != '`';
  TemplateLexer raw = {
      .interpolation = interpolation,
      .literal = interpolation && !verbatim &&
                 (first ? scanner->literal_strings & 1 : scanner->piece_literal),
      .verbatim = verbatim};
  enum TokenType escape = ESCAPE;
  TemplateSegment segment = {0};
  SegmentStep step = SEGMENT_CHARACTER;
  bool empty = true;
  // After a '$' whose role is still open, and whether the token's end is marked after it.
  bool dollar = false;
  bool dollar_marked = false;
  // Whether the segment ended with a backtick or "${".
  bool ends_substitution = false;
  bool ends_backtick = false;
  // Whether the segment goes on after the token, and the parser's state at the token's end.
  bool goes_on = false;
  bool literal = raw.literal;
  lexer->result_symbol = TEMPLATE_CHARS;
  lexer->mark_end(lexer);
  for (;;) {
    // The expression lexer reads a NUL as the end of the input (scanTemplateLiteralPart).
    if (lexer->eof(lexer) || lexer->lookahead == 0) {
      lexer->mark_end(lexer);
      literal = raw.literal;
      empty = empty && !dollar;
      break;
    }
    if (dollar && !dollar_marked && !at_reference(&raw, lexer)) {
      if (lexer->lookahead == '{') {
        step = template_segment_step(&segment, decode_character(&raw, lexer), false);
        ends_substitution = true;
        break;
      }
      lexer->mark_end(lexer);
      literal = raw.literal;
      dollar = false;
      empty = false;
    } else if (!dollar) {
      lexer->mark_end(lexer);
      literal = raw.literal;
    }
    bool after_dollar = dollar;
    bool at_ampersand = at_reference(&raw, lexer);
    step = template_segment_step(&segment, decode_character(&raw, lexer), at_ampersand);
    ends_backtick = step == SEGMENT_END_BACKTICK;
    dollar = false;
    if (step == SEGMENT_END_SUBSTITUTION) {
      ends_substitution = true;
      break;
    }
    if (after_dollar && !dollar_marked && step != SEGMENT_CHARACTER) {
      goes_on = true;
      break;
    }
    if (after_dollar) {
      empty = false;
    }
    if (step == SEGMENT_END_BACKTICK) {
      break;
    }
    if (step == SEGMENT_ESCAPE && !empty) {
      goes_on = true;
      break;
    }
    if (step == SEGMENT_ESCAPE) {
      if (!valid_symbols[escape] || !read_escape(&raw, lexer, &segment)) {
        return false;
      }
      lexer->mark_end(lexer);
      literal = raw.literal;
      lexer->result_symbol = escape;
      empty = false;
      // The segment ends after the escape at the end of input, a backtick or a "${". A '$' before
      // anything else is a character that the next token reads.
      bool at_end = lexer->eof(lexer);
      bool after_dollar = false;
      step = SEGMENT_CHARACTER;
      for (unsigned i = 0; i < 2 && !lexer->eof(lexer); i++) {
        at_ampersand = at_reference(&raw, lexer);
        step = template_segment_step(&segment, decode_character(&raw, lexer), at_ampersand);
        ends_backtick = step == SEGMENT_END_BACKTICK;
        if (step != SEGMENT_DOLLAR) {
          break;
        }
        after_dollar = true;
      }
      ends_substitution = step == SEGMENT_END_SUBSTITUTION;
      goes_on = !at_end && step != (after_dollar ? SEGMENT_END_SUBSTITUTION : SEGMENT_END_BACKTICK);
      break;
    }
    if (step == SEGMENT_DOLLAR) {
      dollar = true;
      dollar_marked = empty && at_reference(&raw, lexer);
      if (dollar_marked) {
        lexer->mark_end(lexer);
        literal = raw.literal;
      }
      continue;
    }
    empty = false;
  }
  if (ends_backtick && empty) {
    if (!valid_symbols[EXPR_BACKTICK]) {
      return false;
    }
    lexer->mark_end(lexer);
    lexer->result_symbol = EXPR_BACKTICK;
    empty = false;
  } else if (ends_backtick) {
    goes_on = true;
  }
  if (ends_substitution && empty) {
    if (!valid_symbols[EXPR_TEMPLATE_SUB]) {
      return false;
    }
    lexer->mark_end(lexer);
    lexer->result_symbol = EXPR_TEMPLATE_SUB;
    empty = false;
  } else if (ends_substitution) {
    goes_on = true;
  }
  if (empty) {
    return false;
  }
  scanner->piece = goes_on ? '`' : 0;
  scanner->piece_literal = literal;
  if (first) {
    // The segment's piece is in the queue when the segment holds a '&', which may come after the
    // token.
    while (goes_on && step != SEGMENT_END_BACKTICK && step != SEGMENT_END_SUBSTITUTION &&
           !lexer->eof(lexer)) {
      bool at_ampersand = at_reference(&raw, lexer);
      step = template_segment_step(&segment, decode_character(&raw, lexer), at_ampersand);
    }
    if (segment.ampersand && !verbatim) {
      scanner->literal_strings >>= 1;
    }
  }
  return true;
}

// isNameEnd in packages/compiler/src/ml_parser/lexer.ts.
static bool is_unquoted_value_end(int32_t c) {
  return is_html_whitespace(c) || c == '>' || c == '<' || c == '/' || c == '\'' || c == '"' ||
         c == '=' || c == '\0';
}

// Angular's HTML lexer ends a quoted attribute value at the next quote of its kind
// (_consumeAttributeValue in packages/compiler/src/ml_parser/lexer.ts). The expression lexer then
// reads the decoded value (packages/compiler/src/expression_parser/lexer.ts). If that quote falls in
// a string, a template literal or a regular expression, the expression has no end there.

// Where a "//" outside quotes starts a comment, which the parser cuts off before the expression
// lexer reads the value (_commentStart in packages/compiler/src/expression_parser/parser.ts). A
// backslash hides the character after it.
typedef struct {
  int32_t quote;
  bool escaped;
  // The last character was a '/' outside quotes.
  bool slash;
} CommentStart;

// Takes the next decoded character and says whether it completes the "//" that starts a comment.
static bool comment_starts_with(CommentStart *start, int32_t c) {
  bool slash = start->slash;
  start->slash = false;
  if (start->escaped) {
    start->escaped = false;
  } else if (c == '\\') {
    start->escaped = true;
  } else if (!start->quote && c == '/') {
    start->slash = true;
    return slash;
  } else if (start->quote == c) {
    start->quote = 0;
  } else if (!start->quote && is_quote(c)) {
    start->quote = c;
  }
  return false;
}

// The decoded text of a binding value, as far as the expression lexer and the parser's comment
// search need it.
typedef struct {
  CommentStart comment;
  bool in_comment;
  Pieces pieces;
} ValueCode;

static void value_code_step(ValueCode *code, int32_t c) {
  code->in_comment = code->in_comment || comment_starts_with(&code->comment, c);
  if (!code->in_comment) {
    pieces_step(&code->pieces, c, false, false, false);
  }
}

// Whether the value from here ends at `quote` in code or in a comment. The template lexer decodes
// every reference in the value (_consumeEntity), and the expression lexer finds strings, template
// literals and regular expressions in the decoded text as it does in an interpolation (Pieces).
static bool value_ends_in_code(TSLexer *lexer, int32_t quote, bool *invalid_reference) {
  ValueCode code = {0};
  *invalid_reference = false;
  while (!lexer->eof(lexer) && lexer->lookahead != quote) {
    int32_t c = lexer->lookahead;
    consume(lexer);
    if (c != '&') {
      value_code_step(&code, c);
      continue;
    }
    Reference reference = read_reference(lexer, false);
    *invalid_reference = *invalid_reference || reference.invalid;
    if (reference.terminated) {
      value_code_step(&code, reference.character);
      continue;
    }
    // A '&' that no ';' ends is text, and the name after it is code, as in "a &&b / 2".
    value_code_step(&code, '&');
    for (const char *name = reference.name; *name; name++) {
      value_code_step(&code, *name);
    }
  }
  // Past the deepest substitution Pieces reads nothing, so the value counts as ending in code.
  return lexer->lookahead == quote &&
         (code.in_comment || code.pieces.quote == -1 ||
          (code.pieces.quote == 0 && code.pieces.depth == 0));
}

// The end of an unquoted binding value, after any whitespace that references write at the end of
// the expression, which the internal lexer would read with the '>' or '/' after it as an operator.
static bool scan_unquoted_value_end(Scanner *scanner, TSLexer *lexer) {
  lexer->result_symbol = UNQUOTED_VALUE_END;
  TemplateLexer raw = {0};
  while (lexer->lookahead == '&') {
    if (decode_character(&raw, lexer) != WHITESPACE_REFERENCE) {
      return false;
    }
    lexer->mark_end(lexer);
  }
  if (is_unquoted_value_end(lexer->lookahead)) {
    scanner->attr_mode = ATTR_NONE;
    return true;
  }
  return false;
}

// The template lexer decodes a value before the expression parser reads it, so a reference that is
// an error anywhere in a bound value leaves no expression (_consumeEntity in ml_parser/lexer.ts).
// Called at the end of such a value: the value with both quotes is one error token, and the
// attribute after it starts where it would after any value.
static bool scan_invalid_quoted_value(Scanner *scanner, TSLexer *lexer, int32_t quote) {
  if (lexer->lookahead == quote) {
    advance(lexer);
  }
  lexer->mark_end(lexer);
  scanner->attr_mode = ATTR_VALUE_ENDED;
  lexer->result_symbol = INVALID_EXPRESSION_CHARACTER;
  return true;
}

// The opening quote of a binding value. A value with nothing in it is an empty quoted string.
static bool scan_quoted_binding_start(Scanner *scanner, TSLexer *lexer, const bool *valid_symbols) {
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
  bool invalid_reference;
  bool ends_in_code = value_ends_in_code(lexer, quote, &invalid_reference);
  if (invalid_reference) {
    return scan_invalid_quoted_value(scanner, lexer, quote);
  }
  if (ends_in_code) {
    scanner->attr_mode = quote == '"' ? ATTR_DOUBLE_QUOTED : ATTR_SINGLE_QUOTED;
  }
  return ends_in_code;
}

// The opening quote of a quoted structural directive value.
static bool scan_quoted_structural_start(Scanner *scanner, TSLexer *lexer,
                                         const bool *valid_symbols) {
  int32_t quote = lexer->lookahead;
  advance(lexer);
  lexer->mark_end(lexer);
  if (lexer->lookahead == quote && valid_symbols[EMPTY_QUOTED_STRING]) {
    advance(lexer);
    lexer->mark_end(lexer);
    lexer->result_symbol = EMPTY_QUOTED_STRING;
    return true;
  }
  scanner->attr_mode = quote == '"' ? ATTR_DOUBLE_QUOTED : ATTR_SINGLE_QUOTED;
  lexer->result_symbol =
      quote == '"' ? DOUBLE_QUOTED_STRUCTURAL_START : SINGLE_QUOTED_STRUCTURAL_START;
  bool invalid_reference;
  value_ends_in_code(lexer, quote, &invalid_reference);
  return !invalid_reference || scan_invalid_quoted_value(scanner, lexer, quote);
}

// Reads the next character of an attribute value as read_character does, and says whether it is a
// character reference that the lexer makes an entity of: one outside an interpolation token.
enum { NO_ENTITY, ENTITY, INVALID_ENTITY };

static int32_t read_value_character(TemplateLexer *raw, Context context, TSLexer *lexer,
                                    int *entity) {
  *entity = NO_ENTITY;
  if (raw->interpolation || raw->step != RAW_CHECK || lexer->lookahead != '&') {
    return read_character(raw, context, lexer);
  }
  advance(lexer);
  Reference reference = read_reference(lexer, false);
  *entity = reference.invalid ? INVALID_ENTITY : reference.entity ? ENTITY : NO_ENTITY;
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
    int entity;
    int32_t c = read_value_character(&raw, context, lexer, &entity);
    if (c == END_OF_TEXT) {
      return text;
    }
    // A reference that is an error is a token of its own, after the text before it.
    if (entity == INVALID_ENTITY && !text && pending.kind == NO_PENDING_TEXT) {
      lexer->mark_end(lexer);
      lexer->result_symbol = INVALID_EXPRESSION_CHARACTER;
      return true;
    }
    if (c == '{' && may_be_brace(lexer)) {
      if (pending.kind == BRACE_TEXT) {
        lexer->mark_end(lexer);
        return true;
      }
      int second_entity;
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
            array_push(&scanner->tags, ((Tag){.type = INTERPOLATION}));
            if (raw.interpolation) {
              scanner->text = (PendingText){AFTER_EXPRESSION, raw};
            }
            scanner->literal_strings = literal_strings;
            scanner->piece = 0;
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

// After a `<` that starts no tag, marks the end after it. The text rule reads such a `<` only with
// a text character after the whitespace that follows it, so returns whether none follows.
static bool lone_less_than(TSLexer *lexer) {
  lexer->mark_end(lexer);
  while (is_ascii_space(lexer->lookahead) || lexer->lookahead == 0xA0) {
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
// A "{{" that the parser finds no end for, written with braces or references, does not end the
// run: the run up to it becomes the start of the text node that holds the "{{" and the rest.
static bool scan_text_run(Scanner *scanner, TSLexer *lexer, bool lone, const bool *valid_symbols) {
  TemplateLexer raw = {0};
  for (;;) {
    TemplateLexer before = raw;
    int32_t c = read_plain_text_character(&raw, lexer);
    if (c == '{') {
      if (read_character(&raw, IN_TEXT, lexer) == '{' &&
          scan_unclosed_start_after_text(scanner, lexer, raw, before, valid_symbols)) {
        return true;
      }
      break;
    }
    if (c == END_OF_TEXT) {
      break;
    }
    if (c == '<') {
      lone = lone_less_than(lexer) || lone;
    } else if (c == '@' || c == '&') {
      lone = true;
      lexer->mark_end(lexer);
    } else if (!is_ascii_space(c) && c != 0xA0) {
      lexer->mark_end(lexer);
    }
  }
  if (!lone) {
    return false;
  }
  lexer->result_symbol = TEXT_RUN;
  return true;
}

// Text that starts with `&`. A `&` that starts no character reference starts a text run. A
// reference is a token of its own, unless it is the first brace of a "{{".
static bool scan_text_at_ampersand(Scanner *scanner, TSLexer *lexer, const bool *valid_symbols) {
  advance(lexer);
  Reference reference = read_reference(lexer, false);
  if (reference.invalid) {
    lexer->mark_end(lexer);
    lexer->result_symbol = INVALID_EXPRESSION_CHARACTER;
    return true;
  }
  if (!reference.terminated) {
    lexer->mark_end(lexer);
    return scan_text_run(scanner, lexer, true, valid_symbols);
  }
  TemplateLexer raw = {0};
  return reference.character == '{' && valid_symbols[INTERPOLATION_START] &&
         read_character(&raw, IN_TEXT, lexer) == '{' &&
         scan_text_interpolation(scanner, lexer, raw, valid_symbols);
}

// Angular reads an attribute name up to a character that ends a name, and after a `[` only a
// newline ends it while brackets are open (_consumeAttributeName in lexer.ts). The name is a binding
// only when it ends with the closing delimiter and has a name inside (r3_template_transform.ts), so
// any other name that starts with `(` or `[` is a plain attribute name, and so is any name that
// starts with `)` or `]`.
static bool scan_unbound_attribute_name(TSLexer *lexer) {
  int32_t first = lexer->lookahead, second = 0, before_last = 0, last = 0;
  unsigned length = 0;
  int open_brackets = 0;
  while (!lexer->eof(lexer) && lexer->lookahead != 0) {
    int32_t c = lexer->lookahead;
    if (first == '[') {
      if (c == '[') {
        open_brackets++;
      } else if (c == ']') {
        open_brackets--;
      }
      if (open_brackets > 0 ? c == '\n' || c == '\r' : is_name_end(c)) {
        break;
      }
    } else if (is_name_end(c)) {
      break;
    }
    if (length == 1) {
      second = c;
    }
    before_last = last;
    last = c;
    length++;
    advance(lexer);
  }
  bool binding = first == '[' && second == '('
                     ? length > 4 && before_last == ')' && last == ']'
                     : (first == '[' || first == '(') && length > 2 &&
                           last == (first == '[' ? ']' : ')');
  if (binding) {
    return false;
  }
  lexer->mark_end(lexer);
  lexer->result_symbol = UNBOUND_ATTRIBUTE_NAME;
  return true;
}

// A code point as a byte to compare with a keyword. One above U+007F is in no keyword, whatever its
// low byte is: `ţlass` is not `class`.
static char keyword_byte(int32_t c) { return c < 0x80 ? (char)c : 0; }

// Reads one part of a bracketed binding name and returns its length. Angular takes any character
// into an attribute name, and a name that starts with `[` goes on to the end of the line while one
// of its brackets is open (_consumeAttributeName in ml_parser/lexer.ts). The scanner reads a name
// as a binding only when its closing bracket is its last character (scan_unbound_attribute_name),
// so a part ends before a `]`, `)` or `)]` that the end of the name follows. A `]` that closes a `[`
// of the same part is not that bracket. A part of a dotted name also ends before a `.` or `:`, but
// not while one of its brackets is open, so every part starts with none open: in `[a[.b] c]` the
// name is `a[.b] c`.
static unsigned scan_binding_name_part(TSLexer *lexer, bool dotted, char word[6]) {
  unsigned length = 0;
  int open_brackets = 0;
  lexer->mark_end(lexer);
  for (;;) {
    int32_t c = lexer->lookahead;
    if (lexer->eof(lexer) || c == 0 || c == '\r' || c == '\n' ||
        (dotted && open_brackets <= 0 && (c == '.' || c == ':'))) {
      return length;
    }
    advance(lexer);
    if (c == '[') {
      open_brackets++;
    } else if (c == ']') {
      open_brackets--;
    }
    if (c == ')' && lexer->lookahead == ']') {
      // `)]` ends the name of a two-way binding.
      advance(lexer);
      open_brackets--;
      if (lexer->eof(lexer) || is_name_end(lexer->lookahead)) {
        return length;
      }
      length++;
    } else if ((c == ')' || (c == ']' && open_brackets < 0)) &&
               (lexer->eof(lexer) || is_name_end(lexer->lookahead))) {
      return length;
    }
    if (length < 6) {
      word[length] = keyword_byte(c);
    }
    length++;
    lexer->mark_end(lexer);
  }
}

// The token that takes pending text: value text, the rest of textarea or title content after a
// "{{" without an end, or text. Text ends before a tag, a comment, a block outside the
// interpolation token, a '}' or the end of input, which other tokens read.
static bool take_pending(Scanner *scanner, TSLexer *lexer, const bool *valid_symbols,
                         PendingText pending) {
  if (valid_symbols[DOUBLE_QUOTED_VALUE_TEXT]) {
    return scan_attribute_value(scanner, lexer, IN_DOUBLE_QUOTED_VALUE, DOUBLE_QUOTED_VALUE_TEXT,
                                pending);
  }
  if (valid_symbols[SINGLE_QUOTED_VALUE_TEXT]) {
    return scan_attribute_value(scanner, lexer, IN_SINGLE_QUOTED_VALUE, SINGLE_QUOTED_VALUE_TEXT,
                                pending);
  }
  if (valid_symbols[UNQUOTED_VALUE_TEXT]) {
    return !(valid_symbols[UNQUOTED_VALUE_END] && is_unquoted_value_end(lexer->lookahead)) &&
           scan_attribute_value(scanner, lexer, IN_UNQUOTED_VALUE, UNQUOTED_VALUE_TEXT, pending);
  }
  if ((pending.kind != IN_INTERPOLATION_TOKEN && pending.kind != AFTER_UNCLOSED_START) ||
      !valid_symbols[INTERPOLATION_TEXT]) {
    return false;
  }
  bool escapable = in_escapable_raw_text(scanner, valid_symbols);
  // The text after a "{{" without an end stops at the end of its line (scan_unclosed_text).
  bool to_line_end =
      pending.kind == AFTER_UNCLOSED_START && pending.lexer.interpolation && !escapable;
  while ((is_ascii_space(lexer->lookahead) || lexer->lookahead == 0xA0) &&
         !(to_line_end && is_line_break(lexer->lookahead))) {
    skip(lexer);
  }
  lexer->mark_end(lexer);
  // A `&` in textarea or title content starts a token of its own, while style text decodes none.
  if (escapable) {
    return pending.kind == AFTER_UNCLOSED_START &&
           (lexer->lookahead != '&' || tag_content_type(array_back(&scanner->tags)) == STYLE) &&
           scan_escapable_raw_text(scanner, lexer, valid_symbols, true);
  }
  if (lexer->eof(lexer)) {
    return false;
  }
  bool text = false;
  int32_t c = lexer->lookahead;
  if (c == '<' || (c == '@' && !pending.lexer.interpolation)) {
    // The template lexer reads a '<' or '@' that starts no tag or block without changing its state.
    advance(lexer);
    if (c == '<' ? is_tag_start(lexer->lookahead) : block_follows(lexer)) {
      return false;
    }
    lexer->mark_end(lexer);
    text = true;
  }
  return scan_pending_text(scanner, lexer, pending, valid_symbols, text);
}

// The token after one that left pending text for it. Tree-sitter keeps the scanner's state only
// after a token the scanner returns, so when no token takes the text, an empty PENDING_END drops it
// before the internal lexer reads on. take_pending marks the end where it starts, and its readers
// move the mark only for a token they return, so PENDING_END stays empty.
static bool scan_pending(Scanner *scanner, TSLexer *lexer, const bool *valid_symbols,
                         PendingText pending) {
  if (!valid_symbols[RAW_TEXT] && take_pending(scanner, lexer, valid_symbols, pending)) {
    return true;
  }
  scanner->text = (PendingText){0};
  lexer->result_symbol = PENDING_END;
  return true;
}

#include "expression.h"

static bool scan(Scanner *scanner, TSLexer *lexer, const bool *valid_symbols) {
  // While the parser recovers from an error it asks for every token.
  bool in_error_recovery =
      valid_symbols[RAW_TEXT] && valid_symbols[START_TAG_NAME] && valid_symbols[END_TAG_NAME];

  // After a `{` given as BLOCK_START to a parser that recovers, the parser asks for fewer tokens
  // exactly when it took the `{`. An empty extra token keeps the answer, whatever token follows.
  if (scanner->block_start_pending) {
    scanner->block_start_pending = false;
    if (!in_error_recovery) {
      array_push(&scanner->tags, ((Tag){.type = CONTROL_FLOW}));
    }
    lexer->mark_end(lexer);
    lexer->result_symbol = PENDING_END;
    return true;
  }

  bool operand_follows = scanner->operand_follows;
  bool name_follows = scanner->name_follows;
  scanner->operand_follows = false;
  scanner->name_follows = false;
  PendingText pending = scanner->text;
  // Only AFTER_EXPRESSION lasts past the next token, up to the end of its interpolation.
  bool to_interpolation_end = pending.kind == AFTER_EXPRESSION && in_interpolation(scanner);
  if (pending.kind != NO_PENDING_TEXT && !to_interpolation_end) {
    scanner->text = (PendingText){0};
    return scan_pending(scanner, lexer, valid_symbols, pending);
  }

  bool closed_before_tag = scanner->closed_before_tag;
  scanner->closed_before_tag = false;

  // After an error token where a value starts, the parser skips it and asks for every token. An
  // empty name, which the state where the token stood takes, sends the parser back there. After a
  // keyword, that state then takes the empty name in the keyword's place.
  if ((operand_follows && in_error_recovery) || (name_follows && valid_symbols[EXPR_IDENTIFIER])) {
    lexer->mark_end(lexer);
    lexer->result_symbol = EXPR_IDENTIFIER;
    return true;
  }

  // A parser that recovers takes no empty token here, and one would lose what attr_mode says before
  // the parser is back at the `=` and asks for a value.
  bool after_value_end = scanner->attr_mode == ATTR_VALUE_ENDED;
  if (after_value_end) {
    scanner->attr_mode = ATTR_NONE;
    if (valid_symbols[AFTER_SPACED_EXPR_END] && !in_error_recovery) {
      lexer->result_symbol = AFTER_SPACED_EXPR_END;
      return true;
    }
  }

  // Where the parser asks for an unquoted value after a quoted one, it dropped the quoted value for
  // an error in it and went back to its `=`. Angular's lexer ends a value at its closing quote
  // whatever it holds (_consumeAttributeValue in ml_parser/lexer.ts), so the binding gets an empty
  // value here and what follows is the next attribute: in `[a]="1 +" [b]="c"`, `[b]` is a binding.
  if (valid_symbols[UNQUOTED_VALUE_START] && valid_symbols[EMPTY_QUOTED_STRING] &&
      !in_error_recovery &&
      (after_value_end || scanner->attr_mode == ATTR_DOUBLE_QUOTED ||
       scanner->attr_mode == ATTR_SINGLE_QUOTED)) {
    scanner->attr_mode = ATTR_NONE;
    lexer->mark_end(lexer);
    lexer->result_symbol = EMPTY_QUOTED_STRING;
    return true;
  }

  // Clear decoded attribute mode / after_word_op as soon as the parser returns to tag attributes or HTML content.
  if ((scanner->attr_mode != ATTR_NONE || scanner->after_word_op) && !valid_symbols[RAW_TEXT] &&
      (valid_symbols[TEXT_RUN] || valid_symbols[START_TAG_NAME] || valid_symbols[END_TAG_NAME] ||
       valid_symbols[UNBOUND_ATTRIBUTE_NAME] || valid_symbols[SELF_CLOSING_TAG_DELIMITER])) {
    scanner->attr_mode = ATTR_NONE;
    scanner->after_word_op = false;
    scanner->piece_is_ref = false;
    lexer->mark_end(lexer);
    lexer->result_symbol = PENDING_END;
    return true;
  }

  if (valid_symbols[RAW_TEXT] && !valid_symbols[START_TAG_NAME] &&
      !valid_symbols[END_TAG_NAME]) {
    return scan_raw_text(scanner, lexer);
  }

  if (valid_symbols[DECLARATION_TEXT] && !valid_symbols[START_TAG_NAME]) {
    return scan_declaration_text(lexer);
  }

  if (valid_symbols[TEMPLATE_CHARS] && !valid_symbols[RAW_TEXT]) {
    return scan_template_piece(scanner, lexer, valid_symbols, !in_decoded_expr(scanner));
  }

  if (valid_symbols[STRING_CHARS] && !valid_symbols[RAW_TEXT]) {
    if (scanner->piece_is_ref) {
      return scan_reference_string_piece(scanner, lexer);
    }
    return scan_plain_string_piece(scanner, lexer);
  }

  if (valid_symbols[DECODED_REGULAR_EXPRESSION_PATTERN] && !valid_symbols[RAW_TEXT]) {
    return scan_regular_expression_pattern(scanner, lexer);
  }

  // Not in a string or a template literal, whose escapes are valid there.
  if (valid_symbols[RAW_EXPRESSION_SPACE] && !valid_symbols[ESCAPE] &&
      is_expression_space(lexer->lookahead) && in_verbatim_interpolation(scanner) &&
      scan_raw_expression_space(lexer, valid_symbols)) {
    return true;
  }

  if (valid_symbols[EXPR_REGEX_CLOSE] && !valid_symbols[RAW_TEXT]) {
    // In style text of svg, the pattern of a regular expression ends before the "}}" that ends its
    // interpolation (scan_regular_expression_pattern), and the interpolation ends there.
    if (lexer->lookahead == '}' && in_interpolation(scanner)) {
      advance(lexer);
      return scan_interpolation_end(scanner, lexer, pending, in_verbatim_interpolation(scanner));
    }
    return scan_immediate_regex_close(scanner, lexer);
  }

  if (in_error_recovery && in_interpolation(scanner)) {
    return scan_interpolation_recovery(scanner, lexer, pending);
  }

  // Immediate canonical binding name tokens (no leading whitespace allowed).
  if ((!valid_symbols[RAW_TEXT] || in_error_recovery) && !lexer->eof(lexer) &&
      lexer->lookahead != 0) {
    if (!in_error_recovery && valid_symbols[CANONICAL_DOT] && lexer->lookahead == '.') {
      advance(lexer);
      lexer->mark_end(lexer);
      lexer->result_symbol = CANONICAL_DOT;
      return true;
    }
    if (!in_error_recovery && valid_symbols[CANONICAL_CLASS_NAME] &&
        !is_name_end(lexer->lookahead)) {
      while (!lexer->eof(lexer) && lexer->lookahead != 0 && !is_name_end(lexer->lookahead)) {
        advance(lexer);
      }
      lexer->mark_end(lexer);
      lexer->result_symbol = CANONICAL_CLASS_NAME;
      return true;
    }
    if (!in_error_recovery && valid_symbols[CANONICAL_STYLE_UNIT] &&
        !is_name_end(lexer->lookahead) && lexer->lookahead != '.') {
      int32_t first = lexer->lookahead;
      unsigned len = 0;
      while (!lexer->eof(lexer) && lexer->lookahead != 0 && !is_name_end(lexer->lookahead) &&
             lexer->lookahead != '.') {
        advance(lexer);
        len++;
      }
      lexer->mark_end(lexer);
      lexer->result_symbol =
          (len == 1 && first == ':' && valid_symbols[CANONICAL_COLON]) ? CANONICAL_COLON
                                                                       : CANONICAL_STYLE_UNIT;
      return true;
    }
    if (!in_error_recovery && valid_symbols[CANONICAL_COLON] && lexer->lookahead == ':') {
      advance(lexer);
      lexer->mark_end(lexer);
      lexer->result_symbol = CANONICAL_COLON;
      return true;
    }
    if (valid_symbols[CANONICAL_IDENTIFIER] && !is_name_end(lexer->lookahead) &&
        lexer->lookahead != '.' && lexer->lookahead != ':' &&
        (!in_error_recovery ||
         (lexer->lookahead != '[' && lexer->lookahead != ']' && lexer->lookahead != '{' &&
          lexer->lookahead != '}' && lexer->lookahead != '(' && lexer->lookahead != ')' &&
          lexer->lookahead != ',' && lexer->lookahead != ';'))) {
      char buf[6];
      unsigned len = 0;
      while (!lexer->eof(lexer) && lexer->lookahead != 0 && !is_name_end(lexer->lookahead) &&
             lexer->lookahead != '.' && lexer->lookahead != ':') {
        if (len < 6) {
          buf[len] = keyword_byte(lexer->lookahead);
        }
        advance(lexer);
        len++;
      }
      lexer->mark_end(lexer);
      if (!in_error_recovery && len == 5 && memcmp(buf, "style", 5) == 0 &&
          valid_symbols[BINDING_STYLE]) {
        lexer->result_symbol = BINDING_STYLE;
      } else if (!in_error_recovery && len == 5 && memcmp(buf, "class", 5) == 0 &&
                 valid_symbols[BINDING_CLASS]) {
        lexer->result_symbol = BINDING_CLASS;
      } else {
        lexer->result_symbol = CANONICAL_IDENTIFIER;
      }
      return true;
    }
  }

  // Angular's template lexer ends an unquoted value at the first character that ends a name
  // (_consumeAttributeValue), wherever that leaves the expression. Whitespace and a NUL character
  // there are an error of their own, so that no token after them goes on with the expression.
  if (!valid_symbols[RAW_TEXT] && scanner->attr_mode == ATTR_UNQUOTED &&
      is_unquoted_value_end(lexer->lookahead)) {
    lexer->mark_end(lexer);
    if (valid_symbols[EXPR_END]) {
      scanner->attr_mode = ATTR_NONE;
      lexer->result_symbol = EXPR_END;
      return true;
    }
    if (lexer->eof(lexer) || !(is_html_whitespace(lexer->lookahead) || lexer->lookahead == 0)) {
      return false;
    }
    while (!lexer->eof(lexer) && (is_html_whitespace(lexer->lookahead) || lexer->lookahead == 0)) {
      advance(lexer);
    }
    lexer->mark_end(lexer);
    lexer->result_symbol = INVALID_EXPRESSION_CHARACTER;
    return true;
  }

  if (valid_symbols[UNQUOTED_VALUE_END] && !valid_symbols[RAW_TEXT] &&
      is_unquoted_value_end(lexer->lookahead)) {
    return scan_unquoted_value_end(scanner, lexer);
  }

  if (valid_symbols[DOUBLE_QUOTED_VALUE_TEXT] && !valid_symbols[RAW_TEXT]) {
    return scan_attribute_value(scanner, lexer, IN_DOUBLE_QUOTED_VALUE, DOUBLE_QUOTED_VALUE_TEXT,
                                (PendingText){0});
  }

  if (valid_symbols[SINGLE_QUOTED_VALUE_TEXT] && !valid_symbols[RAW_TEXT]) {
    return scan_attribute_value(scanner, lexer, IN_SINGLE_QUOTED_VALUE, SINGLE_QUOTED_VALUE_TEXT,
                                (PendingText){0});
  }

  bool after_whitespace = false;
  // Angular closes a void element before anything that follows its start tag (_closeVoidElement and
  // isClosedByChild in ml_parser/parser.ts), except an ICU expansion, which it adds to the element,
  // and a doctype or a processing instruction, which its tree builder skips.
  if (valid_symbols[IMPLICIT_END_TAG] && !valid_symbols[RAW_TEXT] && void_element_open(scanner)) {
    lexer->mark_end(lexer);
    int32_t first = lexer->lookahead;
    if (first == '{' || first == '<') {
      advance(lexer);
      int32_t second = lexer->lookahead;
      if (first == '<' && second == '?') {
        return valid_symbols[PROCESSING_INSTRUCTION] && scan_processing_instruction(lexer);
      }
      if (first == '{' && second != '{') {
        return false;
      }
      if (first == '<' && second == '!') {
        advance(lexer);
        if (lexer->lookahead != '-' && lexer->lookahead != '[') {
          return false;
        }
      }
      // A start tag, `<` and an ASCII letter (_consumeTagOpen in ml_parser/lexer.ts), closes the
      // element as its parent.
      scanner->closed_before_tag = first == '<' && (second | 0x20) >= 'a' && (second | 0x20) <= 'z';
    }
    pop_tag(scanner);
    lexer->result_symbol = IMPLICIT_END_TAG;
    return true;
  }

  // U+00A0 is whitespace in the extras too, so a token after it, such as the `@` of a block, still
  // comes from this scanner.
  while (is_ascii_space(lexer->lookahead) || lexer->lookahead == 0xA0) {
    skip(lexer);
    after_whitespace = true;
  }

  if (valid_symbols[ICU_CASE_START] && !valid_symbols[RAW_TEXT] && lexer->lookahead == '{') {
    advance(lexer);
    array_push(&scanner->tags, ((Tag){.type = ICU_CASE}));
    lexer->result_symbol = ICU_CASE_START;
    return true;
  }

  // A parser that has just met an error in a block parameter, such as one without its `)`, gets the
  // `{` that starts the block too, and inserts the `)` when that lets it go on. Later in the
  // recovery it could take the `{` for a block whose `{` it took before, and the block's barrier
  // would be on the stack twice.
  bool recovering_block =
      in_error_recovery && !scanner->recovering && scanner->attr_mode == EXPR_RAW_BLOCK;
  if (valid_symbols[BLOCK_START] && (!valid_symbols[RAW_TEXT] || recovering_block) &&
      lexer->lookahead == '{') {
    advance(lexer);
    if (recovering_block) {
      scanner->block_start_pending = true;
    } else {
      array_push(&scanner->tags, ((Tag){.type = CONTROL_FLOW}));
    }
    lexer->result_symbol = BLOCK_START;
    return true;
  }

  // Bracketed binding name tokens (whitespace already skipped above).
  if (!valid_symbols[RAW_TEXT] &&
      (valid_symbols[CLASS_NAME] || valid_symbols[STYLE_UNIT] || valid_symbols[BINDING_IDENTIFIER])) {
    char word[6];
    unsigned length = scan_binding_name_part(lexer, !valid_symbols[CLASS_NAME], word);
    if (length > 0) {
      bool word5 = length == 5 && !valid_symbols[CLASS_NAME] && !valid_symbols[STYLE_UNIT];
      lexer->result_symbol =
          valid_symbols[CLASS_NAME]   ? CLASS_NAME
          : valid_symbols[STYLE_UNIT] ? STYLE_UNIT
          : word5 && memcmp(word, "style", 5) == 0 && valid_symbols[BINDING_STYLE] ? BINDING_STYLE
          : word5 && memcmp(word, "class", 5) == 0 && valid_symbols[BINDING_CLASS] ? BINDING_CLASS
                                                                                   : BINDING_IDENTIFIER;
      return true;
    }
    if (valid_symbols[CLASS_NAME]) {
      return false;
    }
  }

  if (valid_symbols[UNBOUND_ATTRIBUTE_NAME] && !valid_symbols[RAW_TEXT] &&
      !valid_symbols[UNQUOTED_VALUE_START] && after_whitespace && lexer->lookahead == ':') {
    return scan_invalid_attribute_name(lexer);
  }

  // Right after a binding's closing bracket, a `)` or `]` would go on with that binding's name, so
  // it starts a name only after whitespace.
  if (valid_symbols[UNBOUND_ATTRIBUTE_NAME] && !valid_symbols[RAW_TEXT] &&
      !valid_symbols[UNQUOTED_VALUE_START] &&
      (lexer->lookahead == '(' || lexer->lookahead == '[' ||
       (after_whitespace && (lexer->lookahead == ')' || lexer->lookahead == ']')))) {
    return scan_unbound_attribute_name(lexer);
  }

  // An `=` followed by a character that ends a name has an empty value (_consumeAttributeValue and
  // isNameEnd in packages/compiler/src/ml_parser/lexer.ts).
  if (valid_symbols[EMPTY_ATTRIBUTE_VALUE] && !valid_symbols[RAW_TEXT] &&
      (lexer->eof(lexer) || lexer->lookahead == '>' || lexer->lookahead == '/' ||
       lexer->lookahead == '<' || lexer->lookahead == '=')) {
    lexer->result_symbol = EMPTY_ATTRIBUTE_VALUE;
    return true;
  }

  if (in_escapable_raw_text(scanner, valid_symbols)) {
    return scan_escapable_raw_text(scanner, lexer, valid_symbols, false);
  }

  if (valid_symbols[UNQUOTED_VALUE_START] && !valid_symbols[RAW_TEXT] &&
      !is_unquoted_value_end(lexer->lookahead)) {
    scanner->attr_mode = ATTR_UNQUOTED;
    lexer->result_symbol = UNQUOTED_VALUE_START;
    return true;
  }

  if (valid_symbols[UNQUOTED_VALUE_TEXT] && !valid_symbols[RAW_TEXT]) {
    // Before the first part, Angular skips whitespace after the `=`, U+00A0 included
    // (_consumeAttribute in packages/compiler/src/ml_parser/lexer.ts).
    while (!valid_symbols[UNQUOTED_VALUE_END] && is_html_whitespace(lexer->lookahead)) {
      skip(lexer);
    }
    return scan_attribute_value(scanner, lexer, IN_UNQUOTED_VALUE, UNQUOTED_VALUE_TEXT,
                                (PendingText){0});
  }

  if (((lexer->lookahead == '"' && valid_symbols[DOUBLE_QUOTED_BINDING_START]) ||
       (lexer->lookahead == '\'' && valid_symbols[SINGLE_QUOTED_BINDING_START])) &&
      !valid_symbols[RAW_TEXT]) {
    return scan_quoted_binding_start(scanner, lexer, valid_symbols);
  }

  if (((lexer->lookahead == '"' && valid_symbols[DOUBLE_QUOTED_STRUCTURAL_START]) ||
       (lexer->lookahead == '\'' && valid_symbols[SINGLE_QUOTED_STRUCTURAL_START])) &&
      !valid_symbols[RAW_TEXT]) {
    return scan_quoted_structural_start(scanner, lexer, valid_symbols);
  }

  // Unified expression token scanner (handles both raw and decoded expressions).
  if (!valid_symbols[RAW_TEXT] && !valid_symbols[TEXT_RUN] && !valid_symbols[START_TAG_NAME] &&
      !valid_symbols[END_TAG_NAME] && !valid_symbols[SELF_CLOSING_TAG_DELIMITER] &&
      !(lexer->lookahead == '@' && valid_symbols[CONTROL_FLOW_START]) &&
      (any_expr_token_valid(valid_symbols) ||
       (in_decoded_expr(scanner) && valid_symbols[RAW_EXPRESSION_SPACE]))) {
    bool ok = scan_expression_token(scanner, lexer, pending, after_whitespace, valid_symbols);
    if (ok && lexer->result_symbol != RAW_EXPRESSION_SPACE && lexer->result_symbol != COMMENT) {
      TSSymbol s = lexer->result_symbol;
      scanner->after_word_op =
          (s == EXPR_IN || s == EXPR_INSTANCEOF || s == EXPR_TYPEOF || s == EXPR_VOID);
      if (s == EXPR_LET && scanner->attr_mode == EXPR_RAW_BLOCK) {
        scanner->attr_mode = EXPR_RAW_NO_COMMENT;
      } else if ((s == EXPR_WHEN || s == EXPR_TRACK) &&
                 scanner->attr_mode == EXPR_RAW_NO_COMMENT) {
        scanner->attr_mode = EXPR_RAW_BLOCK;
      }
    }
    return ok;
  }

  // Text that starts with `<`, `@` or `&` comes through the switch.
  if (valid_symbols[TEXT_RUN] && !valid_symbols[RAW_TEXT] && lexer->lookahead != '<' &&
      lexer->lookahead != '@' && lexer->lookahead != '&' && lexer->lookahead != '\0' &&
      lexer->lookahead != '{' && lexer->lookahead != '}') {
    return scan_text_run(scanner, lexer, false, valid_symbols);
  }

  switch (lexer->lookahead) {
  case '<':
    lexer->mark_end(lexer);
    advance(lexer);

    if (lexer->lookahead == '!') {
      advance(lexer);
      return scan_markup_declaration(lexer, valid_symbols);
    }

    if (lexer->lookahead == '?' && valid_symbols[PROCESSING_INSTRUCTION]) {
      return scan_processing_instruction(lexer);
    }

    if (valid_symbols[TEXT_RUN] && !valid_symbols[RAW_TEXT] &&
        !((lexer->lookahead | 0x20) >= 'a' && (lexer->lookahead | 0x20) <= 'z') &&
        lexer->lookahead != '/' && lexer->lookahead != '?') {
      return scan_text_run(scanner, lexer, lone_less_than(lexer), valid_symbols);
    }

    if (valid_symbols[IMPLICIT_END_TAG]) {
      return scan_implicit_end_tag(scanner, lexer, closed_before_tag);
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
    if (valid_symbols[IMPLICIT_END_TAG] && can_implicit_end(scanner)) {
      return scan_implicit_end_tag(scanner, lexer, closed_before_tag);
    }
    break;

  case '/':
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
    if (valid_symbols[IMPLICIT_END_TAG] && !valid_symbols[RAW_TEXT] && scanner->tags.size > 0) {
      // Outside an interpolation, a `}` closes open elements inside a block/ICU case via
      // IMPLICIT_END_TAG, and finally pops the block's CONTROL_FLOW or ICU_CASE barrier via the
      // trailing optional($._implicit_end_tag) right before '}'. The `}` of a block is an error
      // when it closes an element that its parent does not close (_consumeBlockClose in
      // ml_parser/parser.ts). An ICU case has a tree builder of its own, which reports none.
      lexer->result_symbol = IMPLICIT_END_TAG;
      if (can_implicit_end(scanner) && !closed_by_parent(scanner, scanner->tags.size - 1)) {
        unsigned below = scanner->tags.size - 1;
        while (below > 0 && scanner->tags.contents[below].type != ICU_CASE &&
               scanner->tags.contents[below].type != CONTROL_FLOW) {
          below--;
        }
        // Right after a recovery the element can be one whose start tag the parser dropped, and the
        // `}` then closes none, so that the block's barrier stays in step with the parser.
        if (scanner->tags.contents[below].type == CONTROL_FLOW && !in_interpolation(scanner) &&
            !scanner->recovering) {
          // The `}` still closes the element, so the rest of the template keeps its tree.
          lexer->result_symbol = BLOCK_CLOSED_END_TAG;
        } else if (scanner->tags.contents[below].type != ICU_CASE) {
          return false;
        }
      }
      pop_tag(scanner);
      return true;
    }
    break;

  case '&':
    if (valid_symbols[TEXT_RUN] && !valid_symbols[RAW_TEXT]) {
      return scan_text_at_ampersand(scanner, lexer, valid_symbols);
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
      unsigned length;
      int block = block_name_follows(lexer, &length);
      if (block != NO_BLOCK) {
        if (block_name_is_broken(lexer, block, length)) {
          lexer->result_symbol = INVALID_EXPRESSION_CHARACTER;
          return true;
        }
        scanner->attr_mode = block == BLOCK_LET     ? EXPR_RAW_LET
                             : block == BLOCK_ERROR ? EXPR_RAW_NO_COMMENT
                                                    : EXPR_RAW_BLOCK;
        return true;
      }
      if (valid_symbols[TEXT_RUN] && !valid_symbols[RAW_TEXT]) {
        lexer->mark_end(lexer);
        return scan_text_run(scanner, lexer, true, valid_symbols);
      }
      return false;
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
      return valid_symbols[START_TAG_NAME]
                 ? scan_start_tag_name(scanner, lexer)
                 : scan_end_tag_name(scanner, lexer, closed_before_tag);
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
  bool recovering =
      valid_symbols[RAW_TEXT] && valid_symbols[START_TAG_NAME] && valid_symbols[END_TAG_NAME];
  if (!scan(scanner, lexer, valid_symbols)) {
    return false;
  }
  scanner->recovering = recovering;
  if (lexer->result_symbol == INTERPOLATION_START) {
    scanner->in_backticks = false;
  } else if (lexer->result_symbol == EXPR_BACKTICK && in_interpolation(scanner)) {
    scanner->in_backticks = !scanner->in_backticks;
  }
  return true;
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
