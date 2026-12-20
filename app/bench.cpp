#include "app/bench.hpp"

#ifdef __3DS__
#include <3ds.h>
#include <citro3d.h>
#include <malloc.h>
#include <sys/stat.h>
// libctru defines these as macros, and they clash with InputState's fields
#undef keysDown
#undef keysHeld
#else
#include <chrono>
#endif

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <string>

using namespace openui;
using namespace openui3ds;

namespace {

constexpr size_t kChunkBytes = 16;  // what the app streams per tick for the built-in demos

struct Row {
    size_t demo = 0;
    size_t chunk = 0;
    size_t bytes = 0;      // bytes received after this chunk
    double parseUs = 0;    // Session::pushChunk, or finishStream for the last row
    double frameUs = 0;    // Renderer::renderFrame, including the wait for the GPU and vsync
    double cpuMs = 0;      // citro3d: CPU time between C3D_FrameBegin and C3D_FrameEnd
    double gpuMs = 0;      // citro3d: GPU time to draw the frame
    size_t heapBytes = 0;  // malloc'd bytes in use after the frame
};

#ifdef __3DS__
uint64_t ticks() { return svcGetSystemTick(); }
double ticksToUs(uint64_t t) { return static_cast<double>(t) * 1e6 / SYSCLOCK_ARM11; }
std::string model() {
    bool isNew = false;
    APT_CheckNew3DS(&isNew);
    return isNew ? "new3ds" : "old3ds";
}
size_t heapInUse() { return mallinfo().uordblks; }
#else
uint64_t ticks() {
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
}
double ticksToUs(uint64_t t) { return static_cast<double>(t) / 1000.0; }
std::string model() { return "sim"; }
size_t heapInUse() { return 0; }
#endif

// Nearest-rank percentile
double percentile(std::vector<double> v, double p) {
    if (v.empty()) return 0;
    size_t k = static_cast<size_t>(p * static_cast<double>(v.size() - 1) + 0.5);
    std::nth_element(v.begin(), v.begin() + static_cast<long>(k), v.end());
    return v[k];
}

struct Summary {
    std::string name;
    size_t chunks = 0;
    double parseMed = 0, parseP95 = 0;
    double drawMed = 0, drawP95 = 0;
    double minFps = 0;
    size_t peakHeap = 0;
};

// Layout and draw cost of a frame. On a 3DS that is citro3d's CPU time, which leaves out the
// wait for vsync. The simulator has no such counter, so it uses the whole renderFrame call.
double drawMs(const Row& r) {
#ifdef __3DS__
    return r.cpuMs;
#else
    return r.frameUs / 1000.0;
#endif
}

Summary summarize(const std::string& name, const std::vector<Row>& rows, size_t demo, bool all) {
    Summary s;
    s.name = name;
    std::vector<double> parse, draw;
    double slowestUs = 0;
    for (const auto& r : rows) {
        if (!all && r.demo != demo) continue;
        parse.push_back(r.parseUs / 1000.0);
        draw.push_back(drawMs(r));
        slowestUs = std::max(slowestUs, r.parseUs + r.frameUs);
        s.peakHeap = std::max(s.peakHeap, r.heapBytes);
    }
    s.chunks = parse.size();
    s.parseMed = percentile(parse, 0.5);
    s.parseP95 = percentile(parse, 0.95);
    s.drawMed = percentile(draw, 0.5);
    s.drawP95 = percentile(draw, 0.95);
    s.minFps = slowestUs > 0 ? 1e6 / slowestUs : 0;
    return s;
}

std::string csvField(std::string s) {
    std::replace(s.begin(), s.end(), '"', '\'');
    return "\"" + s + "\"";
}

bool writeCsv(const std::string& path, const std::string& device, float slider,
              const std::vector<DemoProgram>& demos, const std::vector<Row>& rows) {
    FILE* f = std::fopen(path.c_str(), "w");
    if (!f) return false;
    std::fprintf(f, "model,slider3d,demo,chunk,bytes,parse_eval_us,frame_us,c3d_cpu_ms,c3d_gpu_ms,heap_bytes\n");
    for (const auto& r : rows) {
        std::fprintf(f, "%s,%.2f,%s,%zu,%zu,%.1f,%.1f,%.3f,%.3f,%zu\n", device.c_str(), slider,
                     csvField(demos[r.demo].name).c_str(), r.chunk, r.bytes, r.parseUs, r.frameUs,
                     r.cpuMs, r.gpuMs, r.heapBytes);
    }
    return std::fclose(f) == 0;
}

std::string fmt(const char* f, double v) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), f, v);
    return buf;
}

void drawSummary(Canvas& canvas, const Theme& th, const std::vector<Summary>& rows, const std::string& device,
                 float slider, const std::string& csvPath, bool saved) {
    canvas.beginFrame();
    canvas.setParallaxScale(0.0f);
    canvas.setTiltOffset(0.0f, 0.0f);

    canvas.beginScreen(ScreenTarget::TopLeft, th.bgTop);
    canvas.drawRect(0, 0, TOP_SCREEN_W, 20, th.surface);
    canvas.drawText(10, 5, 0.44f, th.textPrimary, "Benchmark: 16 bytes per frame, no network");

    const float cols[] = {8, 128, 170, 212, 262, 304, 352};
    float y = 28;
    canvas.drawText(cols[2], y, 0.34f, th.textSecondary, "Parse+eval ms");
    canvas.drawText(cols[4], y, 0.34f, th.textSecondary, "Layout+draw ms");
    y += 12;
    const char* head[] = {"Demo", "Chunks", "median", "p95", "median", "p95", "Min FPS"};
    for (int i = 0; i < 7; ++i) canvas.drawText(cols[i], y, 0.34f, th.textMuted, head[i]);
    y += 14;
    for (size_t i = 0; i < rows.size(); ++i) {
        const Summary& s = rows[i];
        bool total = i + 1 == rows.size();
        Color c = total ? th.info : th.textPrimary;
        std::string name = s.name.size() > 18 ? s.name.substr(0, 17) + "." : s.name;
        canvas.drawText(cols[0], y, 0.36f, c, name);
        canvas.drawText(cols[1], y, 0.36f, c, std::to_string(s.chunks));
        canvas.drawText(cols[2], y, 0.36f, c, fmt("%.2f", s.parseMed));
        canvas.drawText(cols[3], y, 0.36f, c, fmt("%.2f", s.parseP95));
        canvas.drawText(cols[4], y, 0.36f, c, fmt("%.2f", s.drawMed));
        canvas.drawText(cols[5], y, 0.36f, c, fmt("%.2f", s.drawP95));
        canvas.drawText(cols[6], y, 0.36f, c, fmt("%.0f", s.minFps));
        y += 13;
    }

    canvas.beginScreen(ScreenTarget::Bottom, th.bgBottom);
    canvas.drawRect(0, 0, BOTTOM_SCREEN_W, 20, th.surface);
    canvas.drawText(10, 5, 0.42f, th.info, "BENCHMARK DONE");
    std::string what = device == "new3ds" ? "New 3DS" : device == "old3ds" ? "Old 3DS" : "Simulator";
    canvas.drawText(10, 32, 0.40f, th.textPrimary, what + ", 3D slider " + (slider > 0.01f ? "on" : "off"));
    if (!rows.empty()) {
        canvas.drawText(10, 50, 0.38f, th.textSecondary,
                        "Peak heap: " + fmt("%.1f", static_cast<double>(rows.back().peakHeap) / 1048576.0) + " MB");
    }
    canvas.drawText(10, 76, 0.38f, saved ? th.success : th.danger, saved ? "Saved to" : "Could not write");
    // 40 characters per line fits the bottom screen
    float py = 92;
    for (size_t i = 0; i < csvPath.size(); i += 40, py += 14) {
        canvas.drawText(10, py, 0.36f, th.textPrimary, csvPath.substr(i, 40));
    }
    canvas.drawText(10, 210, 0.40f, th.textMuted, "Press START to exit");
    canvas.endFrame();
}

}  // namespace

bool runBenchmark(Canvas& canvas, Session& session, Renderer& renderer, const std::vector<DemoProgram>& demos,
                  bool interactive) {
    const std::string device = model();
    InputState input;
    canvas.pollInput(input);
    // Read once, so the whole run draws the same number of eyes
    const float slider = input.slider3D;

    std::vector<Row> rows;
    for (size_t d = 0; d < demos.size(); ++d) {
        const std::string& src = demos[d].source;
        session.reset();
        renderer.resetView();
        renderer.setStatusBanner(demos[d].name, "Benchmark " + std::to_string(d + 1) + "/" + std::to_string(demos.size()));
        size_t pos = 0;
        for (size_t chunk = 0;; ++chunk) {
            canvas.pollInput(input);
            if (input.quitRequested) return false;
            bool last = pos >= src.size();

            uint64_t t0 = ticks();
            if (last) session.finishStream();
            else session.pushChunk(src.substr(pos, kChunkBytes));
            uint64_t t1 = ticks();
            renderer.setLoadingState(!last, "Benchmark", demos[d].name);
            renderer.renderFrame(canvas, session, slider);
            uint64_t t2 = ticks();

            Row r;
            r.demo = d;
            r.chunk = chunk;
            r.bytes = std::min(pos + kChunkBytes, src.size());
            r.parseUs = ticksToUs(t1 - t0);
            r.frameUs = ticksToUs(t2 - t1);
#ifdef __3DS__
            r.cpuMs = C3D_GetProcessingTime();
            r.gpuMs = C3D_GetDrawingTime();
#endif
            r.heapBytes = heapInUse();
            rows.push_back(r);
            if (last) break;
            pos += kChunkBytes;
        }
    }

    std::vector<Summary> summary;
    for (size_t d = 0; d < demos.size(); ++d) summary.push_back(summarize(demos[d].name, rows, d, false));
    summary.push_back(summarize("All demos", rows, 0, true));

#ifdef __3DS__
    mkdir("sdmc:/3ds", 0777);
    mkdir("sdmc:/3ds/openui3ds", 0777);
    std::string path = "sdmc:/3ds/openui3ds/bench-" + device + (slider > 0.01f ? "-3d" : "") + ".csv";
#else
    std::string path = "bench-sim.csv";
#endif
    bool saved = writeCsv(path, device, slider, demos, rows);

    std::printf("benchmark (%s, 3D slider %.2f), %zu frames, %s %s\n", device.c_str(), slider, rows.size(),
                saved ? "saved to" : "could not write", path.c_str());
    for (const auto& s : summary) {
        std::printf("  %-22s %4zu chunks  parse+eval ms %.2f / %.2f  layout+draw ms %.2f / %.2f  min fps %.0f\n",
                    s.name.c_str(), s.chunks, s.parseMed, s.parseP95, s.drawMed, s.drawP95, s.minFps);
    }

    if (!interactive) return saved;
    while (true) {
        canvas.pollInput(input);
        if (input.quitRequested || (input.keysDown & InputState::BTN_START)) break;
        drawSummary(canvas, renderer.theme(), summary, device, slider, path, saved);
    }
    return !input.quitRequested;
}
