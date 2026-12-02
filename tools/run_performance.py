#!/usr/bin/env python3
"""Run the PANO baseline matrix with deterministic synthetic PDF fixtures."""

import argparse
from datetime import datetime, timezone
import hashlib
import json
import os
from pathlib import Path
import platform
import random
import shutil
import subprocess
import sys
import zlib


ROOT = Path(__file__).resolve().parents[1]


def pdf_fixture(path, pages, scanned=False):
    """Write a PDF 1.4 document with a separate content stream per page."""
    random_bytes = random.Random(4201)
    offsets = [0]
    with path.open("xb") as stream:
        stream.write(b"%PDF-1.4\n%\xe2\xe3\xcf\xd3\n")

        def write_object(data):
            offsets.append(stream.tell())
            stream.write(f"{len(offsets) - 1} 0 obj\n".encode("ascii"))
            stream.write(data + b"\nendobj\n")

        def write_stream(data, attributes=b""):
            header = b"<< /Length " + str(len(data)).encode("ascii") + b" " + attributes
            write_object(header + b" >>\nstream\n" + data + b"\nendstream")

        stride = 3 if scanned else 2
        kids = " ".join(f"{4 + i * stride} 0 R" for i in range(pages))
        write_object(b"<< /Type /Catalog /Pages 2 0 R >>")
        write_object(f"<< /Type /Pages /Count {pages} /Kids [{kids}] >>".encode("ascii"))
        write_object(b"<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica >>")
        for index in range(pages):
            page = 4 + index * stride
            resources = f"/XObject << /Scan {page + 2} 0 R >>" if scanned else "/Font << /F1 3 0 R >>"
            write_object(f"<< /Type /Page /Parent 2 0 R /MediaBox [0 0 595 842] "
                         f"/Resources << {resources} >> /Contents {page + 1} 0 R >>".encode("ascii"))
            if scanned:
                write_stream(b"q 560 0 0 780 18 30 cm /Scan Do Q")
                image = random_bytes.randbytes(600 * 760)
                write_stream(zlib.compress(image, 1), b"/Type /XObject /Subtype /Image /Width 600 /Height 760 "
                             b"/ColorSpace /DeviceGray /BitsPerComponent 8 /Filter /FlateDecode")
            else:
                lines = [b"BT /F1 12 Tf 54 790 Td 19 TL"]
                for line in range(36):
                    lines.append(f"(PANO baseline page {index + 1:04d}, row {line + 1:02d}: fixed sample text.) "
                                 "Tj T*".encode("ascii"))
                write_stream(b"\n".join(lines + [b"ET"]))
        xref = stream.tell()
        stream.write(f"xref\n0 {len(offsets)}\n0000000000 65535 f \n".encode("ascii"))
        for offset in offsets[1:]:
            stream.write(f"{offset:010d} 00000 n \n".encode("ascii"))
        stream.write(f"trailer\n<< /Size {len(offsets)} /Root 1 0 R >>\nstartxref\n{xref}\n%%EOF\n".encode("ascii"))


def command_output(*args):
    try:
        result = subprocess.run(args, cwd=ROOT, check=True, capture_output=True,
                                text=True, encoding="utf-8", timeout=10)
    except (OSError, subprocess.SubprocessError, UnicodeError):
        return "unknown"
    return result.stdout.strip()


def machine():
    details = {
        "PANO_PERF_COMMIT": command_output("git", "rev-parse", "HEAD"),
        "PANO_PERF_XMAKE": command_output("xmake", "--version").splitlines()[0],
        "PANO_PERF_CPU": platform.processor() or "unknown",
        "PANO_PERF_MEMORY": "unknown",
    }
    tracked = command_output("git", "status", "--porcelain", "--untracked-files=no")
    details["PANO_PERF_DIRTY"] = ("unknown" if tracked == "unknown" else str(bool(tracked)).lower())
    cpu_info = Path("/proc/cpuinfo")
    if cpu_info.is_file():
        for line in cpu_info.read_text().splitlines():
            if line.startswith("model name"):
                details["PANO_PERF_CPU"] = line.partition(":")[2].strip()
                break
    mem_info = Path("/proc/meminfo")
    if mem_info.is_file():
        for line in mem_info.read_text().splitlines():
            if line.startswith("MemTotal:"):
                details["PANO_PERF_MEMORY"] = str(int(line.split()[1]) * 1024)
                break
    return details


def matrix():
    return [
        ("P01", "text20", ["--steps", "120"]),
        ("P02", "text700", ["--steps", "120", "--target", "349",
                             "--search", "PANO baseline page 0350, row 01"]),
        ("P03", "scan220", ["--steps", "120", "--target", "109"]),
        ("P04-100-spread", "text20", ["--annotations", "100", "--steps", "120"]),
        ("P04-1000-spread", "text20", ["--annotations", "1000", "--steps", "120"]),
        ("P04-1000-dense", "text20", ["--annotations", "1000", "--dense", "--steps", "120"]),
        ("P05", "text20", ["--notes", "80", "--steps", "40"]),
        ("P06-1", "text20", ["--books", "1", "--steps", "0"]),
        ("P06-5", "text20", ["--books", "5", "--steps", "0"]),
        ("P07-100", "text20", ["--scenario", "library", "--books", "100"]),
        ("P07-1000", "text20", ["--scenario", "library", "--books", "1000"]),
        ("P08", "text20", ["--scenario", "exchange"]),
    ]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=Path, help="Release path to pano-open-timing")
    parser.add_argument("--output-dir", type=Path)
    parser.add_argument("--runs", type=int, default=3, choices=range(1, 6))
    parser.add_argument("--scenario", action="append", choices=[entry[0] for entry in matrix()])
    parser.add_argument("--skip-search", action="store_true", help="measure P02 opening without its search workload")
    args = parser.parse_args()
    binary = args.binary.resolve()
    if not binary.is_file():
        parser.error("binary does not exist")
    run_id = datetime.now(timezone.utc).strftime("%Y%m%dT%H%M%S%fZ")
    out = (args.output_dir or ROOT / "build" / "performance" / run_id).resolve()
    out.parent.mkdir(parents=True, exist_ok=True)
    if shutil.disk_usage(out.parent).free < 512 * 1024**2:
        parser.error("the result volume needs at least 512 MiB available")
    out.mkdir()
    env = machine()
    fixtures = {}
    results = []
    for identifier, label, flags in matrix():
        if args.scenario and identifier not in args.scenario:
            continue
        if label not in fixtures:
            pages = {"text20": 20, "text700": 700, "scan220": 220}[label]
            path = out / (label + ".pdf")
            pdf_fixture(path, pages, label == "scan220")
            digest = hashlib.sha256()
            with path.open("rb") as source:
                for block in iter(lambda: source.read(1024 * 1024), b""):
                    digest.update(block)
            fixtures[label] = {"pages": pages, "bytes": path.stat().st_size, "sha256": digest.hexdigest()}
        target = out / (identifier + ".json")
        if identifier == "P02" and args.skip_search:
            flags = flags[:flags.index("--search")]
        repetitions = args.runs
        deadline = 90000 if identifier == "P02" and not args.skip_search else 20000
        command = [str(binary), str(out / (label + ".pdf")), "--output", str(target),
                   "--runs", str(repetitions), "--timeout-ms", str(deadline), *flags]
        with (out / (identifier + ".log")).open("xb") as log:
            try:
                process = subprocess.run(command, stdout=log, stderr=subprocess.STDOUT, timeout=max(150, repetitions * (deadline // 1000 + 15)),
                                         env={**os.environ, **env, "PANO_PERF_INPUT": label})
                status = "ok" if process.returncode == 0 and target.is_file() else "failed"
                results.append({"scenario": identifier, "status": status, "exit_code": process.returncode})
            except subprocess.TimeoutExpired:
                status = "process_timeout"
                results.append({"scenario": identifier, "status": status, "exit_code": None})
        print(identifier, status, flush=True)
    with (out / "driver-results.json").open("x", encoding="utf-8") as summary:
        json.dump({"environment": env, "fixtures": fixtures, "results": results}, summary, indent=2)
        summary.write("\n")
    print(out)
    return 0 if all(row["status"] == "ok" for row in results) else 1


if __name__ == "__main__":
    sys.exit(main())
