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

END
