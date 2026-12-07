OPTION CASEMAP:NONE

EXTERN gateway_after:BYTE
EXTERN gateway_unwind_pcs:QWORD
EXTERN gateway_dynamic_entry:QWORD
EXTERN gateway_vectors:BYTE
EXTERN gateway_wide_seed:BYTE
EXTERN gateway_wide_after:BYTE
EXTERN gateway_wide31_seed:BYTE
EXTERN gateway_wide31_after:BYTE
EXTERN gateway_wide_mask_after:DWORD
EXTERN gateway_x87_before:WORD
EXTERN gateway_x87_seed:WORD
EXTERN gateway_x87_after:WORD
EXTERN gateway_x87_value:DWORD
EXTERN gateway_wide_observer_flags:QWORD
EXTERN gateway_wide_return_flags:QWORD
EXTERN gateway_expected_rsp:QWORD
EXTERN gateway_expected_site:QWORD
EXTERN gateway_expected_return:QWORD
EXTERN gateway_expected_resume:QWORD
EXTERN gateway_native_rsp:QWORD
EXTERN gateway_native_return:QWORD
EXTERN gateway_expected_flags:QWORD
EXTERN gateway_expected_mxcsr:DWORD
EXTERN gateway_replayed:DWORD
EXTERN copy_gateway_snapshot:PROC

PUBLIC run_gateway_call
PUBLIC run_gateway_inline
PUBLIC fixture_observer
PUBLIC call_resume
PUBLIC run_generated_call
PUBLIC run_generated_inline
PUBLIC generated_call_site
PUBLIC generated_inline_site
PUBLIC generated_wide_site
PUBLIC run_generated_wide
PUBLIC run_factory_store_fixture
PUBLIC run_support_subkey_store_fixture
PUBLIC fixture_wide_observer

.code

save_gprs MACRO dest, bias
    mov qword ptr [dest+bias+018h], rax
    mov qword ptr [dest+bias+020h], rbx
    mov qword ptr [dest+bias+028h], rcx
    mov qword ptr [dest+bias+030h], rdx
    mov qword ptr [dest+bias+038h], rbp
    mov qword ptr [dest+bias+040h], rsi
    mov qword ptr [dest+bias+048h], rdi
    mov qword ptr [dest+bias+050h], r8
    mov qword ptr [dest+bias+058h], r9
    mov qword ptr [dest+bias+060h], r10
    mov qword ptr [dest+bias+068h], r11
    mov qword ptr [dest+bias+070h], r12
    mov qword ptr [dest+bias+078h], r13
    mov qword ptr [dest+bias+080h], r14
    mov qword ptr [dest+bias+088h], r15
ENDM

load_gprs MACRO dest, bias
    mov rax, qword ptr [dest+bias+018h]
    mov rbx, qword ptr [dest+bias+020h]
    mov rcx, qword ptr [dest+bias+028h]
    mov rdx, qword ptr [dest+bias+030h]
    mov rbp, qword ptr [dest+bias+038h]
    mov rsi, qword ptr [dest+bias+040h]
    mov rdi, qword ptr [dest+bias+048h]
    mov r8, qword ptr [dest+bias+050h]
    mov r9, qword ptr [dest+bias+058h]
    mov r10, qword ptr [dest+bias+060h]
    mov r11, qword ptr [dest+bias+068h]
    mov r12, qword ptr [dest+bias+070h]
    mov r13, qword ptr [dest+bias+078h]
    mov r14, qword ptr [dest+bias+080h]
    mov r15, qword ptr [dest+bias+088h]
ENDM

save_ymm MACRO dest, bias
    vmovdqu ymmword ptr [dest+bias+0A0h], ymm0
    vmovdqu ymmword ptr [dest+bias+0C0h], ymm1
    vmovdqu ymmword ptr [dest+bias+0E0h], ymm2
    vmovdqu ymmword ptr [dest+bias+100h], ymm3
    vmovdqu ymmword ptr [dest+bias+120h], ymm4
    vmovdqu ymmword ptr [dest+bias+140h], ymm5
    vmovdqu ymmword ptr [dest+bias+160h], ymm6
    vmovdqu ymmword ptr [dest+bias+180h], ymm7
    vmovdqu ymmword ptr [dest+bias+1A0h], ymm8
    vmovdqu ymmword ptr [dest+bias+1C0h], ymm9
    vmovdqu ymmword ptr [dest+bias+1E0h], ymm10
    vmovdqu ymmword ptr [dest+bias+200h], ymm11
    vmovdqu ymmword ptr [dest+bias+220h], ymm12
    vmovdqu ymmword ptr [dest+bias+240h], ymm13
    vmovdqu ymmword ptr [dest+bias+260h], ymm14
    vmovdqu ymmword ptr [dest+bias+280h], ymm15
ENDM

load_ymm MACRO dest, bias
    vmovdqu ymm0, ymmword ptr [dest+bias+0A0h]
    vmovdqu ymm1, ymmword ptr [dest+bias+0C0h]
    vmovdqu ymm2, ymmword ptr [dest+bias+0E0h]
    vmovdqu ymm3, ymmword ptr [dest+bias+100h]
    vmovdqu ymm4, ymmword ptr [dest+bias+120h]
    vmovdqu ymm5, ymmword ptr [dest+bias+140h]
    vmovdqu ymm6, ymmword ptr [dest+bias+160h]
    vmovdqu ymm7, ymmword ptr [dest+bias+180h]
    vmovdqu ymm8, ymmword ptr [dest+bias+1A0h]
    vmovdqu ymm9, ymmword ptr [dest+bias+1C0h]
    vmovdqu ymm10, ymmword ptr [dest+bias+1E0h]
    vmovdqu ymm11, ymmword ptr [dest+bias+200h]
    vmovdqu ymm12, ymmword ptr [dest+bias+220h]
    vmovdqu ymm13, ymmword ptr [dest+bias+240h]
    vmovdqu ymm14, ymmword ptr [dest+bias+260h]
    vmovdqu ymm15, ymmword ptr [dest+bias+280h]
ENDM

; The fixture callback follows the Windows ABI but clobbers volatile state.
fixture_observer PROC FRAME
    sub rsp, 28h
    .allocstack 28h
    .endprolog
    call copy_gateway_snapshot
    stmxcsr dword ptr [rsp+20h]
    xor dword ptr [rsp+20h], 1
    ldmxcsr dword ptr [rsp+20h]
    vxorps ymm0, ymm0, ymm0
    vxorps ymm1, ymm1, ymm1
    vxorps ymm2, ymm2, ymm2
    vxorps ymm3, ymm3, ymm3
    vxorps ymm4, ymm4, ymm4
    vxorps ymm5, ymm5, ymm5
    vzeroupper
    xor eax, eax
    xor ecx, ecx
    xor edx, edx
    xor r8d, r8d
    xor r9d, r9d
    xor r10d, r10d
    xor r11d, r11d
    add rsp, 28h
    ret
fixture_observer ENDP

; Both synthetic entries use a real return slot. The flags slot lives
; across the frame body and has its own unwind range after the frame is freed.
gateway MACRO name, site, flags_tail, resume
    LOCAL pushed, body, release_frame
name PROC FRAME
    pushfq
    .allocstack 8
pushed:
    sub rsp, 2C0h
    .allocstack 2C0h
    .endprolog
body:
    save_gprs rsp, 20h
    lea rax, site
    mov qword ptr [rsp+20h], rax
    lea rax, [rsp+2D0h]
    mov qword ptr [rsp+28h], rax
    mov rax, qword ptr [rsp+2C0h]
    mov qword ptr [rsp+30h], rax
    stmxcsr dword ptr [rsp+0B0h]
    mov qword ptr [rsp+0B4h], 0
    mov dword ptr [rsp+0BCh], 0
    save_ymm rsp, 20h

    lea rax, name
    mov qword ptr [gateway_unwind_pcs], rax
    lea rax, pushed
    mov qword ptr [gateway_unwind_pcs+08h], rax
    lea rax, body
    mov qword ptr [gateway_unwind_pcs+10h], rax
    lea rax, release_frame
    mov qword ptr [gateway_unwind_pcs+18h], rax
    lea rax, flags_tail
    mov qword ptr [gateway_unwind_pcs+20h], rax
    lea rax, resume
    mov qword ptr [gateway_unwind_pcs+28h], rax

    lea rcx, [rsp+20h]
    xor edx, edx
    call fixture_observer
    load_ymm rsp, 20h
    ldmxcsr dword ptr [rsp+0B0h]
    load_gprs rsp, 20h
release_frame:
    add rsp, 2C0h
name ENDP

flags_tail PROC FRAME
    ; The prior range left one eight-byte slot on this stack.
    .allocstack 8
    .endprolog
    popfq
flags_tail ENDP

; The replay label must immediately follow the flags range.
ENDM

seed_fixture MACRO site, resume, return_site
    mov gateway_expected_rsp, rsp
    lea rax, site
    mov gateway_expected_site, rax
    lea rax, resume
    mov gateway_expected_resume, rax
    lea rax, return_site
    mov gateway_expected_return, rax
    vmovdqu ymm0, ymmword ptr [gateway_vectors+000h]
    vmovdqu ymm1, ymmword ptr [gateway_vectors+020h]
    vmovdqu ymm2, ymmword ptr [gateway_vectors+040h]
    vmovdqu ymm3, ymmword ptr [gateway_vectors+060h]
    vmovdqu ymm4, ymmword ptr [gateway_vectors+080h]
    vmovdqu ymm5, ymmword ptr [gateway_vectors+0A0h]
    vmovdqu ymm6, ymmword ptr [gateway_vectors+0C0h]
    vmovdqu ymm7, ymmword ptr [gateway_vectors+0E0h]
    vmovdqu ymm8, ymmword ptr [gateway_vectors+100h]
    vmovdqu ymm9, ymmword ptr [gateway_vectors+120h]
    vmovdqu ymm10, ymmword ptr [gateway_vectors+140h]
    vmovdqu ymm11, ymmword ptr [gateway_vectors+160h]
    vmovdqu ymm12, ymmword ptr [gateway_vectors+180h]
    vmovdqu ymm13, ymmword ptr [gateway_vectors+1A0h]
    vmovdqu ymm14, ymmword ptr [gateway_vectors+1C0h]
    vmovdqu ymm15, ymmword ptr [gateway_vectors+1E0h]
    stmxcsr gateway_expected_mxcsr
    xor eax, eax
    stc
    pushfq
    pop rax
    mov gateway_expected_flags, rax
    mov rax, 101h
    mov rbx, 102h
    mov rcx, 103h
    mov rdx, 104h
    mov rbp, 105h
    mov rsi, 106h
    mov rdi, 107h
    mov r8, 108h
    mov r9, 109h
    mov r10, 10Ah
    mov r11, 10Bh
    mov r12, 10Ch
    mov r13, 10Dh
    mov r14, 10Eh
    mov r15, 10Fh
ENDM

record_resume MACRO resume, stack_bias
    save_gprs gateway_after, 0
    pushfq
    pop rax
    mov qword ptr [gateway_after+10h], rax
    mov gateway_native_rsp, rsp
    lea rax, [rsp+stack_bias]
    mov qword ptr [gateway_after+08h], rax
    lea rax, resume
    mov qword ptr [gateway_after], rax
    stmxcsr dword ptr [gateway_after+90h]
    save_ymm gateway_after, 0
    mov rax, qword ptr [gateway_after+18h]
ENDM

save_fixture_caller MACRO
    push rbx
    .pushreg rbx
    push rbp
    .pushreg rbp
    push rsi
    .pushreg rsi
    push rdi
    .pushreg rdi
    push r12
    .pushreg r12
    push r13
    .pushreg r13
    push r14
    .pushreg r14
    push r15
    .pushreg r15
    sub rsp, 0A8h
    .allocstack 0A8h
    movdqa xmmword ptr [rsp+000h], xmm6
    .savexmm128 xmm6, 000h
    movdqa xmmword ptr [rsp+010h], xmm7
    .savexmm128 xmm7, 010h
    movdqa xmmword ptr [rsp+020h], xmm8
    .savexmm128 xmm8, 020h
    movdqa xmmword ptr [rsp+030h], xmm9
    .savexmm128 xmm9, 030h
    movdqa xmmword ptr [rsp+040h], xmm10
    .savexmm128 xmm10, 040h
    movdqa xmmword ptr [rsp+050h], xmm11
    .savexmm128 xmm11, 050h
    movdqa xmmword ptr [rsp+060h], xmm12
    .savexmm128 xmm12, 060h
    movdqa xmmword ptr [rsp+070h], xmm13
    .savexmm128 xmm13, 070h
    movdqa xmmword ptr [rsp+080h], xmm14
    .savexmm128 xmm14, 080h
    movdqa xmmword ptr [rsp+090h], xmm15
    .savexmm128 xmm15, 090h
    .endprolog
ENDM

restore_fixture_caller MACRO
    vzeroupper
    movdqa xmm6, xmmword ptr [rsp+000h]
    movdqa xmm7, xmmword ptr [rsp+010h]
    movdqa xmm8, xmmword ptr [rsp+020h]
    movdqa xmm9, xmmword ptr [rsp+030h]
    movdqa xmm10, xmmword ptr [rsp+040h]
    movdqa xmm11, xmmword ptr [rsp+050h]
    movdqa xmm12, xmmword ptr [rsp+060h]
    movdqa xmm13, xmmword ptr [rsp+070h]
    movdqa xmm14, xmmword ptr [rsp+080h]
    movdqa xmm15, xmmword ptr [rsp+090h]
    add rsp, 0A8h
    pop r15
    pop r14
    pop r13
    pop r12
    pop rdi
    pop rsi
    pop rbp
    pop rbx
    ret
ENDM

run_gateway_call PROC FRAME
    save_fixture_caller
    seed_fixture call_site, call_resume, call_return
call_site::
    call call_gateway
call_return::
    restore_fixture_caller
run_gateway_call ENDP

call_resume PROC
    mov gateway_replayed, 1
    record_resume call_resume, 8
    mov rax, qword ptr [rsp]
    mov gateway_native_return, rax
    mov rax, qword ptr [gateway_after+18h]
    ret
call_resume ENDP

run_gateway_inline PROC FRAME
    save_fixture_caller
    seed_fixture inline_site, inline_continue, inline_return
inline_site::
    call inline_gateway
inline_return::
    nop
    nop
    nop
inline_continue::
    record_resume inline_continue, 0
    restore_fixture_caller
run_gateway_inline ENDP

gateway call_gateway, call_site, call_flags, call_tail
call_tail PROC FRAME
    .endprolog
    jmp call_resume
call_tail ENDP

gateway inline_gateway, inline_site, inline_flags, inline_replay
inline_replay PROC FRAME
    .endprolog
    mov qword ptr [gateway_after+18h], rax
    mov rax, qword ptr [rsp]
    mov gateway_native_return, rax
    mov rax, qword ptr [gateway_after+18h]
    mov gateway_replayed, 1
    ret
inline_replay ENDP

run_generated_call PROC FRAME
    save_fixture_caller
    seed_fixture generated_call_site, call_resume, generated_call_return
generated_call_site::
    call generated_gateway_entry
generated_call_return::
    restore_fixture_caller
run_generated_call ENDP

run_generated_inline PROC FRAME
    save_fixture_caller
    seed_fixture generated_inline_site, generated_inline_continue, generated_inline_return
generated_inline_site::
    call generated_gateway_entry
generated_inline_return::
    nop
    nop
    nop
generated_inline_continue::
    record_resume generated_inline_continue, 0
    restore_fixture_caller
run_generated_inline ENDP

run_generated_wide PROC FRAME
    save_fixture_caller
    seed_fixture generated_wide_site, generated_wide_continue, generated_wide_return
    vmovdqu64 zmm0, zmmword ptr [gateway_wide_seed]
    vmovdqu64 zmm31, zmmword ptr [gateway_wide31_seed]
    mov eax, 0A55Ah
    kmovw k1, eax
    fnstcw word ptr [gateway_x87_before]
    fninit
    fldcw word ptr [gateway_x87_seed]
    fld1
    std
generated_wide_site::
    call generated_gateway_entry
generated_wide_return::
    nop
    nop
    nop
generated_wide_continue::
    pushfq
    pop rax
    mov gateway_wide_return_flags, rax
    cld
    vmovdqu64 zmmword ptr [gateway_wide_after], zmm0
    vmovdqu64 zmmword ptr [gateway_wide31_after], zmm31
    kmovw eax, k1
    mov gateway_wide_mask_after, eax
    fnstcw word ptr [gateway_x87_after]
    fstp dword ptr [gateway_x87_value]
    fldcw word ptr [gateway_x87_before]
    vzeroupper
    restore_fixture_caller
run_generated_wide ENDP

fixture_wide_observer PROC
    pushfq
    pop rax
    mov gateway_wide_observer_flags, rax
    vpxord zmm0, zmm0, zmm0
    vpxord zmm31, zmm31, zmm31
    kxorw k1, k1, k1
    fninit
    ret
fixture_wide_observer ENDP

run_factory_store_fixture PROC FRAME
    push rbx
    .pushreg rbx
    push rsi
    .pushreg rsi
    push rdi
    .pushreg rdi
    sub rsp, 20h
    .allocstack 20h
    .endprolog
    mov r10, rcx
    mov rbx, rdx
    mov rax, r8
    cmp r9, -1
    je factory_store_fixture_call
    lea rsi, [rdx+1B8h]
    mov rax, [rsi]
    mov rdi, r8
    mov rdx, r9
factory_store_fixture_call:
    xor ecx, ecx
    stc
    call r10
    pushfq
    pop rax
    add rsp, 20h
    pop rdi
    pop rsi
    pop rbx
    ret
run_factory_store_fixture ENDP

run_support_subkey_store_fixture PROC FRAME
    sub rsp, 28h
    .allocstack 28h
    .endprolog
    mov r10, rcx
    mov rcx, rdx
    mov eax, r8d
    stc
    call r10
    pushfq
    pop rax
    add rsp, 28h
    ret
run_support_subkey_store_fixture ENDP

generated_gateway_entry PROC
    jmp qword ptr [gateway_dynamic_entry]
generated_gateway_entry ENDP

END
