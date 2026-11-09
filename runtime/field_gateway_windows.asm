OPTION CASEMAP:NONE

PUBLIC field_gateway_template_begin
PUBLIC field_gateway_flags_begin
PUBLIC field_gateway_template_end
PUBLIC field_gateway_site_value
PUBLIC field_gateway_callback_value
PUBLIC field_gateway_context_value

.code

; The generated image provides separate unwind metadata and replay.
; The three immediate slots carry the site and the bound callback.
field_gateway_template_begin LABEL BYTE
    pushfq
    sub rsp, 2C0h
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
    lea rax, [rsp+2D0h]
    mov qword ptr [rsp+28h], rax
    mov rax, qword ptr [rsp+2C0h]
    mov qword ptr [rsp+30h], rax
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
    call rax
    vmovdqu ymm0, ymmword ptr [rsp+0C0h]
    vmovdqu ymm1, ymmword ptr [rsp+0E0h]
    vmovdqu ymm2, ymmword ptr [rsp+100h]
    vmovdqu ymm3, ymmword ptr [rsp+120h]
    vmovdqu ymm4, ymmword ptr [rsp+140h]
    vmovdqu ymm5, ymmword ptr [rsp+160h]
    vmovdqu ymm6, ymmword ptr [rsp+180h]
    vmovdqu ymm7, ymmword ptr [rsp+1A0h]
    vmovdqu ymm8, ymmword ptr [rsp+1C0h]
    vmovdqu ymm9, ymmword ptr [rsp+1E0h]
    vmovdqu ymm10, ymmword ptr [rsp+200h]
    vmovdqu ymm11, ymmword ptr [rsp+220h]
    vmovdqu ymm12, ymmword ptr [rsp+240h]
    vmovdqu ymm13, ymmword ptr [rsp+260h]
    vmovdqu ymm14, ymmword ptr [rsp+280h]
    vmovdqu ymm15, ymmword ptr [rsp+2A0h]
    ldmxcsr dword ptr [rsp+0B0h]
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
    add rsp, 2C0h
field_gateway_flags_begin LABEL BYTE
    popfq
field_gateway_template_end LABEL BYTE

END
