#!/bin/sh
set -eu
sh "$3/tests/celta/client.sh" "$@" deduction/calls.c deduction/invalid.c
ir=$(mktemp)
trap 'rm -f "$ir"' EXIT
"$1" emit-llvm "$3/tests/celta/deduction/calls.c" -O0 -o "$ir"
test "$(grep -c '^define internal .*celta_identity_' "$ir")" = 3
test "$(grep -c '^define internal .*celta_descend_' "$ir")" = 1
grep -Fq '!"llvm.loop.unroll.count", i32 4}' "$ir"
grep -Fq '!"llvm.loop.unroll.count", i32 8}' "$ir"
"$1" cc -fcelta -fsyntax-only -Xclang -ast-dump "$3/tests/celta/deduction/calls.c" > "$ir"
grep -q 'CeltaMemberExpr' "$ir"
grep -q 'CeltaType ' "$ir"
if grep -Eq 'CXXDependentScopeMemberExpr|TemplateTypeParmDecl|FunctionTemplateDecl' "$ir"; then exit 1; fi
