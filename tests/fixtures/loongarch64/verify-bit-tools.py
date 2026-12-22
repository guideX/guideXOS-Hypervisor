"""Verify the LOONGARCH-6 reference tool identities before qualification."""
import hashlib
import pathlib
import sys

root = pathlib.Path(sys.argv[1]) / "usr/bin"
expected = {
    "loongarch64-linux-gnu-as": "e63587cf7170d78c2f86fac42863040bd3186c79cd7245ce9077347f660d1b9d",
    "loongarch64-linux-gnu-objdump": "ea4f19e7cfc36e852ac37381bc613862fe031184ecc44c17d4cd63bc3d8df5a5",
    "qemu-loongarch64-static": "4d9991b26e8639483a722168aae687c5743cea7b54373f5b627d80946c0ae596",
    "gdb-multiarch": "0baeb299d3aa39f40ca72c3cb8ae5b15a5bd01f1995583a52cfdd7527bfffe07",
}
for name, digest in expected.items():
    actual = hashlib.sha256((root / name).read_bytes()).hexdigest()
    if actual != digest:
        raise SystemExit(f"{name}: unexpected SHA-256 {actual}")
    print(f"{name} {actual}")
