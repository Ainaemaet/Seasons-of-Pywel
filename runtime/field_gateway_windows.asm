OPTION CASEMAP:NONE

PUBLIC field_gateway_template_begin
PUBLIC field_gateway_flags_begin
PUBLIC field_gateway_template_end
PUBLIC field_gateway_site_value
PUBLIC field_gateway_callback_value
PUBLIC field_gateway_context_value
PUBLIC field_gateway_save_mask
PUBLIC field_gateway_restore_mask

.code

; The generated image provides separate unwind metadata and replay.
; The template uses a bounded, 64-byte-aligned standard XSAVE area.
; The final 0F00h-byte frame is below one page.
field_gateway_template_begin LABEL BYTE
    pushfq
    sub rsp, 0F00h
    mov qword ptr [rsp+038h], rax
    mov qword ptr [rsp+040h], rbx
    mov qword ptr [rsp+048h], rcx
    mov qword ptr [rsp+050h], rdx
    mov qword ptr [rsp+058h], rbp
    mov qword ptr [rsp+060h], rsi
    mov qword ptr [rsp+068h], rdi
    mov qword ptr [rsp+070h], r8
    mov qword ptr [rsp+078h], r9
    mov qword ptr [rsp+080h], r10
    mov qword ptr [rsp+088h], r11
    mov qword ptr [rsp+090h], r12
    mov qword ptr [rsp+098h], r13
    mov qword ptr [rsp+0A0h], r14
    mov qword ptr [rsp+0A8h], r15
    db 048h, 0B8h
field_gateway_site_value LABEL BYTE
    dq 0
    mov qword ptr [rsp+20h], rax
    lea rax, [rsp+0F10h]
    mov qword ptr [rsp+28h], rax
    mov rax, qword ptr [rsp+0F00h]
    mov qword ptr [rsp+30h], rax
    ; Keep the 0x2c0-byte snapshot and home area below the aligned state.
    lea r10, [rsp+2FFh]
    and r10, -64
    ; XSAVE does not clear the standard header's reserved bytes.
    xor eax, eax
    mov qword ptr [r10+200h], rax
    mov qword ptr [r10+208h], rax
    mov qword ptr [r10+210h], rax
    mov qword ptr [r10+218h], rax
    mov qword ptr [r10+220h], rax
    mov qword ptr [r10+228h], rax
    mov qword ptr [r10+230h], rax
    mov qword ptr [r10+238h], rax
    xor edx, edx
    db 0B8h
field_gateway_save_mask LABEL BYTE
    dd 0
    xsave64 [r10]
    stmxcsr dword ptr [rsp+0B0h]
    mov qword ptr [rsp+0B4h], 0
    mov dword ptr [rsp+0BCh], 0
    vmovdqu ymmword ptr [rsp+0C0h], ymm0
    vmovdqu ymmword ptr [rsp+0E0h], ymm1
    vmovdqu ymmword ptr [rsp+100h], ymm2
    vmovdqu ymmword ptr [rsp+120h], ymm3
    vmovdqu ymmword ptr [rsp+140h], ymm4
    vmovdqu ymmword ptr [rsp+160h], ymm5
    vmovdqu ymmword ptr [rsp+180h], ymm6
    vmovdqu ymmword ptr [rsp+1A0h], ymm7
    vmovdqu ymmword ptr [rsp+1C0h], ymm8
    vmovdqu ymmword ptr [rsp+1E0h], ymm9
    vmovdqu ymmword ptr [rsp+200h], ymm10
    vmovdqu ymmword ptr [rsp+220h], ymm11
    vmovdqu ymmword ptr [rsp+240h], ymm12
    vmovdqu ymmword ptr [rsp+260h], ymm13
    vmovdqu ymmword ptr [rsp+280h], ymm14
    vmovdqu ymmword ptr [rsp+2A0h], ymm15
    lea rcx, [rsp+20h]
    db 048h, 0BAh
field_gateway_context_value LABEL BYTE
    dq 0
    db 048h, 0B8h
field_gateway_callback_value LABEL BYTE
    dq 0
    cld
    call rax
    lea r10, [rsp+2FFh]
    and r10, -64
    xor edx, edx
    db 0B8h
field_gateway_restore_mask LABEL BYTE
    dd 0
    xrstor64 [r10]
    mov rax, qword ptr [rsp+038h]
    mov rbx, qword ptr [rsp+040h]
    mov rcx, qword ptr [rsp+048h]
    mov rdx, qword ptr [rsp+050h]
    mov rbp, qword ptr [rsp+058h]
    mov rsi, qword ptr [rsp+060h]
    mov rdi, qword ptr [rsp+068h]
    mov r8, qword ptr [rsp+070h]
    mov r9, qword ptr [rsp+078h]
    mov r10, qword ptr [rsp+080h]
    mov r11, qword ptr [rsp+088h]
    mov r12, qword ptr [rsp+090h]
    mov r13, qword ptr [rsp+098h]
    mov r14, qword ptr [rsp+0A0h]
    mov r15, qword ptr [rsp+0A8h]
    add rsp, 0F00h
field_gateway_flags_begin LABEL BYTE
    popfq
field_gateway_template_end LABEL BYTE

EXTERN __guard_dispatch_icall_fptr:QWORD
PUBLIC ?pywel_call_native_water_scene@pywel@@YAXPEAX0EEP6AX00EE@ZPEA_K@Z
PUBLIC pywel_water_scene_native_return

; The fifth argument is the original method. The sixth receives the exact
; native Scene return slot before the guarded call, below the thunk frame.
?pywel_call_native_water_scene@pywel@@YAXPEAX0EEP6AX00EE@ZPEA_K@Z PROC FRAME
    sub rsp, 28h
    .allocstack 28h
    .endprolog
    mov r10, [rsp+58h]
    lea r11, [rsp-8]
    mov [r10], r11
    mov rax, [rsp+50h]
    call qword ptr [__guard_dispatch_icall_fptr]
pywel_water_scene_native_return LABEL BYTE
    add rsp, 28h
    ret
?pywel_call_native_water_scene@pywel@@YAXPEAX0EEP6AX00EE@ZPEA_K@Z ENDP

END
