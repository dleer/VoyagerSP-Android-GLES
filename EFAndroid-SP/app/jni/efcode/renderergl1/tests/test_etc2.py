"""Run with the encoder shared library path and the texture2ddecoder package installed."""

import ctypes
import sys
import unittest

import texture2ddecoder


codec = ctypes.CDLL(sys.argv.pop(1))
codec.ETC2_EncodedSize.argtypes = [ctypes.c_int, ctypes.c_int, ctypes.c_int]
codec.ETC2_EncodedSize.restype = ctypes.c_size_t
codec.ETC2_Encode.argtypes = [
    ctypes.c_void_p, ctypes.c_int, ctypes.c_int, ctypes.c_int,
    ctypes.c_void_p, ctypes.c_size_t,
]
codec.ETC2_Encode.restype = ctypes.c_int


class ETC2Tests(unittest.TestCase):
    def encode(self, width, height, rgba, alpha):
        size = codec.ETC2_EncodedSize(width, height, alpha)
        source = ctypes.create_string_buffer(bytes(rgba))
        output = ctypes.create_string_buffer(size)
        self.assertEqual(codec.ETC2_Encode(source, width, height, alpha, output, size), 1)
        decoder = texture2ddecoder.decode_etc2a8 if alpha else texture2ddecoder.decode_etc2
        decoded = decoder(output.raw, width, height)
        return size, decoded

    def test_solid_colors_and_small_mips(self):
        for width, height in ((1, 1), (2, 3), (4, 4), (5, 7)):
            for rgba in ((240, 16, 24, 255), (12, 210, 55, 255), (10, 25, 235, 255)):
                for alpha in (0, 1):
                    size, pixels = self.encode(width, height, rgba * (width * height), alpha)
                    self.assertEqual(size, ((width + 3) // 4) * ((height + 3) // 4) * (16 if alpha else 8))
                    for i in range(width * height):
                        b, g, r, a = pixels[4 * i : 4 * i + 4]
                        for actual, expected in zip((r, g, b, a), rgba):
                            self.assertLessEqual(abs(actual - expected), 25)

    def test_alpha_gradient(self):
        rgba = [v for i in range(16) for v in (80, 120, 160, i * 17)]
        _, decoded = self.encode(4, 4, rgba, True)
        for i in range(16):
            self.assertLessEqual(abs(decoded[4 * i + 3] - i * 17), 25)

    def test_block_positions(self):
        colors = ((240, 16, 24, 255), (12, 210, 55, 255),
                  (10, 25, 235, 255), (180, 130, 50, 255))
        rgba = [channel for y in range(8) for x in range(8)
                for channel in colors[(y // 4) * 2 + x // 4]]
        for alpha in (0, 1):
            _, decoded = self.encode(8, 8, rgba, alpha)
            for y in range(8):
                for x in range(8):
                    b, g, r, a = decoded[(y * 8 + x) * 4 : (y * 8 + x + 1) * 4]
                    expected = colors[(y // 4) * 2 + x // 4]
                    for actual, want in zip((r, g, b, a), expected):
                        self.assertLessEqual(abs(actual - want), 25)

    def test_invalid_input_and_short_output(self):
        self.assertEqual(codec.ETC2_EncodedSize(0, 1, 0), 0)
        self.assertEqual(codec.ETC2_Encode(None, 1, 1, 0, None, 0), 0)
        source = ctypes.create_string_buffer(bytes([255, 0, 0, 255]))
        output = ctypes.create_string_buffer(7)
        self.assertEqual(codec.ETC2_Encode(source, 1, 1, 0, output, 7), 0)


if __name__ == "__main__":
    unittest.main()
