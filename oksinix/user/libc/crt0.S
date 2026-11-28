/* SPDX-License-Identifier: CC0-1.0 */
/*
 * Public Domain (CC0 1.0 Universal)
 * Oksinix Userland libc - Static-PIE CRT0 entry point
 *
 * Performs i386 R_386_RELATIVE self-relocation via auxv AT_PHDR / PT_PHDR /
 * PT_DYNAMIC / DT_REL, then hands (argc, argv, envp) to __libc_start_oksinix.
 */

.section .text
.code32
.global _start
.type _start, @function
_start:
    movl %esp, %ebp

    /* Skip argc, argv[0..argc], envp[0..envc] to reach auxv[] */
    movl 0(%ebp), %eax
    leal 8(%ebp,%eax,4), %esi
.Lskip_env:
    movl (%esi), %eax
    addl $4, %esi
    testl %eax, %eax
    jnz .Lskip_env

    xorl %ebx, %ebx
    xorl %ecx, %ecx
    xorl %edx, %edx
.Laux_loop:
    movl 0(%esi), %eax
    testl %eax, %eax
    jz .Laux_done
    movl 4(%esi), %edi
    addl $8, %esi
    cmpl $3, %eax                 /* AT_PHDR */
    jne 1f
    movl %edi, %ebx
    jmp .Laux_loop
1:  cmpl $4, %eax                 /* AT_PHENT */
    jne 2f
    movl %edi, %ecx
    jmp .Laux_loop
2:  cmpl $5, %eax                 /* AT_PHNUM */
    jne .Laux_loop
    movl %edi, %edx
    jmp .Laux_loop
.Laux_done:
    testl %ebx, %ebx
    jz .Lreloc_done
    testl %ecx, %ecx
    jz .Lreloc_done
    testl %edx, %edx
    jz .Lreloc_done

    xorl %esi, %esi
    xorl %edi, %edi
    pushl %edx
    pushl %ebx
.Lphdr_loop:
    movl 0(%ebx), %eax
    cmpl $6, %eax                 /* PT_PHDR */
    jne 1f
    movl 0(%esp), %esi
    subl 8(%ebx), %esi
    jmp 2f
1:  cmpl $2, %eax                 /* PT_DYNAMIC */
    jne 2f
    movl 8(%ebx), %edi
2:  addl %ecx, %ebx
    decl %edx
    jnz .Lphdr_loop
    addl $8, %esp

    testl %esi, %esi
    jz .Lreloc_done
    testl %edi, %edi
    jz .Lreloc_done

    addl %esi, %edi
    xorl %ebx, %ebx
    xorl %ecx, %ecx
.Ldyn_loop:
    movl 0(%edi), %eax
    testl %eax, %eax
    jz .Ldyn_done
    cmpl $17, %eax                /* DT_REL */
    jne 1f
    movl 4(%edi), %ebx
    jmp 2f
1:  cmpl $18, %eax                /* DT_RELSZ */
    jne 2f
    movl 4(%edi), %ecx
2:  addl $8, %edi
    jmp .Ldyn_loop
.Ldyn_done:
    testl %ebx, %ebx
    jz .Lreloc_done
    testl %ecx, %ecx
    jz .Lreloc_done

    cmpl %esi, %ebx
    jae 1f
    addl %esi, %ebx
1:
.Lrel_loop:
    cmpl $8, %ecx
    jb .Lreloc_done
    movl 4(%ebx), %eax
    andl $0xFF, %eax
    cmpl $8, %eax                 /* R_386_RELATIVE */
    jne 2f
    movl 0(%ebx), %edx
    addl %esi, %edx
    addl %esi, (%edx)
2:  addl $8, %ebx
    subl $8, %ecx
    jmp .Lrel_loop

.Lreloc_done:
    movl %ebp, %esp
    movl 0(%esp), %eax            /* argc */
    leal 4(%esp), %ecx            /* argv */
    leal 8(%esp,%eax,4), %edx     /* envp */
    xorl %ebp, %ebp
    pushl %edx
    pushl %ecx
    pushl %eax
    call __libc_start_oksinix

    movl %eax, %ebx
    movl $252, %eax
    int $0x80
1:  jmp 1b

.size _start, . - _start
.section .note.GNU-stack,"",@progbits
