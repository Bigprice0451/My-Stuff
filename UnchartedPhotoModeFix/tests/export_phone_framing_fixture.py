"""Calibrate phone-photo translation from the user's recorded before/held views.

The old build's profile is historical evidence, not another runtime default.
Undo the observed pan before converting the requested displacement to the
entry actor basis. Native direction, collision and pan remain unmodified.
"""
import argparse
import hashlib
import json
import math
from pathlib import Path
import struct


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--recordings-directory', type=Path,
                        default=Path(__file__).resolve().parents[2] / 'Verification/Chloe Recorder')
    args = parser.parse_args()
    path = args.recordings_directory / 'capture-20260921-084941-413-60921d.json'
    raw = path.read_bytes()
    digest = hashlib.sha256(raw).hexdigest()
    if digest != '1eb78acd39f15d28916dbcac42782a98b022111cb2ff51d650f750f241f56d51':
        raise ValueError('Phone reference capture changed')
    capture = json.loads(raw)
    if capture['addon_sha256'] != '7c5045abeb394fe2faa2451ded212c6401a0b83c32de875be981216a78514314':
        raise ValueError('Wrong source profile')

    def state(row):
        return row['camera_snapshot']['state']

    def phase(row):
        return next((i['normalized_phase'] for layer in state(row)['interaction']['animation']['layers']
                     if layer['enabled'] and layer['layer_sid'] == '0x7339d08c'
                     for i in layer.get('instances', []) if i['resource_keys'][0] == '0x5220c894'), 0)

    def back(row):
        controller = next(c for c in state(row)['controllers'] if c['settings_sid'] == '0x4d6f85de')
        return struct.unpack_from('<4f', bytes.fromhex(controller['strafe_state_prefix_hex']), 0x330-0x220)

    rows = capture['samples']
    entry = next(r for r in rows if not state(r)['photo_mode'] and .12 <= phase(r) < .86)
    before = min(rows, key=lambda r: abs(r['seconds']-7.7))
    held = min(rows, key=lambda r: abs(r['seconds']-15.5))
    if state(before)['photo_mode'] or not state(held)['photo_mode'] or not .12 <= phase(before) < .86:
        raise ValueError('Expected active phone animation followed by held Photo Mode view')
    root = state(entry)['chloe']['object_to_world']
    if any(state(row)['chloe']['object_to_world'] != root for row in (before, held)):
        raise ValueError('Actor moved between calibration views')
    old = [-.71351, .90611, -.96811]
    delta = [x-y for x, y in zip(state(held)['camera']['position'], state(before)['camera']['position'])]
    yaw = math.atan2(back(before)[0], back(before)[2])-math.atan2(back(entry)[0], back(entry)[2])
    c, s = math.cos(yaw), math.sin(yaw)
    unpanned = [c*delta[0]-s*delta[2], delta[1], s*delta[0]+c*delta[2]]
    correction = [sum(unpanned[j]*root[i+j] for j in range(3)) for i in (0, 4, 8)]
    profile = [x+y for x, y in zip(old, correction)]
    lines = ['#pragma once', '#include <array>', 'namespace phone_framing_fixture {',
             f'// {path.name}; SHA256 {digest}',
             f'// Entry {entry["seconds"]}s; before {before["seconds"]}s; held {held["seconds"]}s.',
             '// Position calibration only; does not simulate native world collision.']
    values = dict(root=root, entry_back=back(entry), observed_back=back(before),
                  observed_eye=state(before)['camera']['position']+[1],
                  desired_eye=state(held)['camera']['position']+[1], old_profile=old+[1],
                  corrected_profile=profile+[1])
    for name, numbers in values.items():
        lines.append(f'inline constexpr std::array<float,{len(numbers)}> {name}' +
                     '{'+','.join(f'{x:.9e}f' for x in numbers)+'};')
    lines.append('}')
    Path(__file__).with_name('phone_framing_fixture.hpp').write_text('\n'.join(lines)+'\n', encoding='utf-8')
    print('Corrected entry profile:', ', '.join(f'{x:.7f}' for x in profile))


if __name__ == '__main__':
    main()
