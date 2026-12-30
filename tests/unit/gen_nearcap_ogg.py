#!/usr/bin/env python3
"""Generate tests/fuzz/corpus/ogg/regression_nearcap_setup.ogg — the
near-cap hostile Vorbis header regression fixture (ROADMAP
FOLLOWUP-OGG-NEARCAP, SPRINT-011 review Low-2).

The defect class: stb_vorbis's decode-time residue temp goes through
temp_block_array -> make_block_array (stb_vorbis.c:2145) with NO NULL
check. A stream whose setup consumption lands close enough to the 64 MiB
cap that the decode temp collides with the setup region crashes instead
of rejecting cleanly. The oa-layer guard probes the header with a reduced
budget (cap - 8 MiB structural temp bound - 1 MiB margin) before the real
open; this fixture lands the setup consumption inside the old crash
window (> 55 MiB probe budget) so the guard's rejection is a pinned
regression.

Construction (no encoder involved — pure bit surgery on the pinned
fixture, mirroring stb_vorbis's own header parse, which was verified
against an instrumented stb_vorbis build):

  1. Parse tone_440_44100_mono.ogg's Ogg pages; split into packets
     (Vorbis-over-Ogg has NO page-level header pattern — the 0x01/0x03/0x05
     marker bytes are payload bytes; packets end at a lacing segment <255).
  2. Keep the identification + comment packets untouched; keep ALL audio
     packets untouched (so the stream stays fully decodable pre-guard).
  3. In the setup packet: walk the original k codebooks with a bit reader
     that mirrors stb_vorbis exactly (LSB-first get_bits; header = magic +
     dims LE16 + entries LE24 + ordered/sparse + lengths + lookup_type and
     its conditional block). The codebook section ends at bit 26284 of the
     packet (instrumented-stb measurement; the fixture is byte-pinned, and
     the walk is re-verified below before splicing). Insert N dummy
     codebooks there and bump the count byte. Each dummy is an ordered
     codebook, dimensions=1, entries=262144 (the CODEBOOK_LIMIT product
     bound), all codeword lengths 18 — a complete prefix tree, so
     compute_codewords accepts it — costing ~3.3 MB of setup for ~12 file
     bytes. N is tuned so total setup lands past the 55 MiB probe budget
     but under the 64 MiB cap.
  4. Re-frame into pages (standard lacing, sequential page numbers, fresh
     Ogg CRC32), granulepos/serial of the audio pages preserved.

Usage (from the repo root):

    python3 tests/unit/gen_nearcap_ogg.py [dummy_count]

Then refresh tests/fuzz/corpus/SHA256SUMS and run oa_test_oom_repro /
oa_test_fuzz_replay / oa_test_audiocodecs.
"""

import struct
import sys

FIXTURE = "samples/testdata/formats/tone_440_44100_mono.ogg"
OUT = "tests/fuzz/corpus/ogg/regression_nearcap_setup.ogg"

# Bit position (within the setup packet, LSB-first per byte) where the
# codebook section ends and the floor/residue/map tail begins — measured
# with an instrumented stb_vorbis build against the pinned fixture:
# byte-aligned at 3286 (stb's packet_bytes after the last codebook's
# lookup_type read, valid_bits back to 0). The walk below re-verifies it.
CODEBOOK_SECTION_END_BIT = 26288

OGG_CRC_TABLE = []
for _i in range(256):
    _r = _i << 24
    for _ in range(8):
        _r = ((_r << 1) ^ 0x04c11db7) & 0xFFFFFFFF if _r & 0x80000000 else (_r << 1) & 0xFFFFFFFF
    OGG_CRC_TABLE.append(_r)


def ogg_crc(data: bytes, crc: int = 0) -> int:
    for b in data:
        crc = ((crc << 8) & 0xFFFFFFFF) ^ OGG_CRC_TABLE[((crc >> 24) & 0xFF) ^ b]
    return crc


class BitReader:
    """stb_vorbis get_bits semantics: LSB-first. stb accumulates bytes with
    acc += p << valid_bits and takes z = acc & mask; acc >>= n — so the
    first bit consumed from a byte is its bit 0, and an n-bit field's value
    has its first-consumed bit as the LSB."""

    def __init__(self, b: bytes):
        self.b = b
        self.pos = 0
        self.acc = 0
        self.n = 0

    def bits(self, k: int) -> int:
        v = 0
        for i in range(k):
            if self.n == 0:
                self.acc = self.b[self.pos]
                self.pos += 1
                self.n = 8
            self.n -= 1
            v |= (self.acc & 1) << i
            self.acc >>= 1
        return v


class BitWriter:
    """Inverse of BitReader: place each field's LSB at the next consumed
    bit position (byte bit 0 first). Fields may span bytes; no alignment
    is imposed between fields."""

    def __init__(self):
        self.out = bytearray()
        self.byte = 0
        self.n = 0  # bits used in self.byte

    def bits(self, value: int, k: int):
        for i in range(k):
            self.byte |= ((value >> i) & 1) << self.n
            self.n += 1
            if self.n == 8:
                self.out.append(self.byte)
                self.byte = 0
                self.n = 0

    def finish(self) -> bytes:
        if self.n != 0:
            self.out.append(self.byte)  # zero-pad the final partial byte
        return bytes(self.out)


def ilog(n: int) -> int:
    """stb_vorbis ilog: position of the highest set bit + 1 (ilog(0)=0)."""
    l = 0
    while n:
        n >>= 1
        l += 1
    return l


def parse_pages(data: bytes):
    pages = []
    off = 0
    while off + 27 <= len(data):
        assert data[off:off + 4] == b"OggS", f"bad magic at {off}"
        version, htype, granule, serial, seq, crc = struct.unpack_from("<BBqIII", data, off + 4)
        nseg = data[off + 26]
        segs = list(data[off + 27:off + 27 + nseg])
        body = data[off + 27 + nseg: off + 27 + nseg + sum(segs)]
        assert len(body) == sum(segs)
        pages.append({"htype": htype, "granule": granule, "serial": serial,
                      "seq": seq, "segs": segs, "body": body})
        off += 27 + nseg + sum(segs)
    assert off == len(data), f"trailing bytes at {off}"
    return pages


def split_packets(pages):
    """Packets = maximal segment runs; a packet ends at a lacing segment
    <255 (a page of all-255 segments continues into the next page)."""
    packets = []
    cur = bytearray()
    for p in pages:
        pos = 0
        for slen in p["segs"]:
            cur += p["body"][pos:pos + slen]
            pos += slen
            if slen < 255:
                packets.append(bytes(cur))
                cur = bytearray()
    if cur:
        packets.append(bytes(cur))
    return packets


def bytes_to_bits(b: bytes):
    """LSB-first bit list, matching BitReader consumption order."""
    out = []
    for byte in b:
        for i in range(8):
            out.append((byte >> i) & 1)
    return out


def bits_to_bytes(bits):
    out = bytearray()
    for i in range(0, len(bits), 8):
        v = 0
        for j in range(8):
            if i + j < len(bits):
                v |= bits[i + j] << j
        out.append(v)
    return bytes(out)


def walk_codebooks(br: BitReader, count: int) -> int:
    """Walk `count` codebooks mirroring stb_vorbis's exact bit consumption
    (header + lengths + lookup_type block). Returns the bit position after
    the last codebook — the tail boundary. Used to verify the measured
    CODEBOOK_SECTION_END_BIT against the pinned fixture."""
    total_bits = 0

    def rd(k):
        nonlocal total_bits
        v = br.bits(k)
        total_bits += k
        return v

    for _ in range(count):
        assert rd(8) == 0x42 and rd(8) == 0x43 and rd(8) == 0x56, "codebook magic"
        x = rd(8)
        dims = (rd(8) << 8) + x
        x = rd(8)
        y = rd(8)
        entries = (rd(8) << 16) + (y << 8) + x
        assert dims > 0 and entries > 0
        ordered = rd(1)
        sparse = rd(1) if not ordered else 0
        if ordered:
            cur_len = rd(5) + 1
            tot = 0
            while tot < entries:
                k = ilog(entries - tot)
                n = rd(k)
                tot += n
                cur_len += 1
                assert cur_len < 32 and tot <= entries, "ordered codebook overrun"
        else:
            for _j in range(entries):
                if sparse:
                    if rd(1):
                        rd(5)
                else:
                    rd(5)
        # lookup block (stb_vorbis.c: codebook tail)
        lookup_type = rd(4)
        assert lookup_type <= 2, "lookup_type"
        if lookup_type > 0:
            rd(32)  # minimum_value
            rd(32)  # delta_value
            value_bits = rd(4) + 1
            rd(1)   # sequence_p
            if lookup_type == 1:
                # nvalues = lookup1_values(entries, dims): entries**(1/dims)...
                # stb: lookup1_values returns (entries ** (1.0/dims)) rounded...
                # For verification we only need the bit count: lookup_values
                # entries of value_bits bits. lookup1_values(entries, dims):
                nvalues = entries ** 1  # placeholder, refined below
                # stb_vorbis lookup1_values: for dims==1 -> entries;
                # otherwise the largest n with n^dims <= entries... compute:
                nvalues = 1
                while (nvalues + 1) ** dims <= entries:
                    nvalues += 1
                lookup_values = nvalues
            else:
                lookup_values = entries * dims
            for _ in range(lookup_values):
                rd(value_bits)
    return total_bits


def make_dummy_codebook_bits(entries: int = 1 << 18):
    """One ordered codebook, dimensions=1, `entries` entries, all codeword
    lengths 18 (a complete prefix tree: entries * 2^-18 == 1, so
    compute_codewords accepts). Mirrors stb_vorbis's read sequence:
    magic(24) + dims LE16(16) + entries LE24(24) + ordered(1) +
    length-group field(5) + group count ilog(entries)(19) + lookup_type(4)
    = 93 bits. ~3.3 MB of setup consumption (lengths + codewords + sorted
    tables) for ~12 file bytes.

    Returns a raw BIT LIST (not padded bytes): dummies concatenate without
    byte alignment — any padding would shift the stb read positions of the
    following dummy and of the tail, breaking the parse."""
    bits = []

    def put(value, k):
        for i in range(k):
            bits.append((value >> i) & 1)

    put(0x42, 8)
    put(0x43, 8)
    put(0x56, 8)
    put(1, 8)                      # dimensions low byte  (dims = 1)
    put(0, 8)                      # dimensions high byte
    put(entries & 0xFF, 8)         # entries LE24
    put((entries >> 8) & 0xFF, 8)
    put((entries >> 16) & 0xFF, 8)
    put(1, 1)                      # ordered = 1
    put(17, 5)                     # current_length = 17 + 1 = 18
    put(entries, ilog(entries))    # one group: all entries at length 18
    put(0, 4)                      # lookup_type = 0 (no multiplicands)
    return bits


def make_page(serial: int, seq: int, granule: int, htype: int, packets) -> bytes:
    segs = bytearray()
    body = bytearray()
    for pkt in packets:
        i = 0
        while True:
            take = min(255, len(pkt) - i)
            segs.append(take)
            body += pkt[i:i + take]
            i += take
            if take < 255:
                break
    assert len(segs) <= 255, "page overflow"
    # Ogg page layout: magic(4) | version(1) | flags(1) | granule(8) |
    # serial(4) | seq(4) | CRC(4) | nseg(1) | segment table | body.
    # The CRC covers the whole page with its own field zeroed, then gets
    # patched into bytes 22..25 — it must NOT be appended after the table.
    page = (b"OggS" + struct.pack("<BBqIII", 0, htype, granule, serial, seq, 0)
            + bytes([len(segs)]) + bytes(segs) + bytes(body))
    crc = ogg_crc(page)
    return page[:22] + struct.pack("<I", crc) + page[26:]


def main():
    n_dummies = int(sys.argv[1]) if len(sys.argv) > 1 else 18
    data = open(FIXTURE, "rb").read()
    pages = parse_pages(data)
    packets = split_packets(pages)
    print(f"fixture: {len(data)} B, {len(pages)} pages, {len(packets)} packets")

    # Locate the setup packet: payload marker 0x05 + "vorbis".
    setup_idx = None
    for i, p in enumerate(packets):
        if p[:7] == b"\x05vorbis":
            setup_idx = i
            break
    assert setup_idx is not None, "setup packet not found"
    setup = packets[setup_idx]

    # Verify the measured tail boundary with a full stb-mirroring walk.
    br = BitReader(setup)
    assert br.b[0] == 0x05 and setup[1:7] == b"vorbis"
    br.pos = 7
    count = br.bits(8) + 1
    print(f"setup packet: {len(setup)} B, codebook_count = {count}")
    assert count + n_dummies <= 256, f"count {count} + {n_dummies} dummies exceeds 256"
    walked = walk_codebooks(br, count)
    # walk_codebooks counts the codebooks only; add the 7 prefix bytes
    # (marker + "vorbis") and the count byte read above.
    walked_total = walked + 56 + 8
    assert walked_total == CODEBOOK_SECTION_END_BIT, (
        f"walker disagrees with measured boundary: {walked_total} != {CODEBOOK_SECTION_END_BIT}")
    print(f"walker verified: codebook section ends at bit {CODEBOOK_SECTION_END_BIT}")

    # Bit-level splice: head | dummies | tail.
    head_bits = bytes_to_bits(setup[:CODEBOOK_SECTION_END_BIT // 8])
    partial = CODEBOOK_SECTION_END_BIT % 8
    head = bytes_to_bits(setup[CODEBOOK_SECTION_END_BIT // 8:CODEBOOK_SECTION_END_BIT // 8 + 1])
    head_bits += head[:partial]
    tail_bits = bytes_to_bits(setup[CODEBOOK_SECTION_END_BIT // 8 + 1:])
    tail_bits = head[partial:] + tail_bits  # remaining bits of the partial byte

    dummy_bits = make_dummy_codebook_bits()
    print(f"dummy codebook: {len(dummy_bits)} bits")

    all_bits = head_bits + dummy_bits * n_dummies + tail_bits
    # bits_to_bytes zero-pads the final partial byte; the trailing bits are
    # the tail's own last bits, so the padding only extends the packet (the
    # stb parse stops at the tail structures, and the ogg framing carries
    # the exact packet length anyway).
    new_setup = bits_to_bytes(all_bits)

    # Patch the count byte (byte 7): stb reads count-1.
    ba = bytearray(new_setup)
    ba[7] = (count + n_dummies - 1) & 0xFF
    new_setup = bytes(ba)
    print(f"new setup packet: {len(new_setup)} B (count {count} -> {count + n_dummies})")

    # Re-frame: the first page must carry exactly ONE segment (stb enforces
    # segment_count == 1 on the first page — the ident packet alone, exactly
    # as in the source fixture); comment + new setup follow on the next
    # page(s); then the original audio pages with renumbered seq + fresh CRCs.
    serial = pages[0]["serial"]
    out = bytearray()
    seq = 0
    out += make_page(serial, 0, 0, 0x02, [packets[0]])
    seq = 1
    pending = [packets[1], new_setup]
    while pending:
        page_pkts = []
        nseg = 0
        while pending:
            pkt = pending[0]
            needed = max(1, (len(pkt) + 254) // 255)
            if nseg + needed > 255:
                break
            page_pkts.append(pkt)
            pending.pop(0)
            nseg += needed
        out += make_page(serial, seq, 0, 0x00, page_pkts)
        seq += 1

    # Locate the page holding the setup packet's terminating segment, then
    # re-emit every following page with a fresh seq + CRC (bodies/granules
    # preserved verbatim).
    skip = len(packets[0]) + len(packets[1])
    seen_before_setup = 0
    seen_setup_bytes = 0
    setup_end_page = None
    for pi, p in enumerate(pages):
        for slen in p["segs"]:
            if seen_before_setup < skip:
                take = min(slen, skip - seen_before_setup)
                seen_before_setup += take
                if seen_before_setup == skip:
                    seen_setup_bytes = slen - take
                continue
            if seen_setup_bytes < len(packets[setup_idx]):
                seen_setup_bytes += min(slen, len(packets[setup_idx]) - seen_setup_bytes)
                if seen_setup_bytes == len(packets[setup_idx]) and slen < 255:
                    setup_end_page = pi
    assert setup_end_page is not None, "setup packet end not located"
    print(f"setup packet ends on page {setup_end_page}; audio pages follow")

    for p in pages[setup_end_page + 1:]:
        page = (b"OggS" + struct.pack("<BBqIII", 0, p["htype"], p["granule"],
                                      p["serial"], seq, 0)
                + bytes([len(p["segs"])]) + bytes(p["segs"]) + p["body"])
        crc = ogg_crc(page)
        out += page[:22] + struct.pack("<I", crc) + page[26:]
        seq += 1

    open(OUT, "wb").write(bytes(out))
    print(f"wrote {OUT}: {len(out)} B, {seq} pages, {n_dummies} dummies")


if __name__ == "__main__":
    main()
