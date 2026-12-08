"""Read-only, bounded gameplay sampler. No input injection or process suspension.

Native simulation deltas are NOT PresentMon frame times. Use them to correlate
transition stalls with CPU/page faults and camera work; user-visible FPS remains
separate evidence. Layout offsets are compiler-derived for sealed 4D2A/D83C.
--system-counters adds PDH GPU utilization and per-thread CPU at 5 Hz. It does
not acquire thread contexts, suspend threads, inject code or change the game.
"""
import argparse
import ctypes as ct
from ctypes import wintypes as wt
from datetime import datetime, timezone
import hashlib
import json
import math
from pathlib import Path
import re
import struct
import sys
import time

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "PoseLibrary"))
from read_photo_runtime import ReadProcess, executable_sections, header_matches, sha
from read_native_pose_state import GAME, SnapshotError
from recorder_game import identify, UnavailableTimings, U4_LIMITATION, u4_image_quality

PROFILES = {
    "bdee93ca8d1de9d7099bffa301c4fdf64824c4b3c5f407bb1859ee1804691895": "2026-09-26-BDEE93-U4-Cascades-Render-Scale",
    "f99f2704de14ca8b9360c59fd6b30c840b2721e8f4a8d29669d6b23ce8b49f70": "2026-09-26-F99F27-Optional-DLSS5-U4-Shadow-Telemetry",
    "0608a9d56aae6a58905ee173494a61c8c0a12d29d709159a17d51515a02e16fa": "2026-09-26-0608A9-U4-AA-Shadows-Recorder-Candidate",
    "c4eb6ab487716ff70cadc4175053251d2c3e5245c7f146265350c7c81b92bbf5": "2026-09-26-C4EB6A-U4-AA-Recorder-Candidate",
    "13a48e4949fb291dd72813fa94670343f982a22f9825b4f3bd1d86fe84cf2e59": "2026-09-23-13A48E-Public-Combined-Release-Defaults",
    "9011ef3d04f2a9c97f9eae9d54b69224899fb72c103becf26ba7e3cd515fec69": "2026-09-23-9011EF-Public-Combined-Auto-Return",
    "7cf40d7ff366c8eb87ee356572ea3cec0f3b4d296994a5e0bb477b0c0e3e6f68": "2026-09-23-7CF40D-Public-Combined-Hip-Rotation",
    "8005aaf7c7d4bf256f973f45c35da752a31e9a6ce980e957886bad756efb065d": "2026-09-23-8005AA-Public-Combined-Camera-Gear-Hands",
    "017c3a3300fc1c437381fcc2753d14a06cc8b9df7470f27fda0a56ccc0f53094": "2026-09-22-017C3A-Public-Combined-Navigation",
    "5ec157493f186933087cccd962a04abec4f6cdcfc144c6fe04f7598df747e5b7": "2026-09-22-5EC157-Public-Combined-Labels",
    "92b4e360fdee760e3ec79b027ee0cea021548ac749eb925501b9015153d5f652": "2026-09-22-92B4E3-Public-Combined-Hands-Menu",
    "9d9e8d0a54c35b85c856ae653d83a0be1d9ae732aad993751614ea335b9b5110": "2026-09-22-Personal-Sari-Camera-Repair",
    "b87b28062c333da0b8015c5fa426abdac86093487c110e620424c45e409753d7": "2026-09-22-Personal-Sign-Traversal",
    "7dd931180923542afa056c69cac06c893a7b5e9e68506ca3340fc0ef6367cbb5": "2026-09-22-Public-Sign-Traversal",
    "ac2cb5012dc80d67011e6683550ce34d675a446e0593fe77eb850ef0f7fd9bfa": "2026-09-21-AC2CB5-Personal-Chapter2-Hands",
    "217cb8c14a1c15136d31a6ff4615bc8f6c190e4321c07627c098ffc428b1aad6": "2026-09-21-217CB8-Public-Chapter2-Hands",
    "260b21568d41cf5b679ea79ea646cd03804fc1350b585f2907df46291ab2611e": "2026-09-21-260B21-Public-Native-Inspection",
    "26e4a6df5327c8709d92f5572ed4db1df4d3cad51c5213e006fe3e8ff9193719": "2026-09-21-26E4A6-Personal-Native-Inspection",
    "a16037dcce26707b27e61a6c74fb6ec84d725e3f10e10d637c95004d9e719b2c": "2026-09-21-A16037-Personal-Chapter2-Camera",
    "96e279b09883dc4fedebb7db9fe2f11b28fec1d3865674c5be0c7487c11e6b16": "2026-09-21-96E279-Public-Chapter2-Camera",
    "d2a31d3a59bfa1b5343e1407dfc3c18687b4e5db8c8baec2b29a253b3eb4f655": "2026-09-21-D2A31D-Personal-Phone-Framing",
    "a6127201dd65dcc6dc1482b4a2c147d078df8b4d716a1082e954dc89e75d84ed": "2026-09-21-A61272-Public-Phone-Framing",
    "7c5045abeb394fe2faa2451ded212c6401a0b83c32de875be981216a78514314": "2026-09-21-7C5045-Personal-Native-Crouch",
    "40a536d0415ce8a887b364d9d72428277e1433c3b734d5fab420fc45d86a2a9a": "2026-09-21-40A536-Public-Native-Crouch",
    "4d2b4722b279a8d6d20d46ecdaf0fae0dcbccbe31bd23296e06210ef4bbf5cc2": "2026-09-21-4D2B47-Personal-Map-Smoothing-Inspection-Route",
    "ad5dc0d8eb464a2a4612d9465d9061a85c07cea9d832f9f70abdb48927e8bff6": "2026-09-21-AD5DC0-Public-Map-Smoothing-Inspection-Route",
    "216b03d7bfb5696ab74f58c57d3e4a10f1e4aba45fa7a740eeda1bcf3dcfb332": "2026-09-21-216B03-Personal-Low-Crouch-Inspection",
    "75d8187e1694652748e0acd36dbc8f8ef52e5c290baf50674c9483f4679631df": "2026-09-21-75D818-Public-Low-Crouch-Inspection",
    "4a29cf22f4b2c7004cbb160031d463a2998188e9a63122c7351304ebbe8bc41b": "2026-09-21-4A29CF-Personal-Compact-Interaction",
    "e0bd18d74ce917bed3cef3b6d4de4e985897549826c53a1ccf8303634a37662d": "2026-09-21-E0BD18-Public-Compact-Interaction",
    "bb9c848550a3a86de4e2763b901a96786badd5a246b3d3f5dec46f96c77670fd": "2026-09-21-BB9C84-Personal-Camera-Worker-State",
    "9060be2c4706c9629aebd906f23d3aa06ee216250256b403261006d9d7ef0854": "2026-09-21-9060BE-Public-Camera-Worker-State",
    "c21542b1a8270bfde89046caaa8ef6f745cce836b4c97c4a4b9de854efcb4a65": "2026-09-21-C21542-Camera-Collision-Entry-Phone",
    "f849b962b3cb94a385186263d2227f0eed43357eca6fc1f467d31d35cb316943": "2026-09-21-F849B9-Public-Camera-Collision-Entry-Phone",
    "c1fa8e928d0eddd54d7acbba3bb61e305f0fcd4557b0c38ee4fe3897cc70efae": "2026-09-20-C1FA8E-Map-Pickup-Stability",
    "47f3abff5d02fbea7ed30a5035c72d253802424b6972ff4720b4954f0edb7a25": "2026-09-20-47F3AB-Public-Map-Pickup-Stability",
    "99bee3a76a4fae78b9290ab36eb600eca76375529c0c35924e8639a1d97a35c3": "2026-09-20-99BEE3-Public-Interaction-Cameras",
    "b32bb7af57964631a04fe675b6d2c563299bdba736a0eb8b9758ed9b5308520c": "2026-09-20-B32BB7-Interaction-Cameras",
    "c4f13223189e902553e4e992117b96f7d0e5c5a49e263be643e84d35b0142442": "2026-09-20-C4F132-Shader-Interaction-Recorder",
    "2ac5b9db47cb07dde9e46dc86ac71025729da473582081e3f42d0443fc29523d": "2026-09-20-2AC5B9-Public-Shader-Recorder",
    "153339be7e4cdad30ff79914b1ac2f4ba38fdf53a4dcbe88809fdd14ab4631ee": "2026-09-20-153339-Recorder-Compatible",
    "b1da438626ec5a0d4caf985123323d009bbb98e62fb9ccedf0fc421de205148e": "2026-09-20-b1da43-Recorder-Compatible",
    "efcddaef88f6167742c4d4ef9b6c86f6a20c2915430eeca8a735374c00bdab55": "2026-09-11_EFCD-Reattach-Owner-Wait-Source",
    "246acdc36792556b0d282ec4ed5f2fa3001e4c6ca4350a0b322f8dfe99934620": "2026-09-11_246A-Pose-Performance-Source",
    "cdc2493333e85deff3acf9233189cdf52c5b5fbdcb159c3193aef50a680f64bf": "2026-09-11_CDC2-Accessory-Follow-Source",
    "dee90d7bcb36d1564169b2ab2c0d1fcc3f72caa5d6bfa6352ff369460356c156": "2026-09-11_DEE9-Accessory-Lock-Repair-Source",
    "b1bb8113616e0556db0a431c621b8b813d1f4eec20d5ccbd16a705c1ac9334a3": "2026-09-10_B1BB-Hud-Aim-Lifetime-Source",
    "c80e844de19b55d361a187eaed70f3edf38a301189be639a144fca3bb9c8374f": "2026-09-10_C80E-Hud-Retained-Alpha-Source",
    "2829054e677d03585b0b962b15744728d1b2f3bbde52d02093bca3e5590a63d4": "2026-09-10_2829-Hud-Slider-Optimization-Source",
    "c6507e520b3e0b75ae4f415224b28049c08f623a1a6b68e243e55fdda2e59044": "2026-09-10_C650-Aiming-Repair-Source",
    "57392f135fef4d6d73e2188942b147367a053bdfe22b8386af8700c1d21cb5b2": "2026-09-10_5739-Aiming-Comfort-Source",
    "c30a7fff5f4cbef916b9a91a3034d83a5f8bbc4aeb1ed2ebe64b27676b2fedcb": "2026-09-10_C30A-Chloe-Model-Detail-Source",
    "66066c4e30b772888d7ffed9152ce2645fdaf921267670789bec914c04b1be3d": "2026-09-10_6606-Aiming-Sensitivity-Source",
    "d5ace33506c45a7cc4f4e1ec159bfa4093cdc23364af4cab65ff4c183708a925": "2026-09-10_D5AC-Camera-Mapping-Fix-Source-v2",
    "73f8a6863d2abecf5002af65179e1ef3c340f7ff4d600abeb9cb7e0022eaf7e3": "2026-09-10_73F8-Recorder-Timing-Source",
    "4d2adf7f8e09639888fb1f2ba7764ca7fe236ede9bae604953c2060e9dbd151d": "2026-09-10_4D2A-Reference-Pan-Source",
    "d83c419b07cc37d560e5c2cd007afbe3aa1a09950259dc1b7e1f233a1983f9c7": "2026-09-10_D83C-Accessory-Idle-Source",
}


class MemoryCounters(ct.Structure):
    _fields_ = [("size", wt.DWORD), ("faults", wt.DWORD)] + [
        (name, ct.c_size_t) for name in (
            "peak_working_set", "working_set", "peak_paged", "paged",
            "peak_nonpaged", "nonpaged", "pagefile", "peak_pagefile")]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("pid", type=int)
    parser.add_argument("output", type=Path)
    parser.add_argument("--game-exe", type=Path, default=GAME)
    parser.add_argument("--seconds", type=float, default=45)
    parser.add_argument("--system-counters", action="store_true")
    parser.add_argument("--ui", action="store_true", help="JSON-line events for the native recorder app")
    parser.add_argument("--require-detail", action="store_true")
    parser.add_argument("--presentmon", type=Path, help="Verified helper for actual presentation frame times")
    parser.add_argument("--start-delay", type=int, default=0, choices=range(0, 11))
    parser.add_argument("--cancel-file", type=Path)
    parser.add_argument("--video-tools", type=Path)
    parser.add_argument("--input-tools", type=Path, help="Native session-only input observer directory")
    parser.add_argument("--video-fps", type=int, choices=(30, 60), default=30)
    parser.add_argument("--visual-audit", action="store_true")
    parser.add_argument("--camera-trace", action=argparse.BooleanOptionalAction, default=True,
                        help="Record native camera coordinates and contributors at 50 Hz")
    args = parser.parse_args()
    if not 1 <= args.seconds <= 60:
        parser.error("Duration must be 1..60 seconds")
    output = args.output.resolve()
    output.relative_to(ROOT / "Verification")
    if args.cancel_file:
        args.cancel_file = args.cancel_file.resolve()
        args.cancel_file.relative_to(ROOT / "Verification")
    def emit(event, **fields):
        if args.ui:
            print(json.dumps(dict(event=event, **fields)), flush=True)
    def cancelled():
        return bool(args.cancel_file and args.cancel_file.exists())
    emit("preparing", message="Checking the selected game, telemetry and recording devices...")
    if output.exists():
        raise SnapshotError("Refusing to replace earlier evidence")
    game_path = args.game_exe.resolve()
    game = identify(game_path, GAME.parent, sha(game_path))
    camera_requested = args.camera_trace
    args.camera_trace = camera_requested and game.chloe_layout
    process = ReadProcess(args.pid, expected_game=game_path)
    counters = None
    presentation = None
    video = None
    timings = None
    shaders = None
    gpu = None
    inputs = None
    cloth = None
    try:
        modules = process.modules()
        game_base = next(base for path, base, _ in modules if path == game_path)
        if not header_matches(game_path.read_bytes(), process.read(game_base, 1024), game_base):
            raise SnapshotError("Loaded game differs from disk; restart the game before recording")
        if args.camera_trace:
            from camera_snapshot import verify_layout, sample as camera_sample
            verify_layout(process.read, game_base)
            # Validate the executable layout here, not transient scene state.
            # Loading/changing an outfit can temporarily unpublish the player.
            # The sampling loop records those gaps without blocking the take.
        addon, addon_base, _ = next(item for item in modules if item[0].name == "UnchartedPhotoModeFix.addon64")
        addon_sha = sha(addon)
        seal = ROOT / "Backups" / PROFILES[addon_sha] if addon_sha in PROFILES else None
        for _, rva, expected in executable_sections(addon.read_bytes(), addon_base):
            for offset in range(0, len(expected), 1024*1024):
                part = expected[offset:offset+1024*1024]
                if process.read(addon_base+rva+offset, len(part)) != part:
                    raise SnapshotError("Loaded code differs from selected build")
        # Resolve the map from the immutable seal, not an ongoing rebuild.
        maps = list(seal.rglob("UnchartedPhotoModeFix.map")) if seal else []
        if seal and len(maps) != 1:
            raise SnapshotError("Expected one sealed linker map")
        map_text = maps[0].read_text(encoding="utf-8") if maps else ""
        def symbol(name, optional=False):
            hits = re.findall(r"^([0-9a-fA-F]+)\s+[0-9a-fA-F]+\s+\d+\s+\(anonymous namespace\)::"+name+r"\s*$", map_text, re.M)
            if not hits and optional:return None
            if len(hits) != 1:
                raise SnapshotError("Missing/ambiguous symbol "+name)
            return addon_base+int(hits[0], 16)
        action = symbol("g_action_camera", optional=not bool(seal)) if game.chloe_layout else None
        hdr = symbol("g_hdr_highlights", optional=True) if game.chloe_layout else None
        from native_timing_capture import NativeTimings
        timing_error = None
        try:
            timings = NativeTimings(process, addon_base, map_text, addon.read_bytes())
        except (OSError, ValueError) as failure:
            timing_error = str(failure)
            timings = UnavailableTimings()
        from camera_switch_telemetry import CameraSwitchTelemetry
        switch_reader = None
        switch_error = None
        try:
            if game.chloe_layout:
                switch_reader = CameraSwitchTelemetry(process, addon_base, addon.read_bytes())
        except (OSError, ValueError) as failure:
            switch_error = str(failure)
        from shadow_telemetry import ShadowTelemetry, sample_shadow_evidence
        shadow_observer = ShadowTelemetry(process, addon_base, addon.read_bytes()) if not game.chloe_layout else None
        from shader_telemetry import ShaderTelemetry
        try:
            shaders = ShaderTelemetry(process, addon_base, addon.read_bytes())
        except (OSError, ValueError) as failure:
            shader_error = str(failure)
        if args.require_detail and not timings.available:
            raise SnapshotError("Detailed timing support is missing. Restart the game with the recorder-enabled add-on installed.")
        kernel = process.kernel
        kernel.GetProcessTimes.argtypes = [wt.HANDLE] + [ct.POINTER(wt.FILETIME)]*4
        kernel.GetTickCount64.restype = ct.c_ulonglong
        psapi = ct.WinDLL("psapi", use_last_error=True)
        psapi.GetProcessMemoryInfo.argtypes = [wt.HANDLE, ct.POINTER(MemoryCounters), wt.DWORD]
        def scalar(at, fmt):
            return struct.unpack(fmt, process.read(at, struct.calcsize(fmt)))[0]
        def native_delta():
            if not game.chloe_layout:
                return None
            manager = scalar(game_base+0x37E0250, "<Q")
            if manager != scalar(game_base+0x3FE1088, "<Q") or scalar(manager, "<Q") != game_base+0x28FB968:
                return None
            value = scalar(manager+0x80, "<f")
            return value if math.isfinite(value) else None
        result = dict(utc=datetime.now(timezone.utc).isoformat(), pid=args.pid,
                      game=game.name, game_executable=str(game_path), game_sha256=game.sha256,
                      addon_sha256=addon_sha, loaded_code_verified=True,
                      map_sha256=hashlib.sha256(maps[0].read_bytes()).hexdigest() if maps else None,
                      camera_layout_verified=bool(action),
                      note="Native deltas and render age are not measured presentation frame times.", samples=[])
        result['capabilities'] = dict(chloe_native_readers=game.chloe_layout,
            reason="Lost Legacy native readers available" if game.chloe_layout else U4_LIMITATION,
            timing_error=timing_error)
        result['camera_switch'] = dict(available=bool(switch_reader and switch_reader.available),
            reason=switch_error or 'Optional camera shortcut state; older addons remain supported')
        from recorder_clock import ticks, frequency
        from recorder_system import NvidiaCounters, process_io, foreground_pid
        gpu = NvidiaCounters()
        result.update(schema_version=2, qpc_frequency=frequency(), events=[],
                      camera_event_telemetry=game.chloe_layout and timings.available and timings.version >= 3,
                      visual_audit=args.visual_audit)
        if args.camera_trace:
            result["camera_trace"] = dict(schema_version=1, requested_rate=50,
                valid_samples=0, rejected_samples=0,
                units="metres; world Y up; FOV in degrees",
                limitation="Generation-checked observations, not an atomic engine snapshot. Contributors can blend. States shorter than a sample interval can be missed. Raw addresses are diagnostic identities only.")
        result["modules"] = [{"name": path.name, "sha256": sha(path)} for path, _, _ in modules
                             if path.suffix.lower() == ".addon64" or path.name.lower() in
                             ("dxgi.dll", "nvngx_dlss.dll", "tll.exe", "u4.exe", "winmm.dll",
                              "amd_fidelityfx_dx12.dll", "amd_fidelityfx_upscaler_dx12.dll", "fakenvapi.dll", "nvngx_dlssnr.dll")]
        if args.video_tools:
            from nvidia_video_capture import VideoCapture
            video = VideoCapture(args.video_tools, args.pid, output.with_suffix(".mp4"), args.video_fps,
                                 min(90, math.ceil(args.seconds)+20), args.visual_audit)
            video.prepare()
        if args.system_counters:
            from windows_performance_counters import WindowsCounters
            counters = WindowsCounters(args.pid)
            result["system_counters"] = "5 Hz utilization and cumulative thread CPU, not individual frame timings"
            result["thread_inventory"] = "Existing threads only, opened before capture; process CPU also includes later workers."
        for remaining in range(args.start_delay, 0, -1):
            emit("countdown", remaining=remaining)
            for _ in range(10):
                if cancelled():
                    emit("cancelled", message="Cancelled before recording.")
                    return 2
                time.sleep(.1)
        if cancelled():
            emit("cancelled", message="Cancelled before recording.")
            return 2
        # Warm the encoder before opening the measurement window. This keeps
        # device/shader/encoder startup out of the steady-state frame capture.
        if video:
            video.start()
        if timings.available:
            if shaders and shaders.available:
                try:
                    shaders.sample(baseline=True)
                except (OSError, ValueError) as failure:
                    shaders.errors.append(str(failure))
            timings.request(args.pid)
            result["native_timings"] = timings.metadata()
            result["timing_baseline"] = timings.sample()
        if args.presentmon:
            from presentmon_capture import Capture
            presentation = Capture(args.presentmon, args.pid, output.with_suffix(".frames.csv"), args.seconds)
            presentation.start()
        if args.input_tools:
            from input_telemetry import InputTelemetry
            try:
                inputs = InputTelemetry(args.input_tools, args.pid)
            except (OSError, ValueError, RuntimeError) as failure:
                result["input"] = dict(status="unavailable", error=str(failure))
        else:
            result["input"] = dict(status="not_requested", note="Use the normal recorder Start button to include input telemetry")
        from cloth_telemetry import ClothTelemetry
        try:
            if game.chloe_layout:
                cloth = ClothTelemetry(process.read, game_base)
                cloth.start()
            else:
                result["cloth"] = dict(status="unsupported_game", reason=U4_LIMITATION)
        except (OSError, ValueError) as failure:
            result["cloth"] = dict(status="unavailable", error=str(failure))
        result["utc"] = datetime.now(timezone.utc).isoformat()
        started = time.perf_counter()
        result["start_qpc"] = ticks()
        if not args.ui:
            print("Recording read-only transition samples for", args.seconds, "seconds", flush=True)
        emit("started", duration=args.seconds, detailed=timings.available, frame_times=bool(presentation),
             camera_trace=args.camera_trace)
        deadline = started
        next_progress = started
        error = None
        try:
            while time.perf_counter()-started < args.seconds:
                if cancelled():
                    error = "Recording stopped by user"
                    break
                now = time.perf_counter()
                sample_begin = ticks()
                state = process.read(action, 88) if action else None
                rendered = scalar(hdr+40, "<Q") if hdr else None
                row = dict(seconds=round(now-started, 5), native_delta=native_delta(),
                           photo=scalar(game_base+0x3EC258C, "B") if game.chloe_layout else None,
                           views=struct.unpack_from("<II", state, 44) if state else None,
                           activations=struct.unpack_from("<Q", state, 64)[0] if state else None,
                           evaluations=struct.unpack_from("<Q", state, 72)[0] if state else None,
                           settings=hex(struct.unpack_from("<I", state, 80)[0]) if state else None,
                           render_age_ms=kernel.GetTickCount64()-rendered if rendered else None)
                if switch_reader and switch_reader.available:
                    try:
                        row['camera_switch'] = switch_reader.sample()
                    except (OSError, ValueError) as failure:
                        row['camera_switch'] = dict(status='unavailable', reason=str(failure))
                if args.camera_trace:
                    camera_begin = ticks()
                    try:
                        row["camera_snapshot"] = dict(qpc_begin=camera_begin,
                            state=camera_sample(process.read, game_base, include_cast=len(result["samples"])%10==0), qpc_end=ticks())
                        result["camera_trace"]["valid_samples"] += 1
                    except (OSError, ValueError) as failure:
                        # A transient owner change must not discard the video or
                        # invent coordinates by repeating the previous sample.
                        row["camera_snapshot"] = dict(qpc_begin=camera_begin, qpc_end=ticks(),
                            error=str(failure))
                        result["camera_trace"]["rejected_samples"] += 1
                # CPU and working-set accounting at 5 Hz; no expensive thread stack walk.
                if len(result["samples"]) % 10 == 0:
                    if not game.chloe_layout:
                        try:
                            row["image_quality"] = u4_image_quality(process.read, game_base)
                        except (OSError, ValueError) as failure:
                            row["image_quality"] = dict(status="unavailable", reason=str(failure))
                    if shaders and shaders.available and not shaders.errors:
                        try:
                            row["shader_catalog"] = shaders.sample()
                        except (OSError, ValueError) as failure:
                            shaders.errors.append(str(failure))
                    if timings.available:
                        row["timings"] = timings.sample()
                        result["events"].extend(timings.events())
                    row["io"] = process_io(kernel, process.handle)
                    row["foreground_pid"] = foreground_pid()
                    values = [wt.FILETIME() for _ in range(4)]
                    if not kernel.GetProcessTimes(process.handle, *[ct.byref(v) for v in values]):
                        raise ct.WinError(ct.get_last_error())
                    row["cpu_seconds"] = sum(v.dwLowDateTime+(v.dwHighDateTime << 32) for v in values[2:])*1e-7
                    memory = MemoryCounters(size=ct.sizeof(MemoryCounters))
                    if psapi.GetProcessMemoryInfo(process.handle, ct.byref(memory), ct.sizeof(memory)):
                        row.update(page_faults=memory.faults, working_set=memory.working_set)
                    if counters:
                        row["system"] = counters.sample()
                if len(result["samples"]) % 50 == 0:
                    if shadow_observer:
                        row["shadow_evidence"] = sample_shadow_evidence(process.read, game_base, shadow_observer)
                    row["nvidia"] = gpu.sample()
                row["qpc_begin"] = sample_begin
                row["qpc_end"] = ticks()
                result["samples"].append(row)
                if now >= next_progress:
                    emit("progress", remaining=max(0, math.ceil(args.seconds-(now-started))))
                    next_progress = now+1
                deadline += .02
                # A delayed disk/driver query must not cause a burst of stale
                # catch-up reads against the game. Preserve the actual gap.
                current_time = time.perf_counter()
                if deadline < current_time:
                    deadline = current_time + .02
                time.sleep(max(0, deadline-current_time))
        except (OSError, ValueError, SnapshotError, KeyboardInterrupt) as failure:
            # Preserve the useful part when the user closes the game or cancels.
            # Never silently label a partial recording as a complete comparison.
            error = f"{type(failure).__name__}: {failure}"
        result["elapsed_seconds"] = time.perf_counter() - started
        result["end_qpc"] = ticks()
        # Optional diagnostics must never prevent a useful take from being saved.
        for name, observer in (("input", inputs), ("cloth", cloth)):
            if observer:
                try:
                    result[name] = observer.finish(result["start_qpc"], result["end_qpc"])
                except (OSError, ValueError, RuntimeError) as failure:
                    result[name] = dict(status="unavailable", error=str(failure))
        if presentation:
            presentation.window = dict(start=result["start_qpc"], end=result["end_qpc"], frequency=result["qpc_frequency"])
        if timings.available:
            try:
                result["timing_final"] = timings.sample()
                result["events"].extend(timings.events())
            except (OSError, ValueError, SnapshotError) as failure:
                error = error or f"Final timing read failed: {failure}"
                result["timing_final"] = next((r["timings"] for r in reversed(result["samples"]) if "timings" in r), result["timing_baseline"])
            result["timing_summary"] = timings.summarize(result["timing_baseline"], result["timing_final"])
            result["telemetry_read_lost"] = timings.read_lost
            result["telemetry_writer_dropped"] = max(0, result["timing_final"].get("event_dropped", 0)-result["timing_baseline"].get("event_dropped", 0))
            timings.stop()
        if shaders and shaders.available and not shaders.errors:
            try:
                shaders.sample()
            except (OSError, ValueError) as failure:
                shaders.errors.append(str(failure))
        if video:
            try:
                result["video"] = video.finish()
            except (OSError, ValueError, RuntimeError) as failure:
                result["video"] = {"error": str(failure)}
        if presentation:
            try:
                result["presentation"] = presentation.finish(cancel=bool(error))
            except (OSError, ValueError, RuntimeError) as failure:
                error = error or f"Presentation capture failed: {failure}"
        result["completed"] = error is None
        result["error"] = error
        emit("captured", completed=error is None)
        if args.camera_trace:
            from interaction_names import resolve
            try:
                result["interaction_names"] = resolve((s.get("camera_snapshot",{}).get("state",{}).get("interaction",{})
                                                       for s in result["samples"]), GAME)
            except (OSError, ValueError) as failure:
                result["interaction_names"] = dict(status="unavailable", reason=str(failure))
        try:
            result["shaders"] = shaders.finish(output) if shaders else dict(status="unavailable", reason=shader_error)
        except (OSError, ValueError) as failure:
            result["shaders"] = dict(status="unavailable", reason=str(failure))
        samples = result["samples"]
        foreground = [s["foreground_pid"] == args.pid for s in samples if "foreground_pid" in s]
        result["game_foreground_fraction"] = sum(foreground)/len(foreground) if foreground else None
        activations = [r["activations"] for r in samples if r["activations"] is not None]
        transitions = max(activations)-min(activations) if activations else None
        if result["camera_event_telemetry"]:
            transitions = sum(e["kind"] == 2 for e in result["events"])
        detailed_calls = sum(row["calls"] for row in result.get("timing_summary", []))
        frames = result.get("presentation", {}).get("frames", 0)
        note = ("Interrupted recording; partial evidence saved." if error else
                "Saved actual frame times and system diagnostics." if frames else
                "Saved with detailed timings." if detailed_calls else
                "Saved system diagnostics; no presentation frame times or detailed mod timings.")
        if frames:
            p = result["presentation"]
            note += f" Average {p['average_fps']:.1f} FPS; 1% low {p['one_percent_low_fps']:.1f} FPS."
        if not timings.available: note += " Detailed mod timings are unavailable in this release build."
        if not game.chloe_layout: note += " " + U4_LIMITATION
        if result["camera_event_telemetry"]:
            note += f" Saved {len(result['events'])} synchronized camera/slow-callback events."
        if result.get("video", {}).get("path"):
            note += " NVIDIA video saved with per-frame timestamps."
        elif video:
            note += " Video failed; telemetry retained: " + result["video"]["error"]
        if args.camera_trace:
            trace = result["camera_trace"]
            note += f" Camera trace: {trace['valid_samples']} positions saved; {trace['rejected_samples']} unavailable observations."
        if transitions == 0: note += " No entry in the previously tracked action cameras was detected."
        elif game.chloe_layout and transitions is None and not result["camera_event_telemetry"]: note += " Camera counters are unavailable for this add-on build."
        if foreground and result["game_foreground_fraction"] < .9:
            note += f" Game foreground: {result['game_foreground_fraction']:.0%} of sampled checks; background FPS limits may affect this recording."
        result["quality"] = dict(transitions=transitions, detailed_calls=detailed_calls, frames=frames, note=note)
        if args.video_tools and result.get("video", {}).get("path"):
            emit("preparing", message="Capture finished. Matching screen messages to recording events and frame times...")
            try:
                from recorder_messages import analyze as analyze_messages
                result["messages"] = analyze_messages(output, result, args.video_tools)
                result["quality"]["note"] += f" Screen-message observations: {len(result['messages']['events'])}."
            except (OSError, ValueError, RuntimeError, TimeoutError) as failure:
                result["messages"] = dict(status="unavailable", reason=str(failure), events=[])
                result["quality"]["note"] += " Screen-message analysis unavailable: "+str(failure)
        with output.open("x", encoding="utf-8") as stream:
            json.dump(result, stream, indent=2, allow_nan=False)
            stream.write("\n")
        analysis_path = None
        if len(result["samples"]) >= 2:
            from analyze_transition_performance import summarize
            try:
                analysis = summarize(result)
                analysis["source_sha256"] = hashlib.sha256(output.read_bytes()).hexdigest()
                analysis_path = output.with_name("analysis-"+output.stem+".json")
                with analysis_path.open("x", encoding="utf-8") as stream:
                    json.dump(analysis, stream, indent=2, allow_nan=False)
                    stream.write("\n")
            except (OSError, ValueError) as failure:
                result["quality"]["note"] += " Automatic summary unavailable: "+str(failure)
        summary=dict(output=str(output), samples=len(result["samples"]), completed=error is None, error=error, quality=result["quality"])
        summary["analysis"] = str(analysis_path) if analysis_path else None
        try:
            from recorder_report import create_report
            summary["report"] = str(create_report(output, result))
        except (OSError, ValueError, KeyError) as failure:
            summary["report_error"] = str(failure)
        if args.ui:
            emit("result", **summary)
        else:
            print(json.dumps(summary))
        return 0 if error is None else 1
    finally:
        for observer in (inputs, cloth):
            if observer:
                try:
                    observer.close()
                except (OSError, ValueError, RuntimeError):
                    pass  # Continue releasing the other owned helpers and game handle.
        if presentation:
            presentation.close()
        if video:
            video.close()
        if timings:
            timings.stop()
        if gpu:
            gpu.close()
        if counters:
            counters.close()
        process.close()


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except (OSError, SnapshotError, StopIteration, ValueError, RuntimeError) as failure:
        if "--ui" in sys.argv:
            print(json.dumps(dict(event="error", message=str(failure) or "The selected game or its add-on is not loaded yet.")), flush=True)
            raise SystemExit(1)
        raise
