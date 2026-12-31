; Identifiers and constants
(identifier) @variable

((identifier) @constant
  (#match? @constant "^[A-Z][A-Z0-9_]*$"))

(field_identifier) @variable.member
(statement_identifier) @label
(namespace_identifier) @module

; Types
(type_identifier) @type
(primitive_type) @type.builtin
(sized_type_specifier) @type.builtin
(placeholder_type_specifier) @type.builtin

((type_identifier) @type.builtin
  (#eq? @type.builtin "Self"))

(type_definition
  declarator: (type_identifier) @type.definition)

(interface_definition
  name: (type_identifier) @type.definition)

(generic_parameter
  name: (type_identifier) @type)

(interface_bound
  (type_identifier) @type)

(interface_bound
  (qualified_type
    name: (type_identifier) @type))

; Functions and methods
(call_expression
  function: (identifier) @function.call)

(call_expression
  function: (qualified_identifier
    name: (identifier) @function.call))

(call_expression
  function: (field_expression
    field: (field_identifier) @function.method.call))

(function_declarator
  declarator: (identifier) @function)

(impl_definition
  body: (declaration_list
    (function_definition
      declarator: [
        (function_declarator
          declarator: (identifier) @function.method)
        (pointer_declarator
          declarator: (function_declarator
            declarator: (identifier) @function.method))
      ])))

(interface_definition
  body: (declaration_list
    (declaration
      declarator: [
        (function_declarator
          declarator: (identifier) @function.method)
        (pointer_declarator
          declarator: (function_declarator
            declarator: (identifier) @function.method))
      ])))

(parameter_declaration
  declarator: (identifier) @variable.parameter)

(parameter_declaration
  declarator: (pointer_declarator
    declarator: (identifier) @variable.parameter))

(preproc_function_def
  name: (identifier) @function.macro)

; Celta keywords
(namespace_definition "namespace" @keyword)
(interface_definition "interface" @keyword.type)
(impl_definition "impl" @keyword)
(impl_definition "for" @keyword)
(generic_declaration "generic" @keyword)
(defer_statement ["defer" "_Defer"] @keyword)

; C23 keywords
[
  "struct"
  "union"
  "enum"
  "typedef"
] @keyword.type

[
  "const"
  "constexpr"
  "volatile"
  "restrict"
  "static"
  "extern"
  "inline"
  "register"
  "thread_local"
] @keyword.modifier

[
  "if"
  "else"
  "switch"
  "case"
  "default"
] @keyword.conditional

[
  "for"
  "while"
  "do"
  "break"
  "continue"
] @keyword.repeat

[
  "return"
  "goto"
] @keyword.return

[
  "sizeof"
  "alignof"
  "offsetof"
  "_Generic"
] @keyword.operator

; Preprocessor
[
  "#define"
  "#elif"
  "#elifdef"
  "#elifndef"
  "#else"
  "#endif"
  "#if"
  "#ifdef"
  "#ifndef"
  "#include"
  (preproc_directive)
] @keyword.directive

; Literals
(string_literal) @string
(system_lib_string) @string.special.path
(escape_sequence) @string.escape
(char_literal) @character
(number_literal) @number
(true) @boolean
(false) @boolean
(null) @constant.builtin

; Operators and punctuation
[
  "--"
  "-"
  "-="
  "->"
  "="
  "!="
  "*"
  "*="
  "/"
  "/="
  "%"
  "%="
  "&"
  "&="
  "&&"
  "|"
  "|="
  "||"
  "^"
  "^="
  "~"
  "!"
  "+"
  "++"
  "+="
  "<"
  "<="
  "<<"
  "<<="
  ">"
  ">="
  ">>"
  ">>="
  "=="
  "?"
  ":"
] @operator

[
  "."
  ","
  ";"
  "::"
] @punctuation.delimiter

[
  "("
  ")"
  "["
  "]"
  "{"
  "}"
] @punctuation.bracket

(generic_parameter_list
  [
    "<"
    ">"
  ] @punctuation.bracket)

(type_argument_list
  [
    "<"
    ">"
  ] @punctuation.bracket)

; Comments
(comment) @comment
