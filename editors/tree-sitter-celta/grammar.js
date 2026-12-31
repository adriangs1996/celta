/// <reference types="tree-sitter-cli/dsl" />
// @ts-check

const C = require('tree-sitter-c/grammar');

const PREC = {
  ...C.PREC,
  QUALIFIED: 18,
};

// C23 pone los atributos tras la palabra clave: `struct [[nodiscard]] { ... }`.
const attributed = ($, [keyword, ...rest]) => seq(keyword, repeat($.attribute_declaration), ...rest);

module.exports = grammar(C, {
  name: 'celta',

  inline: ($, original) => [
    ...original,
    $._ident,
    $._contextual_keyword,
    $._namespace_identifier,
  ],

  conflicts: ($, original) => [
    ...original,
    [$.storage_class_specifier, $.placeholder_type_specifier],
    [$.qualified_identifier, $.qualified_type],
    [$.type_specifier, $.namespace_definition],
    [$.type_specifier, $.interface_definition],
    [$.type_specifier, $.impl_definition],
    [$.expression, $.generic_type],
    [$.expression, $.generic_type, $.generic_declaration],
    [$.type_specifier, $.generic_parameter],
    // `f({})`: a block only as the argument of a macro.
    [$.compound_statement, $.initializer_list],
    [$.comma_expression, $.initializer_pair],
    [$.comma_expression, $.initializer_list],
  ],

  rules: {
    string_literal: ($, original) => {
      const [prefix, ...rest] = original.members;
      return seq(choice(prefix, 'b"'), ...rest);
    },

    _top_level_item: ($, original) => choice(
      original,
      $.namespace_definition,
      $.interface_definition,
      $.impl_definition,
      $.generic_declaration,
    ),

    _block_item: ($, original) => choice(
      original,
      $.namespace_definition,
      $.interface_definition,
      $.impl_definition,
      $.generic_declaration,
    ),

    // Contextual Celta introducers remain valid C identifiers outside their
    // syntactic position (e.g. `typedef int interface, impl, namespace, generic;`).
    _contextual_keyword: _ => choice(
      'namespace',
      'interface',
      'impl',
      'generic',
      'defer',
    ),

    _ident: $ => choice(
      $.identifier,
      alias($._contextual_keyword, $.identifier),
    ),

    _type_identifier: $ => alias($._ident, $.type_identifier),
    _field_identifier: $ => alias($._ident, $.field_identifier),
    _statement_identifier: $ => alias($._ident, $.statement_identifier),
    _namespace_identifier: $ => alias($._ident, $.namespace_identifier),

    _declarator: ($, original) => choice(
      original,
      alias($._contextual_keyword, $.identifier),
    ),

    _declaration_declarator: ($, original) => choice(
      original,
      alias($._contextual_keyword, $.identifier),
    ),

    _assignment_left_expression: ($, original) => choice(
      original,
      alias($._contextual_keyword, $.identifier),
      $.qualified_identifier,
    ),

    _expression_not_binary: ($, original) => choice(
      original,
      alias($._contextual_keyword, $.identifier),
      $.qualified_identifier,
    ),

    // Outside its namespace a tag is qualified: `struct panel::Frame frame;`.
    struct_specifier: ($, original) => choice(
      prec.right(attributed($, original.content.members)),
      seq('struct', field('name', $.qualified_type)),
    ),
    union_specifier: ($, original) => choice(
      original,
      seq('union', field('name', $.qualified_type)),
    ),
    enum_specifier: ($, original) => choice(
      attributed($, original.members),
      seq('enum', field('name', $.qualified_type)),
    ),

    // `defer { ... }` runs the block when the scope ends. Outside that position
    // `defer` is an identifier. With `_Defer` any statement can follow.
    defer_statement: $ => prec.dynamic(2, choice(
      seq('defer', field('body', $.compound_statement)),
      seq('_Defer', field('body', $.statement)),
    )),

    _non_case_statement: ($, original) => choice(original, $.defer_statement),

    // Qualified names: `std::Bytes`, `panel::send`, `std::Span<T>`, `List<int>::of`.
    qualified_identifier: $ => prec.right(PREC.QUALIFIED, seq(
      field('scope', choice($._namespace_identifier, $.qualified_namespace, $.generic_type)),
      '::',
      field('name', $._ident),
    )),

    qualified_namespace: $ => prec.left(seq(
      field('scope', choice($._namespace_identifier, $.qualified_namespace)),
      '::',
      field('name', $._namespace_identifier),
    )),

    qualified_type: $ => prec.right(PREC.QUALIFIED, seq(
      field('scope', choice($._namespace_identifier, $.qualified_namespace)),
      '::',
      field('name', $._type_identifier),
    )),

    // Braces initialize the parameter: `User::init({.name = "x"})`.
    argument_list: $ => seq(
      '(',
      optional(C.commaSep1(choice($.expression, $.compound_statement, prec.dynamic(1, $.initializer_list)))),
      ')',
    ),

    // Generic type instantiations: `Span<T>`, `std::Span<T>`, `Span<Entry<K, V>>`.
    type_argument_list: $ => seq(
      '<',
      C.commaSep1($.type_descriptor),
      '>',
    ),

    generic_type: $ => prec.dynamic(1, seq(
      field('name', choice($._type_identifier, $.qualified_type)),
      field('arguments', $.type_argument_list),
    )),

    placeholder_type_specifier: _ => 'auto',

    type_specifier: ($, original) => choice(
      original,
      $.placeholder_type_specifier,
      $.qualified_type,
      $.generic_type,
    ),

    // 1. Namespaces: `namespace panel { ... }`, `namespace panel::input { ... }`
    namespace_definition: $ => prec.dynamic(2, seq(
      'namespace',
      field('name', choice($._namespace_identifier, $.qualified_namespace)),
      field('body', $.declaration_list),
    )),

    // 2. Interfaces: `interface Writer { ... }`
    interface_definition: $ => prec.dynamic(2, seq(
      'interface',
      field('name', $._type_identifier),
      field('body', $.declaration_list),
    )),

    // 3. Implementations: `impl Span<T> { ... }` `impl std::Writer for Output { ... }`
    //    or the promise `impl std::Writer for Output;`
    impl_definition: $ => prec.dynamic(2, seq(
      'impl',
      choice(
        seq(
          field('interface', choice($._type_identifier, $.qualified_type, $.generic_type)),
          'for',
          field('type', $.type_specifier),
          choice(field('body', $.declaration_list), ';'),
        ),
        seq(field('type', $.type_specifier), field('body', $.declaration_list)),
      ),
    )),

    // 4. Generic declarations and interface bounds:
    //    `generic<W: std::Reader & std::Writer> ...`
    interface_bound: $ => choice(
      $._type_identifier,
      $.qualified_type,
      $.generic_type,
    ),

    interface_bounds: $ => seq(
      $.interface_bound,
      repeat(seq('&', $.interface_bound)),
    ),

    generic_parameter: $ => seq(
      field('name', $._type_identifier),
      optional(seq(':', field('bounds', $.interface_bounds))),
    ),

    generic_parameter_list: $ => seq(
      '<',
      C.commaSep1($.generic_parameter),
      '>',
    ),

    generic_declaration: $ => prec.dynamic(2, seq(
      'generic',
      field('parameters', $.generic_parameter_list),
      field('declaration', choice(
        $.function_definition,
        $.declaration,
        $.type_definition,
        $.impl_definition,
      )),
    )),
  },
});
