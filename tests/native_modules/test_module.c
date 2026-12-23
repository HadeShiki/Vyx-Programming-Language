#include "vyx/native_abi.h"

#include <stdint.h>

/* A simple native function: add two integers. */
static VyxValue native_add(VyxState* state, int argc, VyxValue* argv,
                           void* user_data) {
    (void)state;
    (void)user_data;
    VyxValue result;
    result._slots[0] = VYX_NIL;
    result._slots[1] = 0;
    result._slots[2] = 0;
    result._slots[3] = 0;
    if (argc != 2) return result;
    long long a = 0, b = 0;
    if (argv[0]._slots[0] == VYX_INT) a = (long long)argv[0]._slots[1];
    if (argv[1]._slots[0] == VYX_INT) b = (long long)argv[1]._slots[1];
    result._slots[0] = VYX_INT;
    result._slots[1] = (uintptr_t)(a + b);
    return result;
}

/* The symbol table this module exports. */
static const VyxNativeEntry kEntries[] = {
    {"native_add", native_add, NULL},
};

static const VyxNativeModuleTable kTable = {
    VYX_NATIVE_ABI_VERSION,
    sizeof(kEntries) / sizeof(kEntries[0]),
    kEntries,
};

#ifdef _WIN32
#define VYX_EXPORT __declspec(dllexport)
#else
#define VYX_EXPORT
#endif

const VyxNativeModuleTable* VYX_EXPORT vyx_native_module_get_table(uint32_t vm_abi_version) {
    if (vm_abi_version != VYX_NATIVE_ABI_VERSION) return NULL;
    return &kTable;
}
