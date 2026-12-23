# Vyx Grammar

**Status:** Documented current state (verified against `frontend/` source) + proposed direction markers.  
**Audience:** Language architect, parser engineers.  
**Relationship to LANGUAGE_VISION.md:** This document defines syntax consistent with the vision; no Vix or Luau tokens are inherited merely for familiarity.

---

## 1. Current Grammar (verified from `frontend/src/parser.cpp`, `frontend/src/lexer.cpp`)

### Lexical grammar

```
identifier   ::= letter (letter | digit | '_')*
int_literal  ::= digit+
float_literal ::= digit+ '.' digit+
string_literal ::= '"' (char | escape)* '"'
escape       ::= '\n' | '\t' | '\r' | '\"' | '\\'
comment      ::= '//' ([^\n])* | '/*' ([^*] | '*[^/])* '*/'
keyword      ::= 'let' | 'const' | 'fn' | 'import' | 'return' | 'if' | 'else' | 'while' | 'do' | 'enum' | 'struct' | 'for' | 'break' | 'continue' | 'try' | 'catch' | 'true' | 'false' | 'nil'
```

### Tokens

`End, Identifier, IntLiteral, FloatLiteral, StringLiteral, Let, Const, Fn, Import, Return, If, Else, While, Do, Enum, Struct, For, Break, Continue, True, False, Nil, Try, Catch, LParen, RParen, LBrace, RBrace, Lbracket, Rbracket, Semi, Comma, Colon, Equal, EqualEqual, BangEqual, Lt, Gt, LtEqual, GtEqual, Plus, Minus, Star, Slash, Percent, Bang, AndAnd, OrOr, Dot`

### Statement grammar

```
module        ::= attribute* statement* function*
attribute     ::= '!' '[' identifier '(' argument (',' argument)* ')' ']'
argument      ::= identifier | string_literal
statement     ::= let_stmt | import_stmt | return_stmt | if_stmt | while_stmt | do_while_stmt | for_stmt | enum_decl | struct_decl | block_stmt
                | assign_stmt | expr_stmt | break_stmt | continue_stmt | try_stmt
try_stmt      ::= 'try' block_stmt 'catch' block_stmt
let_stmt      ::= ('let' | 'const') identifier (':' type_name)? '=' expression ';'
import_stmt   ::= 'import' string_literal ';'
return_stmt   ::= 'return' expression? ';'
if_stmt       ::= 'if' '(' expression ')' block_stmt ('else' block_stmt)?
while_stmt    ::= 'while' '(' expression ')' block_stmt
do_while_stmt ::= 'do' block_stmt 'while' '(' expression ')' ';'
for_stmt      ::= 'for' '(' let_stmt? ';' expression? ';' assign_stmt? ')' block_stmt
struct_decl   ::= 'struct' identifier '{' field (',' field)* '}' ';'
enum_decl     ::= 'enum' identifier '{' variant (',' variant)* '}' ';'
variant       ::= identifier
field         ::= identifier ':' type_name
block_stmt    ::= '{' statement* '}'
assign_stmt   ::= identifier '=' expression ';'
expr_stmt     ::= expression ';'
break_stmt    ::= 'break' ';'
continue_stmt ::= 'continue' ';'
function      ::= 'fn' identifier ('<' identifier (',' identifier)* '>')? '(' parameter (',' parameter)* ')' (':' type_name)? block_stmt
parameter     ::= identifier (':' type_name)?
type_name     ::= identifier '?'?
```

### Generic functions

`fn id<T>(x: T): T { return x; }` declares a generic function. Type parameters are
inferred from call arguments and specialized per concrete type set. Generic structs,
enums, explicit type arguments, and bounds are not part of the current grammar.

### Optional types

`T?` is a nullable type. `let x: int? = nil;`, parameters, returns, struct fields, and
function expressions all accept the optional suffix. `nil` and `T` assign to `T?`; `T?`
does not assign to `T`, so nil-checked programs compare against `nil` first.

### Expression grammar (precedence, low → high)

```
expression    ::= or_expr
or_expr       ::= and_expr ('||' and_expr)*
and_expr      ::= equality_expr ('&&' equality_expr)*
equality_expr ::= comparison_expr (('==' | '!=') comparison_expr)*
comparison_expr ::= term (('<' | '>' | '<=' | '>=') term)*
term          ::= factor (('+' | '-') factor)*
factor        ::= unary (('*' | '/' | '%') unary)*
unary         ::= ('!' | '-') unary | call_expr
call_expr     ::= primary (('(' argument_list? ')') | ('.' identifier) | ('[' expression ']'))*
primary       ::= int_literal | float_literal | string_literal | 'true' | 'false' | 'nil'
                | identifier | '(' expression ')' | '[' expression_list? ']'
                | '{' dict_entry (',' dict_entry)* '}'
                | 'fn' '(' parameter (',' parameter)* ')' block_stmt
dict_entry    ::= expression ':' expression
argument_list ::= expression (',' expression)*
expression_list ::= expression (',' expression)*
```

### What is NOT in the current grammar (verified absent)

- `loop`, `switch`
- `union`, `type` alias
- `var`, `match`
- `await`, `async`, `yield`
- `throw`
- Type annotations on anything other than `let` initializers, parameters, and function returns

---

## 2. Independent Syntax Decisions Required (proposed, not implemented)

Per Section 3.1 of the master prompt, Vyx must define its own grammar. The following items need explicit Vyx-specific decisions:

| Decision | Current state | Required |
|----------|---------------|----------|
| Block delimiters | `{}` | Confirm or replace with Vyx-specific |
| Statement terminator | `;` | Confirm or replace |
| Function declaration | `fn name(params): ret { }` | Confirm Vyx keyword choice |
| Anonymous function | `fn (params) { body }` captures enclosing scope variables by reference | Implemented |
| Loop construct | `while`, `do-while`, `for`, `break`, `continue` all present | Confirm Vyx loop keywords |
| Array literal | `[a, b, c]` present | Confirm Vyx collection literal syntax |
| Import path | `import "path";` | Confirm Vyx module syntax |
| Nil literal | `nil` | Confirm |
| Boolean literals | `true`/`false` | Confirm |
| Comparison operators | `== != < > <= >=` | Confirm Vyx-specific if diverging |
| Logical operators | `&&` `||` | Confirm Vyx-specific if diverging |

## 3. Constraints from the Master Prompt

- **No Vix syntax:** Do not inherit Vix keywords, operators, or grammar.
- **No blind Luau copy:** Do not adopt `if` without parentheses, `then`, `end`, `local`, `::`, `?`, etc. just because Luau has them.
- **Independent identity:** Vyx must have its own grammar and design philosophy.
- **Semantic purpose:** Avoid introducing syntax without a clear semantic purpose.

## 4. Next Step

Write `docs/language/LANGUAGE_SPEC.md` (type semantics, scope rules, function behavior, module system, error handling) before finalizing any token or construct in this grammar.
