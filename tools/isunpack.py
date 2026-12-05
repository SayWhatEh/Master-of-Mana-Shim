"""Static unpacker for InstallShield 'InstallShield\\0' self-extractor payloads (no code execution)."""
import os, struct, sys
SEED = bytes([0x13, 0x35, 0x86, 0x07])
def rol4(b): return ((b << 4) | (b >> 4)) & 0xff
def decode(buf, name, block_reset):
    key = bytes(c ^ SEED[i % 4] for i, c in enumerate(name))
    out = bytearray(len(buf))
    for i, b in enumerate(buf):
        j = (i % 1024) if block_reset else i
        out[i] = ((~rol4(b)) & 0xff) ^ key[j % len(key)]
    return bytes(out)
def main(src, dst):
    d = open(src, 'rb').read()
    assert d[:14] == b'InstallShield\0'
    n = struct.unpack_from('<H', d, 14)[0]
    off = 46
    os.makedirs(dst, exist_ok=True)
    for _ in range(n):
        name = d[off:off+260].split(b'\0')[0]
        flags, _x3, size = struct.unpack_from('<III', d, off+260)
        off += 312
        raw = d[off:off+size]; off += size
        data = decode(raw, name, bool(flags & 4)) if flags & 6 else raw
        safe = os.path.basename(name.decode('latin-1'))
        open(os.path.join(dst, safe), 'wb').write(data)
        print(f'{safe:40} {size:>10} flags={flags}')
if __name__ == '__main__': main(sys.argv[1], sys.argv[2])
