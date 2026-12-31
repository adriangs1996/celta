[
  (namespace_definition)
  (interface_definition)
  (impl_definition)
  (generic_declaration)
  (function_definition)
  (compound_statement)
  (for_statement)
  (if_statement)
  (while_statement)
  (do_statement)
] @local.scope

(generic_parameter
  name: (type_identifier) @local.definition.type)

(type_definition
  declarator: (type_identifier) @local.definition.type)

(interface_definition
  name: (type_identifier) @local.definition.type)

(namespace_definition
  name: (namespace_identifier) @local.definition.namespace)

(namespace_definition
  name: (qualified_namespace
    name: (namespace_identifier) @local.definition.namespace))

(parameter_declaration
  declarator: (identifier) @local.definition.parameter)

(parameter_declaration
  declarator: (pointer_declarator
    declarator: (identifier) @local.definition.parameter))

(declaration
  declarator: (identifier) @local.definition.var)

(init_declarator
  declarator: (identifier) @local.definition.var)

(identifier) @local.reference
(type_identifier) @local.reference
