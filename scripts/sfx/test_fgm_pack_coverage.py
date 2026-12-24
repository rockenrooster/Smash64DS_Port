"""The FGM coverage audit: its negative controls, how the sounds of the game's data
are counted, and the audit itself on this tree (no pack rendering)."""
import contextlib
import importlib.util
import io
from pathlib import Path
import struct
import sys
import unittest
from unittest.mock import patch

sys.path[:0] = [str(Path(__file__).resolve().parent), str(Path(__file__).resolve().parents[1] / "p4")]
import data_sound_ids  # noqa: E402
import p4_audio  # noqa: E402
import p4_kirby  # noqa: E402

spec = importlib.util.spec_from_file_location(
    "fgm_coverage", Path(__file__).with_name("check-fgm-pack-coverage.py"))
coverage = importlib.util.module_from_spec(spec)
spec.loader.exec_module(coverage)

SOURCE = """
#define NDS_AUDIO_FGM_SAMUS_CHARGE_AUX_ID 673u
static int ndsAudioFgmIDIsIncluded(unsigned id)
{
    switch (id) {
    case nSYAudioFGMBatHit:
    case 188u:
    case NDS_AUDIO_FGM_SAMUS_CHARGE_AUX_ID:
        return 1;
    default: return 0;
    }
}
static int unrelated(unsigned id)
{
    switch (id) {
    case 99u: return 1;
    default: return 0;
    }
}
"""


class FgmCoverageTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        spec = importlib.util.spec_from_file_location("fgm_generator", coverage.GENERATOR)
        cls.generator = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(cls.generator)

    def parse(self, source):
        with patch.object(coverage, "read", return_value=source):
            return coverage.runtime_included({"nSYAudioFGMBatHit": 52})

    def test_cases_are_scoped_and_macro_values_follow_source(self):
        self.assertEqual(self.parse(SOURCE), ({52, 188, 673}, [], []))
        self.assertEqual(self.parse(SOURCE.replace("673u", "674u")),
                         ({52, 188, 674}, [], []))

    def test_unknown_macro_cannot_silently_disappear(self):
        source = SOURCE.replace("#define NDS_AUDIO_FGM_SAMUS_CHARGE_AUX_ID 673u", "")
        self.assertEqual(self.parse(source)[1], ["NDS_AUDIO_FGM_SAMUS_CHARGE_AUX_ID"])

    def test_aliased_duplicate_cases_are_rejected(self):
        source = SOURCE.replace("case 188u:", "case 52u:")
        self.assertEqual(self.parse(source)[2], [52])

    def test_duplicate_generator_ids_fail_the_audit(self):
        with (patch.object(coverage, "coverage_ids", return_value=(set(), [52], [])),
              patch.object(coverage, "port_enum", return_value={}),
              patch.object(coverage, "runtime_included", return_value=(set(), [], [])),
              patch.object(coverage, "referenced_names", return_value={}),
              patch.object(coverage, "hit_table_ids", return_value={}),
              patch.object(coverage, "data_sound_ids", return_value={}),
              patch.object(coverage, "p4_plan", return_value=(None, [])),
              contextlib.redirect_stdout(io.StringIO())):
            self.assertEqual(coverage.main(), 1)

    def test_matching_lists_without_a_selector_factory_fail(self):
        with (patch.object(coverage, "coverage_ids", return_value=({52}, [], [52])),
              patch.object(coverage, "port_enum", return_value={}),
              patch.object(coverage, "runtime_included", return_value=({52}, [], [])),
              patch.object(coverage, "referenced_names", return_value={}),
              patch.object(coverage, "hit_table_ids", return_value={}),
              patch.object(coverage, "data_sound_ids", return_value={}),
              patch.object(coverage, "p4_plan", return_value=(None, [])),
              contextlib.redirect_stdout(io.StringIO())):
            self.assertEqual(coverage.main(), 1)

    def test_a_sound_only_the_data_ask_for_fails_the_audit(self):
        plan = {"played": {76: ["224_LinkMainMotion.c:141"], 52: ["x"], 87: ["y"]}, "sounds": {}, "vanilla": [],
                "aliases": [(87, 83)], "authored_ids": set(), "sources": [], "authored": []}
        for held, expected in (([], 1), ([76], 0)):
            with (patch.object(coverage, "coverage_ids", return_value=({52}, [], [])),
                  patch.object(coverage, "port_enum", return_value={}),
                  patch.object(coverage, "runtime_included", return_value=({52}, [], [])),
                  patch.object(coverage, "referenced_names", return_value={}),
                  patch.object(coverage, "hit_table_ids", return_value={}),
                  patch.object(coverage, "data_sound_ids", return_value={52: ["x"], 76: ["z"]}),
                  patch.object(coverage, "p4_plan", return_value=(dict(plan, vanilla=held), [])),
                  contextlib.redirect_stdout(io.StringIO()) as out):
                self.assertEqual(coverage.main(), expected)
            self.assertEqual("SILENT   76 224_LinkMainMotion.c:141" in out.getvalue(), not held)

    def test_the_audit_passes_on_this_tree(self):
        with contextlib.redirect_stdout(io.StringIO()) as out:
            self.assertEqual(coverage.main(), 0, out.getvalue())

    def test_sample_extent_includes_delayed_child(self):
        ucd = {"entries": {
            1: {"program": [["note", 13, 7, 10], ["fork_voice", 2],
                             ["note", 13, 7, 5], ["stop_voice"]]},
            2: {"program": [["note", 13, 7, 20], ["stop_voice"]]},
        }}
        self.assertEqual(self.generator.fgm_composite_sample_count(1, ucd),
                         30 * self.generator.fgm_samples_per_tick(32000))

    def test_nested_fork_is_not_silently_omitted(self):
        ucd = {"entries": {
            1: {"program": [["fork_voice", 2], ["note", 13, 7, 10], ["stop_voice"]]},
            2: {"program": [["fork_voice", 3], ["note", 13, 7, 20], ["stop_voice"]]},
        }}
        with self.assertRaisesRegex(ValueError, "nested or looped fork"):
            self.generator.fgm_composite_sample_count(1, ucd)


class DataSoundTests(unittest.TestCase):
    ENUM = {"nSYAudioFGMA": 5, "nSYAudioVoiceB": 6, "nSYAudioFGMC": 7, "nSYAudioFGMJapan": 8,
            "nSYAudioFGMVoiceEnd": 695}

    def test_what_a_data_source_asks_for(self):
        source = """
ftMotionCommand dX[] = {
\tftMotionPlayFGM(nSYAudioFGMA),
#if defined(REGION_US)
\tftMotionPlayInterruptableVoice(nSYAudioVoiceB),
#else
\tftMotionPlayVoice(nSYAudioFGMJapan),
#endif
\tftMotionCommandStopLoopSFX(nSYAudioFGMC), // nSYAudioFGMC
\tftMotionCommandPlaySmashVoice(0),
\tftMotionCommandPlayFGMStoreInfo(0x2C),
\tftMotionCommandEffect(4, 28, 0, 0, 0, 0, 0, 0),
};
\t{ nSYAudioFGMC, nSYAudioFGMVoiceEnd }, /* dead_fgm_ids */
    28,  /* sfx              : 10 */
\t0x0064, /* itemthrow_vel_scale */
"""
        self.assertEqual([sound for sound, _line in data_sound_ids.sounds_of(source, self.ENUM)],
                         [5, 6, 0x2C, 7, 28])

    def test_a_sound_command_the_census_does_not_know_is_an_error(self):
        with self.assertRaisesRegex(ValueError, "line 1: ftMotionCommandPlayChant"):
            data_sound_ids.sounds_of("\tftMotionCommandPlayChant(3),", self.ENUM)

    def test_those_that_were_silent(self):
        """Link's landing, air jump, steps and shield drop; the dizzy voices of Fox, Link
        and Mario; Link's voice at a heavy item, which only his attributes name. And the tenth,
        his fall on the ground, from a table of the original's C that the port has in numbers."""
        asked = set(data_sound_ids.original_sound_ids())
        self.assertLessEqual({76, 87, 109, 634, 371, 406, 414, 434, 411, 302}, asked)
        self.assertFalse(asked & set(data_sound_ids.NOT_PACKED))


FGM_ASM = """
    macro add_sound(name, sample_rate, fgm_type, reverb, fgm_length) {
    add_sound(Nana/sounds/HIT, SAMPLE_RATE_16000, FGM_TYPE_VOICE, 0, -1)
    add_sound_advanced(Nana Sleep, Nana/sounds/SLEEP, a, 1, b, 1, OS.TRUE, 0, 1, 2, OS.TRUE)
    // add_sound(Nana/sounds/OFF, SAMPLE_RATE_16000, FGM_TYPE_VOICE, 0, -1)
    add_fgm(NanaHigh, Nana/sounds/HIGH, 0x11, 0x1D0, -1, -1, -1) // note: based on HIT
    add_fgm(A TIPPER, Nana/sounds/TIP, 0x21, 0x8, -1, -1, -1)
    reserve_fgm()
    add_fgm(Charge, Nana/sounds/CHARGE, 0x1B, -1, Nana/sounds/CHARGE_SFX, 0xA8, 0x12B)
    add_sound(Nana/sounds/HIT, SAMPLE_RATE_32000, FGM_TYPE_CHANT, 5, 204)
    add_fgm(ChantLow, Nana/sounds/LOW, 0x11, 0x1D3, -1, -1, -1)
"""
BASS_IDS = {"Nana/sounds/HIT": [0x2B7, 0x2BD], "Nana/sounds/SLEEP": [0x2B8], "NanaHigh": [0x2B9],
            "A TIPPER": [0x2BA], "Charge": [0x2BC], "ChantLow": [0x2BE]}


class Image:
    """remix_rom.Rom, as far as the census reads it."""

    @staticmethod
    def read_ram(ram, size):
        return {0x80400100: struct.pack(">3H", 0x5F7, 0x5F8, 0x5F9),
                0x80400206: struct.pack(">H", 0x601)}[ram][:size]

    @staticmethod
    def file_bytes(file_id):
        return {0xD0: struct.pack(">4H", 0, 0x611, 0x612, 0)}[file_id]


class P4PackTests(unittest.TestCase):
    def test_a_sound_is_its_place_among_the_calls(self):
        table = p4_audio.sound_table(FGM_ASM, BASS_IDS)
        self.assertEqual({i: row["name"] for i, row in table.items()},
                         {i: name for name, ids in BASS_IDS.items() for i in ids})
        # An add_fgm that names an added articulation replays that sound's sample.
        self.assertEqual((table[0x2B9]["sample"], table[0x2B9]["ucd_file"], table[0x2B9]["type"]),
                         ("Nana/sounds/HIT", "Nana/sounds/HIGH", "FGM_TYPE_VOICE"))
        self.assertEqual((table[0x2BE]["sample"], table[0x2BE]["type"]), ("Nana/sounds/HIT", "FGM_TYPE_CHANT"))
        # One that names a vanilla articulation, or has its own, is a program.
        self.assertEqual((table[0x2BA]["type"], table[0x2BA]["articulation"]), (p4_audio.PROGRAM_TYPE, 8))
        self.assertEqual((table[0x2BC]["type"], table[0x2BC]["sound"]), (p4_audio.PROGRAM_TYPE, 0x12B))

    def test_a_sound_that_is_not_where_bass_put_it_is_an_error(self):
        with self.assertRaisesRegex(ValueError, "NanaHigh: FGM.asm's sound 0x2b9"):
            p4_audio.sound_table(FGM_ASM, dict(BASS_IDS, NanaHigh=[0x2BA]))

    def blocks(self, *commands):
        return [{"start": "ram:0x80400200", "commands": [
            dict({"at": "ram:0x80400200", "op": op, "words": [word]}, **more) for op, word, more in commands]}]

    def test_every_sound_command_of_an_added_script(self):
        found = p4_audio.script_sound_ids(self.blocks(
            ("PlayFGM", (14 << 26) | 0x44, {}), ("PlaySmashVoice", 20 << 26, {}), ("StopLoopSFX", (16 << 26) | 9, {}),
            ("RemixSetHitboxFGM", 0xD810835F, {}), ("RemixSetHitboxFGM", 0xD810FFFF, {}),
            ("RemixRandomSFX", 0xD6640103, {"data": "ram:0x80400100"}),
            ("RemixRandomSFX", 0xD6640102, {"data": "file:0xd0:0x2"}),
            ("RemixLVoiceSFX", 0xDC000600, {}), ("SetFlag0", 1, {})), Image)
        self.assertEqual([fgm_id for fgm_id, _where in found],
                         [0x44, 0x35F, 0x5F7, 0x5F8, 0x5F9, 0x611, 0x612, 0x600, 0x601])
        with self.assertRaisesRegex(ValueError, "RemixPlayChant"):
            p4_audio.script_sound_ids(self.blocks(("RemixPlayChant", 1, {})), Image)

    def test_kirbys_scripts_count_for_the_powers_that_are_in(self):
        resolved = {"statuses": [
            {"name": "FALCO_NSP_Ground", "remix_new": True}, {"name": "nFTKirbyStatusSpecialN"},
            {"name": "BANJO_NSP_FORWARD", "remix_new": True}, {"name": "ROY_NSPG_1", "remix_new": True}]}

        def powers(*contents):
            return [(s["name"], power) for s, power in p4_kirby.power_statuses(resolved, contents)]
        self.assertEqual(powers("falco"), [("FALCO_NSP_Ground", "falco")])
        # Ike holds Roy's power, and once for both; Palutena has one of her own.
        self.assertEqual(powers("ike", "roy", "palutena"), [("ROY_NSPG_1", "roy")])


if __name__ == "__main__":
    unittest.main()
