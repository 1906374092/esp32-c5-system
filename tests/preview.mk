# From the firmware root run "make -j4 -f tests/preview.mk".
# The library target also builds while the UI or embedded assets are in progress.
LV_DIR ?= components/lvgl
PREVIEW_BUILD ?= ../../work/preview-build
OUT := $(PREVIEW_BUILD)
LV_SRC := $(shell find "$(LV_DIR)/src" -name '*.c' -type f)
LV_HDR := $(shell find "$(LV_DIR)/src" "$(LV_DIR)/include" -name '*.h' -type f)
ifeq ($(strip $(LV_SRC)),)
$(error Missing LVGL sources in $(LV_DIR). Set LV_DIR to the LVGL 9.6.0 source directory)
endif
LV_OBJ := $(patsubst $(LV_DIR)/src/%.c,$(OUT)/lv/%.o,$(LV_SRC))
UI_SRC := tests/preview.c tests/preview_services.c apps/calculator/calculator.c apps/mac_control/control.c main/qg_packages.c main/shell_model.c main/shell_ui.c \
          main/assets/qg_90.c main/assets/qg_124.c main/assets/qg_14.c main/assets/qg_18.c main/assets/qg_24.c main/assets/qg_han.c
UI_OBJ := $(patsubst %.c,$(OUT)/%.o,$(UI_SRC)) $(OUT)/assets.o
CPPFLAGS += -DQG_CONTROL_PREVIEW=1 -I. -Imain -Isdk -I$(LV_DIR) -I$(LV_DIR)/src -I$(LV_DIR)/include -I$(LV_DIR)/.. \
            -DLV_CONF_SKIP -DLV_USE_SNAPSHOT=1 -DLV_USE_QRCODE=1 -DLV_FONT_SOURCE_HAN_SANS_SC_16_CJK=1 -DLV_DEF_REFR_PERIOD=16 -DLV_FONT_MONTSERRAT_32=1 \
            -DLV_FONT_MONTSERRAT_48=1 -DLV_USE_STDLIB_MALLOC=LV_STDLIB_CLIB \
            -DLV_USE_STDLIB_STRING=LV_STDLIB_CLIB -DLV_USE_STDLIB_SPRINTF=LV_STDLIB_CLIB \
            -DLV_USE_ASSERT=1 -DLV_ASSERT_HANDLER='__builtin_trap();'
CFLAGS += -std=gnu11 -O0
.PHONY: all library
all: $(OUT)/preview
library: $(OUT)/liblvgl.a
$(OUT)/preview: $(UI_OBJ) $(OUT)/liblvgl.a
	@$(CC) $(LDFLAGS) $^ -lm -lz -o "$@"
$(OUT)/liblvgl.a: $(LV_OBJ)
ifeq ($(shell uname -s),Darwin)
	@libtool -static -no_warning_for_no_symbols -o "$@" $^
else
	@$(AR) rcs "$@" $^
endif
# LVGL's public header tree is shared by nearly every object. Track it once.
$(OUT)/lv.headers: $(LV_HDR) $(LV_DIR)/lvgl.h tests/preview.mk
	@mkdir -p "$(@D)"
	@touch "$@"
$(OUT)/lv/%.o: $(LV_DIR)/src/%.c $(OUT)/lv.headers
	@mkdir -p "$(@D)"
	@$(CC) $(CPPFLAGS) $(CFLAGS) -c "$<" -o "$@"
$(OUT)/%.o: %.c tests/preview.mk
	@mkdir -p "$(@D)"
	@$(CC) $(CPPFLAGS) $(CFLAGS) -MMD -MP -Wall -Wextra -c "$<" -o "$@"
$(OUT)/assets.o: tests/preview_assets.S main/assets/lake_land.bin main/assets/lake_port.bin main/assets/icons.bin main/assets/scenes.bin main/assets/voice_orb.bin main/assets/weather.bin main/assets/sundial.bin
	@mkdir -p "$(@D)"
	@$(CC) -c "$<" -o "$@"
-include $(UI_OBJ:.o=.d)
