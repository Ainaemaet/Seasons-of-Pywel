option casemap:none

PUBLIC pywel_scene_registration_entry
EXTERN ?pywel_forward_scene_registration@pywel@@YAXPEAX0EE_K1@Z:PROC

.code

; Preserve the native receiver, attachment and two flags in RCX, RDX, R8
; and R9. Pass the caller return and Mesh in the fifth and sixth slots.
pywel_scene_registration_entry PROC FRAME
    sub rsp, 38h
    .allocstack 38h
    .endprolog
    mov rax, [rsp+38h]
    mov [rsp+20h], rax
    mov [rsp+28h], rbx
    call ?pywel_forward_scene_registration@pywel@@YAXPEAX0EE_K1@Z
    add rsp, 38h
    ret
pywel_scene_registration_entry ENDP

END
