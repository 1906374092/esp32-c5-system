/* Use the same binary resources as EMBED_FILES on the device. */
#ifdef __APPLE__
.section __TEXT,__const
#define SYMBOL(x) _##x
#else
.section .rodata
#define SYMBOL(x) x
#endif

.balign 16
.globl SYMBOL(lake_land_start)
SYMBOL(lake_land_start):
    .incbin "main/assets/lake_land.bin"
.balign 16
.globl SYMBOL(lake_port_start)
SYMBOL(lake_port_start):
    .incbin "main/assets/lake_port.bin"
.balign 16
.globl SYMBOL(icons_start)
SYMBOL(icons_start):
    .incbin "main/assets/icons.bin"

.balign 16
.globl SYMBOL(scenes_start)
SYMBOL(scenes_start):
    .incbin "main/assets/scenes.bin"

.balign 16
.globl SYMBOL(voice_orb_start)
SYMBOL(voice_orb_start):
    .incbin "main/assets/voice_orb.bin"

.balign 16
.globl SYMBOL(weather_start)
SYMBOL(weather_start):
    .incbin "main/assets/weather.bin"
.balign 16
.globl SYMBOL(sundial_start)
SYMBOL(sundial_start):
    .incbin "main/assets/sundial.bin"
