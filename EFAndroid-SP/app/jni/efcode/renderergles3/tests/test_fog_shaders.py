import ast
import importlib.util
from pathlib import Path
import re
import unittest


ROOT = Path(__file__).resolve().parents[1]


class EmbeddedShadersTest(unittest.TestCase):
    def test_fog_and_gamma_shaders_are_converted_and_embedded(self):
        spec = importlib.util.spec_from_file_location(
            "convert_glsl", ROOT / "shaders" / "convert_glsl.py"
        )
        converter = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(converter)
        header = (ROOT / "gl3_shaders.h").read_text()

        for name in ("fog.vert", "fog.frag", "gamma.vert", "gamma.frag"):
            with self.subTest(shader=name):
                symbol = "gl3_shader_" + name.replace(".", "_")
                source = (ROOT / "shaders" / name).read_text()
                original = (Path(converter.SRC) / name).read_text()
                self.assertEqual(source, converter.convert(name, original))
                match = re.search(
                    rf'^static const char {symbol}\[\] =\n(".*");$',
                    header,
                    re.MULTILINE,
                )
                self.assertIsNotNone(match)
                self.assertEqual(source, ast.literal_eval(match.group(1)))
                self.assertIn(f'{{ "{name}", {symbol} }}', header)


if __name__ == "__main__":
    unittest.main()
