# OpenUI 3DS

Native C++17 [OpenUI Lang 1.0](https://github.com/thesysdev/openui) parser, runtime, and Citro2D renderer for the Nintendo 3DS. No browser, WebView, or JavaScript engine. Built for the [Burn the Chat](https://www.burnthechat.com/) Renderer track.

The repo is split into two libraries and a showcase app:

- `libopenui` (`include/openui/`, `src/openui/`): platform-independent C++17 OpenUI Lang 1.0 lexer, streaming parser (`autoClose`, statement caching, `mergeStatements`), evaluator (all 14 `@` built-ins, ECMA-262 coercion, `$state`, forms, all 9 validation rules, `Query`/`Mutation`, error recovery). Passes **59/59** official OpenUI 1.0 conformance fixtures.
- `libopenui3ds` (`include/openui3ds/`, `src/openui3ds/`): layout engine and 29-component renderer targeting Citro2D/Citro3D on 3DS (`#ifdef __3DS__`) and an SDL2 dual-screen simulator on macOS/Linux (`#ifndef __3DS__`).
- `app/`: homebrew app with 5 built-in offline demos, live progressive streaming playback, and direct HTTPS LLM streaming over 3DS Wi-Fi.

## How it uses the 3DS

- **Dual-screen routing**: visual components (`Header`, `Metric`, `BarChart`, `LineChart`, `PieChart`, `Table`, `Text`, `Callout`, `CodeBlock`, `ProgressBar`) render on the 400x240 top screen. Interactive controls (`Form`, `Input`, `Select`, `Slider`, `Switch`, `Button`, `Tabs` strip) route to the 320x240 bottom touchscreen. Models can also place elements explicitly with `DualScreen(top, bottom)`.
- **Stereoscopic 3D and motion**: top screen renders left/right eye passes scaled by `osGet3DSliderState()`, plus accelerometer/gyroscope tilt parallax on elevated cards and charts.
- **Hardware telemetry as an OpenUI Query**: registers `Query("3ds_hardware", {}, defaults, refreshSeconds)` using `ptmu`, `ac`, and `hid` (battery %, charging, Wi-Fi bars, 3D slider, accelerometer/gyro, uptime).
- **Keyboard and links**: tapping an `Input` opens the system `swkbd` applet. Tapping an `@OpenUrl` button (or an extracted web citation) shows a scannable QR code on the top screen with an option to launch the 3DS browser applet.
- **Direct Wi-Fi HTTPS**: links `3ds-curl` + `3ds-mbedtls` with non-blocking `curl_multi_perform()` so the 3DS calls OpenAI, OpenRouter, Gemini, or local Ollama directly without a LAN proxy.

## Running on a 3DS or Emulator

Download `openui3ds.3dsx` from the latest [GitHub Actions run](https://github.com/spjoes/openui-3ds/actions) (artifact `openui3ds-homebrew`), then copy it to `/3ds/openui3ds/openui3ds.3dsx` on your SD card or open it in Azahar / Citra.

To build `.3dsx` locally, install [devkitPro](https://devkitpro.org/wiki/Getting_Started) (`3ds-dev` and `3ds-curl`) and run:

```bash
export DEVKITPRO=/opt/devkitpro
export DEVKITARM=$DEVKITPRO/devkitARM
make
```

Or build in Docker:

```bash
docker run --rm -v "$PWD":/src -w /src devkitpro/devkitarm:latest \
  sh -c "dkp-pacman -Sy --noconfirm 3ds-curl && make"
```

## Running on macOS / Linux (Desktop Simulator & Tests)

Requires `clang++` (or `g++`), `SDL2`, and `libcurl`:

```bash
make -f Makefile.host all

# Run unit tests
./build/test_conformance

# Run official OpenUI 1.0 conformance fixtures (59/59)
git clone --depth 1 https://github.com/thesysdev/openui.git /tmp/openui-spec
./build/test_conformance /tmp/openui-spec/spec/fixtures/1.0

# Launch the dual-screen 3DS simulator
./build/openui3ds_sim
```

## Connecting an LLM

### Option 1: Sign in with ChatGPT (no API key)

Tap **Sign In** on the bottom dock. The 3DS starts an OAuth 2.0 PKCE (`S256`) session, opens a one-shot callback listener on port `1455`, and renders a QR code on the top screen (on macOS, the simulator opens your browser directly). Scan it with your phone, approve ChatGPT plan usage, and the 3DS exchanges and saves the access/refresh tokens to `sdmc:/3ds/openui3ds/config.json` (or `openui3ds_config.json` on desktop).

After signing in, tap **ChatGPT OK** to pick from the models available on your account (`/v1/models`). Requests use the Responses API (`/v1/responses`) with `web_search` enabled.

### Option 2: API key or local Ollama

Create `sdmc:/3ds/openui3ds/config.json` (or `openui3ds_config.json` on desktop, or `export OPENAI_API_KEY="sk-..."`):

```json
{
  "endpoint": "https://api.openai.com/v1/chat/completions",
  "model": "gpt-4o-mini",
  "apiKey": "sk-..."
}
```

Any OpenAI-compatible endpoint works (OpenAI, OpenRouter, Gemini's OpenAI endpoint, or `http://<lan-ip>:11434/v1/chat/completions` for Ollama).

## Controls

| 3DS | Simulator | Action |
| --- | --- | --- |
| Touch / Drag | Mouse Click / Drag | Interact with controls, scroll bottom (or top if bottom fits) |
| D-Pad Up / Down | Arrow Up / Down | Move focus between controls |
| D-Pad Left / Right | Arrow Left / Right | Adjust focused `Slider` |
| Circle Pad | Hold Arrows | Scroll top screen |
| A | Enter / Z | Activate focused control |
| B | Backspace / X | Close overlay |
| L / R | Q / W | Switch built-in demos |
| X | A | Replay progressive stream |
| Y | S | Toggle Control Deck / Stream & `$state` Inspector |
| SELECT | Tab | Apply incremental edit patch (Demo 1) or edit endpoint URL |
| 3D Slider | `[` / `]` | Adjust stereoscopic 3D depth |
| START | Esc | Exit |

## Embedding the Library

```cpp
#include "openui/runtime.hpp"
#include "openui3ds/citro2d_canvas.hpp"
#include "openui3ds/renderer.hpp"

openui3ds::Citro2DCanvas canvas;
canvas.init();

openui::Session session(openui::createStandard3DSLibrary());
openui3ds::Renderer renderer;

session.pushChunk("root = Stack([Header(\"Hello 3DS\"), Metric(\"FPS\", 60)])\n");
session.finishStream();

openui3ds::InputState input;
while (true) {
    canvas.pollInput(input);
    if (input.quitRequested || (input.keysDown & openui3ds::InputState::BTN_START)) break;
    session.tick(canvas.nowMs());
    renderer.handleInput(input, session, canvas);
    renderer.renderFrame(canvas, session, input.slider3D);
}
```

Supported components (29): `DualScreen`, `Stack`, `Card`, `CardHeader`, `Header`, `Separator`, `Tabs`, `TabItem`, `Text`, `TextContent`, `Tag`, `TagBlock`, `Callout`, `Metric`, `ProgressBar`, `CodeBlock`, `ListBlock`, `ListItem`, `Row`, `Series`, `BarChart`, `LineChart`, `PieChart`, `Slice`, `Table`, `Col`, `Button`, `Buttons`, `Form`, `FormControl`, `Input`, `Select`, `SelectItem`, `Slider`, `Switch`.

## Notes & Quirks

- **TLS certificates on 3DS**: `3ds-mbedtls` has no system CA bundle. If you place a Mozilla `cacert.pem` at `sdmc:/3ds/openui3ds/cacert.pem`, peer verification is enabled automatically; otherwise it falls back to unverified TLS so HTTPS works out of the box.
- **OAuth callback fallback**: If your router blocks phone-to-3DS traffic on port `1455` during Sign in with ChatGPT, tap **Paste Auth Code (`swkbd`)** on the bottom screen and paste the `code` parameter (or full redirect URL).
- **Queries while streaming**: Per OpenUI Lang 1.0 (§4.6), `Query` statements render their default values while streaming and execute once the stream completes.
