/* The recorded piano (tools/piano), left in flash: its voices read it from
 * there as they play. The computer's builds (tests, clips) carry it too. */
#ifdef __APPLE__
#define tiles_piano_set _tiles_piano_set
    .section __TEXT,__const
#elif defined(__wasm__)
    .section .rodata.tiles_piano_set,"",@
    .type tiles_piano_set, @object
    .size tiles_piano_set, .Lend - tiles_piano_set
#else
    .section .rodata.tiles_piano_set, "a"
#endif
    .global tiles_piano_set
    .balign 256
tiles_piano_set:
    .incbin "piano_set.bin"
    .balign 4
.Lend:
