.code

; Each caller exposes the actual machine return used by the capture.
MEMBERSHIP_CALL MACRO caller, resume
PUBLIC caller
PUBLIC resume
caller PROC FRAME
    sub rsp, 28h
    .allocstack 28h
    .endprolog
    call QWORD PTR [r8]
resume LABEL BYTE
    add rsp, 28h
    ret
caller ENDP
ENDM

MEMBERSHIP_CALL fixture_presence_default, fixture_presence_default_return
MEMBERSHIP_CALL fixture_presence_alternate, fixture_presence_alternate_return
MEMBERSHIP_CALL fixture_presence_guarded, fixture_presence_guarded_return
PUBLIC fixture_active
PUBLIC fixture_active_return
PUBLIC fixture_body_return
fixture_active PROC FRAME
    sub rsp, 48h
    .allocstack 48h
    .endprolog
    mov [rsp+20h], rcx
    mov [rsp+28h], rdx
    mov [rsp+30h], r9
    call QWORD PTR [r8]
fixture_active_return LABEL BYTE
    test al, al
    jz active_only
    mov r9, [rsp+30h]
    test r9, r9
    jz active_only
    mov rcx, [rsp+20h]
    mov rdx, [rsp+28h]
    add rdx, [rsp+70h]
    call QWORD PTR [r9]
fixture_body_return LABEL BYTE
    add rsp, 48h
    ret
active_only:
    movzx eax, al
    add rsp, 48h
    ret
fixture_active ENDP

END
