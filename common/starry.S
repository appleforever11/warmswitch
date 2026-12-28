// Embeds common/starry_640x507.rgb (raw RGB888) as _binary_starry_640x507_rgb_start.
// Symbol names follow binutils' .incbin convention (path separators -> '_').
	.section .rodata.starry, "a"
	.global _binary_starry_640x507_rgb_start
	.global _binary_starry_640x507_rgb_end
	.align 4
_binary_starry_640x507_rgb_start:
	.incbin "starry_640x507.rgb"
_binary_starry_640x507_rgb_end:
