# S8: Kirby's copy-hat image TUs, each compiled alone and its .fighter_image
# section lifted into NitroFS. scripts/p4/p4_rules.mk runs this as a sub-make
# (with -B, so every hat is made again whenever that rule runs), which compiles
# the hats side by side in the build's own job slots instead of one by one.
# HATS: the generated TUs; OBJ, OUT: the object and NitroFS folders;
# HAT_CFLAGS: the build's CFLAGS and include paths; CC, OBJCOPY: the tools.
SRCS := $(sort $(wildcard $(HATS)/nds_native_fighter_p4kirbyhat_*.image.c))
BINS := $(patsubst $(HATS)/nds_native_fighter_p4kirbyhat_%.image.c,$(OUT)/kirby_hat_%.bin,$(SRCS))

.PHONY: all
all: $(BINS)

$(OUT)/kirby_hat_%.bin: $(HATS)/nds_native_fighter_p4kirbyhat_%.image.c
	@$(CC) -c $(HAT_CFLAGS) -o $(OBJ)/$*.o $<
	@$(OBJCOPY) -O binary --only-section=.fighter_image $(OBJ)/$*.o $@
