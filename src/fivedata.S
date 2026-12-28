// The optional rook endings have their own symbol and mapping. Generating
// them only needs fourdata.o, so that object must remain independent.
#if defined(__APPLE__)
.section __TEXT,__const
.balign 64
.globl _parallax_five
_parallax_five:
#else
.section .rodata
.balign 64
.globl parallax_five
.hidden parallax_five
parallax_five:
#endif
.incbin FIVE_DATA
#if defined(__ELF__)
.section .note.GNU-stack,"",%progbits
#endif
