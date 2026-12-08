# Shader capture for Chloe Performance Recorder

`src/shader_capture.hpp` observes ReShade's D3D12 `init_pipeline`,
`destroy_pipeline` and `bind_pipeline` notifications. It never changes a shader,
pipeline, texture, constant buffer or draw call. This is diagnostic collection,
not a cutscene-skin replacement feature.

## Lifetime and cost

The catalog must start when the game launches, because a later recording cannot
recover bytecode from pipeline creation events that already happened. Creation
copies each distinct DXBC/DXIL container once. The DXBC digest is only a lookup
hint: length and every byte are compared before deduplication. The recorder
computes SHA-256 after capture. Initialization notifications can repeat; identical
pipeline descriptions are reused. Handle reuse after destruction gets a new
immutable catalog ID. Retired rows/bytecode survive until add-on unload so the
external recorder can finish reading a recording safely.

Limits: 65,536 pipeline lifetimes, 32,768 shader containers, 256 MiB retained
bytecode, 4 MiB per container, eight shader stages/render targets, and at most 64
hash-table probes. Overflow/rejection and unknown binding counts are exported;
failure loses diagnostics instead of changing rendering. There is no eviction
that could silently reuse an old ID for different code.

Only pipeline creation/destruction use a mutex. During normal play the binding
callback checks the existing recorder's dormant atomic gate. During a recording,
it performs a bounded lookup, QPC read and atomic counter updates. No allocation,
file write, shader hashing, game-memory walk, draw hook or GPU readback occurs
there. The recorder samples counts at 5 Hz and writes bytecode after recording.
This still has measurement overhead; no zero-cost claim is made.

## Versioned interface

The data export `ChloeShaderTelemetry` is independent of
`ChloePerformanceTelemetry` ABI 3, which remains unchanged. All offsets are
relative to the data export, not a linker map or build-specific DLL address.

* Header: 128 bytes, magic `0x3152444853484343`, version 1.
* Header fields after the magic: version/header-size, pipeline/shader capacity,
  pipeline/shader row size, usage row size/reserved, published row counts.
* Offset 48: retained bytes, rejected shaders, rejected pipelines, unknown
  bindings (four cumulative uint64 counters).
* Pipeline rows: offset 128, 65,536 rows of 128 bytes.
* Shader rows: offset `128 + 65536*128`, 32,768 rows of 64 bytes.
* Usage rows: after the shader rows, 65,536 pairs of atomic uint64
  `(binding_count, last_binding_qpc)`.

Pipeline rows contain device/handle/root-layout identity, shader IDs in
VS/HS/DS/GS/PS/CS/AS/MS order, target formats, depth format, sample count,
topology and an incomplete flag. Shader rows contain immutable bytecode pointer,
length and original 16-byte container digest. IDs are 1-based; zero means absent
or rejected, with the incomplete flag distinguishing incomplete descriptions.
Creation publishes complete immutable rows before their counts/lookup entries.
Usage counters are approximate concurrent observations, not atomic GPU snapshots.

`PlaybackResearch/shader_telemetry.py` validates the schema and all limits before
reading it. It saves a `.shaders.json` timeline/catalog and a sibling `.shaders`
directory with SHA-256-named containers. The ordinary Start recording button
requests it automatically. Missing support, races, unknown bindings and partial
bytecode exports remain explicit alongside otherwise usable recording evidence.

## Interpretation and reuse

A binding is observed while D3D12 commands are recorded. It does not prove that
the GPU executed that pipeline at that instant, that every recorded command was
submitted, or that it touched Chloe's skin. Previously recorded command lists
can execute without new bindings. Formats provide render-state context, not
semantic pass names. Captures do not include descriptor/resource contents,
root-signature serialization, per-draw constants or lights.

The report correlates the observation interval with the video's QPC clock,
camera, player/animation state and cinematic sequence. Compare gameplay and
cutscene captures to identify candidate shaders, then separately establish their
resource contracts and material/lighting differences before attempting reuse.
Changing bytes solely because a shader appeared in a cutscene is unsafe.

Captured game shader binaries are private local research artifacts. Do not add
`.shaders` directories, capture JSON, recordings or game bytecode to the Nexus
package. Both source variants use the same observer; the release contains only
the observer implementation, never the captured game shaders.

## Verification

`tests/run_shader_capture_tests.ps1` compiles against the bundled ReShade SDK and
checks duplicate creation, digest collisions, handle reuse, inactive probes,
concurrent counters and malformed containers. Python reader checks live in
`PlaybackResearch/test_shader_telemetry.py`. Integration requires a game restart
with the new add-on, then an ordinary recording showing nonzero pipeline usage,
valid exported containers and an intact camera-hook startup log. A static build
alone does not prove that runtime integration.
