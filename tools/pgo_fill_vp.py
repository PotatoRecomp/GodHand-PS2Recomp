"""Appends an empty value-profile record for every function that has value sites to a raw profile that
ends right after its names (llvm-profdata: "truncated profile data"). Block counts are kept as they are;
indirect-call target data is lost (there was none in the file).
    python -I tools/pgo_fill_vp.py in.profraw out.profraw"""
import struct, sys

HDR = "Magic Version BinaryIdsSize NumData PadBeforeCnt NumCounters PadAfterCnt NumBitmapBytes PadAfterBitmap NamesSize CountersDelta BitmapDelta NamesDelta NumVTables VNamesSize ValueKindLast".split()
align8 = lambda n: (n + 7) & ~7

def fill(d):
    h = dict(zip(HDR, struct.unpack_from("<16Q", d, 0)))
    assert h["Magic"] == 0xff6c70726f667281 and h["Version"] & 0xff == 10, "only raw profile v10"
    base = 128 + h["BinaryIdsSize"]
    end = (base + h["NumData"] * 64 + h["PadBeforeCnt"] + h["NumCounters"] * 8 + h["PadAfterCnt"]
           + h["NumBitmapBytes"] + h["PadAfterBitmap"] + align8(h["NamesSize"])
           + h["NumVTables"] * 24 + align8(h["VNamesSize"]))
    assert len(d) == end, f"value data already present ({len(d) - end} bytes): nothing to fill"
    out = bytearray(d)
    kinds = h["ValueKindLast"] + 1
    for i in range(h["NumData"]):
        sites = struct.unpack_from(f"<{kinds}H", d, base + i * 64 + 52)
        recs = b"".join(struct.pack("<II", k, n) + bytes(align8(8 + n) - 8) for k, n in enumerate(sites) if n)
        if recs:
            out += struct.pack("<II", 8 + len(recs), sum(1 for n in sites if n)) + recs
    return bytes(out)

if __name__ == "__main__":
    src = open(sys.argv[1], "rb").read()
    fixed = fill(src)
    open(sys.argv[2], "wb").write(fixed)
    print(f"{len(src)} -> {len(fixed)} bytes")
