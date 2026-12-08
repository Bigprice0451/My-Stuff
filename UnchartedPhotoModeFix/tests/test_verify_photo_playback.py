"""Offline tests: no Windows APIs, subprocess helpers, or game input are used.

Run: python -m unittest discover -s tests -p test_verify_photo_playback.py -v
"""
from contextlib import contextmanager
from copy import deepcopy
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from verify_photo_playback import PlaybackChecks, execute


def camera():
    return dict(photo_mode_active=1, photo_mode_ui_flag=0, manual_enabled=1,
                manager="0x100000", manual_controller="0x200000",
                position_xyzw=[0.0, 0.0, 0.0, 1.0],
                rotation_xyzw=[0.0, 0.0, 0.0, 1.0])


def sample(playing=False, tick=100):
    return dict(manager="0x300000", manager_vtable_rva="0x28fb968",
                branch_interface="0x400000", branch_vtable_rva="0x2a044d0",
                branch_predicate_rva="0x15c140", branch_68=1, branch_74=0,
                branch_10c=1, photo_active=1, photo_ui=0,
                photo_pause_owned=int(not playing), native_general_pause=int(not playing),
                native_secondary_pause=int(not playing), normal_ids=[1, 0, 5, 2],
                alternate_ids=[1, 0, 2], clocks=[
                    dict(id=index, tick=tick, pauses=0 if playing or index > 2 else 2,
                         delta=0.016 if playing or index > 2 else 0,
                         delta_ticks=16 if playing or index > 2 else 0)
                    for index in range(9)])


class Running:
    def poll(self):
        return None


class FakeBackend:
    def __init__(self):
        self.playing = False
        self.overlay = False
        self.space_held = False
        self.inputs_safe = True
        self.inputs = []
        self.tick = 100
        self.clock_calls = 0
        self.fail_observation_once = False
        self.fail_input = False
        self.extra_initial_owner = False
        self.changed_manager = False
        self.background_pause = False

    def clocks(self, samples=2):
        self.clock_calls += 1
        if self.fail_observation_once and self.clock_calls == 2:
            raise RuntimeError("Injected read failure after this run started playback")
        result = []
        for _ in range(samples):
            self.tick += 16 if self.playing else 0
            state = sample(self.playing, self.tick)
            if self.extra_initial_owner:
                state["clocks"][0]["pauses"] += 1
            if self.changed_manager and self.clock_calls > 1:
                state["manager"] = "0x900000"
            if self.background_pause and self.clock_calls > 1:
                state["native_general_pause"] = 1
                for clock in state["clocks"][:3]:
                    clock.update(pauses=1, delta=0, delta_ticks=0)
            result.append(state)
        return result

    def camera(self):
        return camera()

    def settle(self):
        pass

    @contextmanager
    def hold(self, key, seconds):
        self.inputs.append(key)
        if key == "SPACE":
            self.space_held = True
            if not self.overlay:
                self.playing = not self.playing
        elif key == "HOME":
            self.overlay = not self.overlay
        try:
            if self.fail_input:
                self.inputs_safe = False
                raise RuntimeError("Injected foreground loss after key-down")
            yield Running()
        finally:
            if key == "SPACE":
                self.space_held = False

    def tap(self, key):
        with self.hold(key, 0.15):
            pass


def run(backend):
    report = dict(events=[], checks=[])
    execute(backend, report)
    return report


class PlaybackHarnessTests(unittest.TestCase):
    def test_full_suite_and_cleanup_remain_paused_with_overlay_closed(self):
        backend = FakeBackend()
        report = run(backend)
        self.assertTrue(report["passed"], report)
        self.assertFalse(backend.playing)
        self.assertFalse(backend.overlay)
        self.assertEqual(backend.inputs.count("HOME"), 2)
        self.assertEqual(backend.inputs.count("SPACE"), 6)
        self.assertTrue(all(item["passed"] for item in report["checks"]))

    def test_another_initial_pause_owner_prevents_all_inputs(self):
        backend = FakeBackend()
        backend.extra_initial_owner = True
        report = run(backend)
        self.assertFalse(report["passed"])
        self.assertEqual(backend.inputs, [])
        self.assertTrue(report["restoration"]["passed"])

    def test_failed_read_restores_only_known_session_playback(self):
        backend = FakeBackend()
        backend.fail_observation_once = True
        report = run(backend)
        self.assertFalse(report["passed"])
        self.assertTrue(report["restoration"]["passed"], report)
        self.assertEqual(backend.inputs, ["SPACE", "SPACE"])
        self.assertFalse(backend.playing)

    def test_focus_failure_never_sends_cleanup_input(self):
        backend = FakeBackend()
        backend.fail_input = True
        report = run(backend)
        self.assertFalse(report["passed"])
        self.assertFalse(report["restoration"]["passed"])
        self.assertEqual(backend.inputs, ["SPACE"])
        self.assertIn("Input/focus failed", report["restoration"]["error"])

    def test_manager_change_never_sends_cleanup_input(self):
        backend = FakeBackend()
        backend.changed_manager = True
        report = run(backend)
        self.assertFalse(report["passed"])
        self.assertFalse(report["restoration"]["passed"])
        self.assertEqual(backend.inputs, ["SPACE"])

    def test_native_background_pause_is_never_cleared_by_cleanup(self):
        backend = FakeBackend()
        backend.background_pause = True
        report = run(backend)
        self.assertFalse(report["passed"])
        self.assertFalse(report["restoration"]["passed"])
        self.assertEqual(backend.inputs, ["SPACE"])
        self.assertIn("Another native pause", report["restoration"]["error"])

    def test_unowned_clock_counter_change_is_rejected(self):
        checks = PlaybackChecks(sample(), camera())
        changed = sample(True)
        changed["clocks"][5]["pauses"] += 1
        with self.assertRaisesRegex(RuntimeError, "Clock 5 pause count"):
            checks.sample(changed, True)

    def test_owned_clock_must_advance_while_playing(self):
        checks = PlaybackChecks(sample(), camera())
        first = sample(True)
        second = deepcopy(first)
        with self.assertRaisesRegex(RuntimeError, "elapsed ticks"):
            checks.sequence([first, second], True)

    def test_owned_clock_must_not_advance_while_paused(self):
        checks = PlaybackChecks(sample(), camera())
        with self.assertRaisesRegex(RuntimeError, "elapsed ticks"):
            checks.sequence([sample(tick=100), sample(tick=101)], False)

    def test_zero_general_owner_does_not_count_as_paused(self):
        checks = PlaybackChecks(sample(), camera())
        changed = sample()
        changed["native_general_pause"] = 0
        with self.assertRaisesRegex(RuntimeError, "general ownership"):
            checks.sample(changed, False)


if __name__ == "__main__":
    unittest.main()
