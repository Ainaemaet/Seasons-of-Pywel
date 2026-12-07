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

EXTERN __guard_dispatch_icall_fptr:QWORD
PUBLIC ?fixture_scene_call@@YAXPEAX0EEP6AX00EE@Z_K@Z
PUBLIC fixture_scene_return

?fixture_scene_call@@YAXPEAX0EEP6AX00EE@Z_K@Z PROC FRAME
    push rbx
    .pushreg rbx
    sub rsp, 20h
    .allocstack 20h
    .endprolog
    mov rbx, [rsp+58h]
    mov rax, [rsp+50h]
    call qword ptr [__guard_dispatch_icall_fptr]
fixture_scene_return LABEL BYTE
    add rsp, 20h
    pop rbx
    ret
?fixture_scene_call@@YAXPEAX0EEP6AX00EE@Z_K@Z ENDP

END
