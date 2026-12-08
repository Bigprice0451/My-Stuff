## 1.0.10 callback optimization

A rejected selection now carries a local rejection bit through that same
focus/target/eye callback. This avoids a second identical actor walk in the
interaction fallback. Each later callback rechecks the current player handle,
generation and type. No pointer or decision is cached across callbacks. The
fixture verifies one gate call and exact native output vectors for sari Chloe.
The switch, profiles, aiming/recenter adapters and visual math are unchanged.

# Sari camera switch — September 22, 2026

Photo Studio > Camera has a separate, saved **Use original camera with non-Western clothing** checkbox beside **Keep my camera angle after entering**. It defaults
to on. The setting continues to use `[ActionCamera]
OriginalCameraForOtherOutfits` for compatibility with already saved preferences;
the historical key name does not describe the switch's narrower current scope.

Western Chloe retains every selected action and aiming camera in both checkbox
states. When on, the Chapter 2 sari/no-scarf actor resource `0x1AF14BC6`
uses the game's original cameras. When off, the selected profiles may be tried
with sari Chloe, though their framing there is unverified. Other valid player
resources are unaffected by the switch. An invalid player handle, generation,
vtable, local player index, or zero actor type retains the original camera.
Specialized pelvis and overhead-swing corrections still use their separate,
Western-only validated actor rules. This camera switch does not control body
or hand-pose eligibility; see HAND-POSES.md for the separate 1.0.10 adapter.

The first installed gate incorrectly read the controller's player handle in
every callback. That handle is not reliably populated when some action and
Zoom settings are copied. The user's 23.8-second `Screen recording (39).mp4`
shows Western Chloe's selected camera with the switch off, then the original
view after turning it on. A read-only inspection of the live game confirmed
the current player was Western actor `0x3F334972`; the setting's polarity was
correct, but its camera-owner test rejected her.

The repair reads the engine's current player handle at RVA `0x3EEBE80`, checks
its generation, Chloe player vtable and actor resource on each relevant native
camera callback, and excludes only the sari resource. It does not cache actor
pointers or query the Windows memory map during camera evaluation. The native
recenter branch uses the same current-player identity. Action-camera selection
now tests the camera's activity before classifying an outfit, and active action
queries reuse that classification instead of repeating it for interactions.

Sources: `src/native_camera_outfit.hpp`, `src/native_lockpick_camera.hpp`,
`src/native_camera_recenter.hpp`, `src/native_camera_recenter_hook.S`, and the
Camera UI in `src/dllmain.cpp`. Rebuild with `build.ps1`; run
`tests/run_action_camera_tests.ps1` and `tests/run_photo_options_tests.ps1`.
Fixtures cover Western Chloe before controller ownership is published, sari
on/off, another valid actor resource, invalid/stale owners, real native detour
register preservation, and existing camera math. Fixture success is not a
measurement of in-game appearance or 1% low frame rate. Verify both outfits
in game before publishing or claiming visual acceptance.

The published 1.0.8 and 1.0.9 source and archives are preserved. The combined
1.0.10 candidate retains this switch and awaits the author's in-game acceptance.
