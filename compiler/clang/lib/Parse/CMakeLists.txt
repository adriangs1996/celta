# Modified by the Celta project.
set(LLVM_LINK_COMPONENTS
  MC
  MCParser
  Support
  TargetParser
  )

add_clang_library(clangParse
  ParseAST.cpp
  ParseCeltaContract.cpp
  ParseCeltaExpr.cpp
  ParseCeltaGeneric.cpp
  ParseCeltaNamespace.cpp
  ParseCeltaType.cpp
  ParseDecl.cpp
  ParseExpr.cpp
  ParseInit.cpp
  ParsePragma.cpp
  ParseStmt.cpp
  ParseStmtAsm.cpp
  Parser.cpp

  LINK_LIBS
  clangAST
  clangBasic
  clangLex
  clangSema

  DEPENDS
  ClangDriverOptions
  )
