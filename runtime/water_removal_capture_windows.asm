.code

EXTERN pywel_observe_water_removal:PROC
EXTERN pywel_water_removal_original:QWORD
PUBLIC pywel_water_removal_slot
PUBLIC pywel_water_removal_tail

; Preserve the native argument registers and home area. The original handles
; its own return to the game, including any register result.
pywel_water_removal_slot PROC FRAME
    sub rsp, 98h
    .allocstack 98h
    .endprolog
    mov [rsp+28h], rcx
    mov [rsp+30h], rdx
    mov [rsp+38h], r8
    mov [rsp+40h], r9
    mov [rsp+48h], rax
    movaps [rsp+50h], xmm0
    movaps [rsp+60h], xmm1
    movaps [rsp+70h], xmm2
    movaps [rsp+80h], xmm3
    lea rax, [rsp+98h]
    mov [rsp+20h], rax
    call pywel_observe_water_removal
    mov rcx, [rsp+28h]
    mov rdx, [rsp+30h]
    mov r8, [rsp+38h]
    mov r9, [rsp+40h]
    mov rax, [rsp+48h]
    movaps xmm0, [rsp+50h]
    movaps xmm1, [rsp+60h]
    movaps xmm2, [rsp+70h]
    movaps xmm3, [rsp+80h]
    add rsp, 98h
pywel_water_removal_tail LABEL BYTE
    jmp QWORD PTR [pywel_water_removal_original]
pywel_water_removal_slot ENDP

END
