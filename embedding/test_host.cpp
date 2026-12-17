#include "vyx/embedding.h"
#include <cstdio>
#include <cstring>
#include <cstdlib>

/* A native C function: doubles its integer argument. */
static VyxValue native_double(VyxState* state, int argc, VyxValue* argv, void* user_data) {
    (void)state; (void)user_data;
    if (argc != 1) return vyx_value_nil();
    long long v = vyx_value_get_int(&argv[0]);
    return vyx_value_int(v * 2);
}

/* A native C function: concatenates two strings. */
static VyxValue native_concat(VyxState* state, int argc, VyxValue* argv, void* user_data) {
    (void)state; (void)user_data;
    if (argc != 2) return vyx_value_nil();
    const char* a = vyx_value_get_string(&argv[0]);
    const char* b = vyx_value_get_string(&argv[1]);
    if (!a || !b) return vyx_value_nil();
    size_t len = std::strlen(a) + std::strlen(b) + 1;
    char* buf = (char*)std::malloc(len);
    if (!buf) return vyx_value_nil();
    std::strcpy(buf, a);
    std::strcat(buf, b);
    VyxValue result = vyx_value_string(buf);
    std::free(buf);
    return result;
}

int main() {
    int failures = 0;

    /* ---- Test 1: compile and run main ---- */
    VyxState* state = vyx_state_create();
    if (!state) { std::fprintf(stderr, "FAIL: vyx_state_create returned null\n"); return 1; }

    const char* source = R"(
        let x = 41
        let y = 1
        let z = x + y
        print(z)
    )";
    if (!vyx_compile(state, source, "test1.vyx")) {
        std::fprintf(stderr, "FAIL: compile: %s\n", vyx_state_last_error(state));
        ++failures;
    } else if (!vyx_run(state)) {
        std::fprintf(stderr, "FAIL: run: %s\n", vyx_state_last_error(state));
        ++failures;
    } else {
        std::printf("Test 1 (compile + run main): PASS\n");
    }

    /* ---- Test 2: call a Vyx function with arguments ---- */
    const char* source2 = R"(
        fn add(a, b) {
            return a + b
        }
    )";
    vyx_state_destroy(state);
    state = vyx_state_create();
    if (!vyx_compile(state, source2, "test2.vyx")) {
        std::fprintf(stderr, "FAIL: compile2: %s\n", vyx_state_last_error(state));
        ++failures;
    } else {
        VyxValue argv[2] = { vyx_value_int(3), vyx_value_int(4) };
        VyxValue out = vyx_value_nil();
        if (!vyx_call(state, "add", 2, argv, &out)) {
            std::fprintf(stderr, "FAIL: call: %s\n", vyx_state_last_error(state));
            ++failures;
        } else if (vyx_value_get_int(&out) != 7) {
            std::fprintf(stderr, "FAIL: add(3,4) = %lld, expected 7\n", vyx_value_get_int(&out));
            ++failures;
        } else {
            std::printf("Test 2 (call Vyx function): PASS\n");
        }
        vyx_value_release(&out);
        vyx_value_release(&argv[0]);
        vyx_value_release(&argv[1]);
    }

    /* ---- Test 3: register and call a native function ---- */
    const char* source3 = R"(
        let result = 0
    )";
    vyx_state_destroy(state);
    state = vyx_state_create();
    if (!vyx_compile(state, source3, "test3.vyx")) {
        std::fprintf(stderr, "FAIL: compile3: %s\n", vyx_state_last_error(state));
        ++failures;
    } else {
        vyx_register_native(state, "double_it", native_double, nullptr);
        VyxValue argv[1] = { vyx_value_int(21) };
        VyxValue out = vyx_value_nil();
        if (!vyx_call(state, "double_it", 1, argv, &out)) {
            std::fprintf(stderr, "FAIL: call native: %s\n", vyx_state_last_error(state));
            ++failures;
        } else if (vyx_value_get_int(&out) != 42) {
            std::fprintf(stderr, "FAIL: double_it(21) = %lld, expected 42\n", vyx_value_get_int(&out));
            ++failures;
        } else {
            std::printf("Test 3 (call native function): PASS\n");
        }
        vyx_value_release(&out);
        vyx_value_release(&argv[0]);
    }

    /* ---- Test 4: value type inspection ---- */
    {
        VyxValue vNil = vyx_value_nil();
        VyxValue vBool = vyx_value_bool(1);
        VyxValue vInt = vyx_value_int(42);
        VyxValue vDbl = vyx_value_double(3.14);
        VyxValue vStr = vyx_value_string("hello");

        if (vyx_value_type(&vNil) != VYX_NIL) { ++failures; std::fprintf(stderr, "FAIL: nil type\n"); }
        if (vyx_value_type(&vBool) != VYX_BOOL) { ++failures; std::fprintf(stderr, "FAIL: bool type\n"); }
        if (vyx_value_type(&vInt) != VYX_INT) { ++failures; std::fprintf(stderr, "FAIL: int type\n"); }
        if (vyx_value_type(&vDbl) != VYX_DOUBLE) { ++failures; std::fprintf(stderr, "FAIL: double type\n"); }
        if (vyx_value_type(&vStr) != VYX_STRING) { ++failures; std::fprintf(stderr, "FAIL: string type\n"); }
        if (!vyx_value_is_nil(&vNil)) { ++failures; std::fprintf(stderr, "FAIL: is_nil\n"); }
        if (vyx_value_get_bool(&vBool) != 1) { ++failures; std::fprintf(stderr, "FAIL: get_bool\n"); }
        if (vyx_value_get_int(&vInt) != 42) { ++failures; std::fprintf(stderr, "FAIL: get_int\n"); }
        if (vyx_value_get_double(&vDbl) != 3.14) { ++failures; std::fprintf(stderr, "FAIL: get_double\n"); }
        if (std::strcmp(vyx_value_get_string(&vStr), "hello") != 0) { ++failures; std::fprintf(stderr, "FAIL: get_string\n"); }

        if (failures == 0) std::printf("Test 4 (value type inspection): PASS\n");

        vyx_value_release(&vNil);
        vyx_value_release(&vBool);
        vyx_value_release(&vInt);
        vyx_value_release(&vDbl);
        vyx_value_release(&vStr);
    }

    /* ---- Test 5: compile error handling ---- */
    {
        const char* badSource = "let x =";
        if (vyx_compile(state, badSource, "bad.vyx")) {
            std::fprintf(stderr, "FAIL: expected compile to fail for invalid source\n");
            ++failures;
        } else {
            const char* err = vyx_state_last_error(state);
            if (!err) {
                std::fprintf(stderr, "FAIL: expected error message\n");
                ++failures;
            } else {
                std::printf("Test 5 (compile error handling): PASS\n");
            }
        }
    }

    /* ---- Test 6: simple (Python-like) API ---- */
    {
        /* vyx_exec: compile + run in one call */
        if (!vyx_exec(state, "let x = 41\nlet y = 1\nprint(x + y)\n", "simple.vyx")) {
            std::fprintf(stderr, "FAIL: vyx_exec: %s\n", vyx_state_last_error(state));
            ++failures;
        } else {
            std::printf("Test 6a (vyx_exec): PASS\n");
        }

        /* vyx_eval: compile + run + capture result */
        VyxValue result = vyx_value_nil();
        if (!vyx_eval(state, "fn add(a, b) { return a + b }\nfn main() { return add(3, 4) }\n", "simple_eval.vyx", &result)) {
            std::fprintf(stderr, "FAIL: vyx_eval: %s\n", vyx_state_last_error(state));
            ++failures;
        } else if (vyx_value_type(&result) != VYX_INT || vyx_int(&result) != 7) {
            std::fprintf(stderr, "FAIL: vyx_eval result = %lld, expected 7\n", vyx_int(&result));
            ++failures;
        } else {
            std::printf("Test 6b (vyx_eval): PASS\n");
        }
        vyx_value_release(&result);
    }

    vyx_state_destroy(state);

    if (failures == 0) {
        std::printf("All embedding API tests PASSED\n");
        return 0;
    }
    std::fprintf(stderr, "%d test(s) FAILED\n", failures);
    return 1;
}
