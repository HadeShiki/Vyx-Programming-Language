#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace vyx::ir {

struct Constant;

/* Opaque handle into the VM's GC object table. 0 = null handle.
   Array elements are stored as GC handles instead of shared_ptr,
   enabling a mark-and-sweep collector that handles reference cycles
   without atomic refcount overhead on every access. */
using GCHandle = uint32_t;
static constexpr GCHandle kNullHandle = 0;

/* Upvalue cell: a shared, heap-allocated box that lets a closure read and
   write a variable captured from an enclosing scope.  While the creating
   frame is alive, `ref` points into that frame's register array; when the
   frame returns, the cell is closed and `ref` is redirected to
   `closedValue`.  Multiple closures can share the same cell via
   shared_ptr, so the cell outlives any single frame. */
struct UpvalueCell {
    Constant* ref = nullptr;        /* points into a frame's register array (open) or null (closed) */
    bool closed = false;
    Constant* closedValue = nullptr;/* heap-allocated copy of the value when closed */
    ~UpvalueCell();
};

using UpvalueCellPtr = std::shared_ptr<UpvalueCell>;

/* First-class closure value: a function index plus the upvalue cells it
   closes over.  Stored in a register like any other value. */
struct ClosureValue {
    int fnIndex = -1;
    std::vector<UpvalueCellPtr> upvalues;
    bool operator==(const ClosureValue&) const = default;
};

/* Static description of one upvalue captured by a function from its
   enclosing scope.  `isLocal` true means the capture targets a local
   register of the enclosing frame; false means it targets another
   upvalue of the enclosing closure. */
struct Upvalue {
    int index = 0;          /* upvalue slot index within the enclosing closure */
    bool isLocal = true;    /* true: capture a local register; false: capture an upvalue from the parent closure */
    int regOrSlot = 0;      /* register index (isLocal) or parent upvalue index (!isLocal) */
    int typeKind = 0;       /* TypeKind of the captured value (0=Unknown, 1=Nil, 2=Bool, 3=Int, 4=Float, 5=String, ...) */
};

template <typename T>
struct SharedVec {
    std::shared_ptr<std::vector<T>> data = std::make_shared<std::vector<T>>();
    SharedVec() = default;
    SharedVec(const SharedVec&) = default;
    SharedVec& operator=(const SharedVec&) = default;
    std::vector<T>& get() { return *data; }
    const std::vector<T>& get() const { return *data; }
    std::size_t size() const { return data->size(); }
    bool empty() const { return data->empty(); }
    void assign(std::size_t count, const T& value) { data->assign(count, value); }
    void push_back(const T& value) { data->push_back(value); }
    void reserve(std::size_t count) { data->reserve(count); }
    void clear() { data->clear(); }
    T& operator[](std::size_t index) { return (*data)[index]; }
    const T& operator[](std::size_t index) const { return (*data)[index]; }
    typename std::vector<T>::iterator begin() { return data->begin(); }
    typename std::vector<T>::iterator end() { return data->end(); }
    typename std::vector<T>::const_iterator begin() const { return data->begin(); }
    typename std::vector<T>::const_iterator end() const { return data->end(); }
    bool operator==(const SharedVec& other) const { return *data == *other.data; }
    SharedVec clone() const {
        SharedVec copy;
        copy.data = std::make_shared<std::vector<T>>(*data);
        return copy;
    }
};

struct ArrayValue {
    SharedVec<GCHandle> elements;  /* GC handles to element Constants */
    bool isStruct = false;
    ArrayValue() = default;
    ArrayValue(const ArrayValue& other) : elements(other.elements), isStruct(other.isStruct) {
        if (isStruct) elements = other.elements.clone();
    }
    ArrayValue& operator=(const ArrayValue& other) {
        if (this != &other) {
            elements = other.isStruct ? other.elements.clone() : other.elements;
            isStruct = other.isStruct;
        }
        return *this;
    }
    ArrayValue(ArrayValue&&) noexcept = default;
    ArrayValue& operator=(ArrayValue&&) noexcept = default;
    bool operator==(const ArrayValue&) const = default;
};

struct DictValue {
    SharedVec<std::pair<GCHandle, GCHandle>> entries;  /* (key, value) GC handles */
    bool operator==(const DictValue&) const = default;
};

struct Constant : std::variant<std::monostate, bool, std::int64_t, double, std::string, ClosureValue, ArrayValue, DictValue> {
    using Base = std::variant<std::monostate, bool, std::int64_t, double, std::string, ClosureValue, ArrayValue, DictValue>;
    using Base::Base;
    using Base::operator=;
    Constant(const Constant&) = default;
    Constant(Constant&&) = default;
    Constant& operator=(const Constant&) = default;
    Constant& operator=(Constant&&) = default;

    /* std::variant's operator== is a free template that cannot deduce a
       derived type, so provide the comparison on the base subobject. */
    friend bool operator==(const Constant& lhs, const Constant& rhs) {
        return static_cast<const Base&>(lhs) == static_cast<const Base&>(rhs);
    }
    friend bool operator!=(const Constant& lhs, const Constant& rhs) { return !(lhs == rhs); }
};

enum class Opcode {
    Constant,
    Load,
    Store,
    Add,
    Sub,
    Mul,
    Div,
    Mod,
    Negate,
    Not,
    Equal,
    NotEqual,
    Less,
    Greater,
    LessEqual,
    GreaterEqual,
    And,
    Or,
    NewArray,
    ArrayGet,
    ArraySet,
    ArrayLen,
    ArraySlice,
    GetField,
    SetField,
    Jump,
    JumpIfFalse,
    JumpIfTrue,
    Call,
    Print,
    ReadLine,
    ReadInt,
    ReadDouble,
    StrLen,
    StrCharAt,
    StrSubstr,
    StrContains,
    StrIndexOf,
    StrSplit,
    DictNew,
    DictGet,
    DictSet,
    DictHas,
    DictLen,
    DictKeys,
    PushHandler,
    PopHandler,
    LoadError,
    Exit,
    ReadFile,
    WriteFile,
    Move,
    Return,
    Closure,
    GetUpvalue,
    SetUpvalue,
    CloseUpvalue,
    CallClosure,
    CallNative,
    NewStruct,
    /* Concurrency */
    Spawn,
    Yield,
    ChanNew,
    ChanSend,
    ChanRecv,
    ChanClose
};

struct Inst {
    Opcode opcode = Opcode::Constant;
    int dst = -1;
    int src1 = -1;
    int src2 = -1;
    int imm = 0;
    Constant constant;
    std::string name;
    std::string elemType;
    std::vector<int> args;
    std::string sourceFile;
    int line = 0;
    int column = 0;
};

struct Function {
    std::string name;
    int paramCount = 0;
    int localCount = 0;
    bool inlineHint = false;   /* #[inline] — suggest inlining at call sites */
    bool pure = false;         /* #[pure] — no side effects, safe for CSE/DCE */
    bool exported = false;     /* #[export] — visible to importing modules */
    std::vector<ir::Constant> constants;
    std::vector<Upvalue> upvalues;  /* upvalues this function captures from enclosing scopes */
    std::vector<Inst> code;
};

struct Module {
    std::vector<Function> functions;
    int mainIndex = 0;
    /* External C libraries declared with `extern lib` in any module. */
    std::vector<struct ExternLib> externLibs;
};

/* One external C library, with the signatures of the functions it exports so
   the VM can build argument/result marshalling thunks at run time. */
struct ExternLib {
    std::string path;
    struct Fn {
        std::string name;
        std::vector<std::string> paramTypes;
        std::string returnType;
    };
    std::vector<Fn> functions;
};

const char* opcodeName(Opcode opcode);

}
