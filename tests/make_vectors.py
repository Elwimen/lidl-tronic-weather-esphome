#!/usr/bin/env python3
"""Build test vectors for emax_decode.h.

real:      python3 make_vectors.py real frames_raw.jsonl > vectors_real.txt
  Input: rtl_433 JSON captured with BOTH -R 215 and the flex decoder
  -X 'n=emaxraw,m=FSK_PCM,s=90,l=90,r=9000'. For each burst the flex rows
  give the raw bits; the 32 bytes after AA AA CA CA 54 are paired with the
  decoder-215 reading of the same second. Independent of our C++.

synthetic: python3 make_vectors.py synth packets.jsonl > vectors_synth.txt
  Encodes 215 readings back into frames using the emax.c layout. Only
  checks our C++ arithmetic against our own encoder - NOT independent.

Vector line: <64 hex chars> id ch battery_ok temp_C hum wind dir rain gust
"""
import json
import sys

SYNC = bytes.fromhex("aaaaca ca54".replace(" ", ""))


def bits_of(hexstr, nbits):
    v = int(hexstr, 16) if hexstr else 0
    total = len(hexstr) * 4
    return [(v >> (total - 1 - i)) & 1 for i in range(min(nbits, total))]


def find_frames(row_hex, nbits):
    bits = bits_of(row_hex, nbits)
    pat = [(byte >> (7 - i)) & 1 for byte in SYNC for i in range(8)]
    out = []
    for p in range(len(bits) - len(pat) - 256 + 1):
        if bits[p:p + len(pat)] == pat:
            start = p + len(pat)
            frame = bytes(
                int("".join(map(str, bits[start + 8 * k:start + 8 * k + 8])), 2) for k in range(32)
            )
            out.append(frame)
    return out


def line(frame, r):
    return "{} {} {} {} {:.3f} {} {:.3f} {} {:.3f} {:.3f}".format(
        frame.hex(), r["id"], r["channel"], r["battery_ok"], r["temperature_C"], r["humidity"],
        r["wind_avg_km_h"], r["wind_dir_deg"], r["rain_mm"], r.get("wind_max_km_h", -1))


def real(path):
    rows = [json.loads(l) for l in open(path) if l.strip().startswith("{")]
    decoded = {r["time"]: r for r in rows if r.get("model", "").startswith("Emax")}
    n = 0
    for r in rows:
        if r.get("model") != "emaxraw":
            continue
        ref = decoded.get(r["time"])
        if ref is None:
            continue
        for row in r.get("rows", []):
            for frame in find_frames(row["data"], row["len"]):
                if sum(frame[:31]) & 0xFF == frame[31]:
                    print(line(frame, ref))
                    n += 1
                    break
            else:
                continue
            break
    print(f"# {n} real vectors", file=sys.stderr)


def enc_plus1(v):
    return (v + 1) & 0xFF


def synth(path):
    n = 0
    for l in open(path):
        if not l.strip().startswith("{"):
            continue
        r = json.loads(l)
        if r.get("model") != "Emax-EM3551H":
            continue
        b = bytearray([0xAA] * 32)
        b[1] = (0 << 4) | r["channel"]
        b[2] = (r["id"] >> 4) & 0xFF
        b[3] = ((r["id"] & 0xF) << 4) | (0 if r["battery_ok"] else 0x08)
        temp_f = r["temperature_C"] * 1.8 + 32
        raw = round(temp_f * 10) + 900
        b[4] = (raw >> 8) & 0x0F
        b[5] = raw & 0xFF
        b[6] = r["humidity"]
        w = round(r["wind_avg_km_h"] / 0.2)
        b[7], b[8] = enc_plus1(w >> 8), enc_plus1(w & 0xFF)
        d = r["wind_dir_deg"]
        b[9], b[10] = enc_plus1(d >> 8), enc_plus1(d & 0xFF)
        rr = round(r["rain_mm"] / 0.2)
        b[11], b[12] = enc_plus1(rr >> 8), enc_plus1(rr & 0xFF)
        b[16] = round(r["wind_max_km_h"] * 1.5)
        b[29] = 0x16
        b[31] = sum(b[:31]) & 0xFF
        print(line(bytes(b), r))
        n += 1
    print(f"# {n} synthetic vectors", file=sys.stderr)


if __name__ == "__main__":
    {"real": real, "synth": synth}[sys.argv[1]](sys.argv[2])
