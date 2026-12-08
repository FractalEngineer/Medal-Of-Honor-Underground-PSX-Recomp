"""Compare synthetic mouse-event-to-Swap latency with copied SP saves.

Run baseline/preview serially using the same build-release executable. This
measures a stamped input reaching a submitted image, not physical display scanout.
"""
import argparse
import json
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import time

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'vr/tools'))
import inspect_weapon_sets as native
import probe_p38_headset as shared


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('out', type=Path)
    parser.add_argument('--slot', type=int, default=1, choices=range(12))
    parser.add_argument('--preview', action='store_true')
    parser.add_argument('--verify', action='store_true')
    parser.add_argument('--samples', type=int, default=120)
    args = parser.parse_args()
    if native.game_pids():
        raise RuntimeError('Another game is running; leave it untouched')
    out = args.out.resolve()
    out.mkdir(parents=True, exist_ok=False)
    saves = out / 'saves/openbios'
    saves.mkdir(parents=True)
    sources = sorted((ROOT / 'saves/openbios').glob(f'*slot{args.slot:02}.*'))
    if sorted(p.suffix for p in sources) != ['.pst', '.thumb']:
        raise RuntimeError('Missing save fixture')
    hashes = {str(p): native.digest(p) for p in sources}
    for p in sources:
        shutil.copyfile(p, saves / p.name)
    preferences = shared.hash_existing(shared.preference_paths())
    exe = ROOT / 'build-release/Medal_of_Honor_Underground_Recompiled.exe'
    env = shared.clean_environment(os.environ)
    env.update(SDL_AUDIODRIVER='dummy', PSX_LOAD_SLOT='-1', PSX_OPENXR_ENABLE='0',
               PSX_DYNRES='0', PSX_INTERNAL_RESOLUTION='960', PSX_VSYNC='0',
               PSX_PRESENT_IMAGE_RING='0', PSX_INPUT_VIEW_TRACE='1',
               PSX_RENDER_PASS_VERIFY='1' if args.verify else '0',
               MOHU_MKB_FRESH_VIEW='1' if args.preview else '0', MOHU_MKB_FRESH_PROBE='0')
    receipt = dict(complete=False, preview=args.preview, verify=args.verify, slot=args.slot,
                   binary_sha256=native.digest(exe), source_hashes=hashes,
                   environment={k:v for k,v in env.items() if k.startswith(('PSX_', 'MOHU_'))})

    def pose():
        player = int.from_bytes(native.read(0x800AA17C, 4), 'little')
        if not 0x800B0000 <= player <= 0x801FC000:
            raise RuntimeError('Unsupported player fixture')
        data = native.read(player, 0x500)
        return dict(player=hex(player), angles=list(struct.unpack_from('<2i', data, 0x23C)),
                    position=list(struct.unpack_from('<3i', data, 0x220)),
                    weapon=data[0x3FC+93])

    def counters():
        return {r['name']:r['count'] for r in native.command('mod_counters')['counters']}

    def screenshot(name):
        seq = native.command('present_shot', path=str(out/name))['seq']
        deadline = time.monotonic() + 5
        while time.monotonic() < deadline:
            done = native.command('present_shot_seq')
            if done['seq'] != seq:
                if not done['wrote']: raise RuntimeError('Present screenshot failed')
                return
            time.sleep(.01)
        raise TimeoutError('Present screenshot timed out')

    with (out/'stdout.log').open('w') as so, (out/'stderr.log').open('w') as se:
        proc = subprocess.Popen([str(exe), '--no-launcher', '--hidden-window',
            '--game', str(ROOT/'game.toml'), '--disc',
            str(ROOT/'Medal of Honor - Underground/Medal of Honor - Underground (USA).cue'),
            '--memcard-dir', str(out/'saves'), '--debug-port', '4372'],
            cwd=out, env=env, stdout=so, stderr=se, creationflags=subprocess.CREATE_NO_WINDOW)
        try:
            shared.wait_for_ping(proc)
            native.require_debugger_owner(proc.pid)
            receipt['load'] = native.load(args.slot)
            native.command('clear_input')
            native.command('set_input', layer='host', buttons=0xffff, pad_type=1,
                           lx=128, ly=128, rx=128, ry=128)
            native.command('mod_cmd', name='mohu.mkb.test', args='motion 0 0')
            native.frames(4)
            native.command('mod_cmd', name='mohu.mkb.test', args='select 2')
            native.frames(120)
            receipt['start_pose'] = pose()
            receipt['display_timing'] = native.command('display_timing')
            screenshot('before.png')
            time.sleep(1)
            before = counters()
            tick0 = int.from_bytes(native.read(0x80031A6C, 4), 'little')
            start = time.perf_counter()
            for i in range(args.samples):
                response = native.command('mod_cmd', name='mohu.mkb.test',
                                          args=f'event {8 if i % 2 == 0 else -8} 0')
                if response['result'] != 1:
                    raise RuntimeError('Synthetic event queue overflow')
                time.sleep([.041, .073, .049, .061, .087][i % 5])
            time.sleep(.1)
            elapsed = time.perf_counter() - start
            tick1 = int.from_bytes(native.read(0x80031A6C, 4), 'little')
            after = counters()
            receipt['window'] = dict(seconds=elapsed, vblanks=(tick1-tick0) & 0xffffffff,
                vblank_hz=((tick1-tick0) & 0xffffffff)/elapsed,
                counters={k: v-before.get(k,0) for k,v in after.items()})
            receipt['input_view_latency'] = native.command('input_view_latency')['trace']
            receipt['end_pose'] = pose()
            receipt['render_pass_stats'] = native.command('render_pass_stats')
            receipt['stereo_stats'] = native.command('stereo_stats')
            screenshot('after.png')
            native.command('mod_cmd', name='mohu.mkb.test', args='release')
            native.frames(6)
            receipt['released_stereo_stats'] = native.command('stereo_stats')
            receipt['complete'] = True
        except Exception as exc:
            receipt['error'] = f'{type(exc).__name__}: {exc}'
            raise
        finally:
            if proc.poll() is None:
                try: native.command('quit')
                except Exception: proc.terminate()
            proc.wait(timeout=15)
            receipt.update(exit_code=proc.returncode,
                source_saves_unchanged=all(native.digest(Path(p)) == h for p,h in hashes.items()),
                preferences_unchanged=shared.hash_existing(shared.preference_paths()) == preferences,
                remaining_game_pids=native.game_pids())
            (out/'receipt.json').write_text(json.dumps(receipt,indent=2)+'\n')
    print(json.dumps(receipt['window']))


if __name__ == '__main__':
    main()
