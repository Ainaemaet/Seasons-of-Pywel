; Each observer reads a copy of the integer arguments. The game's original stack
; arguments and return address remain in place for a single tail-forward.
option casemap:none
EXTERN PywelTerrainObserve:PROC
EXTERN PywelTerrainUploadOriginal:QWORD
EXTERN PywelTerrainPrepareOriginal:QWORD
EXTERN PywelTerrainQueueOriginal:QWORD
EXTERN PywelTerrainNamedOwner:QWORD
EXTERN PywelTerrainFlushOriginal:QWORD
EXTERN PywelTerrainCloseFlushReturn:QWORD
.code
bridge MACRO procname, target, channel
PUBLIC procname
procname PROC FRAME
    sub rsp, 98h
    .allocstack 98h
    .endprolog
    mov [rsp+30h],rcx
    mov [rsp+38h],rdx
    mov [rsp+40h],r8
    mov [rsp+48h],r9
    movdqu [rsp+50h],xmm0
    movdqu [rsp+60h],xmm1
    movdqu [rsp+70h],xmm2
    movdqu [rsp+80h],xmm3
    mov rax,[rsp+98h]
    mov [rsp+28h],rax
    mov [rsp+20h],r9
    mov r9,r8
    mov r8,rdx
    mov rdx,rcx
    mov ecx,channel
    call PywelTerrainObserve
    mov rcx,[rsp+30h]
    mov rdx,[rsp+38h]
    mov r8,[rsp+40h]
    mov r9,[rsp+48h]
    movdqu xmm0,[rsp+50h]
    movdqu xmm1,[rsp+60h]
    movdqu xmm2,[rsp+70h]
    movdqu xmm3,[rsp+80h]
    add rsp,98h
    jmp qword ptr [target]
procname ENDP
ENDM
bridge PywelTerrainUpload,PywelTerrainUploadOriginal,2
bridge PywelTerrainPrepareMatched,PywelTerrainPrepareOriginal,3
bridge PywelTerrainQueue,PywelTerrainQueueOriginal,4
bridge PywelTerrainFlushMatched,PywelTerrainFlushOriginal,11
PUBLIC PywelTerrainFlush
PywelTerrainFlush PROC
    mov rax,[rsp]
    cmp rax,PywelTerrainCloseFlushReturn
    jne flush_original
    cmp PywelTerrainNamedOwner,0
    jne PywelTerrainFlushMatched
flush_original:
    jmp qword ptr [PywelTerrainFlushOriginal]
PywelTerrainFlush ENDP
PUBLIC PywelTerrainPrepare
PywelTerrainPrepare PROC
    test rdx,rdx
    jz passthrough
    cmp rdx,PywelTerrainNamedOwner
    je PywelTerrainPrepareMatched
passthrough:
    jmp qword ptr [PywelTerrainPrepareOriginal]
PywelTerrainPrepare ENDP
END
