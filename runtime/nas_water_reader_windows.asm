; Preserve the native ABI, including stack arguments and floating-point
; registers. The C++ selector changes only this/path for a qualified resource.
option casemap:none
EXTERN PywelNasWaterReaderDispatch:PROC
.code
THUNK MACRO number
PUBLIC PywelNasWaterReaderSlot&number
PywelNasWaterReaderSlot&number PROC
    mov r10d, number
    jmp PywelNasWaterReaderTail
PywelNasWaterReaderSlot&number ENDP
ENDM
THUNK 2
THUNK 3
THUNK 4
THUNK 5
THUNK 6
THUNK 10
THUNK 11
THUNK 12
THUNK 13
PywelNasWaterReaderTail PROC FRAME
    sub rsp, 0c8h
    .allocstack 0c8h
    .endprolog
    mov [rsp+20h], rcx
    mov [rsp+28h], rdx
    mov [rsp+30h], r8
    mov [rsp+38h], r9
    movdqu [rsp+40h], xmm0
    movdqu [rsp+50h], xmm1
    movdqu [rsp+60h], xmm2
    movdqu [rsp+70h], xmm3
    movdqu [rsp+80h], xmm4
    movdqu [rsp+90h], xmm5
    mov ecx, r10d
    lea rdx, [rsp+20h]
    call PywelNasWaterReaderDispatch
    mov r11, rax
    mov rcx, [rsp+20h]
    mov rdx, [rsp+28h]
    mov r8, [rsp+30h]
    mov r9, [rsp+38h]
    movdqu xmm0, [rsp+40h]
    movdqu xmm1, [rsp+50h]
    movdqu xmm2, [rsp+60h]
    movdqu xmm3, [rsp+70h]
    movdqu xmm4, [rsp+80h]
    movdqu xmm5, [rsp+90h]
    add rsp, 0c8h
    jmp r11
PywelNasWaterReaderTail ENDP
END
