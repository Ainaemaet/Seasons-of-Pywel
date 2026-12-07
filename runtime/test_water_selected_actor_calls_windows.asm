.code

fixture_retain_constructor PROC FRAME
    mov QWORD PTR [rsp+10h], r11
    push rdi
    .pushreg rdi
    sub rsp, 30h
    .allocstack 30h
    .endprolog
    call QWORD PTR [r9]
PUBLIC fixture_retain_return
fixture_retain_return LABEL BYTE
    add rsp, 30h
    pop rdi
    ret
fixture_retain_constructor ENDP

; The fixture supplies the already-held parent lookup guard and outgoing
; destination at the same offsets as the pinned selected-actor invocation.
RETAIN_PARENT MACRO caller, resume
PUBLIC caller
PUBLIC resume
caller PROC FRAME
    sub rsp, 148h
    .allocstack 148h
    .endprolog
    mov r10, QWORD PTR [rsp+170h]
    mov QWORD PTR [rsp+118h], r10
    mov QWORD PTR [rsp+120h], rcx
    mov BYTE PTR [rsp+128h], 1
    lea r11, [rsp+0f8h]
    call fixture_retain_constructor
resume LABEL BYTE
    add rsp, 148h
    ret
caller ENDP
ENDM

RETAIN_PARENT fixture_selected_parent, fixture_selected_return
RETAIN_PARENT fixture_other_parent, fixture_other_return

END
