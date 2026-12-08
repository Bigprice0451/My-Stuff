"""U4 shadow evidence: settings, native descriptors and actual depth resources.

Only used after the recorder verifies the exact U4 executable and loaded addon.
No remote writes, GPU readbacks, hooks, suspension or injected engine calls.
"""
import struct
from native_timing_capture import telemetry_export

LIMITATION = ("Native descriptors are requested dimensions, not pixel quality. Depth resources are actual "
              "D3D allocations but include non-shadow uses; they are not attributed to character self-shadows "
              "or cast shadows. Samples are bounded at 1 Hz; transient resources can be missed. "
              "Cascade bindings count command recording, not GPU completion or a visual improvement. "
              "Toggle state alone is not activation proof. Missing/racing reads remain unavailable.")


def pointer(value):
    return 0x10000 <= value < 0x7fffffffffff and value % 8 == 0


def native_descriptors(read, base):
    """SHA-pinned U4 table used by the native shadow allocator (types 24..33).

    A per-sample read budget caps memory traffic at 512 KiB and node walks at 32.
    Owner/node/entry data is rechecked. Cycles and loading races are explicit gaps.
    """
    budget = 512 * 1024
    def bounded(address, size):
        nonlocal budget
        if size < 0 or size > budget:
            raise ValueError("Shadow descriptor read budget exceeded")
        budget -= size
        value = read(address, size)
        if len(value) != size:
            raise ValueError("Short shadow descriptor read")
        return value
    def u64(address):
        return struct.unpack('<Q', bounded(address, 8))[0]
    ceiling = struct.unpack('<I', bounded(base+0x64df67c, 4))[0]
    chunk = struct.unpack('<I', bounded(base+0x34b5d5c, 4))[0]
    rows, nodes = [], 0
    for table in range(4):
        owner = u64(base+0x64df5f8+table*8)
        if not owner:
            continue
        if not pointer(owner):
            raise ValueError('Invalid U4 shadow table owner')
        node = u64(owner+0x30)
        first, seen = node, set()
        while node:
            nodes += 1
            if not pointer(node) or node in seen or nodes > 32:
                raise ValueError('Shadow descriptor list is invalid, cyclic or exceeds 32 nodes')
            seen.add(node)
            header = bounded(node, 0x38)
            count = struct.unpack_from('<I', header)[0]
            entries = struct.unpack_from('<Q', header, 0x18)[0]
            following = struct.unpack_from('<Q', header, 0x30)[0]
            if count > 2048 or (count and not pointer(entries)):
                raise ValueError('Shadow descriptor count/pointer exceeds supported bounds')
            raw = bounded(entries, count*0x40) if count else b''
            if header != bounded(node, 0x38):
                raise ValueError('Shadow descriptor owner changed during read')
            for i in range(count):
                value = struct.unpack_from('<8I', raw, i*0x40)
                if value[1] == 1 and 24 <= value[2] <= 33:
                    if not (1 <= value[3] <= 16384 and 1 <= value[4] <= 16384):
                        raise ValueError('Shadow descriptor dimensions invalid')
                    if raw[i*0x40:i*0x40+32] != bounded(entries+i*0x40, 32):
                        raise ValueError('Shadow descriptor changed during read')
                    rows.append(dict(table=table, type=value[2], width=value[3], height=value[4],
                                     depth_or_layers=value[5], levels=value[6], format=value[7]))
            node = following
        if owner != u64(base+0x64df5f8+table*8) or first != u64(owner+0x30):
            raise ValueError('Shadow table changed during read')
    return dict(status='observed' if rows else 'unavailable', descriptors=rows,
                engine_shadow_ceiling=ceiling, previous_pool_chunk_bytes=chunk,
                bytes_read=512*1024-budget)


class ShadowTelemetry:
    def __init__(self, process, addon_base, addon_bytes):
        self.read = process.read
        offset = telemetry_export(addon_bytes, b'ChloeShadowTelemetry')
        self.address = addon_base+offset if offset is not None else 0

    def sample(self):
        if not self.address:
            return dict(status='unavailable', reason='This addon has no shadow-resource telemetry export')
        header = self.read(self.address, 64)
        magic, version, size, row_size, count, flags, _, changes, overflow = struct.unpack_from('<Q6I2Q', header)
        if (magic, version, size, row_size, count) != (0x3157444853484343, 1, 64, 64, 512):
            raise ValueError('Unsupported shadow telemetry layout')
        data = self.read(self.address+64, count*row_size)
        rows, rejected = [], 0
        for index in range(count):
            seq, device, handle, qpc, w, h, fmt, layers, levels, samples, active, _ = struct.unpack_from('<4Q8I', data, index*64)
            if not active:
                continue
            again = struct.unpack('<Q', self.read(self.address+64+index*64, 8))[0]
            if seq % 2 or seq != again:
                rejected += 1
                continue
            if active != 1 or not handle or not (1 <= w <= 16384 and 1 <= h <= 16384):
                raise ValueError('Invalid depth-resource telemetry row')
            rows.append(dict(device=hex(device), handle=hex(handle), created_qpc=qpc, width=w, height=h,
                             format=fmt, layers=layers, levels=levels, samples=samples))
        cascade_bindings, cascade_failures = struct.unpack_from('<2Q', header, 48)
        cascades = dict(status='observed', resolve_ready=bool(flags&8), penumbra_ready=bool(flags&16),
                        range_ready=bool(flags&32), recorded_replacement_bindings=cascade_bindings,
                        pipeline_failures=cascade_failures) if flags&64 else dict(status='unavailable', reason='Older addon')
        return dict(status='partial' if rejected or overflow else 'observed',
                    hooks_ready=bool(flags&1), environmental_enabled=bool(flags&2), character_enabled=bool(flags&4),
                    changes=changes, overflow=overflow, racing_rows=rejected, depth_resources=rows, cascade_control=cascades)


def sample_shadow_evidence(read, base, observer):
    result = dict(limitation=LIMITATION)
    for name, capture in (('native', lambda: native_descriptors(read, base)),
                          ('resources', observer.sample)):
        try:
            result[name] = capture()
        except (OSError, ValueError, struct.error) as error:
            result[name] = dict(status='unavailable', reason=str(error))
    return result
