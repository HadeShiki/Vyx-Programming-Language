#pragma once

#ifdef __cplusplus
extern "C" {
#endif

#include <stddef.h>
#include <stdint.h>

/* Reuse the value types from the embedding API so native modules and the VM
   share a single definition. */
#include "vyx/embedding.h"

/* Vyx native module ABI version. Bump this whenever the ABI changes in a
   way that breaks existing native modules. Native modules must match this
   version to be loaded. */
#define VYX_NATIVE_ABI_VERSION 1u

/* One entry in a native module's symbol table. `name` is the native name as
   referenced from Vyx source; `fn` is the C implementation; `user_data` is
   passed to fn on each call. */
typedef struct {
    const char* name;
    VyxNativeFn fn;
    void* user_data;
} VyxNativeEntry;

/* The symbol table a native module exports. The VM calls
   vyx_native_module_get_table to obtain it. The table and its entries must
   remain valid for the lifetime of the process. */
typedef struct {
    uint32_t abi_version;   /* must equal VYX_NATIVE_ABI_VERSION */
    uint32_t entry_count;
    const VyxNativeEntry* entries;
} VyxNativeModuleTable;

/* Entry point a native module must export. The VM looks this up via
   GetProcAddress / dlsym. `vm_abi_version` is the VM's ABI version; the
   module can use it to decide whether to load. Returns a pointer to a
   static VyxNativeModuleTable, or NULL on version mismatch. */
typedef const VyxNativeModuleTable* (*VyxNativeModuleInit)(uint32_t vm_abi_version);

/* Name of the init symbol every native module must export. */
#define VYX_NATIVE_INIT_SYMBOL "vyx_native_module_get_table"

/* Query the VM's ABI version. Native modules call this at init time to
   check compatibility. */
uint32_t vyx_native_abi_version(void);

/* Register a native function with the VM state. `name` is the native name as
   referenced from Vyx source; `fn` is the C implementation; `user_data` is
   passed to fn on each call. */
void vyx_native_register(VyxState* state, const char* name, VyxNativeFn fn,
                         void* user_data);

#ifdef __cplusplus
}
#endif
