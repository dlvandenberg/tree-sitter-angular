/**
 * @file Angular Grammar for tree-sitter
 * @author Dennis van den Berg <dennis@vdberg.dev>
 * @license MIT
 */

/* eslint-disable-next-line spaced-comment */
/// <reference types="tree-sitter-cli/dsl" />

const HTML = require('tree-sitter-html/grammar');

// Helpers for external tokens aliased to their anonymous spellings.
const LPAREN = ($) => alias($._expr_lparen, '(');
const LBRACK = ($) => alias($._expr_lbrack, '[');
const LBRACE = ($) => alias($._expr_lbrace, '{');
// Closing/separator delimiters stay internal so LR(1) states across expression contexts merge;
// expressions accept their single-character reference forms, while raw block/let/ICU headers use
// plain literals directly.
const RPAREN_TOK = token(/\)|&#0*41([a-fA-F][0-9a-fA-F]*)?;|&#[xX]0*29;|&rpar;/);
const RBRACK_TOK = token(/\]|&#0*93([a-fA-F][0-9a-fA-F]*)?;|&#[xX]0*5[dD];|&(rbrack|rsqb);/);
const RBRACE_TOK = token(/\}|&#0*125([a-fA-F][0-9a-fA-F]*)?;|&#[xX]0*7[dD];|&(rbrace|rcub);/);
const COMMA_TOK = token(/,|&#0*44([a-fA-F][0-9a-fA-F]*)?;|&#[xX]0*2[cC];|&comma;/);
const COLON_WS_REF =
  '&#0*(0|1|2|3|4|5|6|7|8|9|10|11|12|13|14|15|16|17|18|19|20|21|22|23|24|25|26|27|28|29|30|31|32|160)([a-fA-F][0-9a-fA-F]*)?;|' +
  '&#[xX]0*(0|1|2|3|4|5|6|7|8|9|[aA]|[bB]|[cC]|[dD]|[eE]|[fF]|1[0-9a-fA-F]|20|[aA]0);|' +
  '&(Tab|NewLine|NonBreakingSpace|nbsp);';
const COLON_WS_PREFIX = `(${COLON_WS_REF}|[\\x00-\\x08])([\\x00-\\x20\\xA0]|${COLON_WS_REF})*`;
const COLON_TOK = token(
  new RegExp(`(${COLON_WS_PREFIX})?(:|&#0*58([a-fA-F][0-9a-fA-F]*)?;|&#[xX]0*3[aA];|&colon;)`),
);
const SEMI_TOK = token(/;|&#0*59([a-fA-F][0-9a-fA-F]*)?;|&#[xX]0*3[bB];|&semi;/);
const RPAREN = () => alias(RPAREN_TOK, ')');
const RBRACK = () => alias(RBRACK_TOK, ']');
const RBRACE = () => alias(RBRACE_TOK, '}');
const COMMA = () => alias(COMMA_TOK, ',');
const COLON = () => alias(COLON_TOK, ':');
const SEMI = () => alias(SEMI_TOK, ';');
const ASSIGN = ($) => alias($._expr_assign, '=');
const DOT = ($) => alias($._expr_dot, '.');
const PLUS = ($) => alias($._expr_plus, '+');
const MINUS = ($) => alias($._expr_minus, '-');
const SLASH = ($) => alias($._expr_slash, '/');
const BANG = ($) => alias($._expr_bang, '!');
const QMARK = ($) => alias($._expr_qmark, '?');
const QDOT = ($) => alias($._expr_qdot, '?.');
const QQ = ($) => alias($._expr_qq, '??');
const OR = ($) => alias($._expr_or, '||');
const AND = ($) => alias($._expr_and, '&&');
const PIPE = ($) => alias($._expr_pipe, '|');
const ARROW = ($) => alias($._expr_arrow, '=>');
const SPREAD = ($) => alias($._expr_spread, '...');
const BACKTICK = ($) => alias($._expr_backtick, '`');
const TPL_SUB = ($) => alias($._expr_template_sub, '${');
const RE_CLOSE = ($) => alias($._expr_regex_close, '/');

const PREC = {
  PIPE_ARGUMENT: -2,
  ASSIGN: 1,
  CALL: 1,
  ALIAS: 2,
  ARROW: 2,
  TERNARY: 3,
  PIPE: 4,
  OR: 5,
  AND: 6,
  NULLISH: 7,
  EQUALITY: 8,
  RELATIONAL: 9,
  ADDITIVE: 10,
  MULTIPLICATIVE: 11,
  EXPONENT: 12,
  UNARY: 13,
  POSTFIX: 14,
  MEMBER: 15,
};

// A character of a block parameter comment outside parentheses: anything but `;`, a parenthesis,
// a backslash or a quote, an escaped character, or a quoted string.
const BLOCK_PARAMETER_COMMENT_CHARACTER = [
  /[^;()'"`\\]/,
  /\\[\s\S]/,
  /'([^'\\]|\\[\s\S])*'/,
  /"([^"\\]|\\[\s\S])*"/,
  /`([^`\\]|\\[\s\S])*`/,
]
  .map((pattern) => pattern.source)
  .join('|');

// A character of a `@let` comment: anything but `;` or a quote, or a quoted string.
const LET_COMMENT_CHARACTER = [
  /[^;'"`]/,
  /'([^'\\]|\\[\s\S])*'/,
  /"([^"\\]|\\[\s\S])*"/,
  /`([^`\\]|\\[\s\S])*`/,
]
  .map((pattern) => pattern.source)
  .join('|');

module.exports = grammar(HTML, {
  name: 'angular',

  // Angular's HTML lexer also skips U+00A0 and the control characters below a space between
  // attributes (chars.isWhitespace). Text that starts with one still starts there.
  extras: ($) => [$.comment, /[\t-\x20\xA0]+/, $._pending_end, $._raw_expression_space],

  conflicts: ($) => [
    [$.arrow_function_parameters, $._primitive],
  ],

  externals: ($, original) =>
    original.concat([
      $._interpolation_start,
      $._interpolation_end,
      $._control_flow_start,
      $._empty_quoted_string,
      $._interpolation_comment,
      $._interpolation_text,
      $._unclosed_interpolation_start,
      $._reference_string_start,
      $.template_chars,
      $._unquoted_value_start,
      $._unquoted_value_end,
      $._double_quoted_binding_start,
      $._single_quoted_binding_start,
      $._empty_attribute_value,
      $._double_quoted_value_text,
      $._single_quoted_value_text,
      $._unquoted_value_text,
      $._brace_before_entity,
      $._escapable_raw_text,
      $._text_run,
      $._after_nul,
      $._reference_string_chars,
      $._reference_string_end,
      $._escape,
      $._decoded_regular_expression_pattern,
      $._unbound_attribute_name,
      $._pending_end,
      $._icu_case_start,
      $._icu_case_end,
      $.cdata,
      $._declaration_text,
      $.processing_instruction,
      $._raw_interpolation_start,
      $._raw_expression_space,
      $._raw_empty_expression,
      $._double_quoted_structural_start,
      $._single_quoted_structural_start,
      $._binding_comment_dq,
      $._binding_comment_sq,
      $._string_start_dq,
      $._string_start_sq,
      $._string_chars,
      $._string_end_dq,
      $._string_end_sq,
      $._expr_eq2,
      $._expr_eq3,
      $._expr_neq,
      $._expr_neq2,
      $._expr_lt,
      $._expr_le,
      $._expr_gt,
      $._expr_ge,
      $._expr_star,
      $._expr_percent,
      $._expr_exp_op,
      $._expr_comp_assign_op,
      $._expr_update_op,
      $._expr_plus,
      $._expr_minus,
      $._expr_slash,
      $._expr_bang,
      $._expr_qmark,
      $._expr_qdot,
      $._expr_qq,
      $._expr_or,
      $._expr_and,
      $._expr_pipe,
      $._expr_assign,
      $._expr_arrow,
      $._expr_dot,
      $._expr_spread,
      $._expr_lparen,
      $._expr_lbrack,
      $._expr_lbrace,
      $._expr_backtick,
      $._expr_template_sub,
      $._expr_regex_close,
      $.regular_expression_flags,
      $._expr_in,
      $._expr_instanceof,
      $._expr_typeof,
      $._expr_void,
      $._expr_as,
      $._expr_let,
      $._expr_then,
      $._expr_else,
      $._expr_context,
      $._expr_when,
      $.identifier,
      $.number,
      $._expr_hyphenated_key,
      $._expr_template_binding_key,
    ]),

  rules: {
    // ---------- Root ---------
    _node: ($, original) =>
      choice(
        alias($._text_run, $.text),
        prec(1, $.icu_expression),
        $._after_nul,
        prec(1, $.interpolation),
        prec(1, alias($._raw_interpolation, $.interpolation)),
        alias($._unclosed_interpolation, $.text),
        alias($._interpolation_text, $.text),
        prec(1, $._any_statement),
        alias($._escapable_raw_text, $.text),
        original,
        $.processing_instruction,
        $.cdata,
      ),

    // Angular makes an entity only when `;` ends it (_consumeEntity), so `&amp` without one is text.
    entity: (_) => /&(#[xX][0-9a-fA-F]+|#[0-9][0-9a-fA-F]*|[A-Za-z][A-Za-z0-9]*);/,

    // Angular reads `<!` followed by anything but `[` or `-` up to the first `>` as a doctype
    // (tokenize and _consumeDocType in ml_parser/lexer.ts). The scanner reads the text, so that a
    // NUL character in it is a character as in Angular, where the grammar's own lexer stops.
    doctype: ($) => seq('<!', optional($._declaration_text), '>'),

    // ---------- Overrides ----------
    attribute_name: (_) => /[^<>\*\[\]\(\)"'=\/\t-\x20\xA0][^<>"'=\/\t-\x20\xA0]*/,
    // Angular reads `<` as text unless an ASCII letter, `/`, `!` or `?` follows it (_isTagStart),
    // and `>` as text everywhere.
    text: (_) => {
      const char = /[^<@{}&\s]|<([^a-zA-Z\/!?<@{}&\s]|\s+[^<@{}&\s])/.source;
      return new RegExp(`(${char})(\\s*(${char}))*|&|@`);
    },

    start_tag: ($) => seq('<', alias($._start_tag_name, $.tag_name), repeat($._tag_member), '>'),
    script_start_tag: ($) =>
      seq('<', alias($._script_start_tag_name, $.tag_name), repeat($._tag_member), '>'),
    style_start_tag: ($) =>
      seq('<', alias($._style_start_tag_name, $.tag_name), repeat($._tag_member), '>'),
    self_closing_tag: ($) =>
      seq('<', alias($._start_tag_name, $.tag_name), repeat($._tag_member), '/>'),
    _tag_member: ($) =>
      choice($.attribute, alias($._tag_comment, $.comment), alias($._unnamed_attribute, $.attribute)),
    // An `=` after a name continues that attribute, so the `=` of a nameless one ranks lower.
    _unnamed_attribute: ($) => seq(alias(token(prec(-1, '=')), '='), $._attribute_value),
    // _consumeAttributeValue: a quoted value, or an unquoted one up to isNameEnd, which may be empty.
    _attribute_value: ($) =>
      choice($._unquoted_attribute_value, $.quoted_attribute_value, $._empty_attribute_value),
    attribute_value: (_) => /[^<>"'=\/\t-\x20\xA0]+/,
    _tag_comment: (_) =>
      token(prec(1, choice(seq('//', /[^\r\n]*/), seq('/*', /[^*]*\*+([^/*][^*]*\*+)*/, '/')))),

    // ----------- Statement block --------
    statement_block: ($) => prec.right(seq('{', repeat($._node), '}')),

    // ---------- Statements ----------
    _any_statement: ($) =>
      choice(
        $.if_statement,
        $.for_statement,
        $.defer_statement,
        $.content_statement,
        $.switch_statement,
        $.let_statement,
        $.boundary_statement,
        $._alternative_statement,
      ),

    _alternative_statement: ($) =>
      choice(
        field('alternative', $.else_statement),
        field('alternative_condition', $.else_if_statement),
        field('empty', $.empty_statement),
        field('placeholder', $.placeholder_statement),
        field('loading', $.loading_statement),
        field('error', $.error_statement),
      ),

    // ---------- Let Statement ----------

    let_statement: ($) =>
      prec.right(
        seq(
          alias($._control_flow_start, '@'),
          alias('let', $.control_keyword),
          alias($._let_assignment, $.assignment_expression),
          optional(alias($._let_comment, $.comment)),
          ';',
        ),
      ),

    // ---------- Content Statement ----------

    content_statement: ($) =>
      seq(
        alias($._control_flow_start, '@'),
        alias('content', $.control_keyword),
        LPAREN($),
        repeat(';'),
        field('name', $.identifier),
        repeat(choice(';', field('reference', $.content_reference))),
        ')',
        field('body', $.statement_block),
      ),

    content_reference: ($) =>
      seq(
        ';',
        alias($._expr_let, $.special_keyword),
        $.identifier,
        repeat(seq(',', $.identifier)),
      ),

    // ---------- Switch Statement ----------
    //
    switch_statement: ($) =>
      prec.right(seq($._switch_start_expression, $._switch_body_expression)),

    _switch_start_expression: ($) =>
      seq(alias($._control_flow_start, '@'), alias('switch', $.control_keyword)),

    _switch_body_expression: ($) =>
      prec.left(
        seq(
          LPAREN($),
          repeat(';'),
          field('value', $._any_expression),
          optional(alias($._block_parameter_comment, $.comment)),
          repeat(';'),
          ')',
          field('body', $.switch_body),
        ),
      ),

    switch_body: ($) =>
      seq('{', repeat(choice($.case_statement, $.default_statement)), '}'),

    case_statement: ($) =>
      seq(
        alias($._control_flow_start, '@'),
        alias('case', $.control_keyword),
        LPAREN($),
        repeat(';'),
        field('value', $._any_expression),
        optional(alias($._block_parameter_comment, $.comment)),
        repeat(';'),
        ')',
        optional(field('body', $.statement_block)),
      ),

    default_statement: ($) =>
      seq(
        alias($._control_flow_start, '@'),
        alias('default', $.control_keyword),
        choice(
          // A header without a body shares the next case's body (_consumeBlockStart in lexer.ts).
          seq(optional(seq(LPAREN($), repeat(';'), ')')), optional(field('body', $.statement_block))),
          seq(
            alias('never', $.special_keyword),
            optional(
              seq(
                LPAREN($),
                optional($._default_never_parameter),
                repeat(seq(';', optional($._default_never_parameter))),
                ')',
              ),
            ),
            ';',
          ),
        ),
      ),

    _default_never_parameter: ($) =>
      choice(
        seq(field('value', $._any_expression), optional(alias($._block_parameter_comment, $.comment))),
        alias($._block_parameter_comment, $.comment),
      ),

    // ---------- Defer Statement ----------

    defer_statement: ($) =>
      prec.right(
        seq(
          alias($._control_flow_start, '@'),
          alias('defer', $.control_keyword),
          optional($.defer_trigger),
          field('body', $.statement_block),
        ),
      ),

    placeholder_statement: ($) =>
      prec.right(
        seq(
          alias($._control_flow_start, '@'),
          alias('placeholder', $.control_keyword),
          optional($.placeholder_minimum),
          field('body', $.statement_block),
        ),
      ),

    loading_statement: ($) =>
      prec.right(
        seq(
          alias($._control_flow_start, '@'),
          alias('loading', $.control_keyword),
          optional($.loading_condition),
          field('body', $.statement_block),
        ),
      ),

    error_statement: ($) =>
      seq(
        alias($._control_flow_start, '@'),
        alias('error', $.control_keyword),
        optional($.error_parameters),
        field('body', $.statement_block),
      ),

    defer_trigger: ($) => {
      const parameter = choice(
        field('condition', $.defer_trigger_condition),
        seq(alias('name', $.special_keyword), field('name', $.identifier)),
      );
      return seq(LPAREN($), optional(parameter), repeat(seq(';', optional(parameter))), ')');
    },

    placeholder_minimum: ($) => {
      const parameter = field('minimum', $.timed_expression);
      return seq(LPAREN($), optional(parameter), repeat(seq(';', optional(parameter))), ')');
    },

    loading_condition: ($) => {
      const parameter = field('condition', $.timed_expression);
      return seq(LPAREN($), optional(parameter), repeat(seq(';', optional(parameter))), ')');
    },

    defer_trigger_condition: ($) =>
      choice(
        seq(
          optional(
            choice(
              alias('prefetch', $.prefetch_keyword),
              alias('hydrate', $.hydrate_keyword),
            ),
          ),
          choice(
            seq(
              alias($._expr_when, $.special_keyword),
              field('trigger', $._any_expression),
              optional(alias($._block_parameter_comment, $.comment)),
            ),
            seq(
              alias('on', $.special_keyword),
              field('trigger', $._on_trigger),
              repeat(seq(',', field('trigger', $._on_trigger))),
            ),
          ),
        ),
        seq(alias('hydrate', $.hydrate_keyword), alias('never', $.special_keyword)),
      ),

    timed_expression: ($) =>
      seq(
        alias(choice('after', 'minimum'), $.special_keyword),
        field('value', $.number),
        optional($.unit),
      ),

    // ---------- Boundary Statement ----------

    boundary_statement: ($) =>
      seq(
        alias($._control_flow_start, '@'),
        alias('boundary', $.control_keyword),
        field('body', $.statement_block),
      ),

    error_parameters: ($) =>
      seq(
        LPAREN($),
        optional($._error_parameter),
        repeat(seq(';', optional($._error_parameter))),
        ')',
      ),

    _error_parameter: ($) =>
      choice(
        seq(
          alias($._expr_when, $.special_keyword),
          field('condition', $._any_expression),
          optional(alias($._block_parameter_comment, $.comment)),
        ),
        seq(
          optional(alias($._expr_let, $.special_keyword)),
          field('alias', choice($.assignment_expression, $.identifier)),
          repeat(seq(',', field('alias', choice($.assignment_expression, $.identifier)))),
        ),
      ),

    // ---------- For Statement ----------
    for_statement: ($) =>
      prec.right(seq($._for_start_expression, $._for_body_expression)),

    _for_start_expression: ($) =>
      seq(alias($._control_flow_start, '@'), alias('for', $.control_keyword)),

    _for_body_expression: ($) =>
      prec.left(
        seq(
          LPAREN($),
          repeat(';'),
          field('declaration', $.for_declaration),
          ')',
          field('body', $.statement_block),
        ),
      ),

    empty_statement: ($) =>
      seq(
        alias($._control_flow_start, '@'),
        alias('empty', $.control_keyword),
        field('body', $.statement_block),
      ),

    for_declaration: ($) =>
      seq(
        $._for_of,
        optional(alias($._block_parameter_comment, $.comment)),
        repeat(choice(';', field('reference', $.for_reference))),
        ';',
        alias('track', $.special_keyword),
        field('track', $._any_expression),
        optional(alias($._block_parameter_comment, $.comment)),
        repeat(choice(';', field('reference', $.for_reference))),
      ),

    for_reference: ($) =>
      seq(
        ';',
        alias($._expr_let, $.special_keyword),
        field('alias', $.assignment_expression),
        repeat(seq(',', field('alias', $.assignment_expression))),
      ),

    _for_of: ($) =>
      choice(
        seq(
          field('name', $.identifier),
          alias('of', $.special_keyword),
          field('value', $._any_expression),
        ),
        seq(LPAREN($), $._for_of, ')'),
      ),

    // ---------- If Statement ----------
    if_statement: ($) => prec.right(seq($._if_start_expression, $._if_body_expression)),

    else_if_statement: ($) =>
      prec.right(seq($._else_if_start_expression, $._if_body_expression)),

    else_statement: ($) =>
      prec.right(
        seq(
          alias($._control_flow_start, '@'),
          alias('else', $.control_keyword),
          $.statement_block,
        ),
      ),

    _if_start_expression: ($) =>
      seq(alias($._control_flow_start, '@'), alias('if', $.control_keyword)),

    _else_if_start_expression: ($) =>
      seq(
        alias($._control_flow_start, '@'),
        alias('else', $.control_keyword),
        alias('if', $.control_keyword),
      ),

    _if_body_expression: ($) =>
      prec.left(
        seq(
          LPAREN($),
          repeat(';'),
          field('condition', $.if_condition),
          repeat(choice(';', field('reference', $.if_reference))),
          ')',
          field('consequence', $.statement_block),
        ),
      ),

    if_condition: ($) =>
      prec.right(
        PREC.CALL,
        seq($._any_expression, optional(alias($._block_parameter_comment, $.comment))),
      ),
    if_reference: ($) => seq(';', alias($._expr_as, $.special_keyword), $.identifier),

    // Angular ends a block parameter at a `;` or an unbalanced `)` outside quotes, and skips the
    // character after a backslash (_consumeBlockParameters). Its expression parser drops everything
    // after `//` (_stripComments), so a comment runs to the end of its parameter. Each parenthesis is
    // a token of its own, so the parser balances them at any depth. The tokens are hidden, so queries
    // for `(` and `)` don't reach inside the comment.
    _block_parameter_comment: ($) =>
      seq(
        $._block_parameter_comment_start,
        repeat(choice($._block_parameter_comment_text, $._block_parameter_comment_group)),
      ),
    _block_parameter_comment_group: ($) =>
      seq(
        $._block_parameter_comment_open,
        repeat(choice($._block_parameter_comment_text, $._block_parameter_comment_group)),
        $._block_parameter_comment_close,
      ),
    _block_parameter_comment_start: (_) =>
      token(new RegExp(`//(${BLOCK_PARAMETER_COMMENT_CHARACTER})*`)),
    _block_parameter_comment_open: (_) => token.immediate(/\(/),
    _block_parameter_comment_close: (_) => token.immediate(/\)/),
    _block_parameter_comment_text: (_) =>
      token.immediate(new RegExp(`(${BLOCK_PARAMETER_COMMENT_CHARACTER})+`)),

    // A `@let` value ends at the first `;` outside quotes, where a backslash in quotes skips the
    // character after it (_attemptUntilIgnoreQuotes in packages/compiler/src/ml_parser/lexer.ts),
    // so a comment runs to that `;`.
    _let_comment: (_) => token(new RegExp(`//(${LET_COMMENT_CHARACTER})*`)),
    // The switch value of an ICU ends at the first `,` (_consumeExpansionFormStart), so a comment
    // runs to that `,`.
    _icu_comment: (_) => token(/\/\/[^,]*/),

    // -------- ICU expressions ---------
    icu_expression: ($) =>
      seq(
        '{',
        $._any_expression,
        optional(alias($._icu_comment, $.comment)),
        ',',
        optional($.icu_clause),
        ',',
        repeat($.icu_case),
        '}',
      ),

    // Angular reads the type as all the text up to the next comma (_consumeExpansionFormStart in
    // lexer.ts), so selectordinal and any other word is a type. A brace ends the type here.
    icu_clause: () => /[^,{}\s]([^,{}]*[^,{}\s])?/,

    // Angular builds the nodes of each case with a new tree builder (_parseExpansionCase in
    // ml_parser/parser.ts), so the scanner marks where a case starts and ends.
    icu_case: ($) =>
      seq(
        $.icu_category,
        alias($._icu_case_start, '{'),
        repeat($._node),
        alias($._icu_case_end, '}'),
      ),

    icu_category: () => /[^{}\s]([^{}]*[^{}\s])?/i,

    // ---------- Interpolation ---------
    interpolation: ($) =>
      seq(
        alias($._interpolation_start, '{{'),
        $._any_expression,
        optional(alias($._interpolation_comment, $.comment)),
        alias($._interpolation_end, '}}'),
      ),

    // An interpolation in the text of a style element in svg or math. Angular reads that text as
    // written and finds the interpolations in it (preparseElement in
    // template_parser/template_preparser.ts), so the expression reads references as written, as a
    // block parameter does (decodeReferences). The text keeps the control characters below a space,
    // NUL too, and the expression lexer skips them (_raw_expression_space). An expression of nothing
    // but such characters is empty, which Angular accepts (_raw_empty_expression).
    _raw_interpolation: ($) =>
      seq(
        alias($._raw_interpolation_start, '{{'),
        choice($._any_expression, $._raw_empty_expression),
        optional(alias($._interpolation_comment, $.comment)),
        alias($._interpolation_end, '}}'),
      ),

    // A "{{" that the binding parser finds no end for, with the rest of the text, which Angular keeps
    // as text (splitInterpolation in packages/compiler/src/expression_parser/parser.ts).
    _unclosed_interpolation: ($) =>
      prec.right(seq($._unclosed_interpolation_start, optional($._interpolation_text))),

    // ---------- Property Binding ---------
    attribute: ($) =>
      choice(
        prec(1, alias($._unquoted_structural_directive, $.structural_directive)),
        prec(1, $.property_binding),
        prec(1, $.two_way_binding),
        prec(1, $.animation_binding),
        prec(1, $.event_binding),
        prec(1, $.structural_directive),
        $._canonical_binding,
        $._normal_attribute, // <-- This needs to be hidden from syntax tree
      ),

    // Angular's BIND_NAME_REGEXP: bind-x is [x], on-x is (x), bindon-x is [(x)] and @x is [@x].
    _canonical_binding: ($) =>
      choice(
        alias($._canonical_property_binding, $.property_binding),
        alias($._canonical_event_binding, $.event_binding),
        alias($._canonical_two_way_binding, $.two_way_binding),
        alias($._canonical_animation_binding, $.animation_binding),
      ),
    _canonical_property_binding: ($) =>
      seq(
        token(prec(1, 'bind-')),
        choice(
          alias($._canonical_property_name, $.binding_name),
          alias($._canonical_class_binding, $.class_binding),
          alias($._canonical_class_colon_name, $.binding_name),
        ),
        optional($._binding_assignment),
      ),
    _canonical_event_binding: ($) =>
      seq(
        token(prec(1, 'on-')),
        alias($._canonical_event_name, $.binding_name),
        $._binding_assignment,
      ),
    _canonical_two_way_binding: ($) =>
      seq(
        token(prec(1, 'bindon-')),
        alias($._canonical_property_name, $.binding_name),
        $._binding_assignment,
      ),
    _canonical_animation_binding: ($) =>
      choice(
        seq(
          choice(token(prec(1, 'bind-@')), token(prec(1, '@'))),
          optional(alias($._canonical_dot, '.')),
          alias($._canonical_name, $.binding_name),
          optional(field('trigger', $._binding_assignment)),
        ),
        seq(token(prec(1, 'on-@')), alias($._canonical_name, $.binding_name), $._binding_assignment),
      ),

    // The prefix and the name are one HTML attribute name, which ends only where isNameEnd says, so
    // each part follows the one before it directly and ranks above an attribute name there. The
    // binding parser splits a name only at dots, so a colon stays in it (binding_parser.ts).
    _canonical_name: ($) =>
      seq(
        alias($._canonical_identifier, $.identifier),
        repeat(
          choice(
            alias($._canonical_dot, '.'),
            alias($._canonical_colon, ':'),
            alias($._canonical_identifier, $.identifier),
          ),
        ),
      ),
    _canonical_property_name: ($) => choice($._canonical_name, $._canonical_style_name),
    // In style.<name>.<unit>, the second part is the property and the third its unit, whatever it
    // is (createBoundElementProperty in binding_parser.ts).
    _canonical_style_name: ($) => {
      const dot = alias($._canonical_dot, '.');
      const colon = alias($._canonical_colon, ':');
      const identifier = alias($._canonical_identifier, $.identifier);
      const parts = repeat(choice(dot, colon, identifier));
      return seq(
        alias(token.immediate(prec(1, 'style')), $.identifier),
        optional(
          choice(
            seq(colon, parts),
            seq(
              dot,
              repeat(choice(colon, identifier)),
              optional(
                seq(
                  dot,
                  optional(field('unit', alias($._canonical_style_unit, $.style_unit))),
                  optional(seq(choice(dot, colon), parts)),
                ),
              ),
            ),
          ),
        ),
      );
    },
    // The event's target is the text before the first colon (splitAtColon in
    // parseEventListenerName, binding_parser.ts).
    _canonical_event_name: ($) =>
      choice(
        $._canonical_dotted_name,
        seq(
          optional(field('target', $._canonical_dotted_name)),
          alias($._canonical_colon, ':'),
          optional($._canonical_dotted_name),
          repeat(seq(alias($._canonical_colon, ':'), optional($._canonical_dotted_name))),
        ),
      ),
    _canonical_dotted_name: ($) =>
      seq(
        alias($._canonical_identifier, $.identifier),
        repeat(choice(alias($._canonical_dot, '.'), alias($._canonical_identifier, $.identifier))),
      ),
    // Outside square brackets the class name ends where the attribute name does (isNameEnd in
    // lexer.ts), and the binding parser keeps everything after `class.` (binding_parser.ts).
    _canonical_class_binding: ($) =>
      seq(
        alias(token.immediate(prec(1, 'class')), $.identifier),
        optional(
          seq(
            alias($._canonical_dot, '.'),
            optional(alias($._canonical_class_name, $.class_name)),
          ),
        ),
      ),
    // In bind-class:x the first part is class:x, so it is a property name and no class binding.
    _canonical_class_colon_name: ($) =>
      seq(
        alias(token.immediate(prec(1, 'class')), $.identifier),
        alias($._canonical_colon, ':'),
        repeat(
          choice(
            alias($._canonical_dot, '.'),
            alias($._canonical_colon, ':'),
            alias($._canonical_identifier, $.identifier),
          ),
        ),
      ),
    _canonical_class_name: (_) => token.immediate(prec(1, /[^<>"'=\/\t-\x20\xA0]+/)),
    _canonical_style_unit: (_) => token.immediate(prec(1, /[^<>"'=\/\t-\x20\xA0.]+/)),
    _canonical_identifier: (_) => token.immediate(prec(1, /[^<>"'=\/\t-\x20\xA0.:]+/)),
    _canonical_dot: (_) => token.immediate(prec(1, '.')),
    _canonical_colon: (_) => token.immediate(prec(1, ':')),
    // In bind-attr.x the dot continues the name, ahead of an attribute name that starts with one.
    _binding_name_dot: (_) => token(prec(1, '.')),

    // ---------- Structural Directives ---------
    structural_directive: ($) =>
      seq(
        '*',
        alias($.attribute_name, $.identifier),
        optional(
          choice(
            seq('=', alias($._empty_quoted_string, '""')),
            ...[
              [$._double_quoted_structural_start, '"'],
              [$._single_quoted_structural_start, "'"],
            ].map(([start, quote_text]) =>
              seq(
                '=',
                alias(start, quote_text),
                choice(
                  seq(
                    optional($._structural_colon),
                    choice($.structural_expression, $.structural_declaration),
                  ),
                  $._structural_colon,
                ),
                quote_text,
              ),
            ),
          ),
        ),
      ),

    // Angular decodes the quoted value before parseTemplateBindings reads it, so a reference can
    // write this `:` too.
    _structural_colon: ($) => COLON($),

    // Follows parseTemplateBindings: the directive's own binding, then `let` declarations,
    // `key as alias` variables and keyed expressions. The directive's binding is an optional `:`, an
    // expression unless `as`, `let` or the end comes next, and an optional `as` alias. One `;` or `,`
    // may follow it (consumeStatementTerminator), and two may follow every later binding, one from
    // the binding and one from the loop.
    structural_expression: ($) =>
      prec.left(
        seq(
          choice(seq($._any_expression, optional($._alias)), $._alias),
          optional($._binding_separator),
          repeat($._template_binding),
          optional(alias($._bare_key, $.structural_assignment)),
        ),
      ),

    structural_declaration: ($) =>
      prec.left(
        seq(
          alias($._expr_let, $.special_keyword),
          alias($._let_binding, $.structural_assignment),
          optional($._binding_separator),
          optional($._binding_separator),
          repeat($._template_binding),
          optional(alias($._bare_key, $.structural_assignment)),
        ),
      ),

    // A key takes no value only before `let`, `as` or the end, so a bare key comes last or before `let`.
    _template_binding: ($) =>
      seq(
        choice(
          $.structural_assignment,
          seq(
            alias($._bare_key, $.structural_assignment),
            alias($._let_declaration, $.structural_assignment),
          ),
        ),
        optional($._binding_separator),
        optional($._binding_separator),
      ),

    _binding_separator: ($) => choice(SEMI($), COMMA($)),

    structural_assignment: ($) =>
      choice(
        $._let_declaration,
        prec(1, seq(field('name', $._binding_key), COLON($), field('value', $.identifier))),
        seq(
          field('name', $._binding_key),
          optional(COLON($)),
          field('value', $._any_expression),
          optional($._alias),
        ),
        seq(field('name', $._binding_key), optional(COLON($)), $._alias),
      ),

    _bare_key: ($) => prec(1, seq(field('name', $._binding_key), optional(COLON($)))),

    _let_declaration: ($) => seq(alias($._expr_let, $.special_keyword), $._let_binding),

    // parseLetBinding: a key, then `=` and a key as the value. Anything after it, `as` included, is
    // the next binding. A key that follows instead, as in `let item of items`, starts a keyed binding,
    // which this rule reads as an operator and its value.
    _let_binding: ($) =>
      choice(
        prec.left(
          PREC.ALIAS,
          seq(
            field('name', $._binding_key),
            field('operator', $._structural_operator),
            field('value', $._any_expression),
            optional($._alias),
          ),
        ),
        seq(
          field('name', $._binding_key),
          field('operator', ASSIGN($)),
          field('value', $._binding_key),
        ),
        field('name', $._binding_key),
      ),

    // expectTemplateBindingKey: identifiers, keywords and strings joined by `-`. The token covers
    // keys made of names only, and the sequence covers keys with a string part, as in `'a'-b`.
    // A `-` after a key part always continues the key, so `key -1` is not a key and a negative value.
    _binding_key: ($) => prec.right(seq($._key_part, repeat(seq(MINUS($), $._key_part)))),
    _key_part: ($) =>
      choice(
        $.identifier,
        alias($._expr_hyphenated_key, $.identifier),
        $.string,
        alias(choice($._expr_then, $._expr_else, $._expr_context), $.special_keyword),
      ),

    _structural_operator: ($) => prec(PREC.ALIAS, $.identifier),
    _alias: ($) => seq(alias($._expr_as, $.special_keyword), field('alias', $._binding_key)),

    // ---------- Bindings ----------
    property_binding: ($) =>
      seq(
        '[',
        choice($._property_name, $.class_binding, alias($._class_colon_name, $.binding_name)),
        ']',
        optional($._binding_assignment),
      ),
    event_binding: ($) =>
      seq('(', alias($._event_name, $.binding_name), ')', $._binding_assignment),
    two_way_binding: ($) => seq('[(', $._property_name, ')]', $._binding_assignment),
    animation_binding: ($) =>
      choice(
        seq(
          '[@',
          optional('.'),
          $.binding_name,
          ']',
          optional(field('trigger', $._binding_assignment)),
        ),
        seq('(@', $.binding_name, ')', $._binding_assignment),
      ),

    // An `=` with no value before `>`, `/` or another `=` gives an empty value. The scanner claims
    // any other character after `=` for an unquoted value or a quote.
    _binding_assignment: ($) =>
      choice(
        '=',
        seq('=', alias($._empty_quoted_string, '""')),
        ...[
          [$._double_quoted_binding_start, '"', $._binding_comment_dq],
          [$._single_quoted_binding_start, "'", $._binding_comment_sq],
        ].map(([start, quote_text, comment]) =>
          seq(
            '=',
            alias(start, quote_text),
            optional($._any_expression),
            repeat(seq($._chain_separator, optional($._any_expression))),
            optional(alias(comment, $.comment)),
            quote_text,
          ),
        ),
        // An unquoted value holds actions between `;` too, as in `(click)=a();b()`. Angular rejects
        // a leading `;`, so the first action is required.
        seq(
          '=',
          $._unquoted_value_start,
          $._any_expression,
          repeat(seq($._chain_separator, optional($._any_expression))),
          $._unquoted_value_end,
        ),
      ),
    // parseChain reads the decoded value, so a reference can write the `;` between actions.
    _chain_separator: ($) => SEMI($),

    _unquoted_structural_directive: ($) =>
      seq(
        '*',
        alias($.attribute_name, $.identifier),
        '=',
        optional(
          seq(
            $._unquoted_value_start,
            alias($._unquoted_template_bindings, $.structural_expression),
            $._unquoted_value_end,
          ),
        ),
      ),

    // parseTemplateBindings without `let`, `as` or a key followed by whitespace, which an unquoted
    // value cannot hold: a first expression, then keys, each after an optional `;` or `,` and with
    // an optional `:` and value.
    _unquoted_template_bindings: ($) =>
      choice(
        COLON($),
        seq(
          optional(COLON($)),
          $._any_expression,
          repeat(
            seq(
              optional(choice(SEMI($), COMMA($))),
              alias($._unquoted_keyed_binding, $.structural_assignment),
            ),
          ),
          optional(
            choice(
              SEMI($),
              COMMA($),
              seq(
                optional(choice(SEMI($), COMMA($))),
                alias($._unquoted_key_without_value, $.structural_assignment),
              ),
            ),
          ),
        ),
      ),
    // Keys and values take the shapes the quoted microsyntax gives them.
    _unquoted_keyed_binding: ($) =>
      prec.right(
        choice(
          prec(1, seq(field('name', $._unquoted_binding_key), COLON($), field('value', $.identifier))),
          seq(
            field('name', $._unquoted_binding_key),
            optional(seq(optional(COLON($)), field('value', $._any_expression))),
          ),
        ),
      ),

    // A plain attribute value with interpolations in it, which Angular turns into a property
    // binding (_consumeAttributeValue in its lexer, then parsePropertyInterpolation). Neighboring
    // text tokens make one attribute_value, as in Angular's lexer (scan_attribute_value).
    quoted_attribute_value: ($) =>
      choice(
        seq(
          "'",
          repeat(
            choice(
              alias(prec.right(repeat1($._single_quoted_value_text)), $.attribute_value),
              $.entity,
              $.interpolation,
              $._brace_before_entity,
            ),
          ),
          "'",
        ),
        seq(
          '"',
          repeat(
            choice(
              alias(prec.right(repeat1($._double_quoted_value_text)), $.attribute_value),
              $.entity,
              $.interpolation,
              $._brace_before_entity,
            ),
          ),
          '"',
        ),
      ),

    _unquoted_attribute_value: ($) =>
      seq(
        repeat1(
          choice(
            alias(prec.right(repeat1($._unquoted_value_text)), $.attribute_value),
            $.entity,
            $.interpolation,
            $._brace_before_entity,
          ),
        ),
        $._unquoted_value_end,
      ),
    // getDirectiveBoundTarget gives no value at the end of the input, even after a `:`.
    _unquoted_key_without_value: ($) =>
      seq(field('name', $._unquoted_binding_key), COLON($)),
    _unquoted_binding_key: ($) =>
      choice(
        alias(choice($._expr_then, $._expr_else, $._expr_context), $.special_keyword),
        alias($._expr_template_binding_key, $.identifier),
      ),

    binding_identifier: () => /[-_$\p{L}\p{M}\p{N}]+/,
    // The binding parser splits a name only at dots, so a colon stays in it, as in
    // [attr.xlink:href] (createBoundElementProperty in binding_parser.ts).
    binding_name: ($) =>
      seq($._binding_primitive, repeat(seq(':', optional($._binding_primitive)))),
    // Every segment of a dotted name is a child of binding_name, so one query pattern selects each
    // segment of (keydown.control.alt.shift.enter) the same way.
    _binding_primitive: ($) =>
      seq(
        alias($.binding_identifier, $.identifier),
        repeat(seq(alias($._binding_name_dot, '.'), alias($.binding_identifier, $.identifier))),
        // [title.] names the property `title.`.
        optional(alias($._binding_name_dot, '.')),
      ),
    _property_name: ($) => choice($.binding_name, alias($._style_binding_name, $.binding_name)),
    // In [class:x] the first part is class:x, so it is a property name and no class binding
    // (createBoundElementProperty in binding_parser.ts).
    _class_colon_name: ($) =>
      seq(alias('class', $.identifier), repeat1(seq(':', optional($._binding_primitive)))),
    // In style.<name>.<unit>, the second part is the property and the third its unit, whatever
    // either is (createBoundElementProperty in binding_parser.ts).
    _style_binding_name: ($) => {
      const dot = alias($._binding_name_dot, '.');
      const identifier = alias($.binding_identifier, $.identifier);
      const property = alias($.style_unit, $.identifier);
      const parts = repeat(seq(choice(dot, ':'), optional(identifier)));
      return seq(
        alias('style', $.identifier),
        optional(
          choice(
            seq(':', optional(identifier), parts),
            seq(
              dot,
              optional(property),
              repeat(seq(':', optional(property))),
              optional(seq(dot, optional(field('unit', $.style_unit)), parts)),
            ),
          ),
        ),
      );
    },

    // The target is the text before the first colon, and the event name keeps any later colon
    // (splitAtColon in parseEventListenerName, binding_parser.ts).
    _event_name: ($) =>
      choice(
        $._binding_primitive,
        seq(
          optional(field('target', $._binding_primitive)),
          ':',
          optional($._binding_primitive),
          repeat(seq(':', optional($._binding_primitive))),
        ),
      ),

    class_binding: ($) =>
      seq(
        alias('class', $.identifier),
        optional(seq(alias($._binding_name_dot, '.'), optional($.class_name))),
      ),

    // Inside square brackets the attribute name ends only at the `]` that balances the first `[`, or
    // at a newline (_consumeAttributeName in lexer.ts), and the binding parser keeps everything after
    // `class.` (binding_parser.ts). Brackets nest up to five levels here.
    class_name: () => {
      let part = '[^\\[\\]\\r\\n]';
      for (let depth = 0; depth < 5; depth++) part = `(?:[^\\[\\]\\r\\n]|\\[${part}*\\])`;
      return token(new RegExp(`${part}+`));
    },

    _normal_attribute: ($) =>
      seq(
        choice($.attribute_name, alias($._unbound_attribute_name, $.attribute_name)),
        optional(seq('=', $._attribute_value)),
      ),

    // ---------- Expressions -----------
    // Follows _ParseAST in Angular's packages/compiler/src/expression_parser/parser.ts:
    // pipe < conditional < || < && < ?? < equality < relational < additive < multiplicative
    // < ** < prefix < postfix update < call chain < primary.
    _any_expression: ($) => choice($._expression, $.expression),

    // A piped expression, or a primary operand. Pipes bind loosest, except inside the branches
    // of a conditional.
    expression: ($) => prec.left(PREC.PIPE, seq($._expression, field('pipes', $.pipe_sequence))),

    _expression: ($) =>
      choice(
        alias($._primitive, $.expression),
        $.assignment_expression,
        $.arrow_function,
        $.ternary_expression,
        $.conditional_expression,
        $.nullish_coalescing_expression,
        $.binary_expression,
        $.unary_expression,
        $.update_expression,
      ),

    _primitive: ($) =>
      choice(
        $.identifier,
        $.number,
        $.string,
        $.template_string,
        $.regular_expression,
        $.object,
        $.array,
        $.group,
        $.member_expression,
        $.bracket_expression,
        $.call_expression,
        $.tagged_template,
        $.non_null_expression,
      ),

    // Angular reads an assignment where it reads a property or key, so `a + b = c` is `a + (b = c)`.
    assignment_expression: ($) =>
      prec.right(
        PREC.ASSIGN,
        seq(field('name', $._assignment_target), ASSIGN($), field('value', $._any_expression)),
      ),

    // Only a property or key read takes an assignment (parseAccessMember, parseKeyedReadOrWrite).
    _assignment_target: ($) => choice($.identifier, $.member_expression, $.bracket_expression),

    // A `@let` name is an identifier (_getLetDeclarationName in Angular's lexer).
    _let_assignment: ($) =>
      seq(field('name', $.identifier), ASSIGN($), field('value', $._any_expression)),

    arrow_function: ($) =>
      prec.right(
        PREC.ARROW,
        seq(
          field('parameters', choice($.identifier, $.arrow_function_parameters)),
          ARROW($),
          field('body', $._expression),
        ),
      ),

    arrow_function_parameters: ($) =>
      seq(LPAREN($), optional(seq($.identifier, repeat(seq(COMMA($), $.identifier)))), RPAREN($)),

    ternary_expression: ($) =>
      prec.right(
        PREC.TERNARY,
        seq(
          field('condition', $._expression),
          alias($._expr_qmark, $.ternary_operator),
          field('consequence', $._any_expression),
          alias(COLON_TOK, $.ternary_operator),
          field('alternative', $._any_expression),
        ),
      ),

    conditional_expression: ($) =>
      choice(
        ...[
          [PREC.OR, $._expr_or],
          [PREC.AND, $._expr_and],
        ].map(([precedence, operator]) =>
          prec.left(
            precedence,
            seq(
              field('left', $._expression),
              alias(operator, $.conditional_operator),
              field('right', $._expression),
            ),
          ),
        ),
      ),

    nullish_coalescing_expression: ($) =>
      prec.left(
        PREC.NULLISH,
        seq(
          field('condition', $._expression),
          alias($._expr_qq, $.coalescing_operator),
          field('default', $._expression),
        ),
      ),

    binary_expression: ($) =>
      choice(
        ...[
          [
            prec.left,
            PREC.EQUALITY,
            choice(
              alias($._expr_eq2, '=='),
              alias($._expr_eq3, '==='),
              alias($._expr_neq, '!='),
              alias($._expr_neq2, '!=='),
            ),
          ],
          [
            prec.left,
            PREC.RELATIONAL,
            choice(
              alias($._expr_lt, '<'),
              alias($._expr_le, '<='),
              alias($._expr_gt, '>'),
              alias($._expr_ge, '>='),
            ),
          ],
          [prec.left, PREC.ADDITIVE, choice(PLUS($), MINUS($))],
          [
            prec.left,
            PREC.MULTIPLICATIVE,
            choice(alias($._expr_star, '*'), SLASH($), alias($._expr_percent, '%')),
          ],
          [prec.right, PREC.EXPONENT, $._expr_exp_op],
        ].map(([associativity, precedence, operator]) =>
          associativity(
            precedence,
            seq(
              field('left', $._expression),
              field('operator', operator),
              field('right', $._expression),
            ),
          ),
        ),
        prec.right(
          PREC.ASSIGN,
          seq(
            field('left', $._assignment_target),
            field('operator', $._expr_comp_assign_op),
            field('right', $._expression),
          ),
        ),
        prec.left(
          PREC.RELATIONAL,
          seq(
            field('left', $._expression),
            field('operator', choice(alias($._expr_in, 'in'), alias($._expr_instanceof, 'instanceof'))),
            field('right', $._word_operand),
          ),
        ),
      ),

    unary_expression: ($) =>
      choice(
        prec(PREC.UNARY, seq(field('operator', $.unary_operator), field('value', $._expression))),
        prec(
          PREC.UNARY,
          seq(
            field('operator', alias($._word_unary_operator, $.unary_operator)),
            field('value', $._word_operand),
          ),
        ),
      ),

    unary_operator: ($) => choice(BANG($), PLUS($), MINUS($)),
    _word_unary_operator: ($) => choice(alias($._expr_typeof, 'typeof'), alias($._expr_void, 'void')),

    update_expression: ($) => {
      const operator = field('operator', $._expr_update_op);
      return choice(
        prec.left(PREC.POSTFIX, seq(field('argument', $._primitive), operator)),
        prec(PREC.UNARY, seq(operator, field('argument', $._expression))),
      );
    },

    // The operand of `in`, `instanceof`, `typeof` and `void`. These are keyword tokens, and Angular's
    // lexer reads a `/` after a keyword as division (isStartOfRegex), so the operand can't start with
    // a regular expression. Operators that bind looser than `in` always end the operand, so these
    // rules repeat only the tighter ones: assignment, `+`, `-`, `*`, `/`, `%`, `**`, the update
    // operators and the call chain.
    _word_operand: ($) =>
      choice(
        alias($._word_operand_primitive, $.expression),
        alias($._word_operand_assignment, $.assignment_expression),
        $.arrow_function,
        alias($._word_operand_binary, $.binary_expression),
        $.unary_expression,
        alias($._word_operand_update, $.update_expression),
      ),

    _word_operand_primitive: ($) =>
      choice(
        $.identifier,
        $.number,
        $.string,
        $.template_string,
        $.object,
        $.array,
        $.group,
        alias($._word_operand_member, $.member_expression),
        alias($._word_operand_bracket, $.bracket_expression),
        alias($._word_operand_call, $.call_expression),
        alias($._word_operand_tagged_template, $.tagged_template),
        alias($._word_operand_non_null, $.non_null_expression),
      ),

    _word_operand_target: ($) =>
      choice(
        $.identifier,
        alias($._word_operand_member, $.member_expression),
        alias($._word_operand_bracket, $.bracket_expression),
      ),

    _word_operand_assignment: ($) =>
      prec.right(
        PREC.ASSIGN,
        seq(field('name', $._word_operand_target), ASSIGN($), field('value', $._any_expression)),
      ),

    _word_operand_binary: ($) =>
      choice(
        ...[
          [prec.left, PREC.ADDITIVE, choice(PLUS($), MINUS($))],
          [
            prec.left,
            PREC.MULTIPLICATIVE,
            choice(alias($._expr_star, '*'), SLASH($), alias($._expr_percent, '%')),
          ],
          [prec.right, PREC.EXPONENT, $._expr_exp_op],
        ].map(([associativity, precedence, operator]) =>
          associativity(
            precedence,
            seq(
              field('left', $._word_operand),
              field('operator', operator),
              field('right', $._expression),
            ),
          ),
        ),
        prec.right(
          PREC.ASSIGN,
          seq(
            field('left', $._word_operand_target),
            field('operator', $._expr_comp_assign_op),
            field('right', $._expression),
          ),
        ),
      ),

    _word_operand_update: ($) => {
      const operator = field('operator', $._expr_update_op);
      return choice(
        prec.left(PREC.POSTFIX, seq(field('argument', $._word_operand_primitive), operator)),
        prec(PREC.UNARY, seq(operator, field('argument', $._expression))),
      );
    },

    _word_operand_member: ($) =>
      prec(
        PREC.MEMBER,
        seq(
          field('object', $._word_operand_primitive),
          choice(DOT($), QDOT($)),
          field('property', $.identifier),
        ),
      ),

    _word_operand_bracket: ($) =>
      prec(
        PREC.MEMBER,
        seq(
          field('object', $._word_operand_primitive),
          optional(QDOT($)),
          LBRACK($),
          field('property', $._any_expression),
          RBRACK($),
        ),
      ),

    _word_operand_call: ($) =>
      prec(
        PREC.MEMBER,
        seq(
          field('function', $._word_operand_primitive),
          optional(QDOT($)),
          LPAREN($),
          optional(field('arguments', $.arguments)),
          RPAREN($),
        ),
      ),

    _word_operand_tagged_template: ($) =>
      prec(
        PREC.MEMBER,
        seq(field('tag', $._word_operand_primitive), field('template', $.template_string)),
      ),

    _word_operand_non_null: ($) => prec(PREC.MEMBER, seq($._word_operand_primitive, BANG($))),

    // ---------- Call chain ----------
    member_expression: ($) =>
      prec(
        PREC.MEMBER,
        seq(
          field('object', $._primitive),
          choice(DOT($), QDOT($)),
          field('property', $.identifier),
        ),
      ),

    bracket_expression: ($) =>
      prec(
        PREC.MEMBER,
        seq(
          field('object', $._primitive),
          optional(QDOT($)),
          LBRACK($),
          field('property', $._any_expression),
          RBRACK($),
        ),
      ),

    call_expression: ($) =>
      prec(
        PREC.MEMBER,
        seq(
          field('function', $._primitive),
          optional(QDOT($)),
          LPAREN($),
          optional(field('arguments', $.arguments)),
          RPAREN($),
        ),
      ),

    // A tag function applied to a template literal: TaggedTemplateLiteral in Angular's parseCallChain.
    tagged_template: ($) =>
      prec(PREC.MEMBER, seq(field('tag', $._primitive), field('template', $.template_string))),

    non_null_expression: ($) => prec(PREC.MEMBER, seq($._primitive, BANG($))),

    arguments: ($) => seq($._argument, repeat(seq(COMMA($), $._argument))),

    _argument: ($) => choice($._any_expression, $.spread),

    _timed_argument: ($) => seq($.number, $.unit),

    // Only a trigger takes a duration, as in `on timer(100ms)` (createTimerTrigger in Angular).
    _on_trigger: ($) => choice($._primitive, alias($._timed_call, $.call_expression)),
    _timed_call: ($) =>
      prec(
        PREC.MEMBER,
        seq(
          field('function', $._primitive),
          LPAREN($),
          field('arguments', alias($._timed_argument, $.arguments)),
          RPAREN($),
        ),
      ),

    spread: ($) => seq(SPREAD($), $._any_expression),

    // ---------- Pipes ---------
    pipe_sequence: ($) => prec.right(repeat1(seq(alias($._expr_pipe, $.pipe_operator), $.pipe_call))),

    pipe_call: ($) =>
      prec.right(seq(field('name', $.identifier), optional(field('arguments', $.pipe_arguments)))),

    pipe_arguments: ($) => prec.right(repeat1($._pipe_argument)),
    _pipe_argument: ($) => prec(PREC.PIPE_ARGUMENT, seq(COLON(), $._expression)),

    // ---------- Literals ----------
    regular_expression: ($) =>
      seq(
        SLASH($),
        field('pattern', alias($._decoded_regular_expression_pattern, $.regular_expression_pattern)),
        RE_CLOSE($),
        optional(field('flags', $.regular_expression_flags)),
      ),

    template_string: ($) =>
      seq(
        BACKTICK($),
        repeat(
          choice(
            $.template_chars,
            alias($._escape, $.escape_sequence),
            $.template_substitution,
          ),
        ),
        BACKTICK($),
      ),

    template_substitution: ($) =>
      seq(TPL_SUB($), $._any_expression, RBRACE($)),

    object: ($) =>
      seq(
        LBRACE($),
        optional(
          seq($._object_member, repeat(seq(COMMA($), $._object_member)), optional(COMMA($))),
        ),
        RBRACE($),
      ),

    _object_member: ($) => choice($.pair, $.identifier, $.spread),

    pair: ($) =>
      seq(field('key', choice($.identifier, $.string)), COLON($), field('value', $._any_expression)),

    array: ($) =>
      seq(
        LBRACK($),
        optional(
          seq($._array_element, repeat(seq(COMMA($), $._array_element)), optional(COMMA($))),
        ),
        RBRACK($),
      ),

    _array_element: ($) => choice($._any_expression, $.spread),

    string: ($) =>
      choice(
        seq(
          $._reference_string_start,
          repeat(choice($._reference_string_chars, alias($._escape, $.escape_sequence))),
          $._reference_string_end,
        ),
        seq(
          alias($._string_start_dq, '"'),
          repeat(choice($._string_chars, alias($._escape, $.escape_sequence))),
          alias($._string_end_dq, '"'),
        ),
        seq(
          alias($._string_start_sq, "'"),
          repeat(choice($._string_chars, alias($._escape, $.escape_sequence))),
          alias($._string_end_sq, "'"),
        ),
      ),

    group: ($) => seq(LPAREN($), $._any_expression, RPAREN($)),

    style_unit: () => /[-_$%\p{L}\p{M}\p{N}]+/,

    // ---------- Base ----------
    unit: () => choice('ms', 's'),

    _closing_bracket: (_) => token(prec(-1, '}')),
  },
});
