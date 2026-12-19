# OpenUI 3DS

Generative UI on a 2011 handheld. Ask a model a question and the answer streams in as a real interface across both screens of a Nintendo 3DS, with the top screen in stereoscopic 3D. Everything runs on the 3DS: the parser, the renderer and the HTTPS call to the model.

![A dashboard streaming in on the 3DS top screen](docs/streaming.gif)

**[▶ Try it in your browser](https://spjoes.github.io/openui-3ds/)**: no 3DS needed. The real `openui3ds.3dsx` runs on a 3D model of the handheld, in [Azahar](https://github.com/azahar-emu/azahar) compiled to WebAssembly by [GAEMBOY 3DS Web](https://github.com/DomenicoGonnelli/gaemboy-3ds-web). Click the bottom screen to touch it, and push the 3D slider for stereoscopic 3D.

**[Download the latest release](https://github.com/spjoes/openui-3ds/releases/latest)** (`openui3ds.3dsx`, for the Homebrew Launcher or Azahar).

## For judges

How the repo maps to the Renderer criteria, and how to check each claim.

The quickest check is the [browser demo](https://spjoes.github.io/openui-3ds/): the same `.3dsx` as the release, built by CI from this commit, with nothing to install. Its source is in [`web/`](web).

**Spec coverage**
- All **59/59** official OpenUI 1.0 conformance cases pass at level 1 and all **12/12** interaction cases at level 2, run against the upstream `spec/fixtures/1.0` on every push (`tests/test_conformance.cpp`).
- The runner applies every rule in the fixtures README: `root`, `errors` (as a multiset), `errorObjects`, `unresolved`, `orphans`, `incomplete`, exact `state`, editing `statements`, a serialize-and-reparse check for `*-roundtrip-*` cases, and for level 2 the host events, final state and tool calls.
- All **90** components render natively, including every component in the official `openuiLibrary`, registered with the official signatures so the standard system prompt works unchanged.
- The full language: all 14 `@` built-ins, `$state` and two-way `$binding`s, forms with all 9 validation rules, `Query`/`Mutation` tools, actions, and incremental edits (patches).

**Streaming quality**
- The streaming parser closes unfinished brackets and strings as tokens arrive, so the UI draws on every frame mid-stream. It re-parses only the statement that changed.
- Streaming equals parsing (spec section 4) is tested on every case, not just the streaming ones: the streaming cases are also checked as a batch parse, and every other case is streamed one character at a time, with each partial frame evaluated, and must give the same result.
- The 3DS streams over its own Wi-Fi with HTTPS straight from the model's API (OpenAI, ChatGPT sign-in, OpenRouter, Groq, Gemini or Ollama). There's no relay server, and patches update a UI that's already on screen.
- Images download without blocking (curl's multi interface) and decode one per frame, so the page keeps streaming while they load.

**Code quality**
- `libopenui` is platform-independent C++17. The 3DS renderer is split by component family, and one codebase builds both the `.3dsx` and an SDL2 simulator.
- CI on every push:
  - builds the `.3dsx` with devkitARM
  - runs the unit and conformance suites, and again under ASan and UBSan
  - renders every demo, example and all 90 components headless (`make -f Makefile.host render-check`)
  - fuzzes the pipeline: thousands of malformed programs (cut short, spliced, with stray tokens and bad UTF-8) streamed through parsing, evaluation, edits and rendering, because generated content must never crash the host (spec section 10; `make -f Makefile.host render-fuzz`)
- 0 compiler warnings.
- Per-frame caches keep layout and text measurement cheap on the 3DS's 268 MHz CPU.

```sh
git clone --depth 1 https://github.com/thesysdev/openui.git /tmp/openui-spec  # on Windows add -c core.autocrlf=false
make -f Makefile.host all && ./build/test_conformance /tmp/openui-spec/spec/fixtures/1.0
make -f Makefile.host render-check
make -f Makefile.host render-fuzz FIXTURES=/tmp/openui-spec/spec/fixtures/1.0
```

Native C++17 [OpenUI Lang 1.0](https://github.com/thesysdev/openui) parser, runtime, and Citro2D renderer for the Nintendo 3DS. No browser, WebView, or JavaScript engine. Built for the [Burn the Chat](https://www.burnthechat.com/) Renderer track.

The repo is split into two libraries and a showcase app:

- `libopenui` (`include/openui/`, `src/openui/`): platform-independent C++17 OpenUI Lang 1.0 lexer, streaming parser (`autoClose`, statement caching, `mergeStatements`), evaluator (all 14 `@` built-ins, ECMA-262 coercion, `$state`, forms, all 9 validation rules, `Query`/`Mutation`, error recovery). Passes all **59/59** official OpenUI 1.0 conformance fixtures (level 1) and all **12/12** interaction cases (level 2: clicks, typing and tool results replayed against the runtime, checking host events, state and tool calls).
- `libopenui3ds` (`include/openui3ds/`, `src/openui3ds/`): layout engine and renderer for 90 components (the official OpenUI `openuiLibrary` set plus 3DS additions) targeting Citro2D/Citro3D on 3DS (`#ifdef __3DS__`) and an SDL2 dual-screen simulator on macOS/Linux (`#ifndef __3DS__`).
  The renderer is split by component family: `renderer_layout.cpp`, `renderer_content.cpp`, `renderer_charts.cpp`, `renderer_forms.cpp` and `renderer_markdown.cpp`, with screen passes in `renderer.cpp`, Modal and calendar overlays in `renderer_overlays.cpp`, vector icons in `renderer_icons.cpp`, and touch and button handling in `renderer_input.cpp`. `image_cache.cpp` downloads and decodes images; `markdown.cpp` parses Markdown.
- `app/`: homebrew app with 7 built-in offline demos, a first-run setup wizard, voice prompts, live progressive streaming playback, and direct HTTPS LLM streaming over 3DS Wi-Fi.

## Official component names

Output written for OpenUI's React library renders here unchanged. The parser registers the official signatures (`Stat`, `TextContent`, `HorizontalBarChart`, `AreaChart`, `RadarChart`, `RadialChart`, `SingleStackedBarChart`, `Steps`, `Accordion`, `Modal`, `EntityList`, `RadioGroup`, `CheckBoxGroup`, `SwitchGroup`, `TextArea`, `DatePicker`, `MarkDownRenderer`, `ImageBlock`, and the rest), and a normalization pass (`src/openui3ds/normalize.cpp`) maps each one onto a native 3DS widget. The framework-example forms (`Row`, `Card(title, children, description)`, `Chart(type, labels, series)`) and the older 3DS argument orders still work.

The contest sample renders as-is:

```
root = Card([h, s, b])
h = CardHeader("All green")
s = Stat("Tests", "188")
b = Button("Ship it")
```

More samples are in [`examples/`](examples/). The simulator loads them as extra demos after the built-in ones; on a 3DS, copy them to `sdmc:/3ds/openui3ds/examples/`.

## Component support

All 90 components in the library render on the 3DS:

`Stack`, `Row`, `Card`, `CardHeader`, `InlineHeader`, `Header`, `Separator`, `Tabs`, `TabItem`, `Accordion`, `AccordionItem`, `Steps`, `StepsItem`, `Carousel`, `Modal`, `DualScreen`, `Text`, `BoldText`, `TextContent`, `MarkDownRenderer`, `Label`, `Callout`, `TextCallout`, `CodeBlock`, `Image`, `ImageBlock`, `ImageGallery`, `ImageText`, `ImageTextLarge`, `Icon`, `IconText`, `Tag`, `TagBlock`, `ListBlock`, `ListItem`, `EntityList`, `Stat`, `Metric`, `MetricIndicatorInline`, `MetricIndicatorWithStrikethrough`, `ProgressBar`, `SnippetCardBlock`, `SnippetCardItem`, `OverviewCardBlock`, `OverviewCardItem`, `ContextCardBlock`, `ContextCardItem`, `CompositeCardBlock`, `CompositeCardItem`, `VisualCardBlock`, `VisualCardItem`, `Table`, `Col`, `EditableTable`, `Chart`, `BarChart`, `HorizontalBarChart`, `LineChart`, `AreaChart`, `RadarChart`, `Series`, `PieChart`, `RadialChart`, `SingleStackedBarChart`, `Slice`, `ScatterChart`, `ScatterSeries`, `Point`, `Form`, `FormControl`, `Input`, `TextArea`, `DatePicker`, `Select`, `SelectItem`, `Slider`, `Switch`, `SwitchGroup`, `SwitchItem`, `CheckBoxGroup`, `CheckBoxItem`, `RadioGroup`, `RadioItem`, `Chips`, `ChipItem`, `OptionCards`, `OptionCard`, `Button`, `Buttons`, `IconButton`.

Each one has a native renderer. Some work differently on two small screens:

| Component | On the 3DS |
|---|---|
| `Image`, `ImageBlock`, `ImageGallery` | Downloaded over Wi-Fi in the background (or read from a `data:` URI or the SD card), decoded on the device with [stb_image](https://github.com/nothings/stb) and drawn as GPU textures. JPEG, PNG, GIF and BMP; not WebP or SVG. The alt text shows while an image loads or if it fails. |
| `TextContent`, `MarkDownRenderer`, `Callout` | Markdown: headings, bullet and numbered lists, quotes, fenced code, tables, rules, and inline bold, italics, strikethrough, code and links. Links also become buttons with a QR code on the touchscreen. |
| `Modal` | Dims the page and floats a dialog in front of it, on the top screen in 3D and on the touchscreen with its controls. X or B closes it. |
| `Carousel` | One slide at a time on the top screen, with arrows and position dots on the touchscreen. |
| `DatePicker` | A field that opens a month calendar on the touchscreen, while the top screen shows the selection. `range` mode stores `{from, to}`. |
| `Icon`, `IconText`, `IconButton` | There's no lucide font on the 3DS, so about 110 keywords from common lucide names (matched anywhere in the name, so `circle-check` and `badge-check` both work), plus the `category` fallbacks, map onto 54 vector glyphs drawn with lines, circles and triangles. Other names show their initial in a ring. |
| `SnippetCardBlock`, `OverviewCardBlock`, `ContextCardBlock`, `CompositeCardBlock`, `VisualCardBlock` | Cards in rows of equal height on the top screen (two per row, three for overview cards); `layout: "carousel"` pages through them like `Carousel`. With an `action`, each card becomes a tappable row on the touchscreen that sends the official `Selected item: {...}` context; a composite card's footer `Button` also moves there. |
| `Chips`, `OptionCards` | Wrapping pills or a two-column grid of cards on the touchscreen. The selection is stored under `name` like the official components: a string for `single`, a string array for `multiple`. |
| `EditableTable` | The table on the top screen, with edited cells in amber and the picked cell outlined. The touchscreen shows the same grid: tap a cell to edit it with the software keyboard, or to cycle a `select` column's options. Save Changes stores the `{id, values}[]` rows as the form field `name` and sends "Save Changes"; Reset drops unsaved edits. |
| `ScatterChart` | One color per series, dot size from `z`, each series at its own 3D depth. |

`make -f Makefile.host render-check` renders every built-in demo, every file in `examples/`, and [`tests/render/all-components.oui`](tests/render/all-components.oui) (which uses each component at least once) headless, with 3D on, plus the Markdown and image tests in `tests/render/`. It fails if a program has errors, any component falls back to the unknown-component placeholder, or an image from a file or `data:` URI doesn't decode. CI runs it on every push.

## How it uses the 3DS

- **Dual-screen routing**: visual components (`Header`, `Metric`, `BarChart`, `LineChart`, `PieChart`, `Table`, `Text`, `Callout`, `CodeBlock`, `ProgressBar`) render on the 400x240 top screen. Interactive controls (`Form`, `Input`, `Select`, `Slider`, `Switch`, `Button`, `Tabs` strip) route to the 320x240 bottom touchscreen. Models can also place elements explicitly with `DualScreen(top, bottom)`.
- **Stereoscopic 3D and motion**: top screen renders left/right eye passes scaled by `osGet3DSliderState()`, plus accelerometer/gyroscope tilt parallax on elevated cards and charts.
- **Hardware telemetry as an OpenUI Query**: registers `Query("3ds_hardware", {}, defaults, refreshSeconds)` using `ptmu`, `ac`, and `hid` (battery %, charging, Wi-Fi bars, 3D slider, accelerometer/gyro, uptime).
- **Voice prompts**: tap **Mic** on the dock and speak. The app records 16 kHz PCM from the 3DS microphone (`MICU`), wraps it as WAV, and uploads it to Groq's free `whisper-large-v3-turbo` transcription endpoint over the same Wi-Fi HTTPS stack. You can review or edit the transcript before it's sent to the model.
- **Keyboard and links**: tapping an `Input` opens the system `swkbd` applet. Tapping an `@OpenUrl` button (or an extracted web citation) shows a scannable QR code on the top screen with an option to launch the 3DS browser applet.
- **Direct Wi-Fi HTTPS**: links `3ds-curl` + `3ds-mbedtls` with non-blocking `curl_multi_perform()` so the 3DS calls OpenAI, OpenRouter, Gemini, or local Ollama directly without a LAN proxy.

## Running on a 3DS or Emulator

Download `openui3ds.3dsx` from the [latest release](https://github.com/spjoes/openui-3ds/releases/latest) (or the `openui3ds-homebrew` artifact of any [GitHub Actions run](https://github.com/spjoes/openui-3ds/actions)), then copy it to `/3ds/openui3ds/openui3ds.3dsx` on your SD card or open it in Azahar / Citra.

The first launch shows a setup wizard; tap **Skip setup** to go straight to the 7 built-in demos. They stream offline, so you can try everything with no API key or network: press L/R to switch demos and X to replay a stream. For more pages, unzip `openui3ds-examples.zip` from the same release into `/3ds/openui3ds/` on the SD card (in Azahar: its `sdmc` folder); the files show up as extra demos after the built-in ones.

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

# Run official OpenUI 1.0 conformance fixtures (59/59 level 1, 12/12 level 2 interactions)
git clone --depth 1 https://github.com/thesysdev/openui.git /tmp/openui-spec
./build/test_conformance /tmp/openui-spec/spec/fixtures/1.0

# Launch the dual-screen 3DS simulator
./build/openui3ds_sim

# Useful flags
./build/openui3ds_sim --demo 5               # start on a demo (number or name)
./build/openui3ds_sim --file examples/sales-kpis.oui
./build/openui3ds_sim --demo 5 --screenshot out.bmp   # render once, save both screens
./build/openui3ds_sim --setup 3              # open the setup wizard at a step
./build/openui3ds_sim --file examples/trip-planner.oui --screenshot out.bmp \
  --shot-delay 5000 --taps "160,82;140,130"   # wait for images, tap the touchscreen first
./build/openui3ds_sim --demo 1 --record frames/ 8000   # stream a demo, save a frame every 50 ms

# Render-check every demo, example and tests/render/*.oui headless (what CI runs)
make -f Makefile.host render-check
```

## Connecting an LLM

On first launch a setup wizard walks through connecting a model and an optional Groq key for voice. Press SELECT to reopen it any time.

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

Any OpenAI-compatible endpoint works (OpenAI, OpenRouter, Groq, Gemini's OpenAI endpoint, or `http://<lan-ip>:11434/v1/chat/completions` for Ollama). Keys starting with `sk-or-` or `gsk_` entered in the wizard switch the endpoint to OpenRouter or Groq automatically.

### Voice (optional)

Create a free key at [console.groq.com/keys](https://console.groq.com/keys) (the wizard shows a QR code for it) and enter it in setup step 3, or add `"sttApiKey": "gsk_..."` to the config file. On desktop the simulator uses your default microphone through SDL2.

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
| SELECT | Tab | Apply incremental edit patch (Demo 1) or open setup |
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

## Notes & Quirks

- **TLS certificates on 3DS**: `3ds-mbedtls` has no CA store of its own, and the 3DS's built-in one is too old for today's sites. Luma3DS and the Homebrew Menu (2.4.2+) ship Mozilla's bundle at `sdmc:/config/ssl/cacert.pem`, and the app verifies certificates against it (or against `sdmc:/3ds/openui3ds/cacert.pem` if you put one there). With neither file, HTTPS still works but without certificate checks, so update Luma3DS if yours is missing.
- **Images**: downloads are capped at 6 MB and 6 megapixels, decoded one per frame, and downscaled to at most 512 px on the long side. Up to 12 stay in texture memory; older ones are freed and reload if they come back on screen. Relative paths are read from `sdmc:/3ds/openui3ds/`.
- **OAuth callback fallback**: If your router blocks phone-to-3DS traffic on port `1455` during Sign in with ChatGPT, tap **Paste Auth Code (`swkbd`)** on the bottom screen and paste the `code` parameter (or full redirect URL).
- **Queries while streaming**: Per OpenUI Lang 1.0 (§4.6), `Query` statements render their default values while streaming and execute once the stream completes.

## Third-party code

`third_party/stb/stb_image.h` is [stb_image](https://github.com/nothings/stb) by Sean Barrett, public domain or MIT (see the end of the file).
