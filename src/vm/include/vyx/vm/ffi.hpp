#pragma once

#include "vyx/ir/ir.hpp"

#include <cstdint>
#include <functional>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace vyx::vm::ffi {

using Value = ir::Constant;

// C++ types a foreign function may use. A Vyx `string` parameter is passed as
// `const char*` (borrowed, valid for the call); a `string` result is `char*`
// and is copied into a new Vyx string.
template <int I> struct CType;
template <> struct CType<0> { using type = std::int64_t; };  // i64
template <> struct CType<1> { using type = double; };         // f64
template <> struct CType<2> { using type = int; };            // bool
template <> struct CType<3> { using type = const char*; };    // string

template <int I> struct CResult;
template <> struct CResult<0> { using type = std::int64_t; };  // i64
template <> struct CResult<1> { using type = double; };        // f64
template <> struct CResult<2> { using type = int; };           // bool
template <> struct CResult<3> { using type = char*; };         // string
template <> struct CResult<4> { using type = void; };          // void

inline bool isIntType(const std::string& t) {
    return t == "i64" || t == "i32" || t == "int" || t == "usize";
}
inline bool isFloatType(const std::string& t) { return t == "f64" || t == "f32"; }
inline bool isBoolType(const std::string& t) { return t == "bool"; }
inline bool isStringType(const std::string& t) { return t == "string"; }
inline bool isVoidType(const std::string& t) { return t == "void"; }

// Parameter type index (0..3) or -1 if unsupported.
inline int paramIndex(const std::string& t) {
    if (isIntType(t)) return 0;
    if (isFloatType(t)) return 1;
    if (isBoolType(t)) return 2;
    if (isStringType(t)) return 3;
    return -1;
}
// Result type index (0..3) or 4 for void; -1 if unsupported.
inline int resultIndex(const std::string& t) {
    if (isVoidType(t)) return 4;
    return paramIndex(t);
}

template <int I> struct ArgReader;
template <> struct ArgReader<0> { static std::int64_t get(const Value& v) { return std::get<std::int64_t>(v); } };
template <> struct ArgReader<1> { static double get(const Value& v) { return std::get<double>(v); } };
template <> struct ArgReader<2> { static int get(const Value& v) { return std::get<bool>(v) ? 1 : 0; } };
template <> struct ArgReader<3> { static const char* get(const Value& v) { return std::get<std::string>(v).c_str(); } };

template <int I> struct ResultWriter;
template <> struct ResultWriter<0> { static ir::Constant write(std::int64_t v) { return ir::Constant{v}; } };
template <> struct ResultWriter<1> { static ir::Constant write(double v) { return ir::Constant{v}; } };
template <> struct ResultWriter<2> { static ir::Constant write(int v) { return ir::Constant{v != 0}; } };
template <> struct ResultWriter<3> { static ir::Constant write(char* v) { return ir::Constant{std::string(v ? v : "")}; } };
template <> struct ResultWriter<4> { static ir::Constant write(void*) { return ir::Constant{std::monostate{}}; } };

// Build the callable (NativeFn-compatible) for a C function with the given
// result and parameter type indices. The lambda converts Vyx args to the C
// types, calls through `fp`, and converts the C result back to a Vyx constant.
template <int RetIdx, int... ParamIdxs>
auto makeThunk(void* fn) {
    auto* fp = reinterpret_cast<typename CResult<RetIdx>::type(*)(typename CType<ParamIdxs>::type...)>(fn);
    return [fp](int argc, const Value* argv) -> ir::Constant {
        if (argc != static_cast<int>(sizeof...(ParamIdxs))) {
            return ir::Constant{std::monostate{}};
        }
        auto converted = [&]<std::size_t... Is>(std::index_sequence<Is...>) {
            return std::tuple<typename CType<ParamIdxs>::type...>{
                ArgReader<ParamIdxs>::get(argv[Is])...};
        }(std::make_index_sequence<sizeof...(ParamIdxs)>{});
        if constexpr (RetIdx == 4) {
            [&]<std::size_t... Is>(std::index_sequence<Is...>) {
                fp(std::get<Is>(converted)...);
            }(std::make_index_sequence<sizeof...(ParamIdxs)>{});
            return ir::Constant{std::monostate{}};
        } else {
            auto call = [&]<std::size_t... Is>(std::index_sequence<Is...>) {
                return fp(std::get<Is>(converted)...);
            }(std::make_index_sequence<sizeof...(ParamIdxs)>{});
            return ResultWriter<RetIdx>::write(call);
        }
    };
}

// Map a runtime signature (result type index + parameter type indices) to the
// right thunk instantiation. Unsupported signatures yield nullptr.
using ThunkFn = std::function<ir::Constant(int, const Value*)>;

// Runtime dispatch over parameter type indices for a compile-time result type.
template <int Ret> inline ThunkFn dispatch1(void* fn, int p0) {
    switch (p0) {
        case 0: return makeThunk<Ret, 0>(fn);
        case 1: return makeThunk<Ret, 1>(fn);
        case 2: return makeThunk<Ret, 2>(fn);
        case 3: return makeThunk<Ret, 3>(fn);
    }
    return nullptr;
}
template <int Ret> inline ThunkFn dispatch2(void* fn, int p0, int p1) {
    switch (p0) {
        case 0: switch (p1) { case 0: return makeThunk<Ret,0,0>(fn);
                case 1: return makeThunk<Ret,0,1>(fn);
                case 2: return makeThunk<Ret,0,2>(fn);
                case 3: return makeThunk<Ret,0,3>(fn); } break;
        case 1: switch (p1) { case 0: return makeThunk<Ret,1,0>(fn);
                case 1: return makeThunk<Ret,1,1>(fn);
                case 2: return makeThunk<Ret,1,2>(fn);
                case 3: return makeThunk<Ret,1,3>(fn); } break;
        case 2: switch (p1) { case 0: return makeThunk<Ret,2,0>(fn);
                case 1: return makeThunk<Ret,2,1>(fn);
                case 2: return makeThunk<Ret,2,2>(fn);
                case 3: return makeThunk<Ret,2,3>(fn); } break;
        default: switch (p1) { case 0: return makeThunk<Ret,3,0>(fn);
                case 1: return makeThunk<Ret,3,1>(fn);
                case 2: return makeThunk<Ret,3,2>(fn);
                case 3: return makeThunk<Ret,3,3>(fn); }
    }
    return nullptr;
}
template <int Ret> inline ThunkFn dispatch3(void* fn, int p0, int p1, int p2) {
    switch (p0) {
        case 0: switch (p1) { case 0: switch (p2) { case 0: return makeThunk<Ret,0,0,0>(fn);
                    case 1: return makeThunk<Ret,0,0,1>(fn);
                    case 2: return makeThunk<Ret,0,0,2>(fn);
                    case 3: return makeThunk<Ret,0,0,3>(fn); } break;
                case 1: switch (p2) { case 0: return makeThunk<Ret,0,1,0>(fn);
                    case 1: return makeThunk<Ret,0,1,1>(fn);
                    case 2: return makeThunk<Ret,0,1,2>(fn);
                    case 3: return makeThunk<Ret,0,1,3>(fn); } break;
                case 2: switch (p2) { case 0: return makeThunk<Ret,0,2,0>(fn);
                    case 1: return makeThunk<Ret,0,2,1>(fn);
                    case 2: return makeThunk<Ret,0,2,2>(fn);
                    case 3: return makeThunk<Ret,0,2,3>(fn); } break;
                default: switch (p2) { case 0: return makeThunk<Ret,0,3,0>(fn);
                    case 1: return makeThunk<Ret,0,3,1>(fn);
                    case 2: return makeThunk<Ret,0,3,2>(fn);
                    case 3: return makeThunk<Ret,0,3,3>(fn); } } break;
        case 1: switch (p1) { case 0: switch (p2) { case 0: return makeThunk<Ret,1,0,0>(fn);
                    case 1: return makeThunk<Ret,1,0,1>(fn);
                    case 2: return makeThunk<Ret,1,0,2>(fn);
                    case 3: return makeThunk<Ret,1,0,3>(fn); } break;
                case 1: switch (p2) { case 0: return makeThunk<Ret,1,1,0>(fn);
                    case 1: return makeThunk<Ret,1,1,1>(fn);
                    case 2: return makeThunk<Ret,1,1,2>(fn);
                    case 3: return makeThunk<Ret,1,1,3>(fn); } break;
                case 2: switch (p2) { case 0: return makeThunk<Ret,1,2,0>(fn);
                    case 1: return makeThunk<Ret,1,2,1>(fn);
                    case 2: return makeThunk<Ret,1,2,2>(fn);
                    case 3: return makeThunk<Ret,1,2,3>(fn); } break;
                default: switch (p2) { case 0: return makeThunk<Ret,1,3,0>(fn);
                    case 1: return makeThunk<Ret,1,3,1>(fn);
                    case 2: return makeThunk<Ret,1,3,2>(fn);
                    case 3: return makeThunk<Ret,1,3,3>(fn); } } break;
        case 2: switch (p1) { case 0: switch (p2) { case 0: return makeThunk<Ret,2,0,0>(fn);
                    case 1: return makeThunk<Ret,2,0,1>(fn);
                    case 2: return makeThunk<Ret,2,0,2>(fn);
                    case 3: return makeThunk<Ret,2,0,3>(fn); } break;
                case 1: switch (p2) { case 0: return makeThunk<Ret,2,1,0>(fn);
                    case 1: return makeThunk<Ret,2,1,1>(fn);
                    case 2: return makeThunk<Ret,2,1,2>(fn);
                    case 3: return makeThunk<Ret,2,1,3>(fn); } break;
                case 2: switch (p2) { case 0: return makeThunk<Ret,2,2,0>(fn);
                    case 1: return makeThunk<Ret,2,2,1>(fn);
                    case 2: return makeThunk<Ret,2,2,2>(fn);
                    case 3: return makeThunk<Ret,2,2,3>(fn); } break;
                default: switch (p2) { case 0: return makeThunk<Ret,2,3,0>(fn);
                    case 1: return makeThunk<Ret,2,3,1>(fn);
                    case 2: return makeThunk<Ret,2,3,2>(fn);
                    case 3: return makeThunk<Ret,2,3,3>(fn); } } break;
        default: switch (p1) { case 0: switch (p2) { case 0: return makeThunk<Ret,3,0,0>(fn);
                    case 1: return makeThunk<Ret,3,0,1>(fn);
                    case 2: return makeThunk<Ret,3,0,2>(fn);
                    case 3: return makeThunk<Ret,3,0,3>(fn); } break;
                case 1: switch (p2) { case 0: return makeThunk<Ret,3,1,0>(fn);
                    case 1: return makeThunk<Ret,3,1,1>(fn);
                    case 2: return makeThunk<Ret,3,1,2>(fn);
                    case 3: return makeThunk<Ret,3,1,3>(fn); } break;
                case 2: switch (p2) { case 0: return makeThunk<Ret,3,2,0>(fn);
                    case 1: return makeThunk<Ret,3,2,1>(fn);
                    case 2: return makeThunk<Ret,3,2,2>(fn);
                    case 3: return makeThunk<Ret,3,2,3>(fn); } break;
                default: switch (p2) { case 0: return makeThunk<Ret,3,3,0>(fn);
                    case 1: return makeThunk<Ret,3,3,1>(fn);
                    case 2: return makeThunk<Ret,3,3,2>(fn);
                    case 3: return makeThunk<Ret,3,3,3>(fn); } }
    }
    return nullptr;
}

inline ThunkFn makeThunkForSignature(int retIdx, const std::vector<int>& paramIdxs,
                                     void* fn) {
    const std::size_t n = paramIdxs.size();
    switch (retIdx) {
        case 0:
            if (n == 0) return makeThunk<0>(fn);
            if (n == 1) return dispatch1<0>(fn, paramIdxs[0]);
            if (n == 2) return dispatch2<0>(fn, paramIdxs[0], paramIdxs[1]);
            if (n == 3) return dispatch3<0>(fn, paramIdxs[0], paramIdxs[1], paramIdxs[2]);
            break;
        case 1:
            if (n == 0) return makeThunk<1>(fn);
            if (n == 1) return dispatch1<1>(fn, paramIdxs[0]);
            if (n == 2) return dispatch2<1>(fn, paramIdxs[0], paramIdxs[1]);
            if (n == 3) return dispatch3<1>(fn, paramIdxs[0], paramIdxs[1], paramIdxs[2]);
            break;
        case 2:
            if (n == 0) return makeThunk<2>(fn);
            if (n == 1) return dispatch1<2>(fn, paramIdxs[0]);
            if (n == 2) return dispatch2<2>(fn, paramIdxs[0], paramIdxs[1]);
            if (n == 3) return dispatch3<2>(fn, paramIdxs[0], paramIdxs[1], paramIdxs[2]);
            break;
        case 3:
            if (n == 0) return makeThunk<3>(fn);
            if (n == 1) return dispatch1<3>(fn, paramIdxs[0]);
            if (n == 2) return dispatch2<3>(fn, paramIdxs[0], paramIdxs[1]);
            if (n == 3) return dispatch3<3>(fn, paramIdxs[0], paramIdxs[1], paramIdxs[2]);
            break;
        case 4:
            if (n == 0) return makeThunk<4>(fn);
            if (n == 1) return dispatch1<4>(fn, paramIdxs[0]);
            if (n == 2) return dispatch2<4>(fn, paramIdxs[0], paramIdxs[1]);
            if (n == 3) return dispatch3<4>(fn, paramIdxs[0], paramIdxs[1], paramIdxs[2]);
            break;
    }
    return nullptr;
}

}  // namespace vyx::vm::ffi