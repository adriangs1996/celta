# Modified by the Celta project.
set(LLVM_LINK_COMPONENTS
  Option
  FrontendOpenMP
  Support
  TargetParser
  )

add_subdirectory(Core)
add_subdirectory(Inclusions)

add_clang_library(clangTooling
  ArgumentsAdjusters.cpp
  CompilationDatabase.cpp
  ExpandResponseFilesCompilationDatabase.cpp
  FileMatchTrie.cpp
  GuessTargetAndModeCompilationDatabase.cpp
  InterpolatingCompilationDatabase.cpp
  JSONCompilationDatabase.cpp
  LocateToolCompilationDatabase.cpp
  Tooling.cpp

  DEPENDS
  ClangDriverOptions
  omp_gen

  LINK_LIBS
  clangAST
  clangBasic
  clangDriver
  clangOptions
  clangFrontend
  clangLex
  clangSerialization
  ${LLVM_PTHREAD_LIB}
  )
