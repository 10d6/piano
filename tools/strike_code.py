#!/usr/bin/env python3
"""The recorded strikes, packed without loss (src/StrikeCode.h unpacks them when the synth starts).

As plain samples they were over half of the browser's download, and a server's compression hardly
touches noise-like sound. Here each sample is predicted from the 8 before it, and only what the
prediction missed is stored (as FLAC does), about 6 bits a sample: a third of the size, and
the same samples to the last bit.

make_header.py writes the strike headers through this; model_positions.py reads them back.

    python3 -I tools/strike_code.py check src/*Strike.h     # each header unpacks (sizes; exits 1 on a fault)

The stream: 32-bit words, bits from the lowest up. Per strike and mic, blocks of 1440 samples: the
predictor's 8 coefficients (16 bits, in 4096ths, the latest sample's first), then per 144 samples a 5-bit k
and each residual r as u = 2r or -2r - 1: u >> k zeros, a one, u's low k bits. A strike kept at 8 bits
(shares of its block's peak, Instrument::strikePacked) is predicted from share x peak and
the prediction divided by the sample's own peak.
"""
import re
import sys

import numpy as np

ORDER, SHIFT, BLOCK, PART, PEAK = 8, 12, 1440, 144, 32


def numbers(text):
    return np.array(re.findall(r"-?\d+", text), dtype=np.int64)


def predictions(y, coefs, peaks):
    """y: a block's signal after its ORDER samples of history; peaks: per sample, or None (16 bits)."""
    X = np.lib.stride_tricks.sliding_window_view(y[:-1], ORDER)[:, ::-1]
    s = X @ coefs
    if peaks is None:
        assert np.abs(s).max() < 2 ** 31 - (1 << SHIFT), "StrikeCode.h sums in 32 bits"
        return (s + (1 << (SHIFT - 1))) >> SHIFT
    den = peaks << SHIFT
    return np.clip(np.sign(s) * ((np.abs(s) + (den >> 1)) // den), -127, 127)


def encode(data, peak=None):
    """data: [strikes][2][length] integers; peak: [strikes][2][length / 32], or None. Returns uint32 words."""
    out = []   # (value, bits) runs, as arrays

    def put(values, bits):
        out.append((np.asarray(values, np.uint64), np.asarray(bits, np.int64)))

    for ch, pk in zip(data.reshape(-1, data.shape[-1]).astype(np.int64),
                      [None] * (data.shape[0] * 2) if peak is None else peak.reshape(-1, peak.shape[-1]).astype(np.int64)):
        p = None if pk is None else np.repeat(pk, PEAK)
        y = np.concatenate([np.zeros(ORDER, np.int64), ch if p is None else ch * p])
        for at in range(0, len(ch), BLOCK):
            end = min(at + BLOCK, len(ch))
            seg = y[at:end + ORDER]
            w = np.ones(end - at) if p is None else 127.0 / p[at:end]
            X = np.lib.stride_tricks.sliding_window_view(seg[:-1], ORDER)[:, ::-1] * w[:, None]
            c = np.linalg.solve(X.T @ X + np.eye(ORDER) * 1e-3 * max(1.0, np.trace(X.T @ X) * 1e-9), X.T @ (seg[ORDER:] * w))
            c = np.clip(np.round(c * (1 << SHIFT)), -32768, 32767).astype(np.int64)
            r = ch[at:end] - predictions(seg, c, None if p is None else p[at:end])
            put(c & 0xFFFF, np.full(ORDER, 16))
            u = np.where(r >= 0, 2 * r, -2 * r - 1)
            for i in range(0, len(u), PART):
                v = u[i:i + PART]
                k = min(range(20), key=lambda k: int((v >> k).sum()) + len(v) * k)
                put([k], [5])
                q = v >> k
                vals = np.stack([np.zeros_like(v), 1 | ((v & ((1 << k) - 1)) << 1)], 1).reshape(-1)
                put(vals, np.stack([q, np.full_like(v, k + 1)], 1).reshape(-1))
    vals, bits = np.concatenate([a for a, _ in out]), np.concatenate([b for _, b in out])
    start = np.concatenate([[0], np.cumsum(bits)])
    words = np.zeros(int(start[-1]) // 32 + 2, np.uint64)
    at, off = (start[:-1] >> 5).astype(np.int64), (start[:-1] & 31).astype(np.uint64)
    whole = vals << off   # at most 21 + 31 bits
    np.bitwise_or.at(words, at, whole & np.uint64(0xFFFFFFFF))
    np.bitwise_or.at(words, np.minimum(at + 1, len(words) - 1), whole >> np.uint64(32))
    return words.astype(np.uint32)


def decode(words, strikes, length, peak=None):
    big = int.from_bytes(np.asarray(words, "<u4").tobytes(), "little")
    text = bin(big)[:1:-1] + "0" * 64   # the bits in stream order
    pos = 0

    def take(n):
        nonlocal pos
        pos += n
        return int(text[pos - n:pos][::-1], 2) if n else 0

    out = np.zeros((strikes * 2, length), np.int64)
    pk = None if peak is None else np.asarray(peak).reshape(strikes * 2, -1)
    for c, row in enumerate(out):
        hist = [0] * ORDER   # the latest first
        for at in range(0, length, BLOCK):
            co = [(v ^ 0x8000) - 0x8000 for v in (take(16) for _ in range(ORDER))]
            for i in range(at, min(at + BLOCK, length)):
                if (i - at) % PART == 0:
                    k = take(5)
                one = text.index("1", pos)
                u, pos = (one - pos) << k, one + 1
                u |= take(k)
                r = -((u + 1) >> 1) if u & 1 else u >> 1
                s = sum(a * b for a, b in zip(co, hist))
                if pk is None:
                    v = r + ((s + (1 << (SHIFT - 1))) >> SHIFT)
                    hist = [v] + hist[:-1]
                else:
                    q = int(pk[c][i // PEAK])
                    den = q << SHIFT
                    m = min((abs(s) + (den >> 1)) // den, 127)
                    v = r + (m if s >= 0 else -m)
                    hist = [v * q] + hist[:-1]
                row[i] = v
    return out.reshape(strikes, 2, length)


def text_of(data, packed_peak=None):
    """The header's lines for the samples: their packed stream, and the array it is unpacked into."""
    words = encode(np.asarray(data), packed_peak)
    lines = [",".join("0x%x" % w for w in words[i:i + 16]) for i in range(0, len(words), 16)]
    what = "short strikeData" if packed_peak is None else "signed char strikePacked"
    return ("// the responses' samples, packed without loss (tools/strike_code.py), and where they are unpacked to\n"
            "// when the synth starts (src/StrikeCode.h)\n"
            "constexpr unsigned int strikeCode[] = {\n" + ",\n".join(lines) + "};\n"
            f"inline {what}[kStrikes][2][kStrikeLen];\n")


def read(header):
    """A strike header's samples: (data, peak or None)."""
    n, L = (int(re.search(r"constexpr int %s = (\d+);" % k, header).group(1)) for k in ("kStrikes", "kStrikeLen"))
    words = [int(w, 16) for w in re.findall(r"0x([0-9a-f]+)", header[header.index("strikeCode[] = {"):])]
    peak = None
    if "strikePeak[kStrikes]" in header:
        i = header.index("strikePeak[kStrikes]")
        peak = numbers(header[header.index("= {", i):header.index("};", i)]).reshape(n, 2, -1)
    return decode(words, n, L, peak), peak


if __name__ == "__main__":
    if len(sys.argv) < 3 or sys.argv[1] != "check":
        sys.exit(__doc__)
    for path in sys.argv[2:]:
        text = open(path, encoding="utf-8").read()
        data, peak = read(text)
        same = np.array_equal(encode(data, peak), np.array([int(w, 16) for w in re.findall(r"0x([0-9a-f]+)", text)], np.uint32))
        words = text.count("0x")
        print(f"{path}: {data.shape[0]} strikes, {words * 4 / 1e6:.2f} MB for {data.size * (1 if peak is not None else 2) / 1e6:.2f} MB"
              + ("" if same else "  (packed afresh it differs: another numpy, or a fault)"))
        limit = 127 if peak is not None else 32768
        if abs(data).max() > limit:
            sys.exit(f"{path}: out of range")
