import unittest

from seasonal_wardrobe import Look, Wardrobe, read_learning, retained_assignments


BOY = "character/appearance/3_npc/cd_npc_south/cd_nhm_south/cd_nhm_south_00001.app_xml"
DONOR = "character/appearance/3_npc/cd_npc_north/cd_nhm_north/cd_nhm_north_00001.app_xml"
CLOAK = "cd_phm_00_cloak_test"
PREFAB = "character/bin__/prefab/1_pc/01_phm/cloaks/" + CLOAK + ".prefab"


def outfit(body, parts, voice="original"):
    armor = "".join(f'\r\n    <Prefab Name="{part}"/>' for part in parts)
    return (f'<Appearance><AudioInfo voice="{voice}"/><Nude><Prefab Name="{body}"/></Nude>'
            f'<Armor>{armor}\r\n</Armor></Appearance>').encode("ascii")


class WardrobeTests(unittest.TestCase):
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


if __name__ == "__main__":
    unittest.main()
