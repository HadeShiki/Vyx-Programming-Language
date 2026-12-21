#include "vyx/embedding.h"
#include <stdio.h>
#include <string.h>

static VyxValue native_double(VyxState* state, int argc, VyxValue* argv, void* user_data) {
    (void)state; (void)user_data;
    if (argc != 1) return vyx_value_nil();
    long long v = vyx_value_get_int(&argv[0]);
    return vyx_value_int(v * 2);
}

int main(void) {
    int failures = 0;

    VyxState* state = vyx_state_create();
    if (!state) {
        fprintf(stderr, "FAIL: vyx_state_create returned null\n");
        return 1;
    }

    /* Test 1: compile + run main */
    const char* source1 =
        "let x = 41\n"
        "let y = 1\n"
        "let z = x + y\n"
        "print(z)\n";
    if (!vyx_compile(state, source1, "test1.vyx")) {
        fprintf(stderr, "FAIL: compile: %s\n", vyx_state_last_error(state));
        ++failures;
    } else if (!vyx_run(state)) {
        fprintf(stderr, "FAIL: run: %s\n", vyx_state_last_error(state));
        ++failures;
    } else {
        printf("Test 1 (compile + run main): PASS\n");
    }

    /* Test 2: load_source + compile (split API) */
    const char* source2 =
        "fn add(a, b) {\n"
        "    return a + b\n"
        "}\n";
    if (!vyx_load_source(state, source2, "test2.vyx")) {
        fprintf(stderr, "FAIL: load_source: %s\n", vyx_state_last_error(state));
        ++failures;
    } else if (!vyx_compile(state, source2, "test2.vyx")) {
        fprintf(stderr, "FAIL: compile after load_source: %s\n", vyx_state_last_error(state));
        ++failures;
    } else {
        VyxValue argv[2] = { vyx_value_int(3), vyx_value_int(4) };
        VyxValue out = vyx_value_nil();
        if (!vyx_call(state, "add", 2, argv, &out)) {
            fprintf(stderr, "FAIL: call: %s\n", vyx_state_last_error(state));
            ++failures;
        } else if (vyx_value_get_int(&out) != 7) {
            fprintf(stderr, "FAIL: add(3,4) = %lld, expected 7\n", vyx_value_get_int(&out));
            ++failures;
        } else {
            printf("Test 2 (load_source + call Vyx function): PASS\n");
        }
        vyx_value_release(&out);
        vyx_value_release(&argv[0]);
        vyx_value_release(&argv[1]);
    }

    /* Test 3: register + call native function */
    vyx_register_native(state, "double_it", native_double, NULL);
    VyxValue argv3[1] = { vyx_value_int(21) };
    VyxValue out3 = vyx_value_nil();
    if (!vyx_call(state, "double_it", 1, argv3, &out3)) {
        fprintf(stderr, "FAIL: call native: %s\n", vyx_state_last_error(state));
        ++failures;
    } else if (vyx_value_get_int(&out3) != 42) {
        fprintf(stderr, "FAIL: double_it(21) = %lld, expected 42\n", vyx_value_get_int(&out3));
        ++failures;
    } else {
        printf("Test 3 (call native function): PASS\n");
    }
    vyx_value_release(&out3);
    vyx_value_release(&argv3[0]);

    /* Test 4: value type inspection */
    VyxValue vNil = vyx_value_nil();
    VyxValue vBool = vyx_value_bool(1);
    VyxValue vInt = vyx_value_int(42);
    VyxValue vDbl = vyx_value_double(3.14);
    VyxValue vStr = vyx_value_string("hello");

    int type_ok = 1;
    if (vyx_value_type(&vNil) != VYX_NIL) type_ok = 0;
    if (vyx_value_type(&vBool) != VYX_BOOL) type_ok = 0;
    if (vyx_value_type(&vInt) != VYX_INT) type_ok = 0;
    if (vyx_value_type(&vDbl) != VYX_DOUBLE) type_ok = 0;
    if (vyx_value_type(&vStr) != VYX_STRING) type_ok = 0;
    if (!vyx_value_is_nil(&vNil)) type_ok = 0;
    if (vyx_value_get_bool(&vBool) != 1) type_ok = 0;
    if (vyx_value_get_int(&vInt) != 42) type_ok = 0;
    if (vyx_value_get_double(&vDbl) != 3.14) type_ok = 0;
    if (strcmp(vyx_value_get_string(&vStr), "hello") != 0) type_ok = 0;

    if (type_ok) {
        printf("Test 4 (value type inspection): PASS\n");
    } else {
        fprintf(stderr, "FAIL: value type inspection\n");
        ++failures;
    }

    vyx_value_release(&vNil);
    vyx_value_release(&vBool);
    vyx_value_release(&vInt);
    vyx_value_release(&vDbl);
    vyx_value_release(&vStr);

    /* Test 5: compile error handling */
    const char* badSource = "let x =";
    if (vyx_compile(state, badSource, "bad.vyx")) {
        fprintf(stderr, "FAIL: expected compile to fail for invalid source\n");
        ++failures;
    } else {
        const char* err = vyx_state_last_error(state);
        if (!err) {
            fprintf(stderr, "FAIL: expected error message\n");
            ++failures;
        } else {
            printf("Test 5 (compile error handling): PASS\n");
        }
    }

    /* Test 6: vyx_exec (compile + run in one call) */
    if (!vyx_exec(state, "let x = 41\nlet y = 1\nprint(x + y)\n", "simple.vyx")) {
        fprintf(stderr, "FAIL: vyx_exec: %s\n", vyx_state_last_error(state));
        ++failures;
    } else {
        printf("Test 6a (vyx_exec): PASS\n");
    }

    /* Test 7: vyx_eval (compile + run + capture result) */
    VyxValue result = vyx_value_nil();
    if (!vyx_eval(state, "fn add(a, b) { return a + b }\nfn main() { return add(3, 4) }\n", "simple_eval.vyx", &result)) {
        fprintf(stderr, "FAIL: vyx_eval: %s\n", vyx_state_last_error(state));
        ++failures;
    } else if (vyx_value_type(&result) != VYX_INT || vyx_value_get_int(&result) != 7) {
        fprintf(stderr, "FAIL: vyx_eval result = %lld, expected 7\n", (long long)vyx_value_get_int(&result));
        ++failures;
    } else {
        printf("Test 6b (vyx_eval): PASS\n");
    }
    vyx_value_release(&result);

    vyx_state_destroy(state);

    if (failures == 0) {
        printf("All embedding API tests PASSED\n");
        return 0;
    }
    fprintf(stderr, "%d test(s) FAILED\n", failures);
    return 1;
}
