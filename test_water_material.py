from unittest import TestCase

from water_material import FLUID_TRIGGER, WaterMaterial, classify_surface


def instance(*names):
    materials = ''.join(f'<Material><Common MaterialName="{name}" TileType="Water"/></Material>'
                        for name in names)
    return f'<StaticMeshInstance><MaterialData>{materials}</MaterialData></StaticMeshInstance>'.encode()


class WaterMaterialTests(TestCase):
    def test_admits_four_exact_native_labels(self):
        for material in WaterMaterial:
            with self.subTest(material=material):
                self.assertEqual(classify_surface(instance(material.value, 'WaterVolume'), FLUID_TRIGGER), material)

    def test_ignores_auxiliary_and_duplicate_materials(self):
        self.assertEqual(classify_surface(instance('Sea', 'WaterVolume', 'Sea'), FLUID_TRIGGER), WaterMaterial.SEA)

    def test_refuses_conflicting_missing_and_unrecognized_material(self):
        for names in (('Sea', 'Water'), ('WaterVolume',), ('WaterNear',), ('water',),
                      ('EmissiveLavaTessellate_Ver2', 'Standard')):
            with self.subTest(names=names):
                self.assertIsNone(classify_surface(instance(*names), FLUID_TRIGGER))

    def test_requires_a_length_prefixed_trigger_and_the_expected_xml_location(self):
        self.assertIsNone(classify_surface(instance('Water'), b'FluidPhysicsTrigger'))
        self.assertIsNone(classify_surface(b'<StaticMeshInstance><Common MaterialName="Sea"/></StaticMeshInstance>',
                                           FLUID_TRIGGER))
        self.assertIsNone(classify_surface(b'<StaticMeshInstance/>\x00', FLUID_TRIGGER))
