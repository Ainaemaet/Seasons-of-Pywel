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
MEMBERSHIP_CALL fixture_active, fixture_active_return

END
