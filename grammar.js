/**
 * @file Angular Grammar for tree-sitter
 * @author Dennis van den Berg <dennis@vdberg.dev>
 * @license MIT
 */

/* eslint-disable-next-line spaced-comment */
/// <reference types="tree-sitter-cli/dsl" />

const HTML = require('tree-sitter-html/grammar');

// The names that Angular's NAMED_ENTITIES map to each printable ASCII character. Generated from
// @angular/compiler 22.3.2 by scripts/character-references.mjs.
const NAMED_REFERENCES = {
  // <character-references>
  '!': ['excl'],
  '"': ['QUOT', 'quot'],
  '#': ['num'],
  '$': ['dollar'],
  '%': ['percnt'],
  '&': ['AMP', 'amp'],
  '\'': ['apos'],
  '(': ['lpar'],
  ')': ['rpar'],
  '*': ['ast', 'midast'],
  '+': ['plus'],
  ',': ['comma'],
  '.': ['period'],
  '/': ['sol'],
  ':': ['colon'],
  ';': ['semi'],
  '<': ['LT', 'lt'],
  '=': ['equals'],
  '>': ['GT', 'gt'],
  '?': ['quest'],
  '@': ['commat'],
  '[': ['lbrack', 'lsqb'],
  '\\': ['bsol'],
  ']': ['rbrack', 'rsqb'],
  '^': ['Hat'],
  '_': ['UnderBar', 'lowbar'],
  '`': ['DiacriticalGrave', 'grave'],
  '{': ['lbrace', 'lcub'],
  '|': ['VerticalLine', 'verbar', 'vert'],
  '}': ['rbrace', 'rcub'],
  // </character-references>
};

// A pattern for any character reference that Angular decodes to one of `chars`: a named one, or a
// decimal or hex one with any number of leading zeros (_consumeEntity in Angular's ml_parser).
const references = (chars) => {
  const codes = [...chars].map((c) => c.charCodeAt(0));
  const hex = codes.map((code) => code.toString(16).replace(/[a-f]/g, (d) => `[${d}${d.toUpperCase()}]`));
  const names = [...chars].flatMap((c) => NAMED_REFERENCES[c] ?? []);
  return [`&#0*(${codes.join('|')});`, `&#[xX]0*(${hex.join('|')});`, ...(names.length ? [`&(${names.join('|')});`] : [])].join('|');
};

const escape = (c) => c.replace(/[\\^$.*+?()[\]{}|]/g, '\\$&');

// A token for every spelling of `text`, or with `raw` false, for the spellings that hold at least
// one reference: plain characters up to the first reference, then any spelling.
const spellings = (text, raw) => {
  const chars = [...text];
  const any = (c) => `(${escape(c)}|${references(c)})`;
  if (raw) {
    return token(new RegExp(chars.map(any).join('')));
  }
  const pattern = chars.map((c, i) =>
    chars.slice(0, i).map(escape).join('') + `(${references(c)})` + chars.slice(i + 1).map(any).join(''),
  );
  return token(new RegExp(pattern.join('|')));
};

// The characters a class such as `a-zA-Z_\$` matches.
const classChars = (body) => {
  let chars = '';
  for (let i = 0; i < body.length; i++) {
    const c = body[i] === '\\' ? body[++i] : body[i];
    if (body[i + 1] === '-' && i + 2 < body.length) {
      for (let code = c.charCodeAt(0); code <= body.charCodeAt(i + 2); code++) chars += String.fromCharCode(code);
      i += 2;
    } else {
      chars += c === 'd' && body[i - 1] === '\\' ? '0123456789' : c;
    }
  }
  return chars;
};

// The pattern with each character class, escaped character and plain letter, digit or `_` also
// matching a reference to the characters it matches. Negated classes stay as they are.
const decodePattern = (source) => {
  let decoded = '';
  for (let i = 0; i < source.length;) {
    let atom = source[i];
    let chars = /[A-Za-z0-9_]/.test(atom) ? atom : '';
    if (atom === '[') {
      let end = i + 1;
      while (source[end] !== ']') end += source[end] === '\\' ? 2 : 1;
      atom = source.slice(i, end + 1);
      chars = source[i + 1] === '^' ? '' : classChars(source.slice(i + 1, end));
    } else if (atom === '\\') {
      atom = source.slice(i, i + 2);
      chars = atom === '\\d' ? '0123456789' : /[A-Za-z]/.test(atom[1]) ? '' : atom[1];
    }
    decoded += chars ? `(${atom}|${references(chars)})` : atom;
    i += atom.length;
  }
  return decoded;
};

// `,` and `)` also end block parameters, and quotes end attribute values, where Angular reads them
// raw. One token for every spelling would compete with the plain token in the same parse states,
// so their references get a token of their own.
const SHARED = /[,)"']/;

// Angular decodes references in text and attribute values before it lexes an expression, so each
// token in a rule an expression reaches also matches its spellings with references. Punctuation
// and string quotes keep the plain token's name, and so do keywords, whose spellings with references
// win over an identifier of the same length. `${` stays plain, because template characters read
// its `$`.
const decodeReferences = (angular) => {
  const {rules} = angular.grammar;
  const quotes = {_double_quote: '"', _single_quote: "'"};
  const reached = new Set(['_backtick']);
  const spell = (rule, text, aliased) => {
    const name = (spelled) => (aliased ? spelled : alias(spelled, text));
    return SHARED.test(text) ? choice(rule, name(spellings(text, false))) : name(spellings(text, true));
  };
  const decode = (rule, aliased = false) => {
    switch (rule.type) {
      case 'STRING':
        if (/^[a-z]+$/.test(rule.value)) {
          return choice(rule, aliased ? spellings(rule.value, false) : alias(spellings(rule.value, false), rule.value));
        }
        return /^[!-~]+$/.test(rule.value) && !/[A-Za-z0-9_$]/.test(rule.value) ? spell(rule, rule.value, aliased) : rule;
      case 'PATTERN':
        return {...rule, value: decodePattern(rule.value)};
      case 'SYMBOL':
        if (rule.name in quotes) {
          return spell(rule, quotes[rule.name], aliased);
        }
        reach(rule.name);
        return rule;
      case 'TOKEN':
      case 'IMMEDIATE_TOKEN':
        return rule;
      default: {
        const inner = aliased || rule.type === 'ALIAS';
        return {
          ...rule,
          ...(rule.content && {content: decode(rule.content, inner)}),
          ...(rule.members && {members: rule.members.map((member) => decode(member, inner))}),
        };
      }
    }
  };
  const reach = (name) => {
    if (!reached.has(name) && name in rules) {
      reached.add(name);
      rules[name] = decode(rules[name]);
    }
  };
  reach('_any_expression');
};

const PREC = {
  ARROW: 0,
  CALL: 1,
  ALIAS: 2,
};

module.exports = grammar(HTML, {
  name: 'angular',

  // Angular's HTML lexer also skips U+00A0 and the control characters below a space between
  // attributes (chars.isWhitespace). Text that starts with one still starts there.
  extras: ($) => [$.comment, /[\t-\x20\xA0]+/],

  conflicts: ($) => [
    [$.arrow_function_parameters, $._primitive],
  ],

  externals: ($, original) =>
    original.concat([
      $._interpolation_start,
      $._interpolation_end,
      $._control_flow_start,
      $._empty_quoted_string,
      $._empty_attribute_value,
      $._double_quoted_value_text,
      $._single_quoted_value_text,
      $._unquoted_value_text,
      $._brace_before_entity,
      $._unquoted_value_end,
      $._reference_string,
      $._reference_template_string,
      $._escapable_raw_text,
      $._text_run,
      $._after_nul,
    ]),

  rules: {
    // ---------- Root ---------
    _node: ($, original) =>
      choice(
        alias($._text_run, $.text),
        prec(1, $.icu_expression),
        $._after_nul,
        prec(1, $.interpolation),
        prec(1, $._any_statement),
        alias($._escapable_raw_text, $.text),
        original,
        $.processing_instruction,
      ),

    // Angular makes an entity only when `;` ends it (_consumeEntity), so `&amp` without one is text.
    entity: (_) => /&(#[xX][0-9a-fA-F]+|#[0-9][0-9a-fA-F]*|[A-Za-z][A-Za-z0-9]*);/,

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

    // Angular reads `<?` up to the first `?` or `>` outside quotes, and that `?` must precede `>`
    // (_consumeProcessingInstruction in ml_parser/lexer.ts).
    processing_instruction: (_) =>
      token(seq('<?', /([^?>"'`]|"([^"\\]|\\[\s\S])*"|'([^'\\]|\\[\s\S])*'|`([^`\\]|\\[\s\S])*`)*/, choice('?>', '>'))),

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
          $.assignment_expression,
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
        seq('(', field('value', $.expression), ')', field('body', $.switch_body)),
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
          seq(alias('on', $.special_keyword), field('trigger', $._primitive)),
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
        field('value', $.expression),
        ';',
        alias('track', $.special_keyword),
        field('track', $.expression),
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

    if_condition: ($) => prec.right(PREC.CALL, $._any_expression),
    if_reference: ($) => seq(';', alias('as', $.special_keyword), $.identifier),

    // ---------- Expressions -----------
    _any_expression: ($) =>
      choice(
        $.arrow_function,
        $.binary_expression,
        $.unary_expression,
        $.expression,
        $.ternary_expression,
        $.nullish_coalescing_expression,
        $.regular_expression,
        prec(3, $.conditional_expression),
      ),

    arrow_function: ($) =>
      prec.right(
        PREC.ARROW,
        seq(
          field('parameters', choice(
            $.identifier,
            $.arrow_function_parameters,
          )),
          '=>',
          field('body', $._any_expression),
        ),
      ),

    arrow_function_parameters: ($) =>
      seq(
        '(',
        optional(seq(
          $.identifier,
          repeat(seq(',', $.identifier)),
        )),
        ')',
      ),

    regular_expression: ($) =>
      seq(
        '/',
        field('pattern', $.regular_expression_pattern),
        token.immediate(prec(1, '/')),
        optional(field('flags', $.regular_expression_flags)),
        optional(seq('.', $.call_expression)),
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

    assignment_expression: ($) =>
      seq(
        field('name', choice($.member_expression, $.identifier)),
        '=',
        field('value', $._any_expression),
      ),

    // -------- ICU expressions ---------
    icu_expression: ($) =>
      seq(
        '{',
        choice($._any_expression, $.concatenation_expression),
        ',',
        $.icu_clause,
        ',',
        repeat($.icu_case),
        '}',
      ),

    icu_clause: () => choice('plural', 'select'),

    icu_case: ($) => seq($.icu_category, '{', repeat($._node), '}'),

    icu_category: () => /[^{}\s]([^{}]*[^{}\s])?/i,

    // ---------- Interpolation ---------
    interpolation: ($) =>
      seq(
        alias($._interpolation_start, '{{'),
        choice($._any_expression, $.concatenation_expression),
        alias($._interpolation_end, '}}'),
      ),

    concatenation_expression: ($) =>
      prec(
        2,
        seq($._primitive, '+', $.expression, optional(repeat(seq('+', $._primitive)))),
      ),

    // ---------- Property Binding ---------
    attribute: ($) =>
      choice(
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
          alias($._canonical_name, $.binding_name),
          alias($._canonical_class_binding, $.class_binding),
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
      seq(token(prec(1, 'bindon-')), alias($._canonical_name, $.binding_name), $._binding_assignment),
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

    // The prefix and the name are one HTML attribute name, which ends at whitespace (isNameEnd), so
    // each part follows the one before it directly and ranks above an attribute name there.
    _canonical_name: ($) =>
      seq(
        alias($._canonical_identifier, $.identifier),
        repeat(
          seq(
            alias($._canonical_dot, '.'),
            choice(
              alias($._canonical_identifier, $.identifier),
              field('unit', alias(token.immediate(prec(1, choice('px', '%'))), $.style_unit)),
            ),
          ),
        ),
        optional(alias($._canonical_dot, '.')),
      ),
    _canonical_event_name: ($) =>
      seq(
        optional(
          seq(
            field('target', alias($._canonical_identifier, $.identifier)),
            alias(token.immediate(':'), ':'),
          ),
        ),
        $._canonical_name,
      ),
    _canonical_class_binding: ($) =>
      seq(
        alias(token.immediate(prec(1, 'class')), $.identifier),
        optional(seq(alias($._canonical_dot, '.'), $.class_name)),
      ),
    _canonical_identifier: (_) => token.immediate(prec(1, /[-_$\p{L}\p{M}\p{N}]+/)),
    _canonical_dot: (_) => token.immediate(prec(1, '.')),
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
            ...[$._double_quote, $._single_quote].map((quote) =>
              seq(
                '=',
                quote,
                choice(
                  seq(optional(':'), choice($.structural_expression, $.structural_declaration)),
                  ':',
                ),
                quote,
              ),
            ),
          ),
        ),
      ),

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
          alias('let', $.special_keyword),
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

    _binding_separator: (_) => choice(';', ','),

    structural_assignment: ($) =>
      choice(
        $._let_declaration,
        prec(1, seq(field('name', $._binding_key), ':', field('value', $.identifier))),
        seq(
          field('name', $._binding_key),
          optional(':'),
          field('value', $._any_expression),
          optional($._alias),
        ),
        seq(field('name', $._binding_key), optional(':'), $._alias),
      ),

    _bare_key: ($) => prec(1, seq(field('name', $._binding_key), optional(':'))),

    _let_declaration: ($) => seq(alias('let', $.special_keyword), $._let_binding),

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
        seq(field('name', $._binding_key), field('operator', '='), field('value', $._binding_key)),
        field('name', $._binding_key),
      ),

    // expectTemplateBindingKey: identifiers, keywords and strings joined by `-`. The token covers
    // keys made of names only, and the sequence covers keys with a string part, as in `'a'-b`.
    // A `-` after a key part always continues the key, so `key -1` is not a key and a negative value.
    _binding_key: ($) => prec.right(seq($._key_part, repeat(seq('-', $._key_part)))),
    _key_part: ($) =>
      choice(
        $.identifier,
        alias($._hyphenated_key, $.identifier),
        $.string,
        alias(choice('then', 'else', 'context'), $.special_keyword),
      ),
    _hyphenated_key: (_) => {
      const name = /[a-zA-Z_$][a-zA-Z0-9_$]*/.source;
      return token(new RegExp(`${name}(\\s*-\\s*${name})+`));
    },

    _structural_operator: ($) => prec(PREC.ALIAS, $.identifier),
    _alias: ($) => seq(alias('as', $.special_keyword), field('alias', $._binding_key)),

    // ---------- Bindings ----------
    property_binding: ($) =>
      seq('[', choice($.binding_name, $.class_binding), ']', $._binding_assignment),
    event_binding: ($) =>
      seq('(', alias($._event_name, $.binding_name), ')', $._binding_assignment),
    two_way_binding: ($) => seq('[(', $.binding_name, ')]', $._binding_assignment),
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

    _binding_assignment: ($) =>
      choice(
        seq('=', alias($._empty_quoted_string, '""')),
        seq(
          '=',
          $._double_quote,
          optional(choice($._any_expression, $.assignment_expression)),
          repeat(seq(';', optional(choice($._any_expression, $.assignment_expression)))),
          $._double_quote,
        ),
      ),

    binding_identifier: () => /[-_$\p{L}\p{M}\p{N}]+/,
    binding_name: ($) => $._binding_primitive,
    // Every segment of a dotted name is a child of binding_name, so one query pattern selects each
    // segment of (keydown.control.alt.shift.enter) the same way.
    _binding_primitive: ($) =>
      seq(
        alias($.binding_identifier, $.identifier),
        repeat(
          seq(
            alias($._binding_name_dot, '.'),
            choice(alias($.binding_identifier, $.identifier), field('unit', $.style_unit)),
          ),
        ),
        // [title.] names the property `title.`.
        optional(alias($._binding_name_dot, '.')),
      ),

    _event_name: ($) =>
      seq(
        optional(seq(field('target', alias($.binding_identifier, $.identifier)), ':')),
        $._binding_primitive,
      ),

    class_binding: ($) =>
      seq(
        alias('class', $.identifier),
        optional(seq(alias($._binding_name_dot, '.'), $.class_name)),
      ),

    class_name: () =>
      token(
        repeat1(
          choice(
            /[\!a-zA-Z0-9_\-\/:'"().]+/, // regular characters (no brackets)
            /\[[^\]]+\]/, // bracket pairs for arbitrary variants like [size='large']
          ),
        ),
      ),

    _normal_attribute: ($) =>
      seq(
        $.attribute_name,
        optional(seq('=', $._attribute_value)),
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

    // ---------- Expressions ---------
    // untagged template literal
    template_string: ($) =>
      seq(
        $._backtick,
        repeat(choice($.template_chars, $.template_substitution)),
        $._backtick,
      ),

    template_chars: (_) => token.immediate(prec(1, /(?:[^$`\\]+|\\.)+/)),

    template_substitution: ($) => seq('${', $._any_expression, '}'),

    // Expression
    expression: ($) => seq($._primitive, optional(field('pipes', $.pipe_sequence))),

    // Unary expression
    unary_expression: ($) =>
      seq(field('operator', alias('!', $.unary_operator)), field('value', choice($.expression, $.unary_expression))),

    // Binary expression
    binary_expression: ($) =>
      prec.left(
        PREC.CALL,
        seq(
          field('left', $.expression),
          field('operator', $._binary_op),
          field('right', choice($.binary_expression, $.expression)),
        ),
      ),

    // Ternary expression
    ternary_expression: ($) =>
      prec.right(
        PREC.CALL,
        seq(
          field('condition', $._any_expression),
          alias('?', $.ternary_operator),
          field('consequence', choice($.group, $._primitive, $._short_concat_expression)),
          alias(':', $.ternary_operator),
          field('alternative', choice($.group, $._any_expression)),
        ),
      ),

    _short_concat_expression: ($) => seq($._primitive, '+', $._primitive),

    // Nullish coalescing expression
    nullish_coalescing_expression: ($) =>
      seq(
        field('condition', $._any_expression),
        alias('??', $.coalescing_operator),
        field('default', $._primitive),
      ),

    // Conditional expression
    conditional_expression: ($) =>
      prec.right(
        PREC.CALL,
        seq(
          field('left', choice($._primitive, $.unary_expression, $.binary_expression)),
          alias(choice('||', '&&'), $.conditional_operator),
          field(
            'right',
            choice(
              $._primitive,
              $.unary_expression,
              $.binary_expression,
              $.conditional_expression,
            ),
          ),
        ),
      ),

    // ---------- Pipes ---------
    pipe_sequence: ($) => repeat1(seq(alias('|', $.pipe_operator), $.pipe_call)),

    pipe_call: ($) =>
      seq(field('name', $.identifier), optional(field('arguments', $.pipe_arguments))),

    pipe_arguments: ($) => repeat1($._pipe_argument),
    _pipe_argument: ($) => seq(':', $._primitive),

    // ---------- Primitives ----------
    _primitive: ($) =>
      choice(
        $.object,
        $.array,
        $.identifier,
        $.string,
        $.template_string,
        alias($._reference_template_string, $.template_string),
        $.number,
        $.group,
        $.call_expression,
        $.member_expression,
        $.bracket_expression,
      ),

    // Object
    object: ($) => seq('{', repeat(choice($.pair, $._shorthand, seq($.spread, optional(',')))), '}'),

    pair: ($) =>
      seq(
        field('key', choice($.identifier, $.string)),
        ':',
        field('value', $._any_expression),
        optional(','),
      ),

    _shorthand: ($) => seq($.identifier, optional(',')),
    spread: ($) => seq('...', $._primitive),

    // Array
    array: ($) =>
      seq(
        '[',
        optional(seq(
          choice($.expression, $.unary_expression, $.spread),
          repeat(seq(',', choice($.expression, $.unary_expression, $.spread))),
        )),
        ']',
      ),

    // Identifier
    identifier: () => /[a-zA-Z_\$][a-zA-Z0-9_\$]*/,

    // String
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

    // Number
    number: () => /[0-9]+\.?[0-9]*/,

    // Group
    group: ($) => seq('(', $._any_expression, ')'),

    // Call expression
    call_expression: ($) =>
      prec.left(
        PREC.CALL,
        seq(
          field('function', $.identifier),
          '(',
          optional(field('arguments', $.arguments)),
          ')',
        ),
      ),
    arguments: ($) =>
      seq(
        choice($._primitive, $.binary_expression, $.unary_expression, $._timed_argument, $.spread, $.arrow_function),
        repeat(seq(',', choice($._primitive, $.spread, $.arrow_function))),
      ),

    _timed_argument: ($) => seq($.number, $.unit),

    // Member expression
    member_expression: ($) =>
      seq(
        field('object', $._primitive),
        choice(
          seq(
            choice('.', '?.', '!.'),
            choice(field('property', $.identifier), field('call', $.call_expression)),
          ),
        ),
      ),

    style_unit: () => choice('px', '%'),

    // Bracket expression
    bracket_expression: ($) =>
      prec.left(
        PREC.CALL,
        seq(
          field('object', $._primitive),
          '[',
          field('property', $._any_expression),
          ']',
        ),
      ),

    // ---------- Base ----------
    unit: () => choice('ms', 's'),

    _closing_bracket: (_) => token(prec(-1, '}')),
    _backtick: () => '`',
    // eslint-disable-next-line quotes
    _single_quote: () => "'",
    _double_quote: () => '"',
    _binary_op: () =>
      choice(
        '+',
        '-',
        '/',
        '*',
        '**',
        '%',
        '==',
        '===',
        '!=',
        '!==',
        '&&',
        '||',
        '<',
        '<=',
        '>',
        'in',
        '>=',
        '+=',
        '-=',
        '*=',
        '/=',
        '%=',
        '**=',
        '<<=',
        '>>=',
        '>>>=',
        '&=',
        '^=',
        '|=',
        '&&=',
        '||=',
        '??=',
      ),
  },
});

decodeReferences(module.exports);
