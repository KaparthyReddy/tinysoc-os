#!/usr/bin/env python3
"""run_tests.py - regression runner for tinysoc-os.

Runs, in the Verilator model of the SoC:
  * every test image (build/img/t_*.hex) and demo (demo_*.hex), image preloaded into SRAM
  * every shell session script in scripts/sessions/*.exp against the shell image
  * with --uart, every image again, loaded over the UART by the boot ROM (CRC-checked)
Each run uses random register/memory initialisation with its own seed (--seeds N).
A session script may start with header lines:
    # image: shell          (default shell)
    # result: PASS | FAIL   (default PASS; a panic session expects FAIL)

  usage: make regress ARGS="--seeds 2 --uart -k t_sync"
"""
import argparse
import concurrent.futures as cf
import os
import re
import subprocess
import sys
import time
from dataclasses import dataclass
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
IMG = ROOT / "build" / "img"
SIM = ROOT / "build" / "sim" / "Vsoc_top"
LOGS = ROOT / "build" / "logs"
SESS = ROOT / "scripts" / "sessions"
SOC = Path(os.environ.get("SOC_DIR", ROOT.parent / "tinysoc-bringup")).resolve()
ROM = SOC / "build" / "fw" / "bootrom.hex"
RESULT_RE = re.compile(r"\[TB\] RESULT=(\w+)\s*(.*)")


@dataclass
class Job:
    name: str
    args: list
    expect: str
    timeout: int
    status: str = "?"
    detail: str = ""
    wall: float = 0.0


def header(path: Path):
    meta = {"image": "shell", "result": "PASS"}
    for line in path.read_text().splitlines():
        m = re.match(r"#\s*(image|result):\s*(\S+)", line)
        if m:
            meta[m.group(1)] = m.group(2).upper() if m.group(1) == "result" else m.group(2)
        elif line.strip() and not line.startswith("#"):
            break
    return meta


def make_jobs(a):
    jobs = []
    imgs = sorted(p.stem for p in IMG.glob("*.hex") if p.stem.startswith(("t_", "demo_")))
    base = [f"+BOOTROM_INIT={ROM}"]
    for seed in range(1, a.seeds + 1):
        rnd = ["+verilator+rand+reset+2", f"+verilator+seed+{seed}"]
        sfx = f"/s{seed}" if a.seeds > 1 else ""
        for im in imgs:
            jobs.append(Job(f"sram:{im}{sfx}",
                            base + rnd + ["+boot_mode=1", f"+SRAM_INIT={IMG / (im + '.hex')}",
                                          f"+max_cycles={a.max_cycles}"], "PASS", a.timeout))
            if a.uart:
                jobs.append(Job(f"uart:{im}{sfx}",
                                base + rnd + ["+boot_mode=0", f"+uart_load={IMG / (im + '.bin')}",
                                              f"+max_cycles={a.max_cycles * 2}"], "PASS", a.timeout * 3))
        for s in sorted(SESS.glob("*.exp")):
            meta = header(s)
            hexf = IMG / (meta["image"] + ".hex")
            jobs.append(Job(f"session:{s.stem}{sfx}",
                            base + rnd + ["+boot_mode=1", f"+SRAM_INIT={hexf}", f"+exp={s}",
                                          f"+max_cycles={a.max_cycles}"], meta["result"], a.timeout))
    if a.k:
        jobs = [j for j in jobs if a.k in j.name]
    return jobs


def run_job(job: Job) -> Job:
    t0 = time.time()
    try:
        p = subprocess.run([str(SIM)] + job.args, capture_output=True, text=True,
                           timeout=job.timeout, cwd=ROOT)
        out, rc = p.stdout + p.stderr, p.returncode
    except subprocess.TimeoutExpired as e:
        raw = e.stdout or ""
        out = (raw.decode(errors="replace") if isinstance(raw, bytes) else raw) + "\n[runner] wall-clock timeout\n"
        rc = 124
    job.wall = time.time() - t0

    LOGS.mkdir(parents=True, exist_ok=True)
    log = LOGS / (job.name.replace(":", "_").replace("/", "_") + ".log")
    log.write_text(out)

    m = RESULT_RE.search(out)
    got = m.group(1) if m else ("TIMEOUT" if rc == 124 else "CRASH")
    ok = (got == job.expect) and "ASSERT FAILED" not in out and "[FAIL]" not in out.replace("RESULT=FAIL", "")
    if job.expect == "FAIL":                       # negative tests: only the result matters
        ok = got == "FAIL"
    job.status = "PASS" if ok else (got if got != job.expect else "FAIL")
    job.detail = (m.group(2).strip() if m else f"exit code {rc}") + ("" if ok else f"  (log: {log.relative_to(ROOT)})")
    return job


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawTextHelpFormatter)
    ap.add_argument("-j", "--jobs", type=int, default=os.cpu_count() or 2)
    ap.add_argument("--seeds", type=int, default=1)
    ap.add_argument("--uart", action="store_true", help="also boot every image over the UART")
    ap.add_argument("-k", default="", help="only jobs whose name contains this text")
    ap.add_argument("--max-cycles", type=int, default=60_000_000)
    ap.add_argument("--timeout", type=int, default=300, help="wall-clock seconds per run")
    a = ap.parse_args()

    if not SIM.exists() or not any(IMG.glob("*.hex")):
        print("run `make sim images` first (or use `make regress`)", file=sys.stderr)
        return 2
    if not ROM.exists():
        print(f"boot ROM image missing: {ROM} (run `make rom`)", file=sys.stderr)
        return 2

    jobs = make_jobs(a)
    if not jobs:
        print("no jobs match", file=sys.stderr)
        return 2
    print(f"running {len(jobs)} simulations on {a.jobs} workers ...")

    t0 = time.time()
    done = []
    with cf.ThreadPoolExecutor(max_workers=a.jobs) as ex:
        for j in ex.map(run_job, jobs):
            done.append(j)
            print(f"  [{j.status:7}] {j.name:34} {j.wall:6.1f}s  {j.detail}")

    failed = [j for j in done if j.status != "PASS"]
    print(f"\n{len(done) - len(failed)}/{len(done)} passed in {time.time() - t0:.1f}s")
    for j in failed:
        log = LOGS / (j.name.replace(":", "_").replace("/", "_") + ".log")
        print(f"\n--- {j.name}: {j.status} ---")
        print("\n".join(log.read_text().splitlines()[-25:]))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
