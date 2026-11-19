import os
import sys
import unittest

sys.path.insert(0, os.path.dirname(__file__))
import map_report  # noqa: E402

FIXTURE = os.path.join(os.path.dirname(__file__), "fixtures", "sample.map")


class MapReportTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        with open(FIXTURE, encoding="utf-8") as f:
            cls.rep = map_report.parse(f.read())

    def test_regions_from_memory_configuration(self):
        self.assertEqual(self.rep.regions["RAM3"], (0x20040000, 0x60000))
        self.assertEqual(self.rep.regions["FLASH"], (0x08000000, 0x200000))

    def test_doa_bss_sum(self):
        self.assertEqual(self.rep.by_group[("App/doa", "RAM", "bss")], 0x4 + 0x1000 + 0x1000)

    def test_doa_text_with_wrapped_names(self):
        self.assertEqual(self.rep.by_group[("App/doa", "FLASH", "text")], 0x9c + 0x428)

    def test_kwd_arena_in_ram3(self):
        self.assertEqual(self.rep.by_group[("KWD arena", "RAM3", "arena")], 0x60000)
        self.assertEqual(self.rep.region_used["RAM3"], 0x60000)

    def test_unknown_object_is_other(self):
        self.assertEqual(self.rep.by_group[("other", "FLASH", "text")], 0x74)

    def test_groups(self):
        g = self.rep.by_group
        self.assertEqual(g[("CMSIS-DSP", "FLASH", "rodata")], 0x2000)
        self.assertEqual(g[("FreeRTOS", "FLASH", "text")], 0x40)
        self.assertEqual(g[("HAL", "RAM", "bss")], 0x4)
        self.assertEqual(g[("BLE stack", "RAM", "bss")], 0x10)
        self.assertEqual(g[("libc/libm/libgcc", "FLASH", "text")], 0x88)
        self.assertEqual(g[("startup", "FLASH", "text")], 0x1bc)

    def test_cmsis_nn_group(self):
        self.assertEqual(map_report.group_of(
            "CMakeFiles/firmware.dir/Drivers/CMSIS/NN/Source/ConvolutionFunctions/arm_relu_q7.c.obj"), "CMSIS-NN")
        self.assertEqual(map_report.group_of(
            "CMakeFiles/firmware.dir/App/Model/ds_cnn/arm_avepool_q7_HWC_nonsquare.c.obj"), "CMSIS-NN")

    def test_notable_items(self):
        self.assertEqual(self.rep.notable["kwd_fake_weights"], 0x10000)
        self.assertEqual(self.rep.notable["CMSIS FFT tables"], 0x2000)

    def test_region_used_counts_data_load_image_in_flash(self):
        # .isr_vector + .text + .rodata + .data load image
        self.assertEqual(self.rep.region_used["FLASH"], 0x1c0 + 0x600 + 0x12000 + 0x10)
        # .data + .bss + heap/stack reserve; .bss has no flash image (NOLOAD-like)
        self.assertEqual(self.rep.region_used["RAM"], 0x10 + 0x2018 + 0x600)

    def test_ignores_non_alloc_sections(self):
        for (group, region, kind) in self.rep.by_group:
            self.assertIn(region, self.rep.regions)


if __name__ == "__main__":
    unittest.main()
