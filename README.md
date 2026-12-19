# OpenUI 3DS

A native [OpenUI Lang 1.0](https://github.com/thesysdev/openui) renderer for the Nintendo 3DS. Ask a model a question and the answer streams in as a real interface across both screens, with the top screen in stereoscopic 3D. The parser, the renderer and the HTTPS call to the model all run on the 3DS, in C++17 with Citro2D. There's no browser, WebView or JavaScript engine.

Built for the [Burn the Chat](https://www.burnthechat.com/) Renderer track.

![A dashboard streaming in on the 3DS top screen](docs/streaming.gif)

[Try it in your browser](https://spjoes.github.io/openui-3ds/), with no 3DS needed. The page runs the real `openui3ds.3dsx` in [Azahar](https://github.com/azahar-emu/azahar), compiled to WebAssembly by [GAEMBOY 3DS Web](https://github.com/DomenicoGonnelli/gaemboy-3ds-web), on a 3D model of the handheld. Click the bottom screen to touch it, and push the 3D slider up for stereoscopic 3D.

[Download the latest release](https://github.com/spjoes/openui-3ds/releases/latest) to run it on a 3DS through the Homebrew Launcher, or in Azahar.

## For judges

This section maps the repo to the Renderer criteria and shows how to check each claim. The quickest check is the [browser demo](https://spjoes.github.io/openui-3ds/). It runs the same `.3dsx` as the release, built by CI from this commit, with nothing to install. Its source is in [`web/`](web).

### Spec coverage

- All 59 official OpenUI 1.0 conformance cases pass at level 1, and all 12 interaction cases pass at level 2. They run against the upstream `spec/fixtures/1.0` on every push (`tests/test_conformance.cpp`).
- The runner applies every rule in the fixtures README:
  - `root`, `errors` (compared as a multiset), `errorObjects`, `unresolved`, `orphans`, `incomplete` and the exact `state`
  - editing `statements`
  - a serialize-and-reparse check for the `*-roundtrip-*` cases
  - for level 2: host events, final state and tool calls
- All 90 components render natively. That includes every component in the official `openuiLibrary`, registered with the official signatures, so the standard system prompt works unchanged.
- The whole language is supported:
  - all 14 `@` built-ins
  - `$state` and two-way `$binding`s
  - forms with all 9 validation rules
  - `Query` and `Mutation` tools, and actions
  - incremental edits (patches)

### Streaming

- The streaming parser closes unfinished brackets and strings as tokens arrive, so the UI is drawn on every frame mid-stream. Only the statement that changed is parsed again.
- Streaming never changes what ends up on screen. `make -f Makefile.host stream-render` streams every demo, every example and the all-components page through the real renderer, one byte at a time and again in random chunks, drawing a full frame after each chunk (24,633 frames). When the stream ends, the frame must equal a one-shot render of the same program, draw call for draw call, on both screens. CI runs it on every push.
- Section 4 of the spec says streaming must give the same result as parsing. That is tested on every case:
  - the streaming cases are also checked as a single batch parse
  - every other case is streamed one character at a time, with each partial frame evaluated, and must end with the same result
- The 3DS streams over its own Wi-Fi, with HTTPS straight to the model's API: OpenAI, ChatGPT sign-in, OpenRouter, Groq, Gemini or Ollama. There's no relay server, and patches update a UI that's already on screen.
- Images download without blocking, through curl's multi interface, and decode one per frame, so the page keeps streaming while they load.

### Code quality

- `libopenui` is platform-independent C++17. The 3DS renderer is split by component family, and one codebase builds both the `.3dsx` and an SDL2 desktop simulator.
- A differential test checks `libopenui` against the official `@openuidev/lang-core` (`make -f Makefile.host differential`). Both run 14,746 programs generated from the fixtures: every prefix of every program, random chunkings and mutations. 12,367 agree, including every official program and all 290 random-chunk streams. The other 2,379 are cut-off or mutated programs, listed with their causes in [`tools/differential/known-differences.txt`](tools/differential/known-differences.txt). In the largest groups, `libopenui` follows the spec text where lang-core doesn't. CI fails on any difference not in that list.
- CI on every push:
  - builds the `.3dsx` with devkitARM
  - runs the unit and conformance suites, then runs them again under ASan and UBSan
  - renders every demo, every example and all 90 components headless (`make -f Makefile.host render-check`)
  - streams them through the renderer and compares the final frame with a one-shot render (`make -f Makefile.host stream-render`)
  - runs the differential test against lang-core (`make -f Makefile.host differential`)
  - fuzzes the pipeline: thousands of malformed programs (cut short, spliced, with stray tokens and bad UTF-8) go through parsing, evaluation, edits and rendering. Section 10 of the spec says generated content must never crash the host (`make -f Makefile.host render-fuzz`).
- The build has no compiler warnings.
- Per-frame caches keep layout and text measurement cheap on the 3DS's 268 MHz CPU.

To run the same checks yourself:

```sh
git clone --depth 1 https://github.com/thesysdev/openui.git /tmp/openui-spec  # on Windows add -c core.autocrlf=false
make -f Makefile.host all && ./build/test_conformance /tmp/openui-spec/spec/fixtures/1.0
make -f Makefile.host render-check
make -f Makefile.host stream-render
make -f Makefile.host render-fuzz FIXTURES=/tmp/openui-spec/spec/fixtures/1.0
make -f Makefile.host differential FIXTURES=/tmp/openui-spec/spec/fixtures/1.0  # needs Node; the list matches the fixtures at b8aa798
```

## How the code is organized

| Part | What it does |
| --- | --- |
| `libopenui`<br>`include/openui/`, `src/openui/` | The platform-independent language core: lexer, streaming parser (`autoClose`, statement caching, `mergeStatements`) and evaluator (all 14 `@` built-ins, ECMA-262 coercion, `$state`, forms and validation, `Query`/`Mutation`, error recovery). |
| `libopenui3ds`<br>`include/openui3ds/`, `src/openui3ds/` | Layout and rendering for the 90 components. It targets Citro2D and Citro3D on the 3DS (`#ifdef __3DS__`) and an SDL2 dual-screen simulator on macOS and Linux. |
| `app/` | The homebrew app: 7 built-in offline demos, a first-run setup wizard, voice prompts, streaming playback and direct HTTPS streaming from the model. |
| `web/` | The browser demo, published to GitHub Pages by CI. |

Inside `src/openui3ds/`, the renderer is split by component family:

| File | Contents |
| --- | --- |
| `renderer.cpp` | The top-screen and touchscreen passes |
| `renderer_layout.cpp` | Layout components |
| `renderer_content.cpp` | Text and content |
| `renderer_charts.cpp` | Charts |
| `renderer_forms.cpp` | Forms |
| `renderer_markdown.cpp` | Markdown |
| `renderer_overlays.cpp` | Modal and calendar overlays |
| `renderer_icons.cpp` | Vector icons |
| `renderer_input.cpp` | Touch and button handling |
| `image_cache.cpp` | Image downloads and decoding |
| `markdown.cpp` | The Markdown parser |
| `normalize.cpp` | Maps official component names onto native widgets |

## Components

Output written for OpenUI's React library renders here unchanged. The parser registers the official signatures, such as `Stat`, `TextContent`, `HorizontalBarChart`, `Accordion`, `Modal`, `RadioGroup`, `DatePicker` and `ImageBlock`. A normalization pass (`src/openui3ds/normalize.cpp`) maps each one onto a native 3DS widget. The forms from the framework examples (`Row`, `Card(title, children, description)`, `Chart(type, labels, series)`) and the older 3DS argument orders still work.

The contest sample renders as-is:

```
root = Card([h, s, b])
h = CardHeader("All green")
s = Stat("Tests", "188")
b = Button("Ship it")
```

There are more samples in [`examples/`](examples/). The simulator loads them as extra demos after the built-in ones. On a 3DS, copy them to `sdmc:/3ds/openui3ds/examples/`.

<details>
<summary>All 90 components</summary>

`Stack`, `Row`, `Card`, `CardHeader`, `InlineHeader`, `Header`, `Separator`, `Tabs`, `TabItem`, `Accordion`, `AccordionItem`, `Steps`, `StepsItem`, `Carousel`, `Modal`, `DualScreen`, `Text`, `BoldText`, `TextContent`, `MarkDownRenderer`, `Label`, `Callout`, `TextCallout`, `CodeBlock`, `Image`, `ImageBlock`, `ImageGallery`, `ImageText`, `ImageTextLarge`, `Icon`, `IconText`, `Tag`, `TagBlock`, `ListBlock`, `ListItem`, `EntityList`, `Stat`, `Metric`, `MetricIndicatorInline`, `MetricIndicatorWithStrikethrough`, `ProgressBar`, `SnippetCardBlock`, `SnippetCardItem`, `OverviewCardBlock`, `OverviewCardItem`, `ContextCardBlock`, `ContextCardItem`, `CompositeCardBlock`, `CompositeCardItem`, `VisualCardBlock`, `VisualCardItem`, `Table`, `Col`, `EditableTable`, `Chart`, `BarChart`, `HorizontalBarChart`, `LineChart`, `AreaChart`, `RadarChart`, `Series`, `PieChart`, `RadialChart`, `SingleStackedBarChart`, `Slice`, `ScatterChart`, `ScatterSeries`, `Point`, `Form`, `FormControl`, `Input`, `TextArea`, `DatePicker`, `Select`, `SelectItem`, `Slider`, `Switch`, `SwitchGroup`, `SwitchItem`, `CheckBoxGroup`, `CheckBoxItem`, `RadioGroup`, `RadioItem`, `Chips`, `ChipItem`, `OptionCards`, `OptionCard`, `Button`, `Buttons`, `IconButton`

</details>

Every component has a native renderer. These work differently on two small screens:

| Component | On the 3DS |
| --- | --- |
| `Image`, `ImageBlock`, `ImageGallery` | Downloaded over Wi-Fi in the background, or read from a `data:` URI or the SD card. They're decoded on the device with [stb_image](https://github.com/nothings/stb) and drawn as GPU textures. JPEG, PNG, GIF and BMP work; WebP and SVG don't. The alt text shows while an image loads or if it fails. |
| `TextContent`, `MarkDownRenderer`, `Callout` | Markdown: headings, bullet and numbered lists, quotes, fenced code, tables, rules, and inline bold, italics, strikethrough, code and links. Links also become buttons on the touchscreen that show a QR code. |
| `Modal` | Dims the page and shows a dialog in front of it, on the top screen in 3D and on the touchscreen with its controls. X or B closes it. |
| `Carousel` | One slide at a time on the top screen, with arrows and position dots on the touchscreen. |
| `DatePicker` | A field that opens a month calendar on the touchscreen while the top screen shows the selection. `range` mode stores `{from, to}`. |
| `Icon`, `IconText`, `IconButton` | The 3DS has no lucide font. About 110 keywords from common lucide names, plus the `category` fallbacks, map onto 54 vector glyphs drawn with lines, circles and triangles. A keyword can appear anywhere in the name, so `circle-check` and `badge-check` both work. Other names show their first letter in a ring. |
| `SnippetCardBlock`, `OverviewCardBlock`, `ContextCardBlock`, `CompositeCardBlock`, `VisualCardBlock` | Cards in rows of equal height on the top screen: two per row, or three for overview cards. `layout: "carousel"` pages through them like `Carousel`. With an `action`, each card becomes a row on the touchscreen that sends the official `Selected item: {...}` context when tapped. A composite card's footer `Button` moves there too. |
| `Chips`, `OptionCards` | Wrapping pills, or a two-column grid of cards, on the touchscreen. The selection is stored under `name` like the official components: a string for `single`, an array of strings for `multiple`. |
| `EditableTable` | The table on the top screen, with edited cells in amber and the selected cell outlined. The touchscreen shows the same grid. Tap a cell to edit it with the software keyboard, or to cycle through a `select` column's options. Save Changes stores the `{id, values}[]` rows as the form field `name` and sends "Save Changes". Reset drops unsaved edits. |
| `ScatterChart` | One color per series, dot size from `z`, and each series at its own 3D depth. |

`make -f Makefile.host render-check` renders all of these headless with 3D on: every built-in demo, every file in `examples/`, [`tests/render/all-components.oui`](tests/render/all-components.oui) (which uses each component at least once), and the Markdown and image tests in `tests/render/`. It fails if a program has errors, if any component falls back to the unknown-component placeholder, or if an image from a file or `data:` URI doesn't decode. CI runs it on every push.

## Using the 3DS hardware

| Feature | How it works |
| --- | --- |
| Two screens | Components that show information render on the 400×240 top screen: `Header`, `Metric`, the charts, `Table`, `Text`, `Callout`, `CodeBlock` and `ProgressBar`. Controls go to the 320×240 touchscreen: `Form`, `Input`, `Select`, `Slider`, `Switch`, `Button` and the `Tabs` strip. A model can also place elements itself with `DualScreen(top, bottom)`. |
| Stereoscopic 3D | The top screen is drawn once for each eye, with the depth scaled by the 3D slider (`osGet3DSliderState()`). Raised cards and charts also shift slightly as you tilt the console, using the accelerometer and gyroscope. |
| Hardware as a `Query` | `Query("3ds_hardware", {}, defaults, refreshSeconds)` returns the battery level, charging state, Wi-Fi bars, 3D slider position, accelerometer and gyroscope readings, and uptime, read through `ptmu`, `ac` and `hid`. |
| Voice prompts | Tap **Mic** on the dock and speak. The app records 16 kHz audio from the microphone (`MICU`) and sends it as a WAV file to Groq's free `whisper-large-v3-turbo` transcription API, over the same HTTPS stack. You can edit the transcript before it goes to the model. |
| Keyboard and links | Tapping an `Input` opens the system keyboard (`swkbd`). Tapping an `@OpenUrl` button, or a web citation from the model, shows a QR code on the top screen, with an option to open the 3DS browser. |
| Wi-Fi HTTPS | The app links `3ds-curl` and `3ds-mbedtls` and calls the model's API directly with non-blocking `curl_multi_perform()`, with no proxy on your network. |

## Running it on a 3DS or in an emulator

1. Download `openui3ds.3dsx` from the [latest release](https://github.com/spjoes/openui-3ds/releases/latest), or the `openui3ds-homebrew` artifact from any [Actions run](https://github.com/spjoes/openui-3ds/actions).
2. Copy it to `/3ds/openui3ds/openui3ds.3dsx` on your SD card, or open it in Azahar.
3. On first launch a setup wizard appears. Tap **Skip setup** to go straight to the 7 built-in demos.

The demos stream offline, so you can try everything with no API key or network. Press L and R to switch demos, and X to replay a stream.

For more pages, unzip `openui3ds-examples.zip` from the same release into `/3ds/openui3ds/` on the SD card (in Azahar, its `sdmc` folder). The files show up as extra demos after the built-in ones.

### Building the `.3dsx`

Install [devkitPro](https://devkitpro.org/wiki/Getting_Started) with the `3ds-dev` and `3ds-curl` packages, then run:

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

## Desktop simulator and tests

The simulator runs on macOS and Linux and needs `clang++` (or `g++`), `SDL2` and `libcurl`.

```bash
make -f Makefile.host all

# Unit tests
./build/test_conformance

# Official OpenUI 1.0 conformance fixtures (59/59 at level 1, 12/12 at level 2)
git clone --depth 1 https://github.com/thesysdev/openui.git /tmp/openui-spec
./build/test_conformance /tmp/openui-spec/spec/fixtures/1.0

# The dual-screen simulator
./build/openui3ds_sim

# Render every demo, example and tests/render/*.oui headless, as CI does
make -f Makefile.host render-check
```

<details>
<summary>Simulator flags</summary>

```bash
./build/openui3ds_sim --demo 5                        # start on a demo (number or name)
./build/openui3ds_sim --file examples/sales-kpis.oui  # open a file
./build/openui3ds_sim --demo 5 --screenshot out.bmp   # render once and save both screens
./build/openui3ds_sim --setup 3                       # open the setup wizard at a step
./build/openui3ds_sim --file examples/trip-planner.oui --screenshot out.bmp \
  --shot-delay 5000 --taps "160,82;140,130"           # wait for images and tap the touchscreen first
./build/openui3ds_sim --demo 1 --record frames/ 8000  # stream a demo and save a frame every 50 ms
```

</details>

## Connecting a model

On first launch, a setup wizard walks you through connecting a model and, optionally, a Groq key for voice. Press SELECT to open it again at any time.

### Sign in with ChatGPT (no API key)

Tap **Sign In** on the bottom dock. The 3DS starts an OAuth 2.0 PKCE (`S256`) sign-in, listens once for the callback on port `1455`, and shows a QR code on the top screen. On macOS the simulator opens your browser instead.

Scan the code with your phone and approve. The 3DS then saves the access and refresh tokens to `sdmc:/3ds/openui3ds/config.json` (or `openui3ds_config.json` on desktop).

After signing in, tap **ChatGPT OK** to pick from the models on your account (`/v1/models`). Requests use the Responses API (`/v1/responses`) with `web_search` turned on.

### API key or local Ollama

Create `sdmc:/3ds/openui3ds/config.json` (or `openui3ds_config.json` on desktop), or set `OPENAI_API_KEY`:

```json
{
  "endpoint": "https://api.openai.com/v1/chat/completions",
  "model": "gpt-4o-mini",
  "apiKey": "sk-..."
}
```

Any OpenAI-compatible endpoint works: OpenAI, OpenRouter, Groq, Gemini's OpenAI endpoint, or `http://<lan-ip>:11434/v1/chat/completions` for Ollama. If you enter a key starting with `sk-or-` or `gsk_` in the wizard, it switches the endpoint to OpenRouter or Groq for you.

### Voice (optional)

Create a free key at [console.groq.com/keys](https://console.groq.com/keys). The wizard shows a QR code for that page. Enter the key in step 3 of setup, or add `"sttApiKey": "gsk_..."` to the config file. On desktop, the simulator uses your default microphone through SDL2.

## Controls

| 3DS | Simulator | Action |
| --- | --- | --- |
| Touch or drag | Click or drag | Use controls; scroll the bottom screen, or the top one if the bottom fits |
| D-pad up/down | Up/Down arrows | Move focus between controls |
| D-pad left/right | Left/Right arrows | Adjust the focused `Slider` |
| Circle Pad | Hold the arrows | Scroll the top screen |
| A | Enter or Z | Activate the focused control |
| B | Backspace or X | Close an overlay |
| L / R | Q / W | Switch between the built-in demos |
| X | A | Replay the stream |
| Y | S | Switch between the control deck and the stream and `$state` inspector |
| SELECT | Tab | Apply the edit patch (demo 1), or open setup |
| 3D slider | `[` / `]` | Adjust the 3D depth |
| START | Esc | Quit |

## Embedding the library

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

## Notes

### TLS certificates

`3ds-mbedtls` has no certificate store of its own, and the 3DS's built-in one is too old for today's sites. Luma3DS and the Homebrew Menu (2.4.2 and later) ship Mozilla's bundle at `sdmc:/config/ssl/cacert.pem`, and the app checks certificates against it, or against `sdmc:/3ds/openui3ds/cacert.pem` if you put one there. With neither file, HTTPS still works but without certificate checks, so update Luma3DS if yours is missing.

### Image limits

Downloads are capped at 6 MB and 6 megapixels, decoded one per frame, and scaled down to at most 512 px on the long side. Up to 12 stay in texture memory; older ones are freed and reload if they come back on screen. Relative paths are read from `sdmc:/3ds/openui3ds/`.

### If the ChatGPT callback is blocked

Some routers block traffic from your phone to the 3DS on port `1455`. If yours does, tap **Paste Auth Code (`swkbd`)** on the bottom screen and paste the `code` parameter, or the whole redirect URL.

### Queries while streaming

As section 4.6 of the spec requires, `Query` statements show their default values while the stream is coming in, and run once it completes.

## Third-party code

- `third_party/stb/stb_image.h` is [stb_image](https://github.com/nothings/stb) by Sean Barrett, public domain or MIT (see the end of the file).
- The browser demo uses [three.js](https://threejs.org/) (MIT), vendored in `web/vendor/three/`. It downloads [GAEMBOY 3DS Web](https://github.com/DomenicoGonnelli/gaemboy-3ds-web) and [Azahar](https://github.com/azahar-emu/azahar), both GPLv3, at build time; the source for the published build is linked from the page.
