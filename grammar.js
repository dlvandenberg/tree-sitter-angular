/**
 * @file Angular Grammar for tree-sitter
 * @author Dennis van den Berg <dennis@vdberg.dev>
 * @license MIT
 */

/* eslint-disable-next-line spaced-comment */
/// <reference types="tree-sitter-cli/dsl" />

const HTML = require('tree-sitter-html/grammar');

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

module.exports = grammar(HTML, {
  name: 'angular',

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
      $._reference_string,
      $._reference_template_string,
      $._unquoted_value_start,
      $._unquoted_value_end,
      $._double_quoted_binding_start,
      $._single_quoted_binding_start,
    ]),

  rules: {
    // ---------- Root ---------
    _node: ($, original) =>
      choice(
        prec(1, $.icu_expression),
        prec(1, $.interpolation),
        alias($._unclosed_interpolation, $.text),
        alias($._interpolation_text, $.text),
        prec(1, $._any_statement),
        original,
      ),

    // ---------- Overrides ----------
    attribute_name: (_) => /[^<>\*.\[\]\(\)"'=\s]+/,
    text: (_) => /[^<>@{}&\s]([^<>@{}&]*[^<>@{}&\s])?/,

    // ----------- Statement block --------
    statement_block: ($) => prec.right(seq('{', repeat($._node), '}')),

    // ---------- Statements ----------
    _any_statement: ($) =>
      choice(
        $.if_statement,
        $.for_statement,
        $.defer_statement,
        $.switch_statement,
        $.let_statement,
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
          ';',
        ),
      ),

    // ---------- Switch Statement ----------
    //
    switch_statement: ($) =>
      prec.right(seq($._switch_start_expression, $._switch_body_expression)),

    _switch_start_expression: ($) =>
      seq(alias($._control_flow_start, '@'), alias('switch', $.control_keyword)),

    _switch_body_expression: ($) =>
      prec.left(
        seq('(', field('value', $._any_expression), ')', field('body', $.switch_body)),
      ),

    switch_body: ($) =>
      seq('{', repeat1(choice($.case_statement, $.default_statement)), '}'),

    case_statement: ($) =>
      seq(
        alias($._control_flow_start, '@'),
        alias('case', $.control_keyword),
        '(',
        field('value', $._any_expression),
        ')',
        optional(field('body', $.statement_block)),
      ),

    default_statement: ($) =>
      seq(
        alias($._control_flow_start, '@'),
        alias('default', $.control_keyword),
        field('body', $.statement_block),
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
        field('body', $.statement_block),
      ),

    defer_trigger: ($) =>
      seq(
        '(',
        field('condition', $.defer_trigger_condition),
        optional(repeat(seq(';', field('condition', $.defer_trigger_condition)))),
        ')',
      ),

    placeholder_minimum: ($) => seq('(', field('minimum', $.timed_expression), ')'),

    loading_condition: ($) =>
      seq(
        '(',
        field('condition', $.timed_expression),
        optional(seq(';', field('condition', $.timed_expression))),
        ')',
      ),

    defer_trigger_condition: ($) =>
      seq(
        optional(alias('prefetch', $.prefetch_keyword)),
        choice(
          seq(alias('when', $.special_keyword), field('trigger', $._any_expression)),
          seq(alias('on', $.special_keyword), field('trigger', $._on_trigger)),
        ),
      ),

    timed_expression: ($) =>
      seq(
        alias(choice('after', 'minimum'), $.special_keyword),
        field('value', $.number),
        $.unit,
      ),

    // ---------- For Statement ----------
    for_statement: ($) =>
      prec.right(seq($._for_start_expression, $._for_body_expression)),

    _for_start_expression: ($) =>
      seq(alias($._control_flow_start, '@'), alias('for', $.control_keyword)),

    _for_body_expression: ($) =>
      prec.left(
        seq(
          '(',
          field('declaration', $.for_declaration),
          optional(field('reference', $.for_reference)),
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
        field('name', $.identifier),
        alias('of', $.special_keyword),
        field('value', $._any_expression),
        optional(alias($._block_parameter_comment, $.comment)),
        ';',
        alias('track', $.special_keyword),
        field('track', $._any_expression),
        optional(alias($._block_parameter_comment, $.comment)),
      ),

    for_reference: ($) =>
      seq(
        ';',
        alias('let', $.special_keyword),
        field('alias', $.assignment_expression),
        repeat(seq(choice(';', ','), field('alias', $.assignment_expression))),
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
          '(',
          field('condition', $.if_condition),
          optional(field('reference', $.if_reference)),
          ')',
          field('consequence', $.statement_block),
        ),
      ),

    if_condition: ($) =>
      prec.right(
        PREC.CALL,
        seq($._any_expression, optional(alias($._block_parameter_comment, $.comment))),
      ),
    if_reference: ($) => seq(';', alias('as', $.special_keyword), $.identifier),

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

    // -------- ICU expressions ---------
    icu_expression: ($) =>
      seq(
        '{',
        $._any_expression,
        ',',
        $.icu_clause,
        ',',
        repeat1($.icu_case),
        '}',
      ),

    icu_clause: () => choice('plural', 'select'),

    icu_case: ($) => seq($.icu_category, '{', repeat1($._node), '}'),

    icu_category: () => /[^{}]+/i,

    // ---------- Interpolation ---------
    interpolation: ($) =>
      seq(
        alias($._interpolation_start, '{{'),
        $._any_expression,
        optional(alias($._interpolation_comment, $.comment)),
        alias($._interpolation_end, '}}'),
      ),

    // A "{{" that the binding parser finds no end for, with the rest of the text, which Angular keeps
    // as text (splitInterpolation in packages/compiler/src/expression_parser/parser.ts).
    _unclosed_interpolation: ($) =>
      prec.right(seq($._unclosed_interpolation_start, optional($._interpolation_text))),

    _binding_comment: (_) => token(seq('//', /[^"]*/)),
    _single_quoted_binding_comment: (_) => token(seq('//', /[^']*/)),

    // ---------- Property Binding ---------
    attribute: ($) =>
      choice(
        prec(1, alias($._unquoted_structural_directive, $.structural_directive)),
        prec(1, $.property_binding),
        prec(1, $.two_way_binding),
        prec(1, $.animation_binding),
        prec(1, $.event_binding),
        prec(1, $.structural_directive),
        $._normal_attribute, // <-- This needs to be hidden from syntax tree
      ),

    // ---------- Structural Directives ---------
    structural_directive: ($) =>
      seq(
        '*',
        alias($.attribute_name, $.identifier),
        optional(
          seq(
            '=',
            choice($._double_quote, $._single_quote),
            choice($.structural_expression, $.structural_declaration),
            choice($._double_quote, $._single_quote),
          ),
        ),
      ),

    structural_expression: ($) =>
      seq(
        $._any_expression,
        optional($._alias),
        optional($._else_template_expression),
        optional($._context_expression),
      ),

    structural_declaration: ($) =>
      seq(
        alias('let', $.special_keyword),
        seq(
          $.structural_assignment,
          repeat(seq(choice(';', ','), $.structural_assignment)),
        ),
      ),

    structural_assignment: ($) =>
      choice(
        seq(field('name', $.identifier), ':', field('value', $.identifier)),
        prec.left(
          PREC.ALIAS,
          seq(
            optional(alias('let', $.special_keyword)),
            field('name', $.identifier),
            field('operator', choice($.identifier, '=')),
            field('value', $._any_expression),
            optional($._alias),
          ),
        ),
        seq(field('name', $.identifier), optional($._alias)),
      ),

    _alias: ($) => seq(alias('as', $.special_keyword), field('alias', $.identifier)),
    _else_template_expression: ($) =>
      seq(';', alias('else', $.special_keyword), $.identifier),
    _context_expression: ($) =>
      seq(
        ';',
        choice(alias('context', $.special_keyword), field('named', $.identifier)),
        ':',
        $._any_expression,
      ),

    // ---------- Bindings ----------
    property_binding: ($) =>
      seq('[', choice($.binding_name, $.class_binding), ']', optional($._binding_assignment)),
    event_binding: ($) => seq('(', $.binding_name, ')', $._binding_assignment),
    two_way_binding: ($) => seq('[(', $.binding_name, ')]', $._binding_assignment),
    animation_binding: ($) =>
      seq('[@', $.binding_name, ']', optional(field('trigger', $._binding_assignment))),

    // An `=` with no value before `>`, `/` or another `=` gives an empty value. The scanner claims
    // any other character after `=` for an unquoted value or a quote.
    _binding_assignment: ($) =>
      choice(
        '=',
        seq('=', alias($._empty_quoted_string, '""')),
        ...[
          [$._double_quoted_binding_start, '"', $._double_quote, $._binding_comment],
          [$._single_quoted_binding_start, "'", $._single_quote, $._single_quoted_binding_comment],
        ].map(([start, quote_text, quote, comment]) =>
          seq(
            '=',
            alias(start, quote_text),
            optional($._any_expression),
            repeat(seq(';', optional($._any_expression))),
            optional(alias(comment, $.comment)),
            quote,
          ),
        ),
        // An unquoted value holds actions between `;` too, as in `(click)=a();b()`. Angular rejects
        // a leading `;`, so the first action is required.
        seq(
          '=',
          $._unquoted_value_start,
          $._any_expression,
          repeat(seq(';', optional($._any_expression))),
          $._unquoted_value_end,
        ),
      ),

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
        ':',
        seq(
          optional(':'),
          $._any_expression,
          repeat(
            seq(
              optional(choice(';', ',')),
              alias($._unquoted_keyed_binding, $.structural_assignment),
            ),
          ),
          optional(
            choice(
              ';',
              ',',
              seq(
                optional(choice(';', ',')),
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
          prec(1, seq(field('name', $._unquoted_binding_key), ':', field('value', $.identifier))),
          seq(
            field('name', $._unquoted_binding_key),
            optional(seq(optional(':'), field('value', $._any_expression))),
          ),
        ),
      ),
    // getDirectiveBoundTarget gives no value at the end of the input, even after a `:`.
    _unquoted_key_without_value: ($) =>
      seq(field('name', $._unquoted_binding_key), ':'),
    _unquoted_binding_key: ($) =>
      choice(
        alias(choice('then', 'else', 'context'), $.special_keyword),
        alias($._template_binding_key, $.identifier),
      ),
    // expectTemplateBindingKey: identifiers joined by `-`.
    _template_binding_key: (_) =>
      token(/[a-zA-Z_$][a-zA-Z0-9_$]*(-[a-zA-Z_$][a-zA-Z0-9_$]*)*/),

    binding_identifier: () => /[-a-zA-Z_\$][-a-zA-Z0-9_\$]*/,
    binding_name: ($) => $._binding_primitive,
    _binding_primitive: ($) =>
      choice(
        alias($.binding_identifier, $.identifier),
        alias($.binding_member_expression, $.member_expression),
      ),
    binding_member_expression: ($) =>
      seq(
        field('object', $._binding_primitive),
        '.',
        choice(
          field('property', alias($.binding_identifier, $.identifier)),
          field('unit', $.style_unit),
        ),
      ),

    class_binding: ($) =>
      seq(alias('class', $.identifier), optional(seq('.', $.class_name))),

    class_name: () =>
      token(
        repeat1(
          choice(
            /[\!a-zA-Z0-9_\-\/:'"()]+/, // regular characters (no brackets)
            /\[[^\]]+\]/, // bracket pairs for arbitrary variants like [size='large']
          ),
        ),
      ),

    _normal_attribute: ($) =>
      seq(
        $.attribute_name,
        optional(seq('=', choice($.attribute_value, $.quoted_attribute_value))),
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
        alias($._reference_template_string, $.template_string),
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
        seq(field('name', $._assignment_target), '=', field('value', $._any_expression)),
      ),

    // Only a property or key read takes an assignment (parseAccessMember, parseKeyedReadOrWrite).
    _assignment_target: ($) => choice($.identifier, $.member_expression, $.bracket_expression),

    // A `@let` name is an identifier (_getLetDeclarationName in Angular's lexer).
    _let_assignment: ($) =>
      seq(field('name', $.identifier), '=', field('value', $._any_expression)),

    arrow_function: ($) =>
      prec.right(
        PREC.ARROW,
        seq(
          field('parameters', choice($.identifier, $.arrow_function_parameters)),
          '=>',
          field('body', $._expression),
        ),
      ),

    arrow_function_parameters: ($) =>
      seq('(', optional(seq($.identifier, repeat(seq(',', $.identifier)))), ')'),

    ternary_expression: ($) =>
      prec.right(
        PREC.TERNARY,
        seq(
          field('condition', $._expression),
          alias('?', $.ternary_operator),
          field('consequence', $._any_expression),
          alias(':', $.ternary_operator),
          field('alternative', $._any_expression),
        ),
      ),

    conditional_expression: ($) =>
      choice(
        ...[
          [PREC.OR, '||'],
          [PREC.AND, '&&'],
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
          alias('??', $.coalescing_operator),
          field('default', $._expression),
        ),
      ),

    binary_expression: ($) =>
      choice(
        ...[
          [prec.left, PREC.EQUALITY, choice('==', '===', '!=', '!==')],
          [prec.left, PREC.RELATIONAL, choice('<', '<=', '>', '>=')],
          [prec.left, PREC.ADDITIVE, choice('+', '-')],
          [prec.left, PREC.MULTIPLICATIVE, choice('*', '/', '%')],
          [prec.right, PREC.EXPONENT, '**'],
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
            field('operator', $._compound_assignment_operator),
            field('right', $._expression),
          ),
        ),
        prec.left(
          PREC.RELATIONAL,
          seq(
            field('left', $._expression),
            field('operator', choice('in', 'instanceof')),
            field('right', $._word_operand),
          ),
        ),
      ),

    _compound_assignment_operator: () =>
      choice('+=', '-=', '*=', '/=', '%=', '**=', '&&=', '||=', '??='),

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

    unary_operator: () => choice('!', '+', '-'),
    _word_unary_operator: () => choice('typeof', 'void'),

    update_expression: ($) => {
      const operator = field('operator', choice('++', '--'));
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
        alias($._reference_template_string, $.template_string),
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
        seq(field('name', $._word_operand_target), '=', field('value', $._any_expression)),
      ),

    _word_operand_binary: ($) =>
      choice(
        ...[
          [prec.left, PREC.ADDITIVE, choice('+', '-')],
          [prec.left, PREC.MULTIPLICATIVE, choice('*', '/', '%')],
          [prec.right, PREC.EXPONENT, '**'],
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
            field('operator', $._compound_assignment_operator),
            field('right', $._expression),
          ),
        ),
      ),

    _word_operand_update: ($) => {
      const operator = field('operator', choice('++', '--'));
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
          choice('.', '?.'),
          field('property', $.identifier),
        ),
      ),

    _word_operand_bracket: ($) =>
      prec(
        PREC.MEMBER,
        seq(
          field('object', $._word_operand_primitive),
          optional('?.'),
          '[',
          field('property', $._any_expression),
          ']',
        ),
      ),

    _word_operand_call: ($) =>
      prec(
        PREC.MEMBER,
        seq(
          field('function', $._word_operand_primitive),
          optional('?.'),
          '(',
          optional(field('arguments', $.arguments)),
          ')',
        ),
      ),

    _word_operand_tagged_template: ($) =>
      prec(
        PREC.MEMBER,
        seq(field('tag', $._word_operand_primitive), field('template', $.template_string)),
      ),

    _word_operand_non_null: ($) => prec(PREC.MEMBER, seq($._word_operand_primitive, '!')),

    // ---------- Call chain ----------
    member_expression: ($) =>
      prec(
        PREC.MEMBER,
        seq(
          field('object', $._primitive),
          choice('.', '?.'),
          field('property', $.identifier),
        ),
      ),

    bracket_expression: ($) =>
      prec(
        PREC.MEMBER,
        seq(
          field('object', $._primitive),
          optional('?.'),
          '[',
          field('property', $._any_expression),
          ']',
        ),
      ),

    call_expression: ($) =>
      prec(
        PREC.MEMBER,
        seq(
          field('function', $._primitive),
          optional('?.'),
          '(',
          optional(field('arguments', $.arguments)),
          ')',
        ),
      ),

    // A tag function applied to a template literal: TaggedTemplateLiteral in Angular's parseCallChain.
    tagged_template: ($) =>
      prec(PREC.MEMBER, seq(field('tag', $._primitive), field('template', $.template_string))),

    non_null_expression: ($) => prec(PREC.MEMBER, seq($._primitive, '!')),

    arguments: ($) => seq($._argument, repeat(seq(',', $._argument))),

    _argument: ($) => choice($._any_expression, $.spread),

    _timed_argument: ($) => seq($.number, $.unit),

    // Only a trigger takes a duration, as in `on timer(100ms)` (createTimerTrigger in Angular).
    _on_trigger: ($) => choice($._primitive, alias($._timed_call, $.call_expression)),
    _timed_call: ($) =>
      prec(
        PREC.MEMBER,
        seq(
          field('function', $._primitive),
          '(',
          field('arguments', alias($._timed_argument, $.arguments)),
          ')',
        ),
      ),

    spread: ($) => seq('...', $._any_expression),

    // ---------- Pipes ---------
    pipe_sequence: ($) => prec.right(repeat1(seq(alias('|', $.pipe_operator), $.pipe_call))),

    pipe_call: ($) =>
      prec.right(seq(field('name', $.identifier), optional(field('arguments', $.pipe_arguments)))),

    pipe_arguments: ($) => prec.right(repeat1($._pipe_argument)),
    _pipe_argument: ($) => prec(PREC.PIPE_ARGUMENT, seq(':', $._expression)),

    // ---------- Literals ----------
    regular_expression: ($) =>
      seq(
        '/',
        field('pattern', $.regular_expression_pattern),
        token.immediate(prec(1, '/')),
        optional(field('flags', $.regular_expression_flags)),
      ),

    regular_expression_pattern: (_) =>
      token.immediate(
        prec(
          -1,
          repeat1(
            choice(
              seq(
                '[',
                repeat(
                  choice(
                    /\\./, // escaped character
                    /[^\]\n\\]/, // any character besides ']', '\' or '\n'
                  ),
                ),
                ']',
              ),
              /\\./, // escaped character
              /[^/\\\[\n]/, // any character besides '[', '\', '/', '\n'
            ),
          ),
        ),
      ),

    regular_expression_flags: () => token.immediate(/[dgimsuvy]+/),

    template_string: ($) =>
      seq(
        $._backtick,
        repeat(
          choice(
            $.template_chars,
            alias($._template_dollar, $.template_chars),
            $.template_substitution,
          ),
        ),
        $._backtick,
      ),

    // A `$` that does not start `${` is a plain character.
    template_chars: (_) => token.immediate(prec(1, /(?:[^$`\\]|\\.|\$[^{`\\$])+/)),
    _template_dollar: (_) => token.immediate('$'),

    template_substitution: ($) => seq('${', $._any_expression, '}'),

    object: ($) =>
      seq(
        '{',
        optional(
          seq($._object_member, repeat(seq(',', $._object_member)), optional(',')),
        ),
        '}',
      ),

    _object_member: ($) => choice($.pair, $.identifier, $.spread),

    pair: ($) =>
      seq(field('key', choice($.identifier, $.string)), ':', field('value', $._any_expression)),

    array: ($) =>
      seq(
        '[',
        optional(
          seq($._array_element, repeat(seq(',', $._array_element)), optional(',')),
        ),
        ']',
      ),

    _array_element: ($) => choice($._any_expression, $.spread),

    identifier: () => /[a-zA-Z_\$][a-zA-Z0-9_\$]*/,

    string: ($) =>
      choice(
        $._reference_string,
        seq(
          $._double_quote,
          repeat(choice(token.immediate(/[^"]/), $._escape_sequence)),
          $._double_quote,
        ),
        seq(
          $._single_quote,
          repeat(choice(token.immediate(/[^']/), $._escape_sequence)),
          $._single_quote,
        ),
        seq(
          alias(token(choice('&quot;', '&#34;')), '"'),
          repeat(choice(token.immediate(/[^"]/), $._escape_sequence)),
          alias(token.immediate(choice('&quot;', '&#34;')), '"'),
        ),
        seq(
          alias(token(choice('&#39;', '&apos;')), "'"),
          repeat(choice(token.immediate(/[^']/), $._escape_sequence)),
          alias(token.immediate(choice('&#39;', '&apos;')), "'"),
        ),
      ),

    _escape_sequence: (_) =>
      token.immediate(
        seq(
          '\\',
          choice(
            /[^xu0-7]/,
            /[0-7]{1,3}/,
            /x[0-9a-fA-F]{2}/,
            /u[0-9a-fA-F]{4}/,
            /u\{[0-9a-fA-F]+\}/,
            /[\r?][\n\u2028\u2029]/,
          ),
        ),
      ),

    // Digits, `.` and exponents in any order, as Angular's scanNumber reads them. A `_` separator
    // needs a digit on both sides.
    number: () => /(\d+(_\d+)*|\.\d+(_\d+)*)(\.(\d+(_\d+)*)?|[eE][+-]?\d+(_\d+)*)*/,

    group: ($) => seq('(', $._any_expression, ')'),

    style_unit: () => choice('px', '%'),

    // ---------- Base ----------
    unit: () => choice('ms', 's'),

    _closing_bracket: (_) => token(prec(-1, '}')),
    _backtick: () => '`',
    // eslint-disable-next-line quotes
    _single_quote: () => "'",
    _double_quote: () => '"',
  },
});
