# HLIB

HLIB is a C++20 library family with a C11 ABI on top, built so that one implementation can be called from Android (JNI),
from .NET (P/Invoke), from Rust, and directly from C++ on Linux, Windows and macOS. It holds the engine runtime that
HENGINE is built on and the editor core that HIDE is moving to. It contains no UI toolkit: windows, fonts, clipboards
and GPU surfaces belong to the host application.

The source is public and the license is proprietary. You can read it, build it and run it for yourself, but you cannot
redistribute it or reuse it in another product. See [License](#license).

> Status: 0.1, in active development. Everything below was built and tested on Linux x64 only. Nothing has been built
> or run on Windows, macOS or Android yet, and the Android JNI wrapper has not been loaded on a device. The Windows,
> macOS and Android rows in [Platform status](#platform-status) are open work, not claims.

## What it can do

HLIB is two things you can embed in an application, and a C ABI that lets any language call them.

| You want to | Use | How it works, in one line |
|---|---|---|
| Compile a shader once for Vulkan and OpenGL ES | `HLIB.Engine` Shaders (HSL) | source goes through lex, parse and typed analysis, then out as GLSL ES 3.00, GLSL 450 and SPIR-V, with std140 reflection |
| Draw on the GPU without writing Vulkan or GL code | `HLIB.Engine` RHI | one `Device` interface, typed 32-bit handles, a Vulkan 1.0 and an OpenGL ES 3.0 backend, automatic backend choice |
| Keep a world of entities and move them around | `HLIB.Engine` Scene | generational handles, sparse-set components, parent/child transforms, versioned `.hscene` save and load |
| Skip what the camera cannot see | `HLIB.Engine` Scene culling | six normalized frustum planes from a view-projection matrix, sphere test per entity |
| Log, track memory, run jobs, read JSON | `HLIB.Engine` Core | `Result`/`Error` values, structured logging, tagged memory counters, job system, own JSON parser |
| Edit polygon meshes (vertex, edge, face) and draw an editor viewport | `HLIB.Engine` Rendering | the Edit Mode mesh code and the viewport renderer HENGINE's editor uses |
| Put a code editor in any UI | `HLIB.CodeEditor` | UTF-8 document with multi-caret and undo, tokenizer, folding, search and minimap data, drawing delegated to the host |
| Talk to a language server | `HLIB.CodeEditor.Lsp` | `Content-Length` framing and completion request payloads, the host runs the process |
| Run a small local language model | `HLIB.CodeEditor.Xesc` | loads a transformer model file and streams tokens through a callback |
| Animate the AI effort slider | `HLIB.CodeEditor.Electric` | an electric-arc effect that returns one packed colour per pixel per frame |
| Call all of this from Java, C#, Rust or C | `bindings/` | one C ABI with opaque handles and status codes, plus JNI, P/Invoke and Rust wrappers |

HLIB does not open windows, load fonts or own a render loop. The host application does that and calls HLIB.

## Contents

- [What it can do](#what-it-can-do)
- [Modules](#modules)
- [HLIB.Engine](#hlibengine)
- [HLIB.CodeEditor](#hlibcodeeditor)
- [C ABI](#c-abi)
- [Platform status](#platform-status)
- [Building and testing](#building-and-testing)
- [Layout](#layout)
- [Dependencies and boundaries](#dependencies-and-boundaries)
- [Known limits](#known-limits)
- [License](#license)

## Modules

| Module | C++ namespace | .NET namespace | CMake option | Default |
|---|---|---|---|---|
| Engine | `HLIB::Engine` | `HLIB.Engine` | `HLIB_BUILD_ENGINE` | on |
| Audio (resample, mix, limit, peaks; Android JNI) | `HLIB::Audio` | none | `HLIB_BUILD_AUDIO` | on |
| CodeEditor core | `HLIB::CodeEditor` | `HLIB.CodeEditor` | `HLIB_BUILD_CODEEDITOR` | on |
| CodeEditor LSP | `HLIB::CodeEditor::Lsp` | `HLIB.CodeEditor.Lsp` | `HLIB_BUILD_CODEEDITOR_LSP` | off |
| CodeEditor Xesc | `HLIB::CodeEditor::Xesc` | `HLIB.CodeEditor.Xesc` | `HLIB_BUILD_CODEEDITOR_XESC` | off |
| CodeEditor Electric | `HLIB::CodeEditor::Electric` | `HLIB.CodeEditor.Electric` | `HLIB_BUILD_CODEEDITOR_ELECTRIC` | off |

The editor core has no dependency on the three optional modules. CTest runs the core on its own (6 tests) and with all
three enabled (9 tests); the plan that produced this split is `docs/plans/HLIB-Plan.md` in the Xoeris workspace.

## HLIB.Engine

The engine is the part HENGINE links against. It is written as a set of small static libraries that depend on each
other in one direction: Core, then Shaders and RHI, then Scene, then API and Rendering.

### Core

`HLIB::Engine::Core` holds the pieces every other module needs: a `Result<T>` and `Error` pair so that failures are
values rather than exceptions, structured logging with levels and key/value fields (the `HLOG_*` macros keep their names
from HENGINE), vector, quaternion and 4x4 matrix math, and platform and architecture detection. Around it sit
`Memory` (per-tag allocation counters through a tracked allocator), `Threading` (a job system) and `Serialization`
(a JSON reader and writer of its own, about 270 lines, so the engine has no JSON dependency).

### Shaders: HSL

HSL (Horizone Shading Language) is a small shading language with its own front end, so a material author writes one
source and the engine produces what each GPU API wants. The compiler runs these stages in order: preprocess (with
`#ifdef` variants chosen through `CompileOptions::defines`), lex, parse, semantic analysis into a typed intermediate
form, then code generation.

- Code generation emits GLSL ES 3.00 for OpenGL ES and GLSL 450 for Vulkan. The second output is turned into SPIR-V with
  glslang when HLIB was configured with it (`SpirvAvailable()` reports this at run time). Without glslang the compiler
  still produces GLSL ES, and asking for SPIR-V is a reported compile error, not a silent fallback.
- Every compile returns reflection data: for each material property its type, its byte offset and size inside a std140
  property block, its texture binding, and the vertex attribute locations and stride. A material system can therefore
  set properties by name without parsing shader text. GLES binds samplers by name, so the reflection also carries the
  generated GLSL name.
- Three hardware profiles (`Basic`, `Standard`, `Advanced`) limit which language features a shader may use, so that a
  shader meant for a weak GPU fails at compile time instead of on the device.
- Diagnostics are `file:line:col: error: message`, collected rather than thrown, so one run reports every problem.

The `hslc` command-line tool in `Engine/Tools/HShaderCompiler` wraps the same entry point. The language is specified in
HENGINE's `Documentation/HSL-1.1.md`.

### RHI

`HLIB::Engine::RHI` is the render hardware interface: one abstract `Device` with a Vulkan 1.0 backend and an OpenGL ES
3.0 backend behind it. Resources are plain 32-bit ids wrapped in typed handles (buffer, pipeline, render target,
texture), so a stale or wrong-kind handle cannot be passed by mistake and nothing in the public header exposes a Vulkan
or GL type. The device supports vertex buffers, 2D and 3D RGBA8 textures, render targets with depth, sampled render
targets whose colour can be read as a texture, multisampling (clamped to what the GPU offers), and pixel readback.
`CreateDevice(Backend::Automatic)` picks from the backends compiled in, in preference order.

The conformance test renders the same scene through both backends and compares the images; that is what the `RHI`
test in CTest checks. It is a test of agreement between two backends, not a reference for correct colour.

### Scene

`HLIB::Engine::Scene` is an entity-component store. An entity handle packs a 20-bit slot index (stored plus one, so 0 is
the null handle) and a 12-bit generation, so a handle to a destroyed entity can never alias a new entity that reuses the
slot. Components (name, id, transform, mesh renderer, camera, light) are kept in sparse sets: a sparse array maps slot to
a dense position, and iterating a component type walks a packed array. A parent/child hierarchy produces world matrices
by walking the parent chain, and an entity without a transform counts as identity. A scene saves to and loads from a
versioned `.hscene` JSON document, and it can import the older `.hzproj` project format.

`Culling.hpp` extracts the six frustum planes from a view-projection matrix by adding and subtracting matrix rows,
normalizes them, and rejects a bounding sphere when it lies fully behind any plane. The sphere comes from the entity's
world matrix and a unit local box, so scaling and rotation are accounted for.

### API and Rendering

`HLIB::Engine::API` is the public application-facing layer (mesh, shader and texture handles, materials, frame
statistics) together with `Application` and its description struct. `Rendering` holds the editor viewport renderer, the native scene it draws, and the
polygon-mesh editing code behind Edit Mode (vertex, edge and face selection). Its viewport functions are exported with
a C linkage, which is how HENGINE's separate engine-host process drives it.

## HLIB.CodeEditor

The core is the part of an editor that does not depend on how pixels are drawn, which is why it can sit under a
desktop editor, an Android view and a test harness equally.

- **Document.** Text is held as UTF-8 and addressed by byte offset, with a line-start index kept up to date so that
  offset to line/column is a binary search (`upper_bound`) over line starts, not a scan. It supports several carets at
  once: normalization sorts them and merges ranges that touch or overlap. Undo and redo use whole-text snapshots, grouped
  into transactions, with a depth of 200.
- **Features.** A line-based tokenizer (C and C++, C#, Rust, JavaScript and TypeScript, Python, JSON, and HSL) returns
  token kinds and byte ranges; brace folding; substring search with optional case folding; and minimap data (per line:
  indent, length and dominant token kind) that a host can draw as coloured bars without any rendering code in the core.
- **Rendering by callback.** The C ABI takes a table of three host functions (`draw_rect`, `draw_run`, `measure_text`).
  The core decides what to draw and where; the host draws it with Direct2D, Core Graphics, an Android Canvas or
  anything else.

Optional modules:

- `Lsp` builds and parses Language Server Protocol messages: `Content-Length` framing and completion request payloads.
  It does not start language server processes; the host owns process creation and the pipes.
- `Xesc` loads and runs a small transformer model file (header fields for layers, heads, embedding size and vocabulary)
  and streams generated tokens through a callback. No model weights are in this repository.
- `Electric` computes the animated electric-arc effect used on the AI effort slider, and returns one packed colour per
  frame per pixel so the host crosses the language boundary with a flat array.

## C ABI

`bindings/c/include/HLIB/hlib.h` and `hlib_editor.h` are the stable surface. The rules are the same as in XIME's ABI:
opaque handles, fixed-width integer status codes, an explicit create call that checks the caller's ABI version and a
matching destroy call, no exceptions and no STL types crossing the boundary. `hlib_abi_version()` returns the version
the library was built with, and `HLIB_ABI_VERSION` records the version a caller was compiled against; `hlib_editor_create`
refuses a mismatch. Bindings sit on top: `bindings/jni` (Java), `bindings/dotnet` (P/Invoke) and `bindings/rust`.

## Architecture and flows

The diagrams follow the code under `Engine/`, `CodeEditor*`, `Imaging/` and `bindings/c`.

### Module dependencies

```mermaid
flowchart TD
    Core["Engine Core: Result, logging, math, Memory, Threading, Json"] --> Sh["Shaders: HSL compiler"]
    Core --> RHI["RHI: Vulkan 1.0 and OpenGL ES 3.0"]
    Core --> Sc["Scene: entities and components"]
    Sh --> API["API: Application, materials, handles"]
    RHI --> API
    Sc --> API
    Core --> Rend
    Sh --> Rend["Rendering: viewport, native scene, Edit Mode mesh code"]
    RHI --> Rend
    Sc --> Rend
    CE["CodeEditor core: Document, Features, EditorView"] --> ABI
    Lsp["CodeEditor Lsp, optional"] --> ABI
    Xesc["CodeEditor Xesc, optional"] --> ABI
    Ele["CodeEditor Electric, optional"] --> ABI
    Img["Imaging: Composition, Timeline, compositor"] --> ABI
    ABI["bindings/c: C ABI, opaque handles, status codes"] --> Jni["JNI, Java"]
    ABI --> Dn["P/Invoke, .NET"]
    ABI --> Rs["Rust"]
```

The editor core does not depend on the three optional modules. The imaging module is the compositor behind HIMAGINE and has its own C header, `hlib_imaging.h`.

### HSL compile pipeline

```mermaid
flowchart TD
    Src["HSL source and CompileOptions"] --> Pre["Preprocess: #ifdef with options.defines"]
    Pre --> Lex["Lex into tokens"]
    Lex --> E1{"Errors?"}
    E1 -->|yes| Out
    E1 -->|no| Parse["Parse into a ShaderAST, resync after a bad statement to collect more errors"]
    Parse --> E2{"Errors?"}
    E2 -->|yes| Out
    E2 -->|no| Sema["Semantic analysis, typed"]
    Sema --> Prof["CheckProfile: textures, attributes and varying slots within Basic, Standard or Advanced"]
    Prof --> E3{"Errors?"}
    E3 -->|yes| Out
    E3 -->|no| Es["Generate GLSL ES 3.00, build reflection"]
    Es --> Vk["Generate GLSL 450"]
    Vk --> Sp{"options.spirv?"}
    Sp -->|yes| Gl["glslang: vertex and fragment to SPIR-V"]
    Sp -->|no| Out
    Gl -->|"not built with glslang, or failed"| Err["Error diagnostic, no silent fallback"]
    Gl --> Out
    Err --> Out
    Out["CompiledShader: ok flag, diagnostics, GLSL, SPIR-V, reflection"]
```

### Choosing a graphics backend

```mermaid
flowchart TD
    A["CreateDevice(backend, options)"] --> B{"HENGINE_BACKEND set?"}
    B -->|"vulkan or gles"| C["Use that backend"]
    B -->|no| D{"backend is Automatic?"}
    C --> E["CreateOne"]
    D -->|no| E
    D -->|yes| F["For each compiled backend, in preference order"]
    F --> G{"Device created?"}
    G -->|yes| H["Log the choice and return it"]
    G -->|no| I["Log a warning with the reason, try the next"]
    I --> F
    F -->|"none left"| J["NotSupported error listing every reason"]
```

### Scene storage and culling

```mermaid
flowchart TD
    A["Create entity"] --> B["Slot index plus 12-bit generation packed in the handle, 0 is null"]
    B --> C["Add components: name, id, transform, mesh renderer, camera, light"]
    C --> D[("Sparse set per component type: slot to dense position, packed array")]
    E["Destroy entity"] --> F["Generation bumps, old handles no longer match"]
    G["World matrix"] --> H["Walk the parent chain, no transform counts as identity"]
    I["View-projection matrix"] --> J["Six frustum planes from matrix row sums and differences, normalized"]
    J --> K["For each entity: world sphere from a unit local box"]
    K --> L{"Fully behind any plane?"}
    L -->|yes| M["Skip it"]
    L -->|no| N["Draw it"]
    O["Save"] --> P[".hscene versioned JSON, .hzproj can be imported"]
```

### Code editor: edit and draw

```mermaid
sequenceDiagram
    participant H as Host application
    participant A as C ABI
    participant D as Document
    participant V as EditorView
    H->>A: hlib_editor_create(abi_version)
    alt major version differs
        A-->>H: error, no handle
    else
        A-->>H: handle
    end
    H->>A: set_language, set_text
    H->>A: set_selection, insert
    A->>D: CommitUndo, snapshot of text and selection, depth 200
    A->>D: replace the selection and rebuild the line-start table
    H->>A: hlib_editor_render(callbacks: draw_rect, draw_run, measure_text)
    A->>V: Render(renderer, width, height, lineHeight)
    loop visible lines from the scroll line
        V->>D: line view
        V->>V: TokenizeLine for the language
        V->>H: draw_rect for the background once, then draw_run per token, measure_text for x
    end
    H->>A: undo
    A->>D: pop the snapshot, push the current state onto redo
    H->>A: hlib_editor_destroy
```

### Local model generation

```mermaid
flowchart TD
    L["Load model file: header, tokenizer JSON, Safetensors block"] --> T["Byte-level BPE tokenizer and float32 weights"]
    G["Generate(prompt, callback, maxTokens, temperature, topP)"] --> E["Encode the prompt, crop to the context window minus maxTokens"]
    E --> S["Step"]
    S --> F["Forward pass: attention and softmax, logits for the last position"]
    F --> Sm["Sample: top-k 40, top-p, temperature, repetition penalty 1.2"]
    Sm --> Q{"End token or a stop string such as User: or the end-of-text marker?"}
    Q -->|yes| Done["Flush the pending text"]
    Q -->|no| Cb["Decode one piece and call the host callback"]
    Cb --> N{"maxTokens reached?"}
    N -->|no| S
    N -->|yes| Done
```

### Imaging composition

```mermaid
flowchart TD
    A["hlib_imaging_create(width, height, fps)"] --> B["add_track: Video, Audio, Text, Effect, Adjustment"]
    B --> C["add_clip: start, duration, name, uri, accent colour"]
    C --> D["split_clip returns the id of the right half"]
    C --> K["set_keyframe by property name with an easing: Linear, EaseIn, EaseOut, EaseInOut, Bezier"]
    C --> G["set_grade per clip"]
    R["render_frame(time, width, height, buffer)"] --> P["RenderPreviewFrame"]
    P --> Pr["For each clip covering the time: EvaluateProperty with easing between keyframes"]
    Pr --> Gr["ApplyColorGrade, then blend into the RGBA buffer"]
    X["export_json"] --> J["Composition as JSON"]
```

### How a host uses it

```mermaid
flowchart LR
    U1["Editor host"] --> C1["Create an editor handle, check the ABI version"] --> C2["Feed text and keys"] --> C3["Pass three drawing callbacks to render"] --> C4["Optional: LSP payloads, Xesc tokens, Electric pixels"]
    U2["Engine host"] --> E1["Compile HSL with hslc or Compile"] --> E2["Create the RHI device"] --> E3["Build a scene, cull, draw"]
```

## Platform status

| Target | Engine | CodeEditor | Evidence |
|---|---|---|---|
| Linux x64 | builds, 5 of 5 engine and ABI tests pass, `hslc` smoke test passes | builds, 10 of 10 tests pass including C ABI | CTest, a Linux JNI smoke test, a .NET P/Invoke test and `cargo test` |
| Android arm64 | not built here | not built here | needs the NDK, not installed on the development machine |
| Windows (MSVC) | not built | not built | no Windows environment has run it |
| macOS (clang) | not built | not built | no macOS environment has run it |

The HENGINE editor checks (`e5_*` and the golden screenshots) were not re-run after the engine moved into HLIB.

## Building and testing

```sh
cmake -S . -B build -G Ninja
cmake --build build
ctest --test-dir build --output-on-failure
```

Requirements: CMake 3.22 or newer, a C++20 compiler and a C11 compiler. Vulkan and GLES backends build when their
headers are found; glslang is optional and only needed for SPIR-V output. To build the optional editor modules add
`-DHLIB_BUILD_CODEEDITOR_LSP=ON`, `-DHLIB_BUILD_CODEEDITOR_XESC=ON` and `-DHLIB_BUILD_CODEEDITOR_ELECTRIC=ON`.

Before publishing anything from this tree, run `tools/check-public-safe.sh`. It scans for secrets and for strings that
must not appear in a public repository, and it exits with a non-zero status if it finds one.

## Layout

| Path | Contents |
|---|---|
| `Engine/Core`, `RHI`, `Shaders`, `Scene`, `API`, `Rendering` | HLIB.Engine modules, one static library each |
| `Engine/Tools/HShaderCompiler` | the `hslc` command-line compiler |
| `Engine/Tests` | engine unit and conformance tests |
| `codeeditor` | editor core: document, features, tests |
| `codeeditor-lsp`, `codeeditor-xesc`, `codeeditor-electric` | optional editor modules |
| `bindings/c` | public C headers and the ABI implementation |
| `bindings/jni`, `bindings/dotnet`, `bindings/rust` | language bindings |
| `tools` | `check-public-safe.sh`, `rename-namespace.sh` |

## Dependencies and boundaries

HLIB depends on no other Xoeris project. HENGINE consumes `HLIB.Engine`, and other libraries such as XIME may do so
too. Direction matters: HLIB never includes a header from them, so it stays usable by anyone who is allowed to use it.
The HSL language, the `hslc` tool, the `hz` script API and the `HLOG_*` macros keep the names they had in HENGINE.

## Known limits

- The editor document stores the whole text in one string, and undo keeps a full snapshot per step up to a fixed depth.
  That is simple and correct, but memory and time grow with file size; a piece table or rope would be needed for very
  large files.
- The tokenizer works one line at a time and carries no state between lines, so a block comment or a multi-line string
  is not coloured as one construct. Folding counts braces without regard to strings and comments.
- Search is a plain substring scan, not a regular-expression engine.
- Only the Linux paths above have run. Treat everything else as untested.

## License

HLIB is proprietary software with public source, distributed under the [HLIB Source-Visible Proprietary
License](LICENSE.md). You may read, build and run it for your own use. You may not redistribute it, fork it or reuse its
code in another product. Third-party components keep their own licenses.

Copyright (c) 2018 - 2026 Xoeris. All rights reserved.
