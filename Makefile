# Mt. Hood 'Squatch Hunter — Wii U Makefile (devkitPPC + wut)
ifeq ($(strip $(DEVKITPRO)),)
$(error "Please set DEVKITPRO in your environment (use devkitpro/devkitppc container).")
endif

include $(DEVKITPRO)/wut/share/wut_rules

TARGET   := mt_hood_squatch_hunter
BUILD    := build_wiiu
SOURCES  := src/game.c src/gfx.c src/synth.c src/platform_wiiu.c
OBJS     := $(addprefix $(BUILD)/,$(notdir $(SOURCES:.c=.o)))

ARCH     := -mcpu=750 -meabi -mhard-float
CFLAGS   := -O2 -Wall -Wextra -std=c11 $(ARCH) -ffunction-sections -fdata-sections -Isrc -I$(WUT_ROOT)/include -D__WIIU__ -D__WUT__
LDFLAGS  := -specs=$(WUT_ROOT)/share/wut.specs $(ARCH) -L$(WUT_ROOT)/lib -Wl,--gc-sections
LIBS     := -lwut -lm

all: $(TARGET).wuhb $(TARGET).rpx

$(BUILD):
	@mkdir -p $(BUILD)

$(BUILD)/%.o: src/%.c src/game.h src/gfx.h src/synth.h | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(TARGET).elf: $(OBJS)
	$(CC) $(LDFLAGS) $(OBJS) $(LIBS) -o $@

$(TARGET).rpx: $(TARGET).elf
	elf2rpl $< $@

$(TARGET).wuhb: $(TARGET).rpx meta/icon.png meta/bootTvTex.png meta/bootDrcTex.png
	wuhbtool $< $@ \
		--name="Mt. Hood 'Squatch Hunter" \
		--short-name="Squatch Hunter" \
		--author="mdknapp2" \
		--icon=meta/icon.png \
		--tv-image=meta/bootTvTex.png \
		--drc-image=meta/bootDrcTex.png

clean:
	rm -rf $(BUILD) $(TARGET).elf $(TARGET).rpx $(TARGET).wuhb

.PHONY: all clean
