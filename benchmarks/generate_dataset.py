#!/usr/bin/env python3
"""
generate_dataset.py - builds the reproducible test corpus for the experiments.

Every file is generated from a fixed random seed, so results can be reproduced
exactly on any machine. No downloads are needed.

Categories (see report, section 5.1):
  English text, C++ source code, CSV, JSON, XML, server logs, DNA sequence,
  skewed binary, JPEG image, ZIP archive, random bytes
Edge cases:
  empty file, single repeated byte, Fibonacci-distributed bytes

Usage:
  python benchmarks/generate_dataset.py            # 1 KB ... 10 MB  (+100 MB for text/random)
  python benchmarks/generate_dataset.py --quick    # 1 KB ... 1 MB only
  python benchmarks/generate_dataset.py --no-100mb
"""
import argparse
import io
import json
import os
import random
import sys
import zipfile
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
DATA = ROOT / "benchmarks" / "data"
SAMPLES = ROOT / "web" / "samples"

KB, MB = 1024, 1024 * 1024
SIZES = [1 * KB, 10 * KB, 100 * KB, 1 * MB, 10 * MB]
BIG = 100 * MB

# ---------------------------------------------------------------- English --
WORDS = """the of and to a in is that it was for on are as with his they at be this from have or by one had
not but what all were when we there can an your which their said if do will each about how up out them then she
many some so these would other into has more her two like him see time could no make than first been its who now
people my made over did down only way find use may water long little very after words called just where most know
get through back much before go good new write our used me man too any day same right look think also around
another came come work three word must because does part even place well such here take why things help put years
different away again off went old number great tell men say small every found still between name should home big
give air line set own under read last never us left end along while might next sound below saw something thought
both few those always looked show large often together asked house world going want school important until form
food keep children feet land side without boy once animals life enough took sometimes four head above kind began
almost live page got earth need far hand high year mother light parts country father let night following picture
being study second eyes soon times story boys since white days ever paper hard near sentence better best across
during today others however sure means knew try told young miles sun ways thing whole hear example heard several
change answer room sea against top turned learn point city play toward five using himself usually money seen car
morning given river family history open power state question government company system program number problem
fact group business service area market development information community university research data algorithm
compression entropy signal theory computer science engineering experiment results performance memory evaluation""".split()


def zipf_weights(n, s=1.07):
    return [1.0 / (i + 1) ** s for i in range(n)]


def english(size, rng):
    weights = zipf_weights(len(WORDS))
    out = io.StringIO()
    written = 0
    chapter = 1
    while written < size:
        if rng.random() < 0.01:
            block = f"\n\nCHAPTER {chapter}\n\n"
            chapter += 1
        else:
            n = rng.randint(6, 24)
            words = rng.choices(WORDS, weights=weights, k=n)
            words[0] = words[0].capitalize()
            for i in range(1, n - 1):
                if rng.random() < 0.08:
                    words[i] += ","
            end = rng.choices([".", ".", ".", "?", "!", ";"], k=1)[0]
            block = " ".join(words) + end + ("\n\n" if rng.random() < 0.12 else " ")
        out.write(block)
        written += len(block)
    return out.getvalue().encode("ascii")[:size]


def source_code(size, rng):
    files = sorted((ROOT / "src").glob("*.[ch]pp")) + sorted((ROOT / "tests").glob("*.cpp"))
    corpus = b"\n".join(p.read_bytes() for p in files) or b"int main() { return 0; }\n"
    out = bytearray()
    while len(out) < size:
        out += corpus
    return bytes(out[:size])


FIRST = ["Aarav", "Priya", "Liam", "Olivia", "Noah", "Emma", "Arjun", "Ananya", "Lucas", "Mia", "Kavya", "Rohan",
         "Sofia", "Ethan", "Isha", "Mateo", "Zara", "Vikram", "Chloe", "Diego"]
LAST = ["Sharma", "Patel", "Smith", "Garcia", "Kumar", "Chen", "Nair", "Brown", "Iyer", "Lopez", "Reddy", "Khan"]
CITIES = ["Chennai", "Mumbai", "Bengaluru", "Delhi", "London", "Berlin", "Toronto", "Singapore", "Austin", "Pune"]
DEPTS = ["Engineering", "Sales", "Finance", "Research", "Support", "Marketing", "Operations"]


def csv_data(size, rng):
    out = io.StringIO()
    out.write("id,first_name,last_name,email,city,department,salary,join_date,active\n")
    i = 1
    while out.tell() < size:
        f, l = rng.choice(FIRST), rng.choice(LAST)
        out.write(f"{i},{f},{l},{f.lower()}.{l.lower()}{rng.randint(1, 99)}@example.com,{rng.choice(CITIES)},"
                  f"{rng.choice(DEPTS)},{rng.randint(30, 250) * 1000},20{rng.randint(10, 25):02d}-{rng.randint(1, 12):02d}-"
                  f"{rng.randint(1, 28):02d},{rng.choice(['true', 'false'])}\n")
        i += 1
    return out.getvalue().encode()[:size]


def json_data(size, rng):
    out = io.StringIO()
    out.write("[\n")
    i = 1
    while out.tell() < size:
        rec = {"id": i, "user": {"name": f"{rng.choice(FIRST)} {rng.choice(LAST)}", "city": rng.choice(CITIES)},
               "order": {"items": rng.randint(1, 9), "total": round(rng.uniform(5, 900), 2),
                         "currency": rng.choice(["INR", "USD", "EUR"])},
               "status": rng.choice(["shipped", "pending", "delivered", "cancelled"]),
               "tags": rng.sample(["new", "priority", "gift", "bulk", "return", "express"], k=2)}
        out.write("  " + json.dumps(rec) + ",\n")
        i += 1
    return out.getvalue().encode()[:size]


def xml_data(size, rng):
    out = io.StringIO()
    out.write('<?xml version="1.0" encoding="UTF-8"?>\n<catalog>\n')
    i = 1
    while out.tell() < size:
        out.write(f'  <book id="bk{i:06d}">\n    <author>{rng.choice(LAST)}, {rng.choice(FIRST)}</author>\n'
                  f'    <title>{" ".join(rng.choices(WORDS[:200], k=rng.randint(2, 5))).title()}</title>\n'
                  f'    <genre>{rng.choice(["Fiction", "Science", "History", "Computing"])}</genre>\n'
                  f'    <price>{rng.uniform(3, 80):.2f}</price>\n    <year>{rng.randint(1950, 2025)}</year>\n  </book>\n')
        i += 1
    return out.getvalue().encode()[:size]


def logs(size, rng):
    out = io.StringIO()
    paths = ["/api/login", "/api/orders", "/api/users/42", "/static/app.js", "/index.html", "/api/search?q=huffman",
             "/health", "/api/cart", "/images/logo.png"]
    levels = ["INFO"] * 8 + ["WARN", "ERROR", "DEBUG"]
    t = 1_700_000_000
    while out.tell() < size:
        t += rng.randint(0, 3)
        h, m, s = (t // 3600) % 24, (t // 60) % 60, t % 60
        out.write(f"2026-11-{(t // 86400) % 28 + 1:02d}T{h:02d}:{m:02d}:{s:02d}Z {rng.choice(levels):5s} "
                  f"[worker-{rng.randint(1, 8)}] 10.0.{rng.randint(0, 9)}.{rng.randint(1, 254)} "
                  f"{rng.choice(['GET', 'GET', 'POST', 'PUT'])} {rng.choice(paths)} "
                  f"{rng.choice([200] * 12 + [201, 304, 404, 500])} {rng.randint(1, 900)}ms\n")
    return out.getvalue().encode()[:size]


def dna(size, rng):
    out = bytearray(b">chr1 synthetic sequence for compression benchmark\n")
    bases = b"ACGT"
    while len(out) < size:
        line = bytes(rng.choices(bases, weights=[30, 20, 20, 30], k=70))
        out += line + b"\n"
    return bytes(out[:size])


def skewed_binary(size, rng):
    # geometric distribution over byte values: typical of sensor deltas / residuals
    return bytes(min(255, int(rng.expovariate(0.08))) for _ in range(size))


_JPEG_CACHE = {}


def jpeg(size, rng):
    if "blob" not in _JPEG_CACHE:
        try:
            from PIL import Image, ImageDraw, ImageFilter
        except ImportError:
            _JPEG_CACHE["blob"] = None
        else:
            blobs = bytearray()
            k = 0
            while len(blobs) < 12 * MB:
                w, h = 1600, 1200
                img = Image.effect_noise((w, h), 40 + k).convert("RGB")
                d = ImageDraw.Draw(img)
                r2 = random.Random(k)
                for _ in range(120):
                    x, y = r2.randint(0, w), r2.randint(0, h)
                    d.ellipse([x, y, x + r2.randint(20, 400), y + r2.randint(20, 300)],
                              fill=(r2.randint(0, 255), r2.randint(0, 255), r2.randint(0, 255)))
                img = img.filter(ImageFilter.GaussianBlur(1.2))
                buf = io.BytesIO()
                img.save(buf, "JPEG", quality=90)
                blobs += buf.getvalue()
                k += 1
            _JPEG_CACHE["blob"] = bytes(blobs)
    blob = _JPEG_CACHE["blob"]
    if blob is None:
        return None
    reps = (size // len(blob)) + 1
    return (blob * reps)[:size]


def zip_archive(size, rng):
    # A real ZIP (DEFLATE) archive of text + CSV: "already compressed" data.
    buf = io.BytesIO()
    with zipfile.ZipFile(buf, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
        part = 0
        while buf.tell() < size:
            z.writestr(f"doc{part}.txt", english(512 * KB, rng))
            z.writestr(f"tab{part}.csv", csv_data(256 * KB, rng))
            part += 1
    return buf.getvalue()[:size]


def random_bytes(size, rng):
    return rng.randbytes(size)


CATEGORIES = [
    ("english", "English text", "txt", english, "text"),
    ("source", "C++ source code", "cpp", source_code, "text"),
    ("csv", "CSV records", "csv", csv_data, "structured"),
    ("json", "JSON documents", "json", json_data, "structured"),
    ("xml", "XML catalog", "xml", xml_data, "structured"),
    ("logs", "Server logs", "log", logs, "structured"),
    ("dna", "DNA sequence", "fasta", dna, "structured"),
    ("skewed", "Skewed binary", "bin", skewed_binary, "binary"),
    ("jpeg", "JPEG image", "jpg", jpeg, "compressed"),
    ("zip", "ZIP archive", "zip", zip_archive, "compressed"),
    ("random", "Random bytes", "bin", random_bytes, "random"),
]


def size_label(n):
    return f"{n // MB}MB" if n >= MB else f"{n // KB}KB"


def fib_file():
    a, b, out = 1, 1, bytearray()
    for s in range(27):
        out += bytes([s + 65]) * a
        a, b = b, a + b
    r = random.Random(7)
    lst = list(out)
    r.shuffle(lst)
    return bytes(lst)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--quick", action="store_true", help="only sizes up to 1 MB")
    ap.add_argument("--no-100mb", action="store_true", help="skip the 100 MB scaling files")
    args = ap.parse_args()

    sizes = [s for s in SIZES if not args.quick or s <= MB]
    DATA.mkdir(parents=True, exist_ok=True)
    SAMPLES.mkdir(parents=True, exist_ok=True)
    manifest = []

    for key, label, ext, gen, kind in CATEGORIES:
        cat_sizes = list(sizes)
        if not args.quick and not args.no_100mb and key in ("english", "random"):
            cat_sizes.append(BIG)
        for size in cat_sizes:
            path = DATA / f"{key}_{size_label(size)}.{ext}"
            if not path.exists() or path.stat().st_size != size:
                data = gen(size, random.Random(zlib.crc32(f"{key}:{size}".encode())))
                if data is None:
                    print(f"  skip {label}: Pillow not installed")
                    break
                path.write_bytes(data)
            manifest.append({"file": path.name, "category": label, "kind": kind, "size": size})
            print(f"  {path.name:28s} {size:>11,d} B")

    edge = [("edge_empty.bin", b"", "Empty file"),
            ("edge_single_byte_1MB.bin", b"A" * MB, "Single repeated byte"),
            ("edge_fibonacci.bin", fib_file(), "Fibonacci frequencies")]
    for name, data, label in edge:
        (DATA / name).write_bytes(data)
        manifest.append({"file": name, "category": label, "kind": "edge", "size": len(data)})
        print(f"  {name:28s} {len(data):>11,d} B")

    (DATA / "manifest.json").write_text(json.dumps(manifest, indent=2))

    # small demo files for the web UI's "Try a sample" buttons
    samples = {
        "english.txt": english(200 * KB, random.Random(1)),
        "source.cpp": (ROOT / "src" / "huffman.cpp").read_bytes(),
        "records.csv": csv_data(120 * KB, random.Random(2)),
        "dna.fasta": dna(100 * KB, random.Random(3)),
        "random.bin": random.Random(4).randbytes(64 * KB),
        "single.bin": b"\x2a" * (50 * KB),
    }
    for n, d in samples.items():
        (SAMPLES / n).write_bytes(d)
    print(f"\n  {len(manifest)} benchmark files in {DATA}")
    print(f"  {len(samples)} web samples in {SAMPLES}")


if __name__ == "__main__":
    sys.exit(main())
