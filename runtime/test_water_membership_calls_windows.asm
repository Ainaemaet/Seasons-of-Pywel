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

PUBLIC fixture_removal
PUBLIC fixture_removal_return
PUBLIC fixture_removal_interpreter_return
PUBLIC fixture_removal_manager_return

; Use the pinned aggregate frame sizes so the verifier sees real return slots
; and the saved owner at the same offsets as in the native chain.
fixture_removal PROC FRAME
    sub rsp, 288h
    .allocstack 288h
    mov [rsp+40h], r14
    .savereg r14, 40h
    .endprolog
    mov rax, [rsp+2b0h]
    mov r14, [rsp+2b8h]
    mov BYTE PTR [rsp+278h], 0e5h
    call fixture_removal_manager
fixture_removal_manager_return LABEL BYTE
    mov r14, [rsp+40h]
    add rsp, 288h
    ret
fixture_removal ENDP

fixture_removal_manager PROC FRAME
    sub rsp, 378h
    .allocstack 378h
    .endprolog
    mov [rsp+348h], r14
    call fixture_removal_interpreter
fixture_removal_interpreter_return LABEL BYTE
    add rsp, 378h
    ret
fixture_removal_manager ENDP

fixture_removal_interpreter PROC FRAME
    sub rsp, 0d8h
    .allocstack 0d8h
    .endprolog
    call QWORD PTR [rax+80h]
fixture_removal_return LABEL BYTE
    add rsp, 0d8h
    ret
fixture_removal_interpreter ENDP

END
