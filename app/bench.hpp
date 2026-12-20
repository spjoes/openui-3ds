#pragma once

#include "app/demos.hpp"
#include "openui/runtime.hpp"
#include "openui3ds/canvas.hpp"
#include "openui3ds/renderer.hpp"

#include <vector>

// Opt-in benchmark. Hold Y while the app starts on a 3DS, or pass --bench to the simulator.
//
// It streams each built-in demo 16 bytes per frame, the chunk size the app uses for demos,
// with no network, so every run sees the same input. For every chunk it times parse and
// evaluate (Session::pushChunk) and the frame (Renderer::renderFrame), and on a 3DS also
// records citro3d's CPU and GPU time for the frame and the heap in use. It writes one CSV row
// per chunk, to sdmc:/3ds/openui3ds/bench-<model>.csv on a 3DS and bench-sim.csv on desktop.
//
// With `interactive`, it then shows a summary until START. Returns false if the user quit
// (HOME, or closing the window) before it finished.
bool runBenchmark(openui3ds::Canvas& canvas, openui::Session& session, openui3ds::Renderer& renderer,
                  const std::vector<openui3ds::DemoProgram>& demos, bool interactive);
