# OpenUI 3DS

A native [OpenUI Lang 1.0](https://github.com/thesysdev/openui) renderer for the Nintendo 3DS. Ask a model a question and the answer streams in as a real interface across both screens, with the top screen in stereoscopic 3D. The parser, the renderer, and the HTTPS call to the model all run on the 3DS, in C++17 with Citro2D. There's no browser, WebView, or JavaScript engine.

Built for the [Burn the Chat](https://www.burnthechat.com/) Renderer track.

![A dashboard streaming in on the 3DS top screen](docs/streaming.gif)

[Try it in your browser](https://spjoes.github.io/openui-3ds/), with no 3DS needed. The page runs the real `openui3ds.3dsx` in [Azahar](https://github.com/azahar-emu/azahar), compiled to WebAssembly by [GAEMBOY 3DS Web](https://github.com/DomenicoGonnelli/gaemboy-3ds-web), on a 3D model of the handheld. Click the bottom screen to touch it, and push the 3D slider up for stereoscopic 3D.

[Download the latest release](https://github.com/spjoes/openui-3ds/releases/latest) to run it on a 3DS through the Homebrew Launcher, or in Azahar.

## For judges

The quickest check is the [browser demo](https://spjoes.github.io/openui-3ds/). It runs the same `.3dsx` as the release, built by CI from this commit, with nothing to install. Its source is in [`web/`](web).

Each claim below has a command that checks it. Clone the official fixtures first:

```sh
git clone --depth 1 https://github.com/thesysdev/openui.git /tmp/openui-spec
F=/tmp/openui-spec/spec/fixtures/1.0
```

| Claim | Command |
|---|---|
| All 59 conformance cases pass at level 1, and all 12 interaction cases pass at level 2. | `make -f Makefile.host all test FIXTURES=$F` |
| The 12 interaction cases also pass when the test taps the widgets the renderer drew. | `make -f Makefile.host stream-render FIXTURES=$F` |
| Streaming doesn't change the result. After 25,137 streamed frames, the last frame of each program matches its one-shot render, draw call for draw call. | `make -f Makefile.host stream-render FIXTURES=$F` |
| 19 form controls used mid-stream keep their values to the end. 8 tabs, sections, and carousel slides picked mid-stream stay picked. | `make -f Makefile.host stream-render FIXTURES=$F` |
| Every complete program gives the same result as the official `lang-core`, in any chunking. The 2,108 cut-off or mutated programs that differ are listed by cause. | `make -f Makefile.host differential FIXTURES=$F` (needs Node) |
| All 94 components render, including the chat library. | `make -f Makefile.host render-check` |
| Programs nested up to 50,000 levels deep don't crash. `lang-core` overflows its stack on several of them. | `make -f Makefile.host test deep-check FIXTURES=$F` |
| On an Old 3DS, the median streamed frame takes 16.5 ms, one screen refresh at 60 FPS. 95% take at most 33.2 ms, two refreshes. [Speed on a real 3DS](#speed-on-a-real-3ds) says how to measure your own 3DS. | `python3 tools/bench_table.py docs/bench/bench-old3ds.csv docs/bench/bench-old3ds-3d.csv` |

On Linux you can also run the simulator without building it. Download `openui3ds-sim-linux-x86_64.tar.gz` from the [latest release](https://github.com/spjoes/openui-3ds/releases/latest), unpack it, and run `./openui3ds_sim` in the `openui3ds-sim` folder. It needs SDL2 and libcurl: `sudo apt install libsdl2-2.0-0 curl`.

### Spec coverage

- All 59 official OpenUI 1.0 conformance cases pass at level 1, and all 12 interaction cases pass at level 2. `tests/test_conformance.cpp` runs them against the upstream `spec/fixtures/1.0` on every push.
- The 12 interaction cases also pass through the real renderer. `tests/test_render_stream.cpp` draws each frame and taps the widget the case names, at the center of where it was drawn on the touchscreen. It scrolls the widget into view first if needed. Typing goes through the same keyboard call that opens `swkbd` on the 3DS.
- The runner applies every rule in the fixtures README:
  - `root`, `errors` as a multiset, `errorObjects`, `unresolved`, `orphans`, `incomplete`, and the exact `state`
  - editing `statements`
  - a serialize-and-reparse check for the `*-roundtrip-*` cases
  - for level 2: host events, final state, and tool calls
- All 94 components render natively. That includes every component in the official `openuiLibrary` and in the chat library, `openuiChatLibrary`. They're registered with the official signatures, so the standard system prompts work unchanged.
- `libopenui` supports the whole language:
  - all 14 `@` built-ins
  - `$state` and two-way `$binding`s
  - forms with all 9 validation rules
  - `Query` and `Mutation` tools, and actions
  - incremental edits (patches)
- Tool errors follow sections 8.2 and 8.3. A query or mutation whose call failed keeps its `tool-not-found` or `tool-error` in the error list until a later call succeeds. Another query's success or a state change doesn't clear it. The `tool-not-found` hint lists the registered tools.
- Late tool results follow section 6.1. A result for arguments that have since changed is discarded, even when no new call started. A query whose latest fetch failed keeps the queries that read it waiting until a fetch succeeds, and queries always run after the queries they read. A new stream drops the calls made for the old program, and its queries run again when the stream ends.

### Streaming

- The streaming parser closes unfinished brackets and strings as tokens arrive, so the renderer draws the UI on every frame mid-stream. The parser re-parses only the statement that changed.
- After each chunk, the runtime evaluates the whole program once. A new statement can change what earlier statements resolve to, because a reference can point at a statement that hasn't arrived yet. Evaluating everything keeps every frame equal to a batch parse of the text so far. On an Old 3DS, parsing and evaluating a chunk takes 3.8 ms at the median, down from 5.6 ms in v1.3.5.
- A render test checks that streaming doesn't change the final screen. It streams every demo, every example, and the all-components page through the real renderer, one byte at a time and then in random chunks. It draws a full frame after each chunk, 25,137 frames in all. When the stream ends, the last frame must match a one-shot render of the same program, draw call for draw call, on both screens.
- The same test uses form controls while the stream is still arriving. It types into each `Input` and taps each `Switch`, `Select`, `Slider`, and radio button in the first frame it can be tapped. All 19 controls are used with more of the program still to come, and each keeps its value to the end of the stream.
- The test also picks a tab, a section, and a carousel slide in the first frame each one appears. These selections are the renderer's own state, not `$state`. All 8 picks still hold when the stream ends.
- A widget can be tapped once its statement is complete. Until then a `$binding` might be only part of its name, such as `$na` for `$name`, so typed text would go to the wrong variable.
- Section 4 of the spec says streaming must give the same result as parsing. The conformance runner tests that rule on every case:
  - It parses each streaming case again as a single batch.
  - It streams every other case one character at a time and evaluates each partial frame. The last frame must give the same result.
- `SseDecoder` turns the HTTP response into OpenUI Lang. It reads Chat Completions SSE, Responses API events, a non-streaming JSON completion, and a raw OpenUI Lang body. It reads SSE by the [WHATWG rules](https://html.spec.whatwg.org/multipage/server-sent-events.html#event-stream-interpretation): the `data:` lines of one event join with a newline, a blank line ends the event, and a line can end with `\r\n`, `\n`, or `\r`. A unit test feeds it 11 bodies whole, 1 byte at a time, and in random chunks. Each must decode to the same text every time.
- The 3DS streams over its own Wi-Fi, with HTTPS straight to the model's API: OpenAI, ChatGPT sign-in, OpenRouter, Groq, Gemini, or Ollama. There's no relay server. Patches update a UI that's already on screen.
- Images download without blocking, through curl's multi interface, and decode one per frame, so the page keeps streaming while they load.

### Speed on a real 3DS

These numbers come from an Old 3DS running v1.3.8. The app runs the CPU at 268 MHz on every model. The benchmark streams the 7 built-in demos 16 bytes per frame, the chunk size the app uses, with no network. Each frame parses the new chunk, evaluates the program received so far, and lays out and draws both screens.

With the 3D slider off:

| Demo | Chunks | Parse and evaluate, ms (median / p95) | Layout and draw, ms (median / p95) | GPU, ms (median) | Min FPS | Peak heap, MB |
|---|---:|---:|---:|---:|---:|---:|
| 3D Analytics | 64 | 5.09 / 7.26 | 6.28 / 10.74 | 2.67 | 30 | 2.0 |
| Live Queries | 62 | 3.34 / 4.86 | 5.13 / 7.01 | 2.54 | 51 | 2.0 |
| 3DS Form + swkbd | 71 | 3.55 / 4.80 | 8.43 / 11.13 | 2.89 | 31 | 2.0 |
| Components | 60 | 3.59 / 4.50 | 7.14 / 9.25 | 2.72 | 57 | 2.0 |
| Standard Library | 128 | 4.64 / 6.60 | 10.73 / 16.41 | 3.00 | 30 | 2.1 |
| 3DS Hardware | 69 | 3.69 / 5.68 | 6.92 / 9.10 | 2.78 | 30 | 2.0 |
| Trip Planner | 78 | 3.09 / 4.75 | 8.71 / 12.12 | 3.04 | 30 | 2.1 |
| **All demos** | 532 | 3.76 / 6.53 | 7.59 / 13.59 | 2.85 | 30 | 2.1 |

- The median frame, parse to screen, takes 16.5 ms, one screen refresh at 60 FPS. The 95th percentile takes 33.2 ms, two refreshes at 30 FPS. The slowest frame takes 33.8 ms.
- Evaluation runs over the whole program received so far, so its time grows with the program. The end of the 2 KB Standard Library stream takes 6.6 ms to parse and evaluate. In v1.3.5, before incremental streaming, it took 19.4 ms, and that frame took 49 ms. The v1.3.5 run is [`docs/bench/bench-old3ds-v1.3.5.csv`](docs/bench/bench-old3ds-v1.3.5.csv).
- Layout and draw is citro3d's CPU time for the frame, without the wait for the screen refresh. GPU is citro3d's time to draw the frame. Peak heap is the most memory in use from `malloc` at once, read with `mallinfo()`.

With the 3D slider up, the app draws the top screen twice, once for each eye:

| Demo | Chunks | Parse and evaluate, ms (median / p95) | Layout and draw, ms (median / p95) | GPU, ms (median) | Min FPS | Peak heap, MB |
|---|---:|---:|---:|---:|---:|---:|
| 3D Analytics | 64 | 5.72 / 7.71 | 9.57 / 15.41 | 3.87 | 29 | 2.0 |
| Live Queries | 62 | 3.89 / 5.34 | 7.35 / 9.44 | 3.81 | 26 | 2.0 |
| 3DS Form + swkbd | 71 | 4.06 / 5.36 | 13.10 / 16.02 | 4.39 | 30 | 2.0 |
| Components | 60 | 4.08 / 5.11 | 11.33 / 13.68 | 4.35 | 30 | 2.0 |
| Standard Library | 128 | 5.25 / 7.23 | 16.20 / 21.75 | 4.82 | 29 | 2.1 |
| 3DS Hardware | 69 | 4.19 / 6.40 | 10.20 / 13.87 | 4.36 | 30 | 2.0 |
| Trip Planner | 78 | 2.43 / 5.10 | 12.96 / 17.13 | 4.62 | 30 | 2.1 |
| **All demos** | 532 | 4.18 / 7.05 | 11.71 / 18.90 | 4.41 | 26 | 2.1 |

- Layout and draw rises from 7.59 ms to 11.71 ms at the median, and GPU time rises from 2.85 ms to 4.41 ms.
- The median frame takes 17.8 ms, just over one screen refresh. The 95th percentile takes 33.6 ms, two refreshes at 30 FPS. The slowest frame takes 38.3 ms.

To measure a 3DS yourself, hold **L** and press **Y** in the app. It shows a summary and writes `/3ds/openui3ds/bench-<model>.csv` to the SD card, with `-3d` added when the 3D slider is up. `python3 tools/bench_table.py <csv>` turns each file into a table like these. The runs above are [`docs/bench/bench-old3ds.csv`](docs/bench/bench-old3ds.csv) and [`docs/bench/bench-old3ds-3d.csv`](docs/bench/bench-old3ds-3d.csv). The simulator runs the same benchmark with `--bench`, but its numbers don't predict 3DS speed.

### Code quality

- `libopenui` is platform-independent C++17. The 3DS renderer is split by component family, and one codebase builds both the `.3dsx` and an SDL2 desktop simulator.
- A differential test compares `libopenui` with the official parser, `@openuidev/lang-core` 1.3.1. Both parse 14,746 programs generated from the fixtures: every prefix of every program, random chunk splits, and mutations.
  - Every complete program gives the same result in both. That covers all 58 official programs, and all 290 random chunk splits of them.
  - 12,638 programs agree. The other 2,108 are 1,827 cut-off programs and 281 mutated ones. [`tools/differential/known-differences.txt`](tools/differential/known-differences.txt) names the cause of each group and the spec section it falls under.
  - In 1,731 of the cut-off programs, `libopenui` follows the spec text where `lang-core` doesn't. Most are errors that `lang-core` reports before the stream ends. Sections 2.2, 8.2, and 8.3 say to wait for the end.
  - The other 96 cut-off programs differ in how a cut token closes, such as an object cut after a key. In the mutated programs, error recovery differs on the stray tokens.
  - The comparison also found bugs in `libopenui`, now fixed. A custom action with an invalid argument fell back to the Button's default action. Section 6.3 says such an action does nothing. `Count(x)` without `@` reported an unknown component, where section 1.5 reads it as the reference `Count`.
  - CI fails on any difference that isn't in the file.
- CI runs these steps on every push:
  - builds the `.3dsx` with devkitARM
  - runs the unit and conformance suites, then runs them again under ASan and UBSan, with `float-cast-overflow` on
  - renders every demo, every example, and all 94 components headless
  - runs the render test and the differential test above
  - fuzzes the pipeline under ASan and UBSan. 20,000 malformed programs go through parsing, evaluation, and edits. Another 300 also go through the renderer. Some are cut short or spliced, and some have stray tokens or bad UTF-8. Section 10 of the spec says generated content must never crash the host.
  - feeds the pipeline 13 deeply nested programs, from 5,000 nested brackets to a 50,000-term sum.
- Nesting is capped at 256 levels. Past that, the deeper part becomes null with a `parse-exception` error, and the rest of the statement and the page still render. A chain of references deeper than the limit stops there with a `runtime-error`. An operator chain such as `1 + 1 + 1` counts as one level, since the evaluator walks it in a loop, up to 2,048 terms.
- `make -f Makefile.host deep-check` renders the deepest programs the limits allow with the stack capped at 1 MB. The 3DS build sets a 2 MB stack. The official `lang-core` crashes with a stack overflow on several of these inputs.
- The 3DS and desktop builds compile with `-Wall -Wextra` and no warnings.
- Layout and text measurement are cached for each frame. [Speed on a real 3DS](#speed-on-a-real-3ds) has the frame times on an Old 3DS.

Run these commands to make the same checks yourself:

```sh
git clone --depth 1 https://github.com/thesysdev/openui.git /tmp/openui-spec  # on Windows add -c core.autocrlf=false
make -f Makefile.host all test FIXTURES=/tmp/openui-spec/spec/fixtures/1.0
make -f Makefile.host render-check
make -f Makefile.host stream-render FIXTURES=/tmp/openui-spec/spec/fixtures/1.0
make -f Makefile.host render-fuzz FIXTURES=/tmp/openui-spec/spec/fixtures/1.0
make -f Makefile.host deep-check FIXTURES=/tmp/openui-spec/spec/fixtures/1.0
make -f Makefile.host differential FIXTURES=/tmp/openui-spec/spec/fixtures/1.0  # needs Node. The list matches the fixtures at b8aa798
```

The tests fail if `FIXTURES` doesn't point at the upstream fixtures, so a missing checkout can't pass as a green run.

## How the code is organized

| Part | What it does |
| --- | --- |
| `libopenui`<br>`include/openui/`, `src/openui/` | The platform-independent language core: the lexer, the streaming parser, and the evaluator. The parser closes unfinished input with `autoClose`, caches statements, and merges patches with `mergeStatements`. The evaluator covers all 14 `@` built-ins, ECMA-262 type coercion, `$state`, forms and validation, `Query` and `Mutation`, and error recovery. |
| `libopenui3ds`<br>`include/openui3ds/`, `src/openui3ds/` | Layout and rendering for the 94 components. It targets Citro2D and Citro3D on the 3DS, behind `#ifdef __3DS__`, and an SDL2 dual-screen simulator on macOS and Linux. |
| `app/` | The homebrew app: 7 built-in offline demos, a first-run setup wizard, voice prompts, and HTTPS streaming straight from the model. `bench.cpp` is the benchmark. |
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
| `sse_decoder.cpp` | Reads the model's HTTP response into OpenUI Lang as it arrives |

## Components

Output written for OpenUI's React library renders here unchanged. The parser registers the official signatures, such as `Stat`, `TextContent`, `HorizontalBarChart`, `Accordion`, `Modal`, `RadioGroup`, `DatePicker`, and `ImageBlock`. A normalization pass in `src/openui3ds/normalize.cpp` maps each one onto a native 3DS widget. The forms from the framework examples still work, such as `Row`, `Card(title, children, description)`, and `Chart(type, labels, series)`. So do the older 3DS argument orders.

The contest sample renders as-is:

```
root = Card([h, s, b])
h = CardHeader("All green")
s = Stat("Tests", "188")
b = Button("Ship it")
```

There are more samples in [`examples/`](examples/). The simulator loads them as extra demos after the built-in ones. On a 3DS, copy them to `sdmc:/3ds/openui3ds/examples/`.

<details>
<summary>All 94 components</summary>

`Stack`, `Row`, `Card`, `CardHeader`, `InlineHeader`, `Header`, `Separator`, `Tabs`, `TabItem`, `Accordion`, `AccordionItem`, `SectionBlock`, `SectionItem`, `Steps`, `StepsItem`, `Carousel`, `Modal`, `DualScreen`, `Text`, `BoldText`, `TextContent`, `MarkDownRenderer`, `Label`, `Callout`, `TextCallout`, `CodeBlock`, `Image`, `ImageBlock`, `ImageGallery`, `ImageText`, `ImageTextLarge`, `Icon`, `IconText`, `Tag`, `TagBlock`, `ListBlock`, `ListItem`, `FollowUpBlock`, `FollowUpItem`, `EntityList`, `Stat`, `Metric`, `MetricIndicatorInline`, `MetricIndicatorWithStrikethrough`, `ProgressBar`, `SnippetCardBlock`, `SnippetCardItem`, `OverviewCardBlock`, `OverviewCardItem`, `ContextCardBlock`, `ContextCardItem`, `CompositeCardBlock`, `CompositeCardItem`, `VisualCardBlock`, `VisualCardItem`, `Table`, `Col`, `EditableTable`, `Chart`, `BarChart`, `HorizontalBarChart`, `LineChart`, `AreaChart`, `RadarChart`, `Series`, `PieChart`, `RadialChart`, `SingleStackedBarChart`, `Slice`, `ScatterChart`, `ScatterSeries`, `Point`, `Form`, `FormControl`, `Input`, `TextArea`, `DatePicker`, `Select`, `SelectItem`, `Slider`, `Switch`, `SwitchGroup`, `SwitchItem`, `CheckBoxGroup`, `CheckBoxItem`, `RadioGroup`, `RadioItem`, `Chips`, `ChipItem`, `OptionCards`, `OptionCard`, `Button`, `Buttons`, `IconButton`

</details>

Every component has a native renderer. The components in this table work differently on two small screens:

| Component | On the 3DS |
| --- | --- |
| `Image`, `ImageBlock`, `ImageGallery` | Downloaded over Wi-Fi in the background, or read from a `data:` URI or the SD card. They're decoded on the device with [stb_image](https://github.com/nothings/stb) and drawn as GPU textures. JPEG, PNG, GIF, and BMP work. WebP and SVG don't. The alt text shows while an image loads or if it fails. |
| `TextContent`, `MarkDownRenderer`, `Callout` | Markdown: headings, bullet and numbered lists, quotes, fenced code, tables, rules, and inline bold, italics, strikethrough, code, and links. Links also become buttons on the touchscreen that show a QR code. |
| `Modal` | Dims the page and shows a dialog in front of it, on the top screen in 3D and on the touchscreen with its controls. **X** or **B** closes it. |
| `Carousel` | One slide at a time on the top screen, with arrows and position dots on the touchscreen. |
| `SectionBlock` | Section headers on the touchscreen and the open section on the top screen. While the response streams, the newest section opens. When the stream ends, the first one opens, unless the user picked one. `isFoldable: false` shows every section under a flat header. |
| `FollowUpBlock` | Rows on the touchscreen. Tapping one sends its text as the next user message. |
| `DatePicker` | A field that opens a month calendar on the touchscreen while the top screen shows the selection. `range` mode stores `{from, to}`. |
| `Icon`, `IconText`, `IconButton` | The 3DS has no lucide font. About 110 keywords from common lucide names, plus the `category` fallbacks, map onto 54 vector glyphs drawn with lines, circles, and triangles. A keyword can appear anywhere in the name, so `circle-check` and `badge-check` both work. Other names show their first letter in a ring. |
| `SnippetCardBlock`, `OverviewCardBlock`, `ContextCardBlock`, `CompositeCardBlock`, `VisualCardBlock` | Cards in rows of equal height on the top screen: two per row, or three for overview cards. `layout: "carousel"` pages through them like `Carousel`. With an `action`, each card becomes a row on the touchscreen that sends the official `Selected item: {...}` context when tapped. A composite card's footer `Button` moves there too. |
| `Chips`, `OptionCards` | Wrapping pills, or a two-column grid of cards, on the touchscreen. The selection is stored under `name` like the official components: a string for `single`, an array of strings for `multiple`. |
| `EditableTable` | The table on the top screen, with edited cells in amber and the selected cell outlined. The touchscreen shows the same grid. Tap a cell to edit it with the software keyboard, or to cycle through a `select` column's options. **Save Changes** stores the `{id, values}[]` rows as the form field `name` and sends "Save Changes". **Reset** drops unsaved edits. |
| `ScatterChart` | One color per series, dot size from `z`, and each series at its own 3D depth. |

`make -f Makefile.host render-check` renders all of these headless with 3D on. It renders every built-in demo, every file in `examples/`, and the Markdown and image tests in `tests/render/`. It also renders [`tests/render/all-components.oui`](tests/render/all-components.oui), a page that uses each component at least once. The check fails if a program has errors or if a component falls back to the unknown-component placeholder. It also fails if an image from a file or `data:` URI doesn't decode. CI runs it on every push.

## Using the 3DS hardware

| Feature | How it works |
| --- | --- |
| Two screens | Components that show information render on the 400×240 top screen: `Header`, `Metric`, the charts, `Table`, `Text`, `Callout`, `CodeBlock`, and `ProgressBar`. Controls go to the 320×240 touchscreen: `Form`, `Input`, `Select`, `Slider`, `Switch`, `Button`, and the `Tabs` strip. A model can also place elements itself with `DualScreen(top, bottom)`. |
| Stereoscopic 3D | The renderer draws the top screen once for each eye. The 3D slider, read with `osGet3DSliderState()`, scales the depth. Raised cards and charts also shift slightly as you tilt the console. The app reads the tilt from the accelerometer and gyroscope. |
| Hardware as a `Query` | `Query("3ds_hardware", {}, defaults, refreshSeconds)` returns the battery level, charging state, Wi-Fi bars, 3D slider position, accelerometer and gyroscope readings, and uptime. The app reads them through `ptmu`, `ac`, and `hid`. |
| Voice prompts | Tap **Mic** on the dock and speak. The app records 16 kHz audio from the microphone with `MICU`. It sends the audio as a WAV file to Groq's free `whisper-large-v3-turbo` transcription API, over the same HTTPS stack. You can edit the transcript before it goes to the model. |
| Keyboard and links | Tapping an `Input` opens the system keyboard (`swkbd`). Tapping an `@OpenUrl` button, or a web citation from the model, shows a QR code on the top screen. A button on the touchscreen opens the 3DS browser instead. |
| Wi-Fi HTTPS | The app links `3ds-curl` and `3ds-mbedtls` and calls the model's API directly with non-blocking `curl_multi_perform()`, with no proxy on your network. |

## Running it on a 3DS or in an emulator

1. Download `openui3ds.3dsx` from the [latest release](https://github.com/spjoes/openui-3ds/releases/latest), or the `openui3ds-homebrew` artifact from any [Actions run](https://github.com/spjoes/openui-3ds/actions).
2. Copy it to `/3ds/openui3ds/openui3ds.3dsx` on your SD card, or open it in Azahar.
3. On first launch a setup wizard appears. Tap **Skip setup** to go straight to the 7 built-in demos.

The demos stream offline, so you can try everything with no API key or network. Press **L** or **R** to switch demos, and **X** to replay a stream.

For more pages, unzip `openui3ds-examples.zip` from the same release into `/3ds/openui3ds/` on the SD card. In Azahar, use its `sdmc` folder. The files show up as extra demos after the built-in ones.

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

The simulator runs on macOS and Linux and needs `clang++` or `g++`, `SDL2`, and `libcurl`.

```bash
make -f Makefile.host all

# Unit tests, then the official OpenUI 1.0 conformance fixtures (59/59 at level 1, 12/12 at level 2)
git clone --depth 1 https://github.com/thesysdev/openui.git /tmp/openui-spec
./build/test_conformance /tmp/openui-spec/spec/fixtures/1.0

# The dual-screen simulator
./build/openui3ds_sim

# Render every demo, example, and tests/render/*.oui headless, as CI does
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

On first launch, a setup wizard helps you connect a model. It also asks for an optional Groq key for voice input. HTTPS needs a CA bundle on the SD card, as [TLS certificates](#tls-certificates) explains. To open the wizard again, press **SELECT**. In demo 1, the first press applies the edit patch instead.

### Sign in with ChatGPT

This needs no API key. Tap **Sign In** on the bottom dock. The 3DS starts an OAuth 2.0 PKCE sign-in with the `S256` method. It listens once for the callback on port `1455` and shows a QR code on the top screen. On macOS the simulator opens your browser instead.

Scan the code with your phone and approve. The 3DS then saves the access and refresh tokens to `sdmc:/3ds/openui3ds/config.json`. The simulator saves them to `openui3ds_config.json`.

After you sign in, tap **ChatGPT OK** to pick from the models that `/v1/models` lists for your account. Requests go to the Responses API at `/v1/responses`, with `web_search` turned on.

### API key or local Ollama

Create `sdmc:/3ds/openui3ds/config.json` with your endpoint, model, and key, or set `OPENAI_API_KEY`. On desktop, name the file `openui3ds_config.json`. A config file looks like this:

```json
{
  "endpoint": "https://api.openai.com/v1/chat/completions",
  "model": "gpt-4o-mini",
  "apiKey": "sk-..."
}
```

Any OpenAI-compatible endpoint works: OpenAI, OpenRouter, Groq, Gemini's OpenAI endpoint, or `http://<lan-ip>:11434/v1/chat/completions` for Ollama. If you enter a key that starts with `sk-or-` or `gsk_` in the wizard, it switches the endpoint to OpenRouter or Groq for you.

### Voice input

Create a free key at [console.groq.com/keys](https://console.groq.com/keys). The wizard shows a QR code for that page. Enter the key in step 3 of setup, or add `"sttApiKey": "gsk_..."` to the config file. On desktop, the simulator uses your default microphone through SDL2.

## Controls

| 3DS | Simulator | Action |
| --- | --- | --- |
| Touch or drag | Click or drag | Use controls and scroll. Dragging scrolls the bottom screen, or the top one if the bottom fits. |
| D-pad up or down | Up or Down arrow | Move focus between controls |
| D-pad left or right | Left or Right arrow | Adjust the focused `Slider` |
| Circle Pad | Hold the arrows | Scroll the top screen |
| A | Enter or Z | Activate the focused control |
| B | Backspace or X | Close an overlay |
| L or R | Q or W | Switch between the built-in demos |
| X | A | Replay the stream |
| Y | S | Switch between the control deck and the stream and `$state` inspector |
| SELECT | Tab | Apply the edit patch (demo 1), or open setup |
| 3D slider | `[` or `]` | Adjust the 3D depth |
| Hold L, then press Y | `--bench` flag | Run the benchmark in [Speed on a real 3DS](#speed-on-a-real-3ds) |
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

## Limits and troubleshooting

### TLS certificates

Every HTTPS request checks the server's certificate and host name. `3ds-mbedtls` has no certificate store of its own, and the 3DS's built-in one is too old for today's sites. Luma3DS and Homebrew Menu 2.4.2 and later ship Mozilla's bundle at `sdmc:/config/ssl/cacert.pem`. The app checks certificates against that file, or against `sdmc:/3ds/openui3ds/cacert.pem` if you put one there.

With neither file, HTTPS requests fail with "No CA bundle", and the app sends nothing. To fix it, update Luma3DS, or copy Mozilla's [`cacert.pem`](https://curl.se/ca/cacert.pem) to `sdmc:/3ds/openui3ds/`.

### Image limits

Downloads are capped at 6 MB and 6 megapixels, decoded one per frame, and scaled down to at most 512 px on the long side. Up to 12 stay in texture memory. The app frees older ones and reloads them if they come back on screen. Relative paths are read from `sdmc:/3ds/openui3ds/`.

Before it downloads an image URL, the app looks for an offline copy in `sdmc:/3ds/openui3ds/offline/`. The copy's name is the URL without `https://`, with each character other than a letter, a digit, `.`, or `-` replaced by `_`. For example, `https://picsum.photos/id/1040/800/450` becomes `picsum.photos_id_1040_800_450`. The emulator in the browser demo has no network, so the demo page puts the demos' photos there.

### If the ChatGPT callback is blocked

Some routers block traffic from your phone to the 3DS on port `1455`. If yours does, tap **Paste Auth Code (`swkbd`)** on the bottom screen and paste the `code` parameter, or the whole redirect URL.

### Queries and mutations while streaming

As section 4.6 of the spec requires, `Query` statements show their default values while the stream is coming in, and run once it completes. A button whose action contains `@Run` does nothing until the stream ends, so no query or mutation runs early.

## Third-party code

- `third_party/stb/stb_image.h` is [stb_image](https://github.com/nothings/stb) by Sean Barrett, public domain or MIT. The license is at the end of the file.
- The browser demo uses [three.js](https://threejs.org/), MIT-licensed and vendored in `web/vendor/three/`. It downloads [GAEMBOY 3DS Web](https://github.com/DomenicoGonnelli/gaemboy-3ds-web) and [Azahar](https://github.com/azahar-emu/azahar), both GPLv3, at build time. The source for the published build is linked from the page.
