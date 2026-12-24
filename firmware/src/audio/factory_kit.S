/* The built-in drum & bass kit's audio (tools/drum_kit), left in flash: the
 * sampler streams it from there as it does a loaded sample. */
    .section .rodata.tiles_factory_kit, "a"
    .global tiles_factory_kit
    .balign 256
tiles_factory_kit:
    .incbin "factory_kit.bin"
    .balign 4
