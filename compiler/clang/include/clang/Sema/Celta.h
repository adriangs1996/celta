#pragma once
#include "clang/AST/ASTConsumer.h"
#include "clang/AST/Attr.h"
#include "clang/AST/Decl.h"
#include "clang/Sema/Sema.h"
#include <functional>
#include <llvm/ADT/MapVector.h>
#include <llvm/ADT/SetVector.h>
#include <llvm/Support/SaveAndRestore.h>
#include <map>
#include <memory>
#include <set>
namespace celta {
using namespace clang;
using Id = const IdentifierInfo *;
struct Interface;
struct Reference {
  enum Kind { Type, Interface, Implementation, Method, TypeParameter };
  SourceLocation use;
  SourceLocation declaration;
  std::string type;
  Kind kind = Type;
  NamedDecl *decl = nullptr;
  const celta::Interface *contract = nullptr;
};
struct Interface {
  SourceLocation location;
  std::string name;
  llvm::MapVector<Id, FunctionDecl *> methods;
};
using TypeKey = const Type *;
inline TypeKey typeKey(QualType T) { return T.getCanonicalType().getTypePtr(); }
struct IncompleteImpl {
  SourceLocation start, open, close;
  const Interface *contract;
  SmallVector<Id, 4> missing;
};
struct Operation {
  FunctionDecl *pattern = nullptr;
  // A promised interface can defer its concrete prototype until first use.
  FunctionDecl *external = nullptr;
  const Interface *owner = nullptr;
  SourceLocation declared{};
  bool defined = false;
  // The symbol that identifies the operation in the shape of its type.
  std::string shape{};
  bool isPublic() const { return external || (owner && !defined); }
  FunctionDecl *prototype(Sema &S, QualType self, Id name);
};
std::string spaceSymbol(const DeclContext *context);
struct Space {
  Id name = nullptr;
  Space *parent = nullptr;
  std::map<Id, std::unique_ptr<Space>> children;
  NamespaceDecl *context = nullptr;
  llvm::DenseMap<Id, NamedDecl *> members;
  llvm::DenseMap<Id, TagDecl *> tags;
  std::map<Id, Interface> contracts;
  NamedDecl *member(Id id) const { return members.lookup(id); }
  Space *child(Id id) const {
    auto it = children.find(id);
    return it == children.end() ? nullptr : it->second.get();
  }
  Space &open(Id id) {
    auto &slot = children[id];
    if (!slot) {
      slot = std::make_unique<Space>();
      slot->name = id;
      slot->parent = this;
    }
    return *slot;
  }
  std::string path() const {
    return parent ? parent->path() + name->getName().str() + "::" : "";
  }
  std::string symbol(Id id) const {
    return "celta.ns." + spaceSymbol(context) + id->getName().str();
  }
};
TypedefDecl *makeParameter(Sema &S, IdentifierInfo *id, SourceLocation loc,
                           unsigned index);
inline const CeltaType *parameter(QualType T) {
  auto *type = T.isNull() ? nullptr : T->getAs<CeltaType>();
  return type && type->isParameter() ? type : nullptr;
}
inline bool isTypeParameter(const NamedDecl *decl) {
  auto *alias = dyn_cast<TypedefDecl>(decl);
  auto *type = alias ? parameter(alias->getUnderlyingType()) : nullptr;
  return type && type->getDecl() == alias;
}
inline unsigned parameterIndex(const TypedefDecl *decl) {
  return parameter(decl->getUnderlyingType())->getIndex();
}
using Bounds = llvm::SmallVector<std::pair<const TypedefDecl *, Interface *>, 4>;
// Every instance whose arguments meet the bounds implements the interface.
struct Conformance {
  Interface *interface;
  Bounds bounds;
  SourceLocation location;
  bool defined = false;
};
struct TypeListInfo : llvm::DenseMapInfo<ArrayRef<QualType>> {
  static unsigned getHashValue(ArrayRef<QualType> types) {
    return llvm::hash_combine_range(llvm::map_range(
        types, [](QualType T) { return T.getAsOpaquePtr(); }));
  }
};
struct Family {
  Space *space;
  RecordDecl *record;
  TypedefDecl *alias;
  SourceLocation start;
  llvm::DenseMap<ArrayRef<QualType>, QualType, TypeListInfo> instances;
  unsigned arity;
  Bounds bounds;
  llvm::DenseMap<const IdentifierInfo *, FunctionDecl *> methods;
  SmallVector<Conformance, 2> conformances;
  Conformance *conformance(const Interface *I) {
    auto *it =
        llvm::find_if(conformances, [&](auto &c) { return c.interface == I; });
    return it == conformances.end() ? nullptr : it;
  }
};
struct Instance {
  Family *family;
  ArrayRef<QualType> types;
};
struct FunctionPattern {
  SmallVector<TypedefDecl *, 4> parameters;
  Bounds bounds;
  SourceRange range;
  llvm::MapVector<ArrayRef<QualType>, FunctionDecl *,
                  llvm::DenseMap<ArrayRef<QualType>, unsigned, TypeListInfo>>
      instances;
};
struct FunctionInstance {
  FunctionDecl *pattern = nullptr;
  ArrayRef<QualType> types;
};
// A generic whose prototype is visible before its body. Callers only see the
// prototype and the body compiles once per shape of its arguments.
struct Generic {
  std::string name;
  FunctionDecl *declaration = nullptr;
  FunctionDecl *definition = nullptr;
  Family *family = nullptr;
  SmallVector<bool, 4> sized;
  FunctionDecl *checked = nullptr;
};
struct Pending {
  Generic *generic;
  SmallVector<QualType> args;
  std::string symbol;
  unsigned depth;
};
struct Result {
  Interface *contract = nullptr;
  QualType type, concrete;
  std::string key, shape, source;
  std::optional<unsigned> parameter;
  bool used = false;
};
struct Unit {
  std::string id;
  std::map<std::string, Result> results;
  llvm::DenseMap<TypeKey, Result *> resultTypes;
  llvm::DenseMap<const TagDecl *, unsigned> localTags;
  // Their order is part of the IR and its cache key.
  llvm::SmallSetVector<FunctionDecl *, 4> deferred;
  std::map<std::string, Generic> generics;
  llvm::DenseMap<FunctionDecl *, Generic *> separate;
  std::map<std::string, std::string> requests;
  // Stand-ins for the parameters while a separate body is checked.
  llvm::DenseSet<const RecordDecl *> abstracts;
  llvm::DenseSet<const FunctionDecl *> ruled;
  llvm::DenseSet<const FunctionDecl *> imports;
  // Each unit makes its own, so another one never asks for them.
  llvm::DenseSet<const FunctionDecl *> thunks;
  Interface sized{{}, "std::Sized", {}};
  // Only set while generating instances for the linker.
  bool generating = false;
  unsigned depth = 0;
  std::vector<Pending> pending;
  std::set<std::string> generated;
  SmallVector<Reference> *references = nullptr;
  // An index does not need the bodies of the headers that it already knows.
  std::function<bool(SourceLocation)> skipBody;
  std::vector<IncompleteImpl> incomplete;
  void interfaceUse(SourceLocation loc, const Interface &I, bool impl = false) {
    if (references)
      references->push_back(
          {loc, I.location, "interface " + I.name,
           impl ? Reference::Implementation : Reference::Interface, nullptr,
           &I});
  }
  void methodUse(SourceLocation loc, Id name, FunctionDecl *fn) {
    if (references)
      references->push_back(
          {loc, fn->getLocation(),
           name->getName().str() + " : " + fn->getType().getAsString(),
           Reference::Method, fn});
  }
  Space global;
  Space *current = &global;
  llvm::DenseMap<TypeKey, llvm::DenseMap<Id, Operation>> operations;
  llvm::DenseMap<TypeKey, llvm::DenseSet<const Interface *>> implements;
  Operation *operation(QualType T, Id id) {
    auto type = operations.find(typeKey(T));
    if (type == operations.end())
      return nullptr;
    auto op = type->second.find(id);
    return op == type->second.end() ? nullptr : &op->second;
  }

  // Where each public operation was declared and where its body is.
  SmallVector<std::pair<SourceLocation, SourceLocation>> definitions;
  std::map<const FunctionDecl *, FunctionPattern> functions;
  llvm::DenseMap<const FunctionDecl *, FunctionInstance> specializations;
  llvm::DenseMap<const Expr *, QualType> receivers;
  void addFunction(FunctionDecl *fn, ArrayRef<TypedefDecl *> params,
                   const Bounds &bounds, SourceRange range) {
    auto &pattern = functions[fn];
    pattern.parameters.assign(params);
    pattern.bounds = bounds;
    pattern.range = range;
  }
  FunctionInstance specialization(const FunctionDecl *fn) const {
    return specializations.lookup(fn);
  }
  llvm::DenseMap<FunctionDecl *, Id> deducedMethods;
  // Operations without a receiver, named as Type::operation.
  llvm::DenseSet<FunctionDecl *> typeFunctions;
  Bounds *active = nullptr;
  // What Self names in the impl being parsed. A generic has no type of its own.
  QualType self;
  Family *selfFamily = nullptr;
  // The depth of the parentheses whose next argument is a function to call later.
  unsigned callable = 0;
  bool parsingOperation = false;
  IdentifierInfo *operationName = nullptr;
  unsigned operationID = 0;
  llvm::DenseMap<FunctionDecl *, Space *> owners;

  std::map<std::pair<Space *, Id>, Family> families;
  llvm::DenseMap<const RecordDecl *, Family *> recordFamilies;
  llvm::DenseMap<TypeKey, Instance> instances;
  const Instance *instance(QualType T) const {
    if (T.isNull())
      return nullptr;
    auto it = instances.find(typeKey(T));
    return it == instances.end() ? nullptr : &it->second;
  }
  Family *family(QualType T) const {
    auto *I = instance(T);
    return I ? I->family : nullptr;
  }
  // The symbols that identify the operations of an instance in the shape of its
  // type.
  std::map<std::pair<TypeKey, Id>, std::string> instanceShapes;

  llvm::DenseSet<FunctionDecl *> instantiating;
  unsigned next = 0;
  // The innermost space that has the first name decides the rest. A type hides
  // the outer spaces with its name.
  Space *space(ArrayRef<Id> path) const {
    for (auto *from = current; from; from = from->parent) {
      if (auto *found = from->child(path.front())) {
        for (auto id : path.drop_front())
          found = found ? found->child(id) : nullptr;
        return found;
      }
      if (isa_and_nonnull<TypedefDecl>(from->member(path.front())))
        return nullptr;
    }
    return nullptr;
  }
  // The compiler provides it, even if nothing opens std.
  bool isSized(ArrayRef<Id> path, Id name) const {
    if (!name->isStr("Sized"))
      return false;
    if (!path.empty())
      return path.size() == 1 && path.front()->isStr("std");
    for (auto *from = current; from->parent; from = from->parent)
      if (from->parent == &global)
        return from->name->isStr("std");
    return false;
  }
  Space *contractSpace(ArrayRef<Id> path, Id name) {
    if (!path.empty())
      return space(path);
    auto *from = current;
    while (from->parent && !from->contracts.count(name))
      from = from->parent;
    return from;
  }
};

inline Unit &unit(Sema &S) {
  if (!S.Celta)
    S.Celta = std::make_unique<Unit>();
  return *S.Celta;
}

bool isAbstract(Unit &U, QualType T);
std::string resultKey(Unit &U, Result &result, ArrayRef<QualType> args);
QualType resultType(Sema &S, Interface &I, std::string key, SourceLocation loc);
ExprResult resultValue(Sema &S, FunctionDecl *fn, Expr *value,
                       SourceLocation loc);
void checkResults(Sema &S, FunctionDecl *fn);
std::string resultShape(Sema &S, Result &result);
bool checkRules(Sema &S, FunctionDecl *spec);
void checkValues(Sema &S, FunctionDecl *spec);
bool isComplete(Sema &S, QualType T);
// On failure, missing is the innermost type that breaks the promise.
bool implements(Sema &S, QualType T, const Interface *I,
                std::pair<QualType, const Interface *> &missing);
FunctionDecl *request(Sema &S, Generic &G, ArrayRef<QualType> args,
                      SourceLocation loc);

FunctionDecl *declareInstance(Sema &S, FunctionDecl *pattern,
                              ArrayRef<QualType> types, SourceLocation loc);
FunctionDecl *instantiate(Sema &S, FunctionDecl *method,
                          ArrayRef<QualType> args, SourceLocation op, Id name);
FunctionDecl *instantiateBody(Sema &S, FunctionDecl *spec, SourceLocation loc,
                              StringRef name, FunctionDecl *external = nullptr);

// Two units name the same type through its declared name and space.
std::string typeSymbol(Unit &U, QualType T);
std::string operationSymbol(Unit &U, QualType Self, Id name);
FunctionDecl *declareOperation(Sema &S, FunctionDecl *G, QualType Self,
                               SourceLocation loc, Id name);

FunctionDecl *genericCallee(Sema &S, Expr *fn);
// The callee is a genericCallee.
FunctionDecl *deduce(Sema &S, Expr *callee, ArrayRef<Expr *> args,
                     SourceLocation Loc);

bool checkFields(Sema &S, Family &F);
// The prototype that an interface gives to a family, or null.
QualType operationType(Sema &S, FunctionDecl *fn, QualType self,
                       SourceLocation loc);
FunctionDecl *prototype(Sema &S, FunctionDecl *required,
                        TypedefDecl *self, SourceLocation loc);
// An implementation for one type that would compete with the one for its
// family.
QualType overlap(Unit &U, Family &F, const Interface *I);
// A method, field or operation of some instance that already has the name.
bool taken(Unit &U, Family &F, Id name);
// Self is the concrete type that owns the operation, if any.
Generic *declareGeneric(Sema &S, FunctionDecl *G, Id name, Family *family,
                        QualType Self = {});
bool defineGeneric(Sema &S, Generic &G, FunctionDecl *definition, bool body);
bool checkEnums(Sema &S, FunctionDecl *pattern);
void checkGeneric(Sema &S, Generic &G);
bool generate(Sema &S, StringRef generic, StringRef shapes);
QualType familyType(Sema &S, Family &F, ArrayRef<QualType> types,
                    SourceLocation loc);
ExprResult byteLiteral(Sema &S, StringLiteral *text);
// io.async(fn, args...) runs a generic of std that takes the whole call as its
// last argument. Returns the position of fn plus one, or zero.
unsigned dispatches(Sema &S, Expr *base, bool arrow, Id id);
ExprResult dispatch(Sema &S, Expr *base, bool arrow, SourceLocation opLoc,
                    Id id, SourceLocation name, ArrayRef<Expr *> args,
                    SourceLocation end);
// A method named without calling it, kept until dispatch knows its receiver.
Expr *unboundMethod(Sema &S, Expr *base, bool arrow, SourceLocation opLoc,
                    Id id, SourceLocation name);
bool hasMethod(Sema &S, Expr *base, bool arrow, Id id);
// The type of an expression in a body that waits for its types, as far as Self
// and the declarations already tell it. Null if they do not.
QualType receiverType(Sema &S, const Expr *E);
// The tree does not keep a type that only chooses an instance.
void typeUse(Sema &S, ParsedType type);
ExprResult bindMethod(Sema &S, Scope *scope, Expr *base, bool arrow,
                      SourceLocation opLoc, const IdentifierInfo *id,
                      SourceLocation name, Expr *&receiver);
// The type that a path names in front of ::, or null if it names a space.
TypeDecl *ownerType(Sema &S, ArrayRef<Id> path);
// Type::id, kept until its type is known inside a generic body.
ExprResult bindTypeFunction(Sema &S, QualType T, Id id, SourceLocation name);
} // namespace celta
