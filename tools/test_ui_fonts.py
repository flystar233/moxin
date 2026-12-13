"""Host tests for the two embedded UI subsets."""
from pathlib import Path
import tempfile
import unittest

import ui_fonts as ui

ROOT = Path(__file__).resolve().parents[1]


class Subsets(unittest.TestCase):
    def test_cpp(self):
        text = r'''// "魔"
        /* "狼" */ auto a = u8"时钟\"温度\xC2\xB0" "C";
        auto b = R"web(热点"网址)web";
        auto c = "\u66c9";
        '''
        chars = ui.characters(text)
        self.assertTrue(set("时钟温度°C热点网址曉") <= chars)
        self.assertFalse(set("魔狼") & chars)

    def test_fonts(self):
        chars = ui.required(ROOT / "src")
        self.assertTrue(set("°还没对时曉→①②…月闰") <= chars)
        for size in [20, 26]:
            blob = ui.subset(ROOT / "data", size, chars)
            self.assertEqual(blob[5], size)
            self.assertLess(len(blob), 110000)
            actual = ui.glyphs(blob)
            self.assertEqual(set(actual), chars)
            full, extra = ui.sources(ROOT / "data", size)
            self.assertEqual(actual["中"], ui.glyphs(full)["中"])
            self.assertEqual(actual["曉"], ui.glyphs(extra)["曉"])
            with self.assertRaises(ValueError):
                ui.subset(ROOT / "data", size, {"😀"})

    def test_build(self):
        with tempfile.TemporaryDirectory() as folder:
            out = Path(folder) / "ui_fonts_generated.h"
            ui.generate(ROOT, out)
            before = out.stat().st_mtime_ns
            ui.generate(ROOT, out)
            self.assertEqual(out.stat().st_mtime_ns, before)


if __name__ == "__main__":
    unittest.main()
