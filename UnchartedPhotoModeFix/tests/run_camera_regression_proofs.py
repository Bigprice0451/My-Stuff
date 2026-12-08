"""Prove the offline suites reject known camera regressions.

Mutations exist only in a private build-directory copy, never installed source.
The supported game image is read as instruction evidence; no game is launched.
Run the normal action/interaction suites first. A crash is NOT a passing proof:
each mutant must fail at the intended assertion with exit code 1.
"""
import argparse
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import tempfile


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--compiler', default='x86_64-w64-mingw32-clang++')
    parser.add_argument('--game', type=Path, default=Path(r'Z:\SteamLibrary\steamapps\common\Uncharted Legacy of Thieves Collection\tll.exe'))
    args = parser.parse_args()
    root = Path(__file__).resolve().parents[1]
    build = (root / 'build').resolve()
    build.mkdir(exist_ok=True)
    game_hash = hashlib.file_digest(args.game.open('rb'), 'sha256').hexdigest()
    if game_hash != 'd6aeafb1ad7ec428cc0b4849fd45b0dfb1349e00142b7911d63b407aa4c1a73a':
        raise ValueError('Unsupported game instruction fixture')
    mutations = [
        ('phone_profile_crops_character', 'interaction_camera.hpp',
         '{{-.3587935f,.9617292f,-1.2115831f,1},{-.3587935f,.9617292f,0,1}}',
         '{{-.71351f,.90611f,-.96811f,1},{-.71351f,.90611f,0,1}}',
         'interaction', 'phone profile does not match recorded correction'),
        ('retired_inspection_selected', 'interaction_camera.hpp',
         'const bool script=state==0x25D76468;',
         'if(state==0xA92FAAF1){out.kind=Kind::lever;return same_owner();} const bool script=state==0x25D76468;',
         'interaction', 'retired inspection state retains native view'),
        ('map_transition_too_fast', 'compact_interaction_camera.hpp',
         'enabled?.40f:.55f',
         'enabled?.25f:.40f',
         'interaction', 'map entry still moves too sharply'),
        ('address_keyed_interactions', 'native_interaction_camera.hpp',
         'std::memcpy(&key.settings,p+0x11C,4);return key;',
         'std::memcpy(&key.settings,p+0x11C,4);key.generation^=static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(camera)>>4);return key;',
         'interaction', 'candidate viewing ray lost coherent scale'),
        ('null_collision_focus', 'native_interaction_camera.hpp',
         'if(!ready()||!camera||!output)return;\n        std::lock_guard guard(focus_mutex_);',
         'if(!ready()||!camera||!output||!back)return;\n        std::lock_guard guard(focus_mutex_);',
         'interaction', 'null-direction collision focus disagrees with rendered focus'),
        ('worker_local_focus', 'native_interaction_camera.hpp',
         'auto &slots=focus_slots_;', 'auto &slots=legacy_worker_focus();',
         'interaction', 'worker handoff restarted phone camera transition'),
        ('worker_local_curve', 'native_interaction_camera.hpp',
         'auto &locals=curve_slots_;', 'auto &locals=legacy_worker_curve();',
         'interaction', 'worker handoff restarted indoor lever camera'),
        ('worker_local_pose', 'native_interaction_camera.hpp',
         'auto &slots=pose_slots_;', 'static thread_local decltype(pose_slots_) slots;',
         'interaction', 'worker handoff restarted authored lever camera'),
        ('worker_local_ledge_entry', 'native_lockpick_camera.hpp',
         'Entries &entries() noexcept {return entries_;}',
         'Entries &entries() noexcept {static thread_local Entries value;return value;}',
         'action', 'worker handoff lost recorded ledge entry correction'),
        ('ledge_entry_correction_missing', 'ledge_entry_camera.hpp',
         'target_=wrap(facing+pi-native);calibrated_=true;', 'target_=0;calibrated_=true;',
         'action', 'recorded entry'),
    ]
    evidence = []
    for name, header, old, new, suite, expected in mutations:
        sandbox = Path(tempfile.mkdtemp(prefix='regression-proof-', dir=build)).resolve()
        try:
            shutil.copytree(root / 'src', sandbox / 'src')
            shutil.copytree(root / 'tests', sandbox / 'tests', ignore=shutil.ignore_patterns('__pycache__'))
            file = sandbox / 'src' / header
            source = file.read_text(encoding='utf-8')
            if source.count(old) != 1:
                raise ValueError(f'{name}: production contract changed; review this mutation')
            source = source.replace(old, new)
            if name in ('worker_local_focus', 'worker_local_curve'):
                # A TLS variable inside the templated adjustment method would
                # wrongly split state by lambda type too. Reproduce the former
                # non-template accessor, isolating ONLY worker ownership.
                adapter = name.removeprefix('worker_local_')
                marker = 'std::mutex focus_mutex_,curve_mutex_,pose_mutex_;'
                if source.count(marker) != 1:
                    raise ValueError('Shared state declaration changed; review TLS proof')
                helper = (f'decltype({adapter}_slots_) &legacy_worker_{adapter}() noexcept '
                          f'{{static thread_local decltype({adapter}_slots_) value;return value;}}')
                source = source.replace(marker, marker+'\n    '+helper)
            file.write_text(source, encoding='utf-8')
            exe = sandbox / 'proof.exe'
            command = [args.compiler, '-std=c++20', '-O2', '-Wall', '-Wextra', '-Wpedantic', '-static',
                '-I', str(root.parent / 'UnchartedChloeGear/third_party/minhook-1.3.4/include'),
                str(sandbox / 'tests' / f'{suite}_camera_tests.cpp')]
            if suite == 'action':
                command.append(str(sandbox / 'src/native_ledge_damp_hook.S'))
            subprocess.run(command + ['-o', str(exe)], check=True, capture_output=True, text=True)
            result = subprocess.run([str(exe), 'normal', str(args.game)], capture_output=True, text=True, timeout=60)
            detail = (result.stdout + result.stderr).strip()
            if result.returncode != 1 or expected not in detail:
                raise RuntimeError(f'{name}: expected assertion was not reached ({result.returncode}): {detail}')
            evidence.append(dict(regression=name, rejected=True, assertion=detail))
            print(f'{name}: correctly rejected ({detail})', flush=True)
        finally:
            # Delete only our newly allocated, direct child of build, never an
            # argument supplied by a caller or a resolved link outside it.
            if sandbox.parent != build or sandbox.is_symlink() or sandbox.resolve().parent != build:
                raise RuntimeError('Unsafe regression-fixture cleanup path')
            shutil.rmtree(sandbox)
    (build / 'camera-regression-proofs.json').write_text(json.dumps(dict(game_sha256=game_hash,
        proofs=evidence, limitation='Offline instruction/contract replay, not the live world collision mesh.'), indent=2)+'\n')


if __name__ == '__main__':
    main()
