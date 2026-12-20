"""Run with the ESP-IDF Python interpreter. No board or personal signing key required."""
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

from cryptography.exceptions import InvalidSignature
from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import ec

import build_app as sdk


class SDKTest(unittest.TestCase):
    def test_build_and_sign(self):
        app = sdk.SDK.parent / "apps/calculator/calculator.c"
        raw = sdk.build([app], sdk.compiler())
        self.assertTrue(0 < sdk.check_elf(raw) <= 256 * 1024)
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            key = ec.generate_private_key(ec.SECP256R1())
            pem = root / "private.pem"
            pem.touch(mode=0o600)
            pem.write_bytes(key.private_bytes(serialization.Encoding.PEM,
                            serialization.PrivateFormat.PKCS8, serialization.NoEncryption()))
            pub = key.public_key()
            (root / "qg_dev_pub.der").write_bytes(pub.public_bytes(
                serialization.Encoding.DER, serialization.PublicFormat.SubjectPublicKeyInfo))
            with patch.object(sdk, "SDK", root):
                data = sdk.package(raw, 11, 1, "计算器", "四则运算与百分比", pem)
                self.assertEqual(data, sdk.package(raw, 11, 1, "计算器", "四则运算与百分比", pem))
                flagged = sdk.package(raw, 11, 1, "计算器", "四则运算与百分比", pem, services=True)
                self.assertEqual(sdk.HEADER.unpack_from(flagged)[4], 1)
                self.assertEqual(flagged[8:96+len(raw)], data[8:96+len(raw)])
                pub.verify(flagged[96+len(raw):], flagged[:96+len(raw)], ec.ECDSA(hashes.SHA256()))
        self.assertEqual(sdk.HEADER.size, 96)
        header = sdk.HEADER.unpack_from(data)
        self.assertEqual(header[:7], (b"QAP1", 1, 11, 5, 0, 1, len(raw)))
        self.assertEqual(header[7].rstrip(b"\0").decode(), "计算器")
        self.assertEqual(data[88:96], bytes(8))
        payload, signature = data[:96+len(raw)], data[96+len(raw):]
        self.assertEqual(payload[96:], raw)
        alg = ec.ECDSA(hashes.SHA256())
        pub.verify(signature, payload, alg)
        for index in (5, 7, 16, 96, len(payload)-1):
            changed = bytearray(payload)
            changed[index] ^= 1
            with self.assertRaises(InvalidSignature):
                pub.verify(signature, bytes(changed), alg)

    def test_service_app(self):
        app = sdk.SDK.parent / "apps/service_demo/service_demo.c"
        raw = sdk.build([app], sdk.compiler(), services=True)
        self.assertTrue(0 < sdk.check_elf(raw) <= 256 * 1024)

    def test_control_app(self):
        root = sdk.SDK.parent / "apps/mac_control"
        src = [root / "control.c"]
        raw = sdk.build(src, sdk.compiler(), control=True)
        self.assertTrue(0 < sdk.check_elf(raw) <= 256 * 1024)
        data = (root / "15.qapp").read_bytes()
        header = sdk.HEADER.unpack_from(data)
        self.assertEqual(header[:6], (b"QAP1", 1, 15, 5, 5, 1))
        self.assertEqual(header[7].rstrip(b"\0").decode(), "Mac 控制")
        end = sdk.HEADER.size + header[6]
        pub = serialization.load_der_public_key((sdk.SDK / "qg_dev_pub.der").read_bytes())
        pub.verify(data[end:], data[:end], ec.ECDSA(hashes.SHA256()))
        with self.assertRaises(ValueError):
            sdk.package(raw, 11, 1, "测试", "错误编号", None, control=True)
        with self.assertRaises(ValueError):
            sdk.build(src, sdk.compiler(), control=True, pulse=True)

    def test_limits(self):
        for name in ("", "   ", "a|b", "换\n行", "限" * 7):
            with self.assertRaises(ValueError):
                sdk.field(name, 18)
        for i, version in ((9, 1), (32, 1), (10, 0), (10, 2**32)):
            with self.assertRaises(ValueError):
                sdk.package(b"", i, version, "应用", "简介", None)
        with self.assertRaises(ValueError):
            sdk.check_elf(bytes(131073))


if __name__ == "__main__":
    unittest.main()
