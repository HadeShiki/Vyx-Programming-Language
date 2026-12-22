.intel_syntax noprefix
.text

.globl vyx_build_freelist
#ifdef _WIN32
.def vyx_build_freelist
.scl 2
.type 32
.endef
vyx_build_freelist:
    xor rax, rax
    test r8, r8
    je .Ldone
    dec r8
.Lloop:
    mov r9, r8
    imul r9, rdx
    add r9, rcx
    mov [r9], rax
    mov rax, r9
    test r8, r8
    je .Ldone
    dec r8
    jmp .Lloop
.Ldone:
    ret
#else
.type vyx_build_freelist, @function
vyx_build_freelist:
    xor rax, rax
    test rdx, rdx
    je .Ldone
    dec rdx
.Lloop:
    mov r9, rdx
    imul r9, rsi
    add r9, rdi
    mov [r9], rax
    mov rax, r9
    test rdx, rdx
    je .Ldone
    dec rdx
    jmp .Lloop
.Ldone:
    ret
.size vyx_build_freelist, .-vyx_build_freelist
.section .note.GNU-stack,"",@progbits
#endif
