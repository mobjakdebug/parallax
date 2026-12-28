// Only the pages containing probed positions need to become resident.
#if defined(__APPLE__)
.section __TEXT,__const
.balign 64
.globl _parallax_four
_parallax_four:
#else
.section .rodata
.balign 64
.globl parallax_four
.hidden parallax_four
parallax_four:
#endif
.incbin FOUR_DATA
#ifdef THREE_DATA
.balign 64
#if defined(__APPLE__)
.globl _parallax_three
_parallax_three:
#else
.globl parallax_three
.hidden parallax_three
parallax_three:
#endif
.incbin THREE_DATA
#endif
#if defined(__ELF__)
.section .note.GNU-stack,"",%progbits
#endif
