"""Package a compiled ESP8285 image. The signing key stays outside the repository."""
import argparse
import gzip
import hashlib
from pathlib import Path
import re
import struct
from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import padding

root = Path(__file__).parent
manifest = struct.Struct("<4sII20s32s")
public = serialization.load_pem_public_key((root / "release-public.pem").read_bytes())


def verify(index, payload):
    if len(index) != 320:
        raise ValueError("Invalid index length")
    public.verify(index[64:], index[:64], padding.PKCS1v15(), hashes.SHA256())
    magic, seq, size, version, digest = manifest.unpack(index[:64])
    if magic != b"PCP1" or not seq or size != len(payload) or size > 440320:
        raise ValueError("Incompatible manifest")
    if hashlib.sha256(payload).digest() != digest:
        raise ValueError("Wrong firmware digest")
    return seq, version.rstrip(b"\x00").decode()


if __name__ == "__main__":
    cli = argparse.ArgumentParser()
    cli.add_argument("binary", type=Path)
    cli.add_argument("output", type=Path)
    cli.add_argument("--key", type=Path)
    args = cli.parse_args()
    version = re.search(r'version: "([0-9.]+)"', (root / "pc-power.yaml").read_text(encoding="utf-8"))[1]
    seq = int(re.search(r"sequence: (\d+)", (root / "universal.yaml").read_text(encoding="utf-8-sig"))[1])
    raw = args.binary.read_bytes()
    if raw[0] != 0xE9 or version.encode() + b"\x00" not in raw or len(version) > 19:
        raise ValueError("Wrong firmware version or format")
    data = gzip.compress(raw, compresslevel=9, mtime=0)
    if len(data) > 440320 or len(raw) > 560 * 1024:
        raise ValueError("ESP8285 OTA space budget exceeded")
    print(f"{version} #{seq}: {len(raw)} bytes, {len(data)} compressed")
    if args.key:
        key = serialization.load_pem_private_key(args.key.read_bytes(), password=None)
        header = manifest.pack(b"PCP1", seq, len(data), version.encode(), hashlib.sha256(data).digest())
        index = header + key.sign(header, padding.PKCS1v15(), hashes.SHA256())
        if verify(index, data) != (seq, version):
            raise ValueError("Version mismatch")
        args.output.mkdir(exist_ok=True, parents=True)
        target = args.output / f"pcp1-{seq}.bin.gz"
        if target.exists() and target.read_bytes() != data:
            raise ValueError("Already published sequence, increment it first")
        target.write_bytes(data)
        (args.output / "pcp1.idx").write_bytes(index)
        print(hashlib.sha256(data).hexdigest())
