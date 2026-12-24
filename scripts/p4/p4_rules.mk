# P4 generated-data rules beside the Makefile's NDS_P4_CONTENT_RULES. Kept in
# their own fragment: every object depends on the Makefile itself, so a rule
# added here does not recompile the whole build. Included from the Makefile
# when NDS_P4=1, after NDS_P4_GEN, NDS_P4_STAGING, NDS_P4_EXPORT and
# NDS_P4_ENABLED are set.

# Colour animations: Remix's extended GFX routines the enabled contents reach
# (scripts/p4/p4_colanims.py); reloc_backend_source_shims.c appends them to
# dGMColScriptsDescs.
NDS_P4_COLANIM_INC := $(NDS_P4_GEN)/nds_p4_colanims.generated.inc
$(NDS_P4_COLANIM_INC): $(NDS_P4_STAGING)/ssb64asm.z64 \
		$(PROJECT_ROOT)/scripts/p4/p4_colanims.py $(PROJECT_ROOT)/scripts/p4/remix_rom.py \
		$(foreach name,$(NDS_P4_ENABLED),$(NDS_P4_EXPORT)/$(name)/resolved.json)
	python "$(PROJECT_ROOT)/scripts/p4/p4_colanims.py" --staging "$(NDS_P4_STAGING)" \
		--export-root "$(NDS_P4_EXPORT)" --contents "$(NDS_P4_ENABLED)" --out "$@"
# reloc_backend_source_shims.c is a slice of scene_backend.o.
scene_backend.o: $(NDS_P4_COLANIM_INC)

# Remix's own effects that the contents ask for (scripts/p4/p4_effects.py):
# their particle scripts, which battleship_lbparticle.c puts behind the common
# bank's, and their images, which nds_renderer_p4_effects.c reads from
# nitro:/p4/effects.bin for a match with a content that asks for them.
NDS_P4_EFFECTS_H := $(NDS_P4_GEN)/nds_p4_effects.generated.h
$(NDS_P4_EFFECTS_H): $(NDS_P4_STAGING)/ssb64asm.z64 $(NDS_BUILD_CONFIG) \
		$(PROJECT_ROOT)/scripts/p4/p4_effects.py $(PROJECT_ROOT)/scripts/p4/remix_rom.py \
		$(PROJECT_ROOT)/scripts/p4/contents.json \
		$(PROJECT_ROOT)/scripts/generate_nds_particle_banks.py \
		$(foreach name,$(NDS_P4_ENABLED),$(NDS_P4_EXPORT)/$(name)/resolved.json)
	python "$(PROJECT_ROOT)/scripts/p4/p4_effects.py" --staging "$(NDS_P4_STAGING)" \
		--export-root "$(NDS_P4_EXPORT)" --contents "$(NDS_P4_ENABLED)" --out "$(NDS_P4_GEN)"
$(NITROFS_DIR)/p4/effects.bin: $(NDS_P4_EFFECTS_H)
	@mkdir -p $(dir $@)
	@cp -f $(NDS_P4_GEN)/nds_p4_effects.bin $@
$(OUTPUT).nds: $(NITROFS_DIR)/p4/effects.bin
battleship_lbparticle.o battleship_scvsbattle.o nds_renderer.o: $(NDS_P4_EFFECTS_H)

# S8: Kirby's copies of the enabled contents (scripts/p4/p4_kirby.py): his
# statuses for their powers (the generated data and header nds_p4_data.c,
# nds_p4.c and the contents' routines include), the motion rows in
# nitro:/p4/kirby.tab, and the power animations and script file beside the
# contents' files in nitro:/reloc/p4.
NDS_P4_KIRBY_GEN := $(NDS_P4_GEN)/kirby
NDS_P4_KIRBY_OUT := $(NDS_P4_KIRBY_GEN)/nds_p4_kirby.generated.c \
	$(NDS_P4_KIRBY_GEN)/nds_p4_kirby.generated.h $(NDS_P4_KIRBY_GEN)/nds_p4_kirby.tables.c
$(NDS_P4_EXPORT)/kirby/resolved.json: $(NDS_P4_STAGING)/ssb64asm.z64 \
		$(PROJECT_ROOT)/scripts/p4/remix_export.py $(PROJECT_ROOT)/scripts/p4/remix_rom.py
	python "$(PROJECT_ROOT)/scripts/p4/remix_export.py" --staging "$(NDS_P4_STAGING)" \
		--fighter KIRBY --out "$(NDS_P4_EXPORT)/kirby" --no-o2r
$(NDS_P4_KIRBY_OUT) &: $(NDS_P4_EXPORT)/kirby/resolved.json $(NDS_P4_EXPORT_FILES) \
		$(PROJECT_ROOT)/scripts/p4/p4_kirby.py $(PROJECT_ROOT)/scripts/p4/generate_p4_fighter.py \
		$(PROJECT_ROOT)/scripts/p4/p4_kirby_custom_hats.py $(PROJECT_ROOT)/scripts/p6/p6_audio.py \
		$(wildcard $(PROJECT_ROOT)/scripts/p6/*/audio.json) \
		$(PROJECT_ROOT)/scripts/p4/p4_anim_compact.py $(PROJECT_ROOT)/scripts/p4/contents.json
	python "$(PROJECT_ROOT)/scripts/p4/p4_kirby.py" --staging "$(NDS_P4_STAGING)" \
		--kirby-export "$(NDS_P4_EXPORT)/kirby" --export-root "$(NDS_P4_EXPORT)" \
		--contents "$(NDS_P4_ENABLED)" --out "$(NDS_P4_KIRBY_GEN)"
$(BUILD)/p4_tables_kirby.o: $(NDS_P4_KIRBY_GEN)/nds_p4_kirby.tables.c \
		$(NDS_BUILD_CONFIG) $(NDS_P4_CONTENTS_HEADER) $(PROJECT_ROOT)/include/nds/nds_p4.h
	@mkdir -p $(dir $@)
	$(CC) -c $(CFLAGS) -I $(PROJECT_ROOT)/include -I $(BUILD) -I $(NDS_P4_GEN) \
		-o $@ $(NDS_P4_KIRBY_GEN)/nds_p4_kirby.tables.c
$(NITROFS_DIR)/p4/kirby.tab: $(BUILD)/p4_tables_kirby.o
	@mkdir -p $(dir $@)
	$(OBJCOPY) -O binary --only-section=.p4_tables $< $@
$(NDS_P4_GEN)/.nitrofs-kirby-staged: $(NDS_P4_KIRBY_GEN)/nds_p4_kirby.generated.c
	@mkdir -p $(NITROFS_DIR)/reloc/p4
	@for f in $(NDS_P4_KIRBY_GEN)/o2r/*; do cp -f "$$f" "$(NITROFS_DIR)/reloc/p4/$${f##*/}" || exit 1; done
	@touch $@
$(OUTPUT).nds: $(NITROFS_DIR)/p4/kirby.tab $(NDS_P4_GEN)/.nitrofs-kirby-staged
nds_p4_data.o: $(NDS_P4_KIRBY_GEN)/nds_p4_kirby.generated.c
nds_p4.o $(foreach name,$(NDS_P4_CODE_NAMES),nds_p4_$(name).o): \
	$(NDS_P4_KIRBY_GEN)/nds_p4_kirby.generated.h

# The sound pack holds what the powers' scripts play too, and what the original
# asks for (scripts/p4/p4_audio.py played_sound_ids).
$(NDS_P4_AUDIO_DIR)/fgm_p4.bin $(NDS_P4_AUDIO_DIR)/nds_p4_bgm.generated.inc \
		$(NDS_P4_AUDIO_DIR)/nds_p4_fgm.generated.h: $(NDS_P4_EXPORT)/kirby/resolved.json \
		$(PROJECT_ROOT)/scripts/p4/p4_kirby.py $(PROJECT_ROOT)/scripts/sfx/data_sound_ids.py

# P6: the authored contents' sound cue ids for their own code
# (scripts/p6/p6_audio.py --cue-header: NDS_P6_<NAME>_CUE_<CUE>, the ids the
# sound pack and the generator give each cue), rewritten only when they change.
NDS_P6_CUES_HEADER := $(NDS_P4_GEN)/nds_p6_cues.generated.h
$(NDS_P6_CUES_HEADER): $(PROJECT_ROOT)/scripts/p6/p6_audio.py $(PROJECT_ROOT)/scripts/p4/contents.json \
		$(wildcard $(PROJECT_ROOT)/scripts/p6/*/audio.json)
	python "$(PROJECT_ROOT)/scripts/p6/p6_audio.py" --cue-header "$@"
$(foreach name,$(NDS_P4_CODE_NAMES),nds_p4_$(name).o): $(NDS_P6_CUES_HEADER)

# S8: Remix's Kirby hats (scripts/p4/p4_kirby_hats.py): native copy-hat images
# built through the owner generator's own copy-hat path, their trio programs
# (nds_renderer_assets.c includes them, in nds_renderer.o) and each power's
# hat texture file (into o2r/, staged with the Kirby files above).
NDS_P4_KIRBY_HATS := $(NDS_P4_KIRBY_GEN)/hats
NDS_P4_KIRBY_HAT_STAMP := $(NDS_P4_KIRBY_HATS)/.stamp
$(NDS_P4_KIRBY_HAT_STAMP): $(NDS_P4_KIRBY_GEN)/nds_p4_kirby.generated.c \
		$(PROJECT_ROOT)/scripts/p4/p4_kirby_hats.py \
		$(PROJECT_ROOT)/scripts/fighters/generate_nds_native_owners.py \
		$(PROJECT_ROOT)/scripts/fighters/generate_nds_native_owner_images.py
	python "$(PROJECT_ROOT)/scripts/p4/p4_kirby_hats.py" --staging "$(NDS_P4_STAGING)" \
		--manifest "$(NDS_P4_KIRBY_GEN)/manifest.json" --out "$(NDS_P4_KIRBY_GEN)"
	@touch $@
# Each image TU compiled alone and lifted from .fighter_image into NitroFS,
# side by side in the build's job slots (scripts/p4/p4_kirby_hats.mk).
$(NDS_P4_GEN)/.nitrofs-kirby-hats: $(NDS_P4_KIRBY_HAT_STAMP) $(NDS_BUILD_CONFIG) \
		$(PROJECT_ROOT)/include/nds/nds_native_fighter_tables.h \
		$(PROJECT_ROOT)/scripts/p4/p4_kirby_hats.mk
	@mkdir -p $(NITROFS_DIR)/fighters/p4 $(BUILD)/p4_kirby_hats
	@$(MAKE) --no-print-directory -B -f $(PROJECT_ROOT)/scripts/p4/p4_kirby_hats.mk \
		HATS=$(NDS_P4_KIRBY_HATS) OBJ=$(BUILD)/p4_kirby_hats OUT=$(NITROFS_DIR)/fighters/p4 \
		CC=$(CC) OBJCOPY=$(OBJCOPY) \
		HAT_CFLAGS='$(CFLAGS) -I $(PROJECT_ROOT)/include -I $(BUILD) -I $(NDS_P4_KIRBY_HATS)'
	@touch $@
$(NDS_P4_GEN)/.nitrofs-kirby-staged: $(NDS_P4_KIRBY_HAT_STAMP)
$(OUTPUT).nds: $(NDS_P4_GEN)/.nitrofs-kirby-hats
nds_renderer.o: $(NDS_P4_KIRBY_HAT_STAMP)
# The weapon Kirby holds with a content's power is a sidecar root of that
# content: p4_articles.py merges p4_kirby.py's row (articles_<content>.json).
$(foreach name,$(NDS_P4_ENABLED),$(NDS_P4_GEN)/$(name)/articles.json): \
	$(NDS_P4_KIRBY_GEN)/nds_p4_kirby.generated.c

# A content-set change rewrites nds_build_config.h (its NDS_P4_<NAME> rows):
# the aggregates over the enabled contents follow it, as the select's tables
# do. Their export prerequisites alone miss it when a build directory is
# seeded from another (build_p4play.ps1 copies with mtimes): the copied
# aggregates stay newer than a new content's export (play-1011sn kept
# NDS_P4_CONTENT_MAX_ID 16 with 18 contents).
$(NDS_P4_CONTENTS_HEADER) $(NDS_P4_COLANIM_INC) $(NDS_P4_KIRBY_OUT): $(NDS_BUILD_CONFIG)

# The later contents' routines, size-optimized as the Makefile's first
# fourteen are (resident in every scene; they run only in their specials).
nds_p4_piano.o nds_p4_metaknight.o nds_p4_mrgaw.o nds_p4_snake.o nds_p4_ganondorf.o: CFLAGS += -Os

# The P4 article textures' texels and each content's article corners:
# generate_nds_entry_effects.py --p4 writes them beside the packet, and the
# renderer reads them from NitroFS (the texels at texture preparation,
# NDS_ENTRY_EFFECT_COMPRESSION_FILE; the corners per match for the contents in
# it, ndsRendererEntryP4CornersLoad) instead of keeping 63 KB of .main data
# every scene's heap pays for. The packet also follows its generator, which
# writes all three.
$(NDS_P4_ENTRY_EFFECT_INC): $(PROJECT_ROOT)/scripts/3d_vfx/generate_nds_entry_effects.py
$(NITROFS_DIR)/p4/entry_texels.bin $(NITROFS_DIR)/p4/entry_corners.bin: $(NITROFS_DIR)/p4/entry_%.bin: 		$(NDS_P4_ENTRY_EFFECT_INC)
	@mkdir -p $(dir $@)
	@cp -f $(NDS_P4_GEN)/nds_p4_entry_$*.bin $@
$(OUTPUT).nds: $(NITROFS_DIR)/p4/entry_texels.bin $(NITROFS_DIR)/p4/entry_corners.bin
# The select's preview code places its fighters by the P4 screen's panel
# offset (p4_css.py writes nds_p4_css_screen.generated.h with the tables).
battleship_mnplayersvs.o: $(NDS_P4_CSS_DIR)/nds_p4_css.generated.inc
# The contents' (and Kirby's powers') FIGATREE clips as one BPS1 stream pack
# (scripts/p4/p4_anim_stream.py), read like the cast's ftanim_stream_pack.bin:
# one storage command a clip and no byte swap, relocation or AObj16
# normalization at run time (nds_reloc_assets.c, the P4 clip stream). The
# loose files stay staged in nitro:/reloc/p4 for event32 clips and the menus.
NDS_P4_ANIM_STREAM := $(NITROFS_DIR)/animation/ftanim_p4_stream.bin
$(NDS_P4_ANIM_STREAM): \
		$(foreach name,$(NDS_P4_ENABLED),$(NDS_P4_GEN)/$(name)/nds_p4_$(name).generated.c) \
		$(NDS_P4_KIRBY_GEN)/nds_p4_kirby.generated.c \
		$(PROJECT_ROOT)/scripts/p4/p4_anim_stream.py \
		$(PROJECT_ROOT)/scripts/generate_battlepack_anim.py \
		$(PROJECT_ROOT)/scripts/ftanim_reloc_probe.py \
		$(PROJECT_ROOT)/scripts/ftanim_script_model.py \
		$(PROJECT_ROOT)/include/nds/nds_ft_pose_late.h
	python "$(PROJECT_ROOT)/scripts/p4/p4_anim_stream.py" --gen "$(NDS_P4_GEN)" \
		--contents "$(NDS_P4_ENABLED)" --out "$@"
$(OUTPUT).nds: $(NDS_P4_ANIM_STREAM)
# The contents' fighter texture admission records (scripts/p4/p4_admission.py):
# the cast's table for the contents, replayed at battle load
# (ndsFtrLeanAdmitRun) so a content's textures convert before GO.
NDS_P4_ADMISSION := $(NITROFS_DIR)/fighters/p4_admission.bin
$(NDS_P4_ADMISSION): \
		$(foreach name,$(NDS_P4_ENABLED),$(NDS_P4_GEN)/$(name)/nds_p4_$(name).generated.c) \
		$(PROJECT_ROOT)/scripts/p4/p4_admission.py \
		$(PROJECT_ROOT)/scripts/fighters/generate_nds_fighter_admission.py
	@mkdir -p $(dir $@)
	python "$(PROJECT_ROOT)/scripts/p4/p4_admission.py" --gen "$(NDS_P4_GEN)" \
		--export-root "$(NDS_P4_EXPORT)" --contents "$(NDS_P4_ENABLED)" --out "$@"
$(OUTPUT).nds: $(NDS_P4_ADMISSION)
# nitro:/reloc/p4 resolves by its boot-time FNT runs (nds_reloc_assets.c,
# ndsRelocP4DirBuild): every resolver -- libfat's open included -- reaches
# __wrap_nitroromResolvePath, which answers "reloc/p4/<id>" without walking
# the directory's 2,161 names through the ARM7 storage path.
LDFLAGS += -Wl,--wrap=nitroromResolvePath
# P7 C1: the contents' own 1P art (scripts/p4/p4_onep_art.py): Remix's
# congratulations plates and stage intro names, and an authored content's
# plates from its local still (assets/congra/c<NN>.png), staged beside the
# contents' files; nds_p4.c resolves their ids, battleship_mncongra.c and
# battleship_sc1pintro.c show a content's.
NDS_P4_ONEP_ART_HEADER := $(NDS_P4_GEN)/nds_p4_onep_art.generated.h
$(NDS_P4_ONEP_ART_HEADER): $(NDS_P4_STAGING)/ssb64asm.z64 \
		$(PROJECT_ROOT)/scripts/p4/p4_onep_art.py $(PROJECT_ROOT)/scripts/p4/remix_rom.py \
		$(PROJECT_ROOT)/scripts/p4/contents.json $(NDS_BUILD_CONFIG) \
		$(wildcard $(PROJECT_ROOT)/assets/congra/c*.png)
	python "$(PROJECT_ROOT)/scripts/p4/p4_onep_art.py" --staging "$(NDS_P4_STAGING)" \
		--contents "$(NDS_P4_ENABLED)" --out "$(NDS_P4_GEN)"
nds_p4.o battleship_mncongra.o battleship_sc1pintro.o scene_backend.o: $(NDS_P4_ONEP_ART_HEADER)
$(NDS_P4_GEN)/onep_art/.nitrofs-staged: $(NDS_P4_ONEP_ART_HEADER)
	@mkdir -p $(NITROFS_DIR)/reloc/p4
	@for f in $(NDS_P4_GEN)/onep_art/o2r/*; do if [ -e "$$f" ]; then cp -f "$$f" "$(NITROFS_DIR)/reloc/p4/$${f##*/}" || exit 1; fi; done
	@touch $@
$(OUTPUT).nds: $(NDS_P4_GEN)/onep_art/.nitrofs-staged
# P7: the contents' dead article geometry (scripts/p4/p4_dead_spans.py): the
# display lists and vertices only the entry-effect packet draws, which
# battleship_ftmanager.c lends to a VS battle once their files load.
NDS_P4_DEAD_SPANS_H := $(NDS_P4_GEN)/nds_p4_dead_spans.generated.h
$(NDS_P4_DEAD_SPANS_H): $(PROJECT_ROOT)/scripts/p4/p4_dead_spans.py \
		$(PROJECT_ROOT)/scripts/p4/p4_native_owner.py \
		$(foreach name,$(NDS_P4_ENABLED),$(NDS_P4_GEN)/$(name)/articles.json)
	python "$(PROJECT_ROOT)/scripts/p4/p4_dead_spans.py" --gen-root "$(NDS_P4_GEN)" \
		--contents "$(NDS_P4_ENABLED)" --out "$@"
battleship_ftmanager.o: $(NDS_P4_DEAD_SPANS_H)
# P6: a clip that eases into another built clip (a recipe's "blend_to"
# {"anim": ...}, anim.py) is built after it. Ike's entry eases into his
# wait: without the edge, a clean parallel build ran the entry first and
# found no wait.o2r (2026-10-29).
$(PROJECT_ROOT)/builds/p6-art/ike/anims/entry.o2r: $(PROJECT_ROOT)/builds/p6-art/ike/anims/wait.o2r
