"""Cross-check aligned/unaligned blocks, padding boundaries, and split updates."""
import hashlib
import subprocess
import sys

data = bytes((i * 37 + 11) & 255 for i in range(2052))
lines = subprocess.check_output([sys.argv[1]], text=True).splitlines()
assert len(lines) == 4 * 19 * 7
for line in lines:
    offset, length, step, actual = line.split()
    offset, length = int(offset), int(length)
    expected = hashlib.sha256(data[offset:offset + length]).hexdigest()
    assert actual == expected, (offset, length, step, actual, expected)
print(f"Verified {len(lines)} SHA-256 cases against hashlib")
