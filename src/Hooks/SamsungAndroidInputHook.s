
// ============================================================================
// SamsungAndroidInputHook.s - InputConsumer::consume hook (AArch64 / Android)
// ============================================================================
//
// Hooks android::InputConsumer::consume to forward input events to the overlay.
//
// The original function uses x8 for its sret return pointer on Android 17.
// A C++ hook could overwrite x8 when calling the original trampoline, causing
// the original function to write its return value to an invalid address.
// This assembly hook preserves x8 and restores the original return registers.
//
// Signature:
//   consume(this, factory, consumeBatches, frameTime, seq, event)
//
// Registers:
//   x0 = this
//   x1 = factory
//   x2 = consumeBatches
//   x3 = frameTime
//   x4 = seq
//   x5 = event (AInputEvent**)
//   x8 = sret return pointer
//
// ============================================================================

        .hidden gInputConsumerConsumeTrampoline
        .hidden sonneAfterConsume

        .text
        .align  2
        .global _asmHookSamsungAndroidInputConsumerConsume
        .hidden _asmHookSamsungAndroidInputConsumerConsume
        .type   _asmHookSamsungAndroidInputConsumerConsume, %function

_asmHookSamsungAndroidInputConsumerConsume:
        // BTI landing pad for indirect branches.
        hint    #34

        // Save callee-saved registers and establish the stack frame.
        stp     x29, x30, [sp, #-48]!
        mov     x29, sp
        stp     x19, x20, [sp, #16]
        stp     x21, x22, [sp, #32]

        // Preserve the event pointer and clear its output.
        mov     x19, x5
        cbz     x5, 1f
        str     xzr, [x5]
1:

        // Load the original function trampoline.
        adrp    x16, gInputConsumerConsumeTrampoline
2:
        ldr     x17, [x16, :lo12:gInputConsumerConsumeTrampoline]
        cbnz    x17, 3f
        yield
        b       2b
3:

        // Call the original function without modifying x0-x8.
        blr     x17

        // Preserve the original return registers.
        mov     x21, x0
        mov     x22, x1

        // Forward the resulting event to the overlay.
        mov     x0, x19
        bl      sonneAfterConsume

        // Restore the original return value.
        mov     x0, x21
        mov     x1, x22

        // Restore the stack frame and callee-saved registers.
        ldp     x21, x22, [sp, #32]
        ldp     x19, x20, [sp, #16]
        ldp     x29, x30, [sp], #48
        ret

        .size   _asmHookSamsungAndroidInputConsumerConsume, . - _asmHookSamsungAndroidInputConsumerConsume

        .section .note.GNU-stack, "", %progbits
