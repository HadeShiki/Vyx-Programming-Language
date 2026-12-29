#pragma once

#include "vyx/support/source.hpp"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "vyx/sema/type.hpp"

namespace vyx::ast {

struct BaseExpr {
    SourceLocation location;
    virtual ~BaseExpr() = default;
};

struct LiteralExpr : BaseExpr {
    std::variant<std::monostate, bool, std::int64_t, double, std::string> value;
};

struct IdentifierExpr : BaseExpr {
    std::string name;
    int resolvedSlot = -1;
    int resolvedUpvalueIndex = -1;  /* >=0 when this identifier is an upvalue capture */
    int resolvedFunction = -1;
    std::string resolvedFunctionName;
};

struct UnaryExpr : BaseExpr {
    std::string op;
    std::unique_ptr<BaseExpr> operand;
};

struct BinaryExpr : BaseExpr {
    std::string op;
    std::unique_ptr<BaseExpr> left;
    std::unique_ptr<BaseExpr> right;
};

struct ConditionalExpr : BaseExpr {
    std::unique_ptr<BaseExpr> condition;
    std::unique_ptr<BaseExpr> thenExpr;
    std::unique_ptr<BaseExpr> elseExpr;
};

struct CallExpr : BaseExpr {
    std::string callee;
    std::vector<std::unique_ptr<BaseExpr>> arguments;
    int resolvedFunction = -1;
    int calleeSlot = -1;   /* slot of variable holding a closure, if resolvedFunction < 0 */
    int auxIndexSlot = -1;
    int auxAccSlot = -1;
    std::string resolvedElemType;
    std::string resolvedName;
};

struct ArrayLiteralExpr : BaseExpr {
    std::vector<std::unique_ptr<BaseExpr>> elements;
};

struct DictLiteralExpr : BaseExpr {
    std::vector<std::pair<std::unique_ptr<BaseExpr>, std::unique_ptr<BaseExpr>>> entries;
};

struct ArrayIndexExpr : BaseExpr {
    std::unique_ptr<BaseExpr> object;
    std::unique_ptr<BaseExpr> index;
    bool isDict = false;
    bool isStringIndex = false;
    std::string resolvedElemType;
};

struct BaseStmt {
    SourceLocation location;
    virtual ~BaseStmt() = default;
};

struct BlockStmt;

struct LetStmt : BaseStmt {
    std::string name;
    SourceLocation nameLocation;
    std::optional<std::string> annotation;
    std::unique_ptr<BaseExpr> initializer;
    int slot = -1;
    bool isConst = false;
};

struct AssignStmt : BaseStmt {
    std::string name;
    SourceLocation nameLocation;
    std::unique_ptr<BaseExpr> value;
    int resolvedSlot = -1;
    int resolvedUpvalueIndex = -1; /* >=0 when assigning to an upvalue capture */
};

struct ExprStmt : BaseStmt {
    std::unique_ptr<BaseExpr> expression;
};

struct ReturnStmt : BaseStmt {
    std::unique_ptr<BaseExpr> value;
};

struct IfStmt : BaseStmt {
    std::unique_ptr<BaseExpr> condition;
    std::unique_ptr<BlockStmt> thenBranch;
    std::unique_ptr<BlockStmt> elseBranch;
};

struct WhileStmt : BaseStmt {
    std::unique_ptr<BaseExpr> condition;
    std::unique_ptr<BlockStmt> body;
};

struct TryStmt : BaseStmt {
    std::unique_ptr<BlockStmt> tryBody;
    std::unique_ptr<BlockStmt> catchBody;
    int errorSlot = -1;
};

struct DoWhileStmt : BaseStmt {
    std::unique_ptr<BlockStmt> body;
    std::unique_ptr<BaseExpr> condition;
};

struct ForStmt : BaseStmt {
    std::unique_ptr<BaseStmt> init;
    std::unique_ptr<BaseExpr> condition;
    std::unique_ptr<BaseStmt> update;
    std::unique_ptr<BlockStmt> body;
};

struct ForInStmt : BaseStmt {
    std::string varName;
    SourceLocation varLocation;
    std::unique_ptr<BaseExpr> iterable;
    std::unique_ptr<BlockStmt> body;
    int indexSlot = -1;
    int valueSlot = -1;
    int iterKind = 0;
    std::string elemType;
};

struct BreakStmt : BaseStmt {};

struct ContinueStmt : BaseStmt {};

/* `spawn <call>` — start a new fiber running the call. */
struct SpawnStmt : BaseStmt {
    std::unique_ptr<BaseExpr> call;
};

/* `yield` — cooperatively yield to the fiber scheduler. */
struct YieldStmt : BaseStmt {};

struct StructField {
    std::string name;
    SourceLocation location;
    std::optional<std::string> annotation;
};

struct StructDecl : BaseStmt {
    std::string name;
    std::vector<std::string> typeParameters;
    std::vector<StructField> fields;
};

struct FieldAccessExpr : BaseExpr {
    std::unique_ptr<BaseExpr> object;
    std::string field;
    SourceLocation fieldLocation;
    int resolvedFieldIndex = -1;
    bool isEnumAccess = false;
    std::string resolvedElemType;
};

/* Static description of one variable captured by a function expression from
   its enclosing scope.  `isLocal` true means the capture targets a local
   register of the enclosing frame; false means it targets another upvalue
   of the enclosing closure. */
struct Capture {
    std::string name;
    Type type;
    int index = 0;          /* assigned during lowering */
    bool isLocal = true;    /* assigned during lowering */
    int regOrSlot = 0;      /* assigned during lowering */
};

struct Parameter;

/* Function expression (anonymous function).  Can capture variables from
   enclosing scopes; the compiler rewrites those as upvalues and emits
   Closure/GetUpvalue/SetUpvalue/CloseUpvalue/CallClosure opcodes. */
struct FnExpr : BaseExpr {
    std::vector<Parameter> parameters;
    std::string returnAnnotation;
    std::unique_ptr<BlockStmt> body;
    std::vector<Capture> upvalues;   /* filled by sema analysis */
    int resolvedFunction = -1;            /* index into module.functions */
};

struct EnumVariant {
    std::string name;
    int index = -1;
};

struct EnumDecl : BaseStmt {
    std::string name;
    std::vector<std::string> typeParameters;
    std::vector<EnumVariant> variants;
};

struct FieldAssignStmt : BaseStmt {
    std::unique_ptr<BaseExpr> object;
    std::string field;
    SourceLocation fieldLocation;
    std::unique_ptr<BaseExpr> value;
    int resolvedFieldIndex = -1;
};

struct ArrayAssignStmt : BaseStmt {
    std::unique_ptr<BaseExpr> object;
    std::unique_ptr<BaseExpr> index;
    std::unique_ptr<BaseExpr> value;
    bool isDict = false;
};

struct ImportStmt : BaseStmt {
    std::string path;
    SourceLocation pathLocation;
};

struct BlockStmt : BaseStmt {
    std::vector<std::unique_ptr<BaseStmt>> statements;
};

struct Parameter {
    std::string name;
    std::optional<std::string> annotation;
    SourceLocation location;
};

struct Attribute {
    SourceLocation location;
    std::string name;      /* e.g. "gc", "optimize", "debug", "allow", "native" */
    std::vector<std::string> args;  /* e.g. {"manual"}, {"speed"}, {"trace"} */
};

struct FunctionDecl {
    std::vector<Attribute> attributes;  /* #[...] before function declaration */
    std::string name;
    SourceLocation location;
    std::string returnAnnotation;
    std::vector<Parameter> parameters;
    std::unique_ptr<BlockStmt> body;
    int index = -1;
    int maxSlots = 0;
    std::vector<ast::Capture> upvalues; /* upvalues captured by this function expression */
    std::vector<std::string> typeParameters;
    std::vector<std::pair<std::string, Type>> typeBindings;
};

struct Module {
    std::vector<Attribute> attributes;  /* top-of-file ![...] directives only */
    std::vector<FunctionDecl> functions;
    std::vector<std::unique_ptr<BaseStmt>> statements;
    /* External C libraries declared with `extern lib "path" { fn ...; }`. */
    std::vector<struct ExternLibDecl> externLibs;
    int maxSlots = 0;
};

/* One function exported by an external C library, with the Vyx signature
   that determines how arguments and the result are marshalled at the call. */
struct ExternFnDecl {
    std::string name;
    SourceLocation location;
    std::vector<Parameter> parameters;
    std::string returnAnnotation;
};

/* An external C library and the functions it exports. `path` is the shared
   library the VM loads at run time; each fn is bound to a C symbol of the
   same name. */
struct ExternLibDecl {
    SourceLocation location;
    std::string path;
    std::vector<ExternFnDecl> functions;
};

}
