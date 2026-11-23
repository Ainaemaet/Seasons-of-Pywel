import unittest
from dataclasses import replace
from hashlib import sha256

from seasonal_wardrobe import Look, Wardrobe, read_learning, retained_assignments
from wardrobe_reads import CompletedRead, coat_mesh_paths, matched_winter_source


BOY = "character/appearance/3_npc/cd_npc_south/cd_nhm_south/cd_nhm_south_00001.app_xml"
DONOR = "character/appearance/3_npc/cd_npc_north/cd_nhm_north/cd_nhm_north_00001.app_xml"
CLOAK = "cd_phm_00_cloak_test"
PREFAB = "character/bin__/prefab/1_pc/01_phm/cloaks/" + CLOAK + ".prefab"


def outfit(body, parts, voice="original"):
    armor = "".join(f'\r\n    <Prefab Name="{part}"/>' for part in parts)
    return (f'<Appearance><AudioInfo voice="{voice}"/><Nude><Prefab Name="{body}"/></Nude>'
            f'<Armor>{armor}\r\n</Armor></Appearance>').encode("ascii")


class WardrobeTests(unittest.TestCase):
    def test_completion_keeps_packed_and_decoded_coat_identities_separate(self):
        packed, decoded, xml = b"wire", b"mesh", b"<Appearance/>"
        def digest(data):
            return sha256(data).hexdigest()

        index = {
            "outfits": {"cache/name.bin": {"source": DONOR, "coat": PREFAB, "size": len(xml), "sha256": digest(xml)}},
            "coats": {PREFAB: {"archive": "0009/0.paz", "offset": 20, "size": len(packed),
                               "packed_sha256": digest(packed), "prefab_size": len(decoded), "prefab_sha256": digest(decoded)}},
        }
        outer = CompletedRead(("session", 7), "cache/name.bin", 0, xml, True)
        archive_read = CompletedRead(outer.load, "0009/0.paz", 20, packed, True)
        prefab_read = CompletedRead(outer.load, PREFAB, 0, decoded, True)
        for read, swapped_data in ((archive_read, decoded), (prefab_read, packed)):
            self.assertEqual(matched_winter_source(index, outer, read), DONOR)
            self.assertIsNone(matched_winter_source(index, outer, replace(read, data=swapped_data)))
            self.assertIsNone(matched_winter_source(index, outer, replace(read, load=("session", 8))))
        self.assertIsNone(matched_winter_source(index, replace(outer, load=None), replace(prefab_read, load=None)))

    def test_coat_mesh_path_requires_exact_encoded_length(self):
        path = b"character/model/fitted_coat.pac"
        field = len(path).to_bytes(4, "little") + path
        self.assertEqual(coat_mesh_paths(field + field), [path.decode()])
        self.assertEqual(coat_mesh_paths(path + b"\x00\x00\x00\x00" + path), [])

    def test_renamed_child_rig_preserves_current_bytes_even_with_mixed_cache(self):
        base = outfit("phm_00_nude_40_6001", ("stock_ub_coat", "stock_foot"), "updated")
        known = outfit("cd_phm_00_nude_40_6001", ("stock_ub_coat", "stock_foot", CLOAK))
        unsafe = outfit("phm_00_nude_40_6001", ("different_ub_coat",), "updated")
        wardrobe = Wardrobe({BOY: base}, [PREFAB])
        self.assertNotEqual(wardrobe.qualify("winter", BOY, "layered", unsafe), "qualified")
        self.assertEqual(wardrobe.qualify("winter", BOY, "layered", unsafe, accepted_child=known), "qualified")
        result = wardrobe.appearance(BOY, "winter")
        self.assertEqual(result.replace(f'\r\n\t\t<Prefab Name="{CLOAK}"/>'.encode(), b""), base)
        for season in ("summer", None, "unknown"):
            self.assertEqual(wardrobe.appearance(BOY, season), base)

    def test_missing_prefab_or_changed_original_garment_keeps_child_in_stock_clothes(self):
        base = outfit("phm_00_nude_40_6001", ("new_ub",))
        candidate = outfit("phm_00_nude_40_6001", ("unsafe_ub",))
        known = outfit("cd_phm_00_nude_40_6001", ("old_ub", CLOAK))
        for paths, old in (([PREFAB], known), ([], known.replace(b"old_ub", b"new_ub")),
                           ([PREFAB, PREFAB.replace("01_phm", "02_phw")], known.replace(b"old_ub", b"new_ub"))):
            wardrobe = Wardrobe({BOY: base}, paths)
            self.assertNotEqual(wardrobe.qualify("winter", BOY, "layered", candidate, accepted_child=old), "qualified")
            self.assertEqual(wardrobe.appearance(BOY, "winter"), base)

    def test_exclusions_are_versioned_and_whole_outfit_requires_current_donor(self):
        name = DONOR.rsplit("/", 1)[1]
        learned = (name + "\r\n").encode()
        self.assertEqual(read_learning(learned, learned), ({name}, set()))
        base = outfit("rig_nude_20_01", ("own_ub",))
        donor = outfit("rig_nude_20_01", ("northern_ub",))
        coat = "character/bin__/prefab/3_npc/01_nhm/north_armor/northern_ub.prefab"
        for prior, expected in ((b"", "qualified"), (b"# v2\n" + learned, "excluded donor")):
            wardrobe = Wardrobe({BOY:base, DONOR:donor}, [coat], learned, prior)
            self.assertEqual(wardrobe.qualify("winter", BOY, name, donor), expected)
        wardrobe = Wardrobe({BOY:base, DONOR:donor.replace(b"_20_", b"_40_")}, [coat])
        self.assertEqual(wardrobe.qualify("winter", BOY, name, donor), "donor body changed")

    def test_index_extent_and_complex_armor(self):
        with self.assertRaises(ValueError):
            list(retained_assignments(b"npcgarb 7|fixture\nwinter|location|16|10|layered", b"garment"))
        xml = outfit("standard", ("stock",))
        self.assertIsNone(Look.read(xml.replace(b'Name="stock"', b'Name="stock" Condition="event"')))

    def test_cloak_preserves_native_garment_preview_attributes(self):
        rig = "rig_nude_20_01"
        parts = ("own_ub", "own_foot")
        stock = outfit(rig, parts).replace(b'Name="own_ub"', b'Name="own_ub" Preview="true"')
        retained = outfit(rig, parts + (CLOAK,))
        donor = outfit(rig, ("coat", CLOAK))
        for current, selected in (
                (stock.replace(b'Preview="true"', b'Condition="weather"'), retained),
                (stock.replace(b'voice="original"', b'voice="new"'), retained),
                (stock, outfit(rig, parts[::-1] + (CLOAK,))),
                (stock, outfit(rig, parts + ("untested_cloak",))),
                (stock.replace(b"own_foot", b"own_cloak"), retained.replace(b"own_foot", b"own_cloak"))):
            wardrobe = Wardrobe({BOY: current, DONOR: donor}, [PREFAB])
            self.assertNotEqual(wardrobe.qualify("spring", BOY, "cloak", selected), "qualified")
            self.assertEqual(wardrobe.appearance(BOY, "spring"), current)
        wardrobe = Wardrobe({BOY: stock, DONOR: donor}, [PREFAB])
        for season in ("spring", "autumn"):
            self.assertEqual(wardrobe.qualify(season, BOY, "cloak", retained), "qualified")
            dressed = wardrobe.appearance(BOY, season)
            self.assertEqual(dressed.replace(f'\r\n\t\t<Prefab Name="{CLOAK}"/>'.encode(), b""), stock)
        self.assertNotEqual(wardrobe.qualify("winter", BOY, "layered", retained), "qualified")
        self.assertEqual(wardrobe.appearance(BOY, "summer"), stock)

    def test_winter_donor_survives_an_unqualified_optional_cloak(self):
        name = DONOR.rsplit("/", 1)[1]
        good = name.encode()
        rig = "rig_nude_20_01"
        own = outfit(rig, ("own_ub",), "own")
        donor = outfit(rig, ("northern_ub_coat", "boots"), "donor")
        retained = outfit(rig, ("northern_ub_coat", "boots", CLOAK), "own")
        paths = [PREFAB, "character/bin__/prefab/3_npc/01_nhm/armor/northern_ub_coat.prefab",
                 "character/bin__/prefab/3_npc/01_nhm/boots/boots.prefab"]
        for shown, exclude, expected in ((good, b"", True), (b"", b"", True), (good, b"# v2\n" + good, False)):
            wardrobe = Wardrobe({BOY: own, DONOR: donor}, paths, shown, exclude)
            self.assertEqual(wardrobe.qualify("winter", BOY, name, retained) == "qualified", expected)
            self.assertEqual(wardrobe.appearance(BOY, "winter"),
                             outfit(rig, ("northern_ub_coat", "boots"), "own") if expected else own)
            self.assertEqual(wardrobe.appearance(BOY, "summer"), own)
            self.assertEqual(name in wardrobe.shown, bool(shown))
        wardrobe = Wardrobe({BOY: own, DONOR: donor}, paths, good)
        changed = retained.replace(b'<Prefab Name="boots"/>', b'')
        self.assertNotEqual(wardrobe.qualify("winter", BOY, name, changed), "qualified")
        self.assertEqual(wardrobe.appearance(BOY, "winter"), own)

    def test_layered_winter_keeps_a_fitting_hat_when_only_the_cloak_fails(self):
        rig = "rig_nude_20_01"
        hat = "cd_phm_00_hel_good"
        own = outfit(rig, ("own_ub", "own_hand"))
        hat_path = "character/bin__/prefab/1_pc/01_phm/hats/" + hat + ".prefab"
        wardrobe = Wardrobe({BOY: own}, [hat_path, PREFAB])
        self.assertNotEqual(wardrobe.qualify("winter", BOY, "layered",
                                            outfit(rig, ("own_hand", hat, CLOAK))), "qualified")
        retained = outfit(rig, ("own_ub", "own_hand", hat, CLOAK))
        self.assertEqual(wardrobe.qualify("winter", BOY, "layered", retained), "qualified")
        self.assertEqual(wardrobe.appearance(BOY, "winter"), outfit(rig, ("own_ub", "own_hand", hat)))
        self.assertNotEqual(wardrobe.qualify("spring", BOY, "cloak",
                                            outfit(rig, ("own_ub", "own_hand", CLOAK))), "qualified")

    def test_retained_winter_layer_repeats_the_entire_stock_outfit(self):
        rig = "rig_nude_20_01"
        parts = ("own_ub", "own_boot")
        stock = outfit(rig, parts)
        wearing = outfit(rig, ("north_coat", CLOAK))
        retained = outfit(rig, parts + parts + (CLOAK,))
        wardrobe = Wardrobe({BOY: stock, DONOR: wearing}, [PREFAB])
        for bad in (outfit(rig, parts + parts[::-1] + (CLOAK,)),
                    outfit(rig, parts + parts + ("unfitted_cloak",)),
                    retained.replace(b'voice="original"', b'voice="changed"')):
            self.assertNotEqual(wardrobe.qualify("winter", BOY, "layered", bad), "qualified")
        self.assertEqual(wardrobe.qualify("winter", BOY, "layered", retained), "qualified")
        actual = wardrobe.appearance(BOY, "winter")
        self.assertEqual(Look.read(actual).armor, parts + (CLOAK,))
        self.assertEqual(actual.replace(f'\r\n\t\t<Prefab Name="{CLOAK}"/>'.encode(), b""), stock)
        self.assertEqual(wardrobe.appearance(BOY, "summer"), stock)


if __name__ == "__main__":
    unittest.main()
