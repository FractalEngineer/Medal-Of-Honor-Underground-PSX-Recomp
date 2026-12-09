"""Alternate baseline/candidate cold-boot benches on identical settings.

Run from the title root. Both executables get the same environment, disc and
copied save folder so only the framework revision differs. Output goes to an
ignored analysis/ directory, never to the personal saves.
"""
import argparse
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import time
from pathlib import Path

BENCH = re.compile(r"\[BENCH\] window=(\d+):(\d+) frames=(\d+) wall_ms=([\d.]+) "
                   r"guest_work_ms=([\d.]+) pacer_ms=([\d.]+) canonical_ms=([\d.]+) "
                   r"sim_ms=([\d.]+)")
TOTAL = re.compile(r"instructions:\s+native\s+(\d+).*?interpreted\s+(\d+)", re.DOTALL)


def sha(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def run(exe, root, disc, saves, window, logdir):
    env = {k: v for k, v in os.environ.items()
           if not k.startswith(("MOHU_VR_", "PSX_VR_", "PSX_OPENXR"))
           and k not in {"PSX_LOAD_SLOT", "PSX_STEREO_SHED", "PSX_RENDER_PASS_VERIFY",
                         "XR_RUNTIME_JSON"}}
    env.update(PSX_DEV_INPUT="0", SDL_AUDIODRIVER="dummy", PSX_OPENXR_ENABLE="0",
               PSX_VSYNC="0", PSX_DITHERING="0", PSX_INTERNAL_RESOLUTION="1080p",
               PSX_RUNTIME_PERF_DIAG="1", PSX_RUNTIME_PERF_DIAG_MS="1000",
               PSX_BENCH_WINDOW=f"1:{window}", PSX_BENCH_EXIT="1")
    cmd = [str(exe), "--hidden-window", "--no-launcher", "--game", str(root / "game.toml"),
           "--disc", str(disc), "--memcard-dir", str(saves)]
    start = time.monotonic()
    stdout_path = logdir / "stdout.log"
    with stdout_path.open("w") as out, (logdir / "stderr.log").open("w") as err:
        proc = subprocess.Popen(cmd, cwd=logdir, env=env, stdout=out, stderr=err,
                                creationflags=subprocess.CREATE_NO_WINDOW)
        deadline = time.monotonic() + 240
        found = False
        while time.monotonic() < deadline:
            if stdout_path.exists() and "[BENCH]" in stdout_path.read_text(errors="replace"):
                found = True
                break
            if proc.poll() is not None:
                found = True
                break
            time.sleep(0.2)
        if proc.poll() is None:
            proc.terminate()
        try:
            proc.wait(timeout=15)
        except subprocess.TimeoutExpired:
            proc.kill()
            proc.wait(timeout=10)
        if not found:
            raise RuntimeError(f"no [BENCH] line within 240 s (exit {proc.returncode})")
    stdout = stdout_path.read_text(errors="replace")
    m = BENCH.search(stdout)
    if not m:
        raise RuntimeError(f"no [BENCH] line (exit {proc.returncode})\n{stdout[-2000:]}")
    totals = TOTAL.search(stdout)
    native = int(totals.group(1)) if totals else -1
    interp = int(totals.group(2)) if totals else -1
    return {
        "exit": proc.returncode,
        "bench_frames": int(m.group(3)),
        "wall_ms": float(m.group(4)),
        "guest_work_ms": float(m.group(5)),
        "pacer_ms": float(m.group(6)),
        "canonical_ms": float(m.group(7)),
        "native_insns": native,
        "interp_insns": interp,
        "wall_s": round(time.monotonic() - start, 3),
        "binary_sha256": sha(exe),
    }


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--baseline-exe", required=True)
    ap.add_argument("--baseline-root", required=True)
    ap.add_argument("--candidate-exe", required=True)
    ap.add_argument("--candidate-root", required=True)
    ap.add_argument("--disc", required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--window", type=int, default=600)
    ap.add_argument("--runs", type=int, default=3)
    args = ap.parse_args()

    out = Path(args.out)
    if out.exists():
        shutil.rmtree(out)
    out.mkdir(parents=True)
    saves = out / "saves"
    saves.mkdir()
    src = Path(__file__).resolve().parents[1] / "saves" / "openbios"
    for card in ("card1.mcd", "card2.mcd"):
        candidate = src.parent / card
        if candidate.exists():
            shutil.copyfile(candidate, saves / card)
    receipts = []
    disc = Path(args.disc).resolve()
    for i in range(args.runs):
        for label, exe, root in (("baseline", Path(args.baseline_exe).resolve(), Path(args.baseline_root).resolve()),
                                 ("candidate", Path(args.candidate_exe).resolve(), Path(args.candidate_root).resolve())):
            logdir = out / f"{i + 1:02d}-{label}"
            logdir.mkdir()
            record = run(exe, root, disc, saves.resolve(), args.window, logdir)
            record.update(run=i + 1, label=label)
            receipts.append(record)
            print(json.dumps(record), flush=True)
    (out / "receipts.json").write_text(json.dumps(receipts, indent=2) + "\n")
    for label in ("baseline", "candidate"):
        rows = [r for r in receipts if r["label"] == label]
        med = lambda key: sorted(r[key] for r in rows)[len(rows) // 2]
        p99 = lambda key: sorted(r[key] for r in rows)[-1]
        print(f"{label}: wall_ms median={med('wall_ms'):.1f} p99={p99('wall_ms'):.1f} "
              f"guest_work_ms median={med('guest_work_ms'):.1f} "
              f"p99={p99('guest_work_ms'):.1f} native={med('native_insns')}")


if __name__ == "__main__":
    sys.exit(main())
