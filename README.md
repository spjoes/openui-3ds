# OpenUI 3DS — Native Generative UI Renderer for Nintendo 3DS

> **Burn the Chat Hackathon — Renderer Track ("Firestarter") Submission**
> A zero-dependency C++17 **OpenUI Lang 1.0** engine (`libopenui`) and native **Citro2D / Citro3D** Nintendo 3DS renderer (`libopenui3ds`) with **59/59 official OpenUI 1.0 conformance tests passing**, real-time progressive streaming, stereoscopic 3D data visualizations, dual-screen touch controls, native `swkbd` software keyboard input, and Wi-Fi SSE streaming.

---

## Highlights

- **100% Native C++17 — Zero Browser / WebView / JS Runtime**: Hand-rolled single-pass lexer, recursive-descent expression parser, streaming auto-closing parser, evaluator, layout engine, and GPU-accelerated Citro2D renderer.
- **59 / 59 Official OpenUI 1.0 Conformance Fixtures Passing**: Verified directly against `spec/fixtures/1.0/` from [`thesysdev/openui`](https://github.com/thesysdev/openui) across `grammar`, `entry`, `evaluation`, `streaming`, `editing`, `state`, `errors`, and `actions`.
- **Smooth Progressive Streaming**: Statement completion caching + pending-tail `autoClose()` + prefix reconciliation. Every partial chunk renders a valid, crash-free 3DS UI frame at 60 FPS, and `finish()` is guaranteed equivalent to batch parsing.
- **True Nintendo 3DS Hardware Integration**:
  - **True Dual-Screen Smart Routing**: Automatically routes visual/chart/metric components to the **Top Screen (400×240, Stereoscopic 3D Stage)** and interactive controls (`Form`, `Input`, `Select`, `Slider`, `Switch`, `Button`, split `Tabs`) to the **Bottom Touchscreen (320×240, Control Deck)** — plus an explicit `DualScreen(top, bottom)` component.
  - **Stereoscopic 3D + Gyro Parallax**: Dual-eye (`GFX_LEFT` + `GFX_RIGHT`) Citro2D rendering driven live by `osGet3DSliderState()` plus subtle accelerometer/gyroscope tilt parallax.
  - **On-Device 3DS Hardware Query Tool**: Exposes real battery %, charging state, Wi-Fi signal, 3D slider, accelerometer/gyro, and uptime via standard OpenUI 1.0 `Query("3ds_hardware", {}, {...}, 1)` with timed refresh.
  - **Native 3DS Software Keyboard (`swkbd`) & `@OpenUrl` QR Handoff**: Tapping any `Input` opens `swkbd`; tapping any `@OpenUrl` link or auto-extracted web source displays an on-device scannable **QR Code** + 3DS Browser applet launch.
  - **Direct 3DS Wi-Fi HTTPS Streaming + Sign in with ChatGPT**: Non-blocking `libcurl` + `mbedTLS` (`curl_multi`) streams OpenAI Responses API & Chat Completions directly from the 3DS (zero external bridge!), with on-device **OAuth 2.0 PKCE + QR Code Sign in with ChatGPT**, live `/v1/models` account model selector, OpenAI `web_search`, and animated live activity loading states.
- **Reusable Library Architecture**: Split cleanly into `libopenui` (platform-agnostic C++17 OpenUI Lang 1.0 runtime) and `libopenui3ds` (pluggable `Canvas` backend: `Citro2DCanvas` for 3DS hardware/emulators + `SDL2Canvas` Dual-Screen 3DS Simulator for macOS/Linux development).

---

## OpenUI Lang 1.0 Specification Coverage

| Spec Area | Status | Details |
| --- | --- | --- |
| Grammar, Lexing & Preprocessing | Complete | `]]>openui:` protocol stripping, markdown fence extraction (`openui-js` skipped), `//` & `#` comment stripping, JSON/single-quote escapes, multiline ternaries, optional commas |
| Hoisting, References & Entry | Complete | Forward references, `root` entry + fallback to library root component, cycle detection, unresolved & orphan tracking |
| Progressive Streaming | Complete | `StreamingParser` with completed-statement caching, `autoClose()`, pending-never-overwrites-completed, prefix reconciliation, streaming == batch guarantee |
| Expressions & ECMA-262 Coercion | Complete | Full operator precedence (`? :`, `\|\|`, `&&`, `==`/`!=`, `<`/`>`/`<=`/`>=`, `+`/`-`, `*`/`/`/`%`, `!`, `-`), member access, array plucking (`rows.amount`), indexing, JS-compatible `toNumber`, `toBoolean`, `IsLooselyEqual`, `Number::toString` |
| All 14 Built-in `@` Functions | Complete | `@Count`, `@First`, `@Last`, `@Sum`, `@Avg`, `@Min`, `@Max`, `@Filter` (all ops incl. `contains`), `@Sort` (stable, numeric + locale collation), `@Round`, `@Abs`, `@Floor`, `@Ceil` (including nested array mapping), `@Each` (scoped deferred templates) |
| Custom Functions & Actions | Complete | Schema-driven positional argument validation, `LibrarySpec::fromJson`, `generateSystemPrompt()` |
| Reactive `$state` & Two-Way Binding | Complete | Flat `$state` store preserving user edits across re-parses & patches, `$binding<T>` two-way binding for `Input`, `Select`, `Slider`, `Switch`, `Tabs` |
| Forms & All 9 Validation Rules | Complete | Scoped `Form` state + `required`, `email`, `url`, `numeric`, `minLength`, `maxLength`, `min`, `max`, `pattern` |
| Queries, Mutations & Actions | Complete | `Query` auto-run + reactive re-run + cycle detection (`query-cycle`), `Mutation` (`idle`/`loading`/`success`/`error`), `@Set`, `@Reset`, `@Run`, `@ToAssistant`, `@OpenUrl`, `Action([...])` |
| Incremental Editing (`mergeStatements`) | Complete | Statement-level patch merge, `name = null` deletion, reachability pruning |
| Error Recovery ("Drop and Render") | Complete | All spec error codes (`unknown-component`, `missing-required`, `null-required`, `type-mismatch`, `excess-args`, `inline-reserved`, `unknown-function`, `query-cycle`, `no-root`, `parse-failed`, `tool-not-found`), unknown component hook |
| Tree Serialization | Complete | `serializeTree()` round-trips component trees + state defaults back to OpenUI Lang |

---

## Native 3DS Component Catalog (28 Components)

- **Layout**: `Stack` (`row`/`column`/gap), `Card` (`default`/`elevated`/`accent`), `CardHeader`, `Header`, `Separator`, `Tabs`, `TabItem`
- **Typography & Content**: `Text`, `TextContent`, `Tag`, `TagBlock`, `Callout` (`info`/`warning`/`success`/`error`), `Metric` (3D elevated KPI tile), `ProgressBar`, `CodeBlock`, `ListBlock`, `ListItem`, `Row`
- **Stereoscopic 3D Charts & Data**: `BarChart`, `LineChart`, `PieChart`, `Slice`, `Series`, `Table`, `Col`
- **Interactive Controls & Forms**: `Form`, `FormControl`, `Button`, `Buttons`, `Input` (native 3DS `swkbd`), `Select`, `SelectItem`, `Slider`, `Switch`

---

## Architecture

```text
include/
  openui/                  # Reusable platform-agnostic C++17 OpenUI Lang 1.0 library
    value.hpp              # Dynamic Value, ECMA-262 coercion, self-contained JSON parser
    lexer.hpp              # Protocol/fence/comment prep, autoClose(), single-pass lexer
    ast.hpp                # Expression & Statement AST, OpenUIError
    schema.hpp             # LibrarySpec, JSON loader, 3DS standard library, prompt generator
    parser.hpp             # Batch parser, StreamingParser, mergeStatements(), serializeTree()
    evaluator.hpp          # Evaluator, 14 built-in @ functions, query cycle detector
    runtime.hpp            # Reactive Session, $state, forms, 9 validation rules, tools & actions
  openui3ds/               # Reusable Nintendo 3DS Renderer library
    theme.hpp              # 3DS LCD high-contrast palette & stereoscopic 3D depth layers
    canvas.hpp             # Abstract 2D + Stereoscopic 3D drawing & input interface
    citro2d_canvas.hpp     # Native Nintendo 3DS Citro2D/Citro3D + swkbd backend (#ifdef __3DS__)
    sdl2_canvas.hpp        # Desktop Dual-Screen 3DS Simulator backend (#ifndef __3DS__)
    renderer.hpp           # Reusable OpenUI3DS::Renderer (28 components + Inspector)
    stream_client.hpp      # SimulatedStreamer + non-blocking 3DS Wi-Fi HTTP/SSE client
src/
  openui/                  # Core implementation
  openui3ds/               # Renderer, Citro2D, SDL2, and Wi-Fi streaming implementation
app/
  demos.hpp                # 4 interactive showcase OpenUI Lang programs + live patch demo
  main.cpp                 # Full Nintendo 3DS homebrew showcase application
tools/
  proxy_server.py          # Zero-dependency LAN HTTP->HTTPS bridge for 3DS Wi-Fi LLM streaming
tests/
  test_conformance.cpp     # Unit tests + official OpenUI 1.0 conformance fixture runner
```

---

## Installation & Building

### 1. Build for Nintendo 3DS (`.3dsx` for Hardware & Citra / Azahar Emulators)

Install [devkitPro / devkitARM](https://devkitpro.org/wiki/Getting_Started) with the `3ds-dev` package group (`libctru`, `citro2d`, `citro3d`), then run:

```bash
export DEVKITPRO=/opt/devkitpro
export DEVKITARM=$DEVKITPRO/devkitARM
make
```

Or build cleanly anywhere using Docker with zero local toolchain setup:

```bash
docker run --rm -v "$PWD":/src -w /src devkitpro/devkitarm:latest make
```

Copy the resulting `openui3ds.3dsx` to `/3ds/openui3ds/openui3ds.3dsx` on your 3DS SD card (launch via Homebrew Launcher) or open `openui3ds.3dsx` directly in **Azahar** / **Citra**.

### 2. Build & Run on macOS / Linux (Dual-Screen 3DS Simulator + Conformance Tests)

Requires `clang++` (or `g++`) and `SDL2` (`brew install sdl2` on macOS):

```bash
# Build static library, unit/conformance runner, and SDL2 Dual-Screen 3DS Simulator
make -f Makefile.host all

# Run core unit tests
./build/test_conformance

# Run against official OpenUI 1.0 conformance fixtures (59/59 passing)
git clone --depth 1 https://github.com/thesysdev/openui.git /tmp/openui-spec
./build/test_conformance /tmp/openui-spec/spec/fixtures/1.0

# Launch the Dual-Screen 3DS Simulator (400x240 Top + 320x240 Bottom at 2x scale)
./build/openui3ds_sim
```

### 3. Direct Wi-Fi HTTPS LLM Streaming on Your Nintendo 3DS (No Bridge Needed!)

OpenUI 3DS links **`3ds-curl` + `3ds-mbedtls`** with non-blocking `curl_multi_perform()`, so the Nintendo 3DS connects **directly over Wi-Fi via HTTPS** to OpenAI, OpenRouter, Google Gemini's OpenAI-compatible endpoint, or a local Ollama server — **zero external proxy or bridge required**.

Create `sdmc:/3ds/openui3ds/config.json` on your 3DS SD card (or `openui3ds_config.json` on desktop, or simply `export OPENAI_API_KEY="sk-..."`):

```json
{
  "endpoint": "https://api.openai.com/v1/chat/completions",
  "model": "gpt-4o-mini",
  "apiKey": "sk-..."
}
```

Then tap **Ask AI** on the Bottom Screen dock to type any prompt with the native 3DS keyboard (`swkbd`). Every generated `@ToAssistant(...)` button and `Form` submit automatically continues the multi-turn OpenUI conversation directly over 3DS Wi-Fi! *(Optional: place a Mozilla `cacert.pem` at `sdmc:/3ds/openui3ds/cacert.pem` to enable strict peer certificate verification on 3DS.)*

---

## Controls

| Nintendo 3DS | Desktop Simulator | Action |
| --- | --- | --- |
| **Stylus Touch** | **Mouse Click / Drag** | Tap Buttons, Inputs (`swkbd`), Selects, Switches, Sliders, Tabs; drag to scroll |
| **D-Pad Up / Down** | **Arrow Up / Down** | Move focus ring between interactive components |
| **D-Pad Left / Right** | **Arrow Left / Right** | Adjust focused `Slider` value |
| **Circle Pad** | **Hold Arrows** | Smooth scroll both screens |
| **A** | **Enter / Z** | Activate focused component |
| **L / R** | **Q / W** | Switch showcase OpenUI demos (triggers progressive streaming) |
| **X** | **A** | Replay progressive streaming animation |
| **Y** | **S** | Toggle Bottom Screen: **Interactive Touch UI** ↔ **Live Stream & `$state` Inspector** |
| **SELECT** | **Tab** | Apply live incremental OpenUI patch (Demo 1) / Open Wi-Fi stream prompt |
| **3D Depth Slider** | **`[` / `]`** | Adjust stereoscopic 3D parallax depth on Top Screen |
| **START** | **Esc** | Exit cleanly |

---

## Using `libopenui` + `libopenui3ds` in Your Own 3DS Homebrew App

```cpp
#include "openui/runtime.hpp"
#include "openui3ds/citro2d_canvas.hpp"
#include "openui3ds/renderer.hpp"

openui3ds::Citro2DCanvas canvas;
canvas.init();

openui::Session session(openui::createStandard3DSLibrary());
openui3ds::Renderer renderer;

// Stream chunks progressively as they arrive over Wi-Fi or from disk:
session.pushChunk("root = Stack([Header(\"Hello 3DS\"), Metric(\"FPS\", 60)])\n");
session.finishStream();

openui3ds::InputState input;
while (true) {
    canvas.pollInput(input);
    if (input.quitRequested || (input.keysDown & openui3ds::InputState::BTN_START)) break;
    renderer.handleInput(input, session, canvas);
    renderer.renderFrame(canvas, session, input.slider3D);
}
```
