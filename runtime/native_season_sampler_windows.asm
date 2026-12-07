; The pinned frame owner calls the clock producer with its owner in RDI.
; Forward RDI as the third C++ argument while retaining the native return slot.
option casemap:none
EXTERN PywelObserveFieldClock:PROC
PUBLIC PywelFieldClockProducer
.code
PywelFieldClockProducer PROC
    mov r8, rdi
    jmp PywelObserveFieldClock
PywelFieldClockProducer ENDP
END
