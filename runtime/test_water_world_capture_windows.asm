option casemap:none

.code

PUBLIC fixture_world_call
PUBLIC fixture_world_return

fixture_world_call PROC FRAME
    mov r11, [rsp+40h]
    sub rsp, 38h
    .allocstack 38h
    .endprolog
    mov rax, [rsp+60h]
    mov [rsp+20h], rax
    mov rax, [rsp+68h]
    mov [rsp+28h], rax
    mov rax, [rsp+70h]
    mov [rsp+30h], rax
    call r11
fixture_world_return LABEL BYTE
    add rsp, 38h
    ret
fixture_world_call ENDP

PUBLIC fixture_factory_call
PUBLIC fixture_factory_return

fixture_factory_call PROC FRAME
    sub rsp, 28h
    .allocstack 28h
    .endprolog
    call qword ptr [rsp+50h]
fixture_factory_return LABEL BYTE
    add rsp, 28h
    ret
fixture_factory_call ENDP

END
