#include "app/demos.hpp"
#include "app/screens.hpp"
#include "openui/runtime.hpp"
#include "openui3ds/hardware.hpp"
#include "openui3ds/llm_host.hpp"
#include "openui3ds/renderer.hpp"
#include "openui3ds/stream_client.hpp"

#ifdef __3DS__
#include "openui3ds/citro2d_canvas.hpp"
#else
#include "openui3ds/sdl2_canvas.hpp"
#endif

#include <dirent.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

using namespace openui;
using namespace openui3ds;

#ifdef __3DS__
static const char* kExamplesDir = "sdmc:/3ds/openui3ds/examples";
#else
static const char* kExamplesDir = "examples";
#endif

static bool readTextFile(const std::string& path, std::string& out) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    std::ostringstream ss;
    ss << in.rdbuf();
    out = ss.str();
    return true;
}

static DemoProgram demoFromFile(const std::string& path, const std::string& source) {
    std::string name = path.substr(path.find_last_of('/') + 1);
    if (name.size() > 4) name = name.substr(0, name.size() - 4);
    return {name, path, source, ""};
}

// Every *.oui file in the examples folder becomes a demo, so anyone can stream their own
// OpenUI Lang through the renderer without rebuilding.
static void appendExampleFiles(std::vector<DemoProgram>& demos, const std::string& dir) {
    DIR* d = opendir(dir.c_str());
    if (!d) return;
    std::vector<std::string> files;
    while (dirent* e = readdir(d)) {
        std::string n = e->d_name;
        if (n.size() > 4 && n.compare(n.size() - 4, 4, ".oui") == 0) files.push_back(dir + "/" + n);
    }
    closedir(d);
    std::sort(files.begin(), files.end());
    for (const auto& f : files) {
        std::string src;
        if (readTextFile(f, src)) demos.push_back(demoFromFile(f, src));
    }
}

int main(int argc, char** argv) {
    // Desktop flags: --demo <n|name>, --file <program.oui>, --inspector, --setup [step], --voice,
    //                --screenshot <out.bmp>, --shot-delay <ms>, --check-all,
    //                --record <dir> <ms> (stream the demo and save a BMP every 50 ms, for GIFs),
    //                --taps "x,y;x,y" (tap the touchscreen at these points before the screenshot)
    std::string argDemo, argFile, argShot, argRecordDir;
    int argShotDelayMs = 0;
    int argRecordMs = 0;
    std::vector<std::pair<float, float>> argTaps;
    bool argCheckAll = false;
    bool argInspector = false;
    bool argVoice = false;
    int argSetup = -1;
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--demo" && i + 1 < argc) argDemo = argv[++i];
        else if (a == "--file" && i + 1 < argc) argFile = argv[++i];
        else if (a == "--screenshot" && i + 1 < argc) argShot = argv[++i];
        else if (a == "--shot-delay" && i + 1 < argc) argShotDelayMs = std::atoi(argv[++i]);
        else if (a == "--record" && i + 2 < argc) { argRecordDir = argv[++i]; argRecordMs = std::atoi(argv[++i]); }
        else if (a == "--taps" && i + 1 < argc) {
            std::string list = argv[++i];
            size_t pos = 0;
            while (pos < list.size()) {
                size_t end = list.find(';', pos);
                if (end == std::string::npos) end = list.size();
                float tx = 0, ty = 0;
                if (std::sscanf(list.substr(pos, end - pos).c_str(), "%f,%f", &tx, &ty) == 2) argTaps.emplace_back(tx, ty);
                pos = end + 1;
            }
        }
        else if (a == "--inspector") argInspector = true;
        else if (a == "--check-all") argCheckAll = true;
        else if (a == "--voice") argVoice = true;
        else if (a == "--setup") {
            argSetup = 0;
            if (i + 1 < argc && std::isdigit(static_cast<unsigned char>(argv[i + 1][0]))) argSetup = std::atoi(argv[++i]) - 1;
        }
    }

    HttpStreamClient::initNetwork();

#ifdef __3DS__
    Citro2DCanvas canvas;
#else
    SDL2Canvas canvas(2);
#endif
    if (!canvas.init()) {
        HttpStreamClient::shutdownNetwork();
        return 1;
    }

    HardwareMonitor hardware;
    hardware.init();

    LibrarySpec lib = createStandard3DSLibrary();
    Session session(lib);
    Renderer renderer;
    SimulatedStreamer streamer;
    LLMHost llmHost;

    // Teach the LLM about the on-device OpenUI 1.0 Query tool "3ds_hardware"
    llmHost.setExtraSystemInstructions(
        "On-device Query tools available:\n"
        "- Query(\"3ds_hardware\", {}, {platform:\"3DS\", batteryPercent:0, charging:false, wifiLevel:0, slider3D:0, accelX:0, accelY:0, uptimeSeconds:0}, 1)\n"
        "  Returns live Nintendo 3DS battery, Wi-Fi bars, 3D depth slider, accelerometer tilt, and uptime (refreshes every 1s when 4th arg is 1)."
    );

    // If already signed in with ChatGPT (or API key set), pull available account models on startup
    if (llmHost.isSignedInWithChatGPT() || !llmHost.apiKey().empty()) {
        llmHost.fetchAvailableModels();
    }

    // Register real 3DS hardware OpenUI Query tool + demo tools
    hardware.registerOpenUITools(session);

    int ticketCounter = 0;
    session.registerTool("listTickets", [&](const Value& args) -> ToolCallResult {
        std::string status = args.getField("status") ? args.getField("status")->toDisplayString() : "open";
        Array rows;
        if (status == "open") {
            if (ticketCounter < 1) {
                rows.push_back(Value::makeObject({
                    {"title", Value::makeString("3D Slider Depth Calibration")},
                    {"priority", Value::makeString("high")},
                    {"score", Value::makeNumber(98)}
                }));
            }
            rows.push_back(Value::makeObject({
                {"title", Value::makeString("SSE Chunked Transfer Buffer")},
                {"priority", Value::makeString("high")},
                {"score", Value::makeNumber(91)}
            }));
            rows.push_back(Value::makeObject({
                {"title", Value::makeString("swkbd UTF-8 Accent Support")},
                {"priority", Value::makeString("normal")},
                {"score", Value::makeNumber(74)}
            }));
        } else {
            rows.push_back(Value::makeObject({
                {"title", Value::makeString("OpenUI 1.0 Conformance Suite")},
                {"priority", Value::makeString("normal")},
                {"score", Value::makeNumber(100)}
            }));
        }
        return {true, Value::makeObject({{"rows", Value::makeArray(std::move(rows))}}), ""};
    });

    session.registerTool("resolveTop", [&](const Value&) -> ToolCallResult {
        ticketCounter++;
        return {true, Value::makeObject({{"resolved", Value::makeNumber(ticketCounter)}}), ""};
    });

    auto demos = getShowcaseDemos();
    appendExampleFiles(demos, kExamplesDir);
    size_t startDemo = 0;
    if (!argFile.empty()) {
        std::string src;
        if (!readTextFile(argFile, src)) {
            std::cerr << "Cannot read " << argFile << "\n";
            return 1;
        }
        demos.push_back(demoFromFile(argFile, src));
        startDemo = demos.size() - 1;
    } else if (!argDemo.empty()) {
        for (size_t i = 0; i < demos.size(); ++i) {
            if (demos[i].name == argDemo) startDemo = i;
        }
        if (std::isdigit(static_cast<unsigned char>(argDemo[0]))) {
            startDemo = static_cast<size_t>(std::max(1, std::atoi(argDemo.c_str())) - 1) % demos.size();
        }
    }
    size_t demoIdx = 0;
    bool patchApplied = false;
    bool liveAiMode = false;
    bool loginOverlay = false;
    bool urlOverlay = false;
    std::string activeUrl;
    QrMatrix activeUrlQr;
    std::string activePrompt;
    std::string lastToast;

    // Spec-compliant OpenUI 1.0 HostEvent callback:
    // @ToAssistant / Form submit automatically sends a multi-turn follow-up when in live AI mode
    // (or starts a live AI turn if the user taps an "Ask AI..." button from a demo!)
    session.setEventCallback([&](const HostEvent& ev) {
        if (ev.type == "continue_conversation") {
            if (liveAiMode || ev.humanFriendlyMessage.find("Analyze my 3DS") != std::string::npos) {
                streamer.stop();
                liveAiMode = true;
                activePrompt = ev.humanFriendlyMessage;
                renderer.resetView();
                if (llmHost.sendActionFollowUp(ev, session)) {
                    lastToast = "Streaming AI follow-up...";
                } else {
                    lastToast = llmHost.lastError();
                }
            } else {
                lastToast = "Event: " + ev.humanFriendlyMessage;
            }
        } else if (ev.type == "open_url") {
            const Value* u = ev.params.getField("url");
            std::string urlStr = u ? u->toDisplayString() : "";
            if (!urlStr.empty()) {
                activeUrl = urlStr;
                activeUrlQr = QrMatrix{};
                generateQrCode(activeUrl, activeUrlQr);
                urlOverlay = true;
            }
        } else {
            lastToast = "Action: @" + ev.type;
        }
    });

    auto loadDemo = [&](size_t idx, bool progressive) {
        demoIdx = idx % demos.size();
        patchApplied = false;
        liveAiMode = false;
        llmHost.clearHistory();
        lastToast.clear();
        session.reset();
        renderer.resetView();
        if (progressive) {
            streamer.start(demos[demoIdx].source, 16, 18);
        } else {
            streamer.stop();
            session.setProgram(demos[demoIdx].source);
        }
    };

    auto sendPrompt = [&](const std::string& prompt) {
        streamer.stop();
        liveAiMode = true;
        activePrompt = prompt;
        renderer.resetView();
        if (llmHost.sendUserPrompt(prompt, session)) {
            lastToast = "AI Streaming...";
        } else {
            lastToast = llmHost.lastError();
        }
    };

    auto openAskAIPrompt = [&]() {
        std::string prompt;
        if (canvas.openKeyboard("Ask AI to build a 3DS UI", "", prompt) && !prompt.empty()) {
            sendPrompt(prompt);
        }
    };

    SetupWizard setup(canvas, renderer.theme(), llmHost);
    VoiceOverlay voice(canvas, renderer.theme(), llmHost);

    // Wire persistent bottom touch dock buttons
    renderer.setDockCallback([&](DockAction act) {
        if (act == DockAction::PrevDemo) {
            loadDemo((demoIdx + demos.size() - 1) % demos.size(), true);
        } else if (act == DockAction::NextDemo) {
            loadDemo((demoIdx + 1) % demos.size(), true);
        } else if (act == DockAction::AskAI) {
            openAskAIPrompt();
        } else if (act == DockAction::Voice) {
            voice.begin();
        } else if (act == DockAction::SignInChatGPT) {
            loginOverlay = true;
            if (llmHost.isSignedInWithChatGPT()) {
                if (llmHost.availableModels().empty()) llmHost.fetchAvailableModels();
            } else {
                llmHost.startChatGPTLogin();
            }
        } else if (act == DockAction::ReplayStream) {
            if (liveAiMode) {
                openAskAIPrompt();
            } else {
                loadDemo(demoIdx, true);
            }
        }
    });

    // Helper: render the Dual-Screen "Sign in with ChatGPT" QR Code & Auth screen
    auto renderSignInOverlay = [&]() {
        const Theme& th = renderer.theme();
        const QrMatrix& qr = llmHost.oauth().qrCode();
        bool signedIn = llmHost.isSignedInWithChatGPT();

        canvas.beginFrame();
        canvas.setParallaxScale(0.0f);
        canvas.setTiltOffset(0.0f, 0.0f);

        // Top Screen: Scannable QR Code + Instructions
        canvas.beginScreen(ScreenTarget::TopLeft, th.bgTop);
        canvas.drawRect(0, 0, TOP_SCREEN_W, 20, th.surface);
        canvas.drawText(10, 5, 0.44f, th.textPrimary, "Sign in with ChatGPT (OAuth 2.0 + PKCE)");

        if (!signedIn && qr.size > 0) {
            float maxBox = 186.0f;
            float cell = std::floor(maxBox / static_cast<float>(qr.size + 4));
            if (cell < 2.0f) cell = 2.0f;
            float boxSize = cell * static_cast<float>(qr.size + 4);
            float qx = 14.0f;
            float qy = 26.0f + (maxBox - boxSize) * 0.5f;
            canvas.drawRect(qx, qy, boxSize, boxSize, {255, 255, 255, 255});
            float ox = qx + cell * 2.0f;
            float oy = qy + cell * 2.0f;
            for (int y = 0; y < qr.size; ++y) {
                for (int x = 0; x < qr.size; ++x) {
                    if (qr.at(x, y)) {
                        canvas.drawRect(ox + x * cell, oy + y * cell, cell, cell, {12, 16, 24, 255});
                    }
                }
            }
        }

        float rx = signedIn ? 18.0f : 210.0f;
        canvas.drawText(rx, 30, 0.48f, signedIn ? th.success : th.info,
                        signedIn ? "Signed in with ChatGPT!" : "Scan QR on Phone");
        if (signedIn) {
            canvas.drawText(rx, 52, 0.42f, th.textPrimary, "Active Model: " + llmHost.model());
            canvas.drawText(rx, 72, 0.38f, th.textSecondary,
                            "Account Models (" + std::to_string(llmHost.availableModels().size()) + "):");
            float my = 88.0f;
            const auto& mods = llmHost.availableModels();
            for (size_t i = 0; i < mods.size() && i < 8; ++i) {
                bool sel = (mods[i].id == llmHost.model());
                std::string prefix = sel ? "> " : "  ";
                canvas.drawText(rx, my, 0.36f, sel ? th.focusRing : th.textMuted,
                                prefix + mods[i].displayName + " (" + mods[i].id + ")");
                my += 13.0f;
            }
            if (!llmHost.lastError().empty()) {
                canvas.drawText(rx, 206, 0.36f, th.danger, llmHost.lastError());
            }
        } else {
            canvas.drawText(rx, 58, 0.38f, th.textSecondary, "1. Scan QR (or use browser)");
            canvas.drawText(rx, 74, 0.38f, th.textSecondary, "2. Approve Plan Usage");
            canvas.drawText(rx, 90, 0.38f, th.textSecondary, "3. Redirect returns to 3DS");
            canvas.drawText(rx, 114, 0.36f, th.textMuted, "Callback:");
            canvas.drawText(rx, 128, 0.34f, th.textPrimary, llmHost.oauth().redirectUri());
            canvas.drawText(rx, 148, 0.36f, th.textMuted, "Client ID:");
            canvas.drawText(rx, 162, 0.34f, th.textPrimary, llmHost.clientId());
            if (!llmHost.lastError().empty()) {
                canvas.drawText(rx, 186, 0.36f, th.danger, llmHost.lastError());
            }
        }

        // Bottom Screen: Touch Controls for OAuth & Model Selector
        canvas.beginScreen(ScreenTarget::Bottom, th.bgBottom);
        canvas.drawRect(0, 0, BOTTOM_SCREEN_W, 20, th.surface);
        canvas.drawText(10, 5, 0.42f, th.info, signedIn ? "CHATGPT MODEL & ACCOUNT" : "CHATGPT OAUTH CONTROLS");

        auto drawBtn = [&](Rect r, const std::string& label, Color bg) {
            canvas.drawRoundedRect(r.x, r.y, r.w, r.h, 5.0f, bg);
            float tw = canvas.measureTextWidth(label, 0.40f);
            canvas.drawText(r.x + (r.w - tw) * 0.5f, r.y + 8.0f, 0.40f, th.textPrimary, label);
        };

        if (signedIn) {
            drawBtn({16, 36,  288, 32}, "Model: " + llmHost.model() + " (Tap to Switch)", th.primary);
            drawBtn({16, 78,  288, 32}, "Refresh Models from Account", th.surfaceAlt);
            drawBtn({16, 120, 288, 32}, "Sign Out (Clear OAuth Tokens)", th.danger);
            drawBtn({16, 178, 288, 34}, "Back to OpenUI [B]", th.secondary);
        } else {
            drawBtn({16, 36,  288, 32}, "Paste Auth Code (swkbd)", th.primary);
            drawBtn({16, 78,  288, 32}, "Set OAuth Client ID (oaiapp_...)", th.surfaceAlt);
            drawBtn({16, 120, 288, 32}, "Use API Key Instead (swkbd)", th.surfaceAlt);
            drawBtn({16, 178, 288, 34}, "Back to OpenUI [B]", th.secondary);
        }

        canvas.endFrame();
    };

    // Helper: render the Dual-Screen @OpenUrl QR Code + Browser Handoff overlay
    auto renderUrlOverlay = [&]() {
        const Theme& th = renderer.theme();
        canvas.beginFrame();
        canvas.setParallaxScale(0.0f);
        canvas.setTiltOffset(0.0f, 0.0f);

        // Top Screen: Scannable QR Code + URL Preview
        canvas.beginScreen(ScreenTarget::TopLeft, th.bgTop);
        canvas.drawRect(0, 0, TOP_SCREEN_W, 20, th.surface);
        canvas.drawText(10, 5, 0.44f, th.textPrimary, "Open Link (@OpenUrl)");

        if (activeUrlQr.size > 0) {
            float maxBox = 186.0f;
            float cell = std::floor(maxBox / static_cast<float>(activeUrlQr.size + 4));
            if (cell < 2.0f) cell = 2.0f;
            float boxSize = cell * static_cast<float>(activeUrlQr.size + 4);
            float qx = 14.0f;
            float qy = 26.0f + (maxBox - boxSize) * 0.5f;
            canvas.drawRect(qx, qy, boxSize, boxSize, {255, 255, 255, 255});
            float ox = qx + cell * 2.0f;
            float oy = qy + cell * 2.0f;
            for (int y = 0; y < activeUrlQr.size; ++y) {
                for (int x = 0; x < activeUrlQr.size; ++x) {
                    if (activeUrlQr.at(x, y)) {
                        canvas.drawRect(ox + x * cell, oy + y * cell, cell, cell, {12, 16, 24, 255});
                    }
                }
            }
        }

        float rx = 210.0f;
        canvas.drawText(rx, 36, 0.46f, th.info, "Scan with Phone");
        canvas.drawText(rx, 58, 0.36f, th.textSecondary, "Point your phone camera at");
        canvas.drawText(rx, 72, 0.36f, th.textSecondary, "the QR code to open this");
        canvas.drawText(rx, 86, 0.36f, th.textSecondary, "link in a modern browser.");
        canvas.drawText(rx, 112, 0.36f, th.textMuted, "URL:");
        // Wrap URL across lines in the right column
        float uy = 126.0f;
        for (size_t i = 0; i < activeUrl.size() && uy < 224.0f; i += 28) {
            canvas.drawText(rx, uy, 0.34f, th.textPrimary, activeUrl.substr(i, 28));
            uy += 12.0f;
        }

        // Bottom Screen: Browser Launch + Back
        canvas.beginScreen(ScreenTarget::Bottom, th.bgBottom);
        canvas.drawRect(0, 0, BOTTOM_SCREEN_W, 20, th.surface);
        canvas.drawText(10, 5, 0.42f, th.info, "LINK HANDOFF");

        auto drawBtn = [&](Rect r, const std::string& label, Color bg) {
            canvas.drawRoundedRect(r.x, r.y, r.w, r.h, 5.0f, bg);
            float tw = canvas.measureTextWidth(label, 0.42f);
            canvas.drawText(r.x + (r.w - tw) * 0.5f, r.y + 8.0f, 0.42f, th.textPrimary, label);
        };

#ifdef __3DS__
        drawBtn({16, 54, 288, 36}, "Open in 3DS Browser (Limited TLS)", th.primary);
#else
        drawBtn({16, 54, 288, 36}, "Open in System Browser", th.primary);
#endif
        drawBtn({16, 112, 288, 36}, "Back to OpenUI [B]", th.secondary);
        canvas.endFrame();
    };

#ifndef __3DS__
    // Problems that make a render check fail: parse or runtime errors, and components that
    // fell back to the "[Component: X]" placeholder because nothing knows how to draw them.
    auto renderProblems = [&]() {
        std::vector<std::string> problems;
        for (const auto& e : session.program().parseErrors) problems.push_back("parse " + e.code + ": " + e.message);
        for (const auto& e : session.lastEval().errors) problems.push_back(e.source + " " + e.code + ": " + e.message);
        for (const auto& u : renderer.metrics().unknownComponents) problems.push_back("no renderer for " + u);
        for (const auto& im : renderer.imageProblems()) problems.push_back("image " + im);
        if (session.rootTree().isNull()) problems.push_back("nothing to render (no root)");
        return problems;
    };
    auto reportProblems = [&](const std::string& label, const std::vector<std::string>& problems) {
        std::printf("render-check %-22s %3d nodes  %s\n", label.c_str(), renderer.metrics().nodeCount,
                    problems.empty() ? "ok" : "FAIL");
        for (const auto& p : problems) std::printf("    - %s\n", p.c_str());
    };

    // --check-all: render every built-in demo and example file headless, with 3D on, and
    // apply each demo's edit patch too. Exits non-zero if anything fails. Used by CI.
    if (argCheckAll) {
        int failed = 0;
        for (size_t i = 0; i < demos.size(); ++i) {
            loadDemo(i, false);
            renderer.renderFrame(canvas, session, 0.0f);
            for (int f = 0; f < 6; ++f) renderer.renderFrame(canvas, session, 1.0f); // lets local images decode
            auto problems = renderProblems();
            reportProblems(demos[i].name, problems);
            failed += problems.empty() ? 0 : 1;
            if (!demos[i].patchSource.empty()) {
                session.applyPatch(demos[i].patchSource);
                renderer.renderFrame(canvas, session, 1.0f);
                problems = renderProblems();
                reportProblems(demos[i].name + " +patch", problems);
                failed += problems.empty() ? 0 : 1;
            }
        }
        std::printf("render-check: %zu programs, %d failed\n", demos.size(), failed);
        renderer.releaseResources(canvas);
        hardware.shutdown();
        canvas.shutdown();
        HttpStreamClient::shutdownNetwork();
        return failed ? 1 : 0;
    }
#else
    (void)argCheckAll;
#endif

    // Start by streaming the first demo (or render it at once for a screenshot)
    loadDemo(startDemo, argShot.empty() || !argRecordDir.empty());
    if (argInspector) renderer.cycleBottomMode();
    if (argSetup >= 0) setup.open(argSetup);
    else if (!llmHost.setupComplete() && argShot.empty() && argRecordDir.empty()) setup.open();
    if (argVoice) voice.begin();
    int frameCount = 0;
    (void)frameCount;

    InputState input;
    while (true) {
        canvas.pollInput(input);
        if (input.quitRequested || (input.keysDown & InputState::BTN_START)) {
            break;
        }
#ifndef __3DS__
        if (!argRecordDir.empty()) {
            static uint64_t recordStart = canvas.nowMs();
            static int recordIndex = 0;
            uint64_t elapsed = canvas.nowMs() - recordStart;
            if (elapsed > static_cast<uint64_t>(argRecordMs)) break;
            if (elapsed >= static_cast<uint64_t>(recordIndex) * 50u) {
                char name[32];
                std::snprintf(name, sizeof(name), "/frame%05d.bmp", recordIndex++);
                canvas.requestScreenshot(argRecordDir + name);
            }
        } else if (!argShot.empty()) {
            static uint64_t shotStart = canvas.nowMs();
            static bool shotRequested = false;
            // Scripted taps: press on one frame, release on the next, a few frames apart
            static size_t tapIndex = 0;
            if (tapIndex < argTaps.size() && frameCount >= 3 && frameCount % 3 != 0) {
                input.touchX = argTaps[tapIndex].first;
                input.touchY = argTaps[tapIndex].second;
                if (frameCount % 3 == 1) {
                    input.touchDown = input.touchHeld = true;
                } else {
                    input.touchUp = true;
                    ++tapIndex;
                }
            }
            if (!shotRequested) {
                if (tapIndex >= argTaps.size() && frameCount >= 4 && canvas.nowMs() - shotStart >= static_cast<uint64_t>(argShotDelayMs)) {
                    canvas.requestScreenshot(argShot);
                    shotRequested = true;
                }
            } else if (!canvas.screenshotPending()) {
                break;
            }
            ++frameCount;
        }
#endif

        uint64_t nowMs = canvas.nowMs();
        hardware.update(nowMs, input.slider3D);

        // Handle @OpenUrl Dual-Screen QR + Browser Handoff Overlay
        if (urlOverlay) {
            if (input.keysDown & InputState::BTN_B) {
                urlOverlay = false;
            }
            if (input.touchUp) {
                Rect bOpen{16, 54, 288, 36};
                Rect bBack{16, 112, 288, 36};
                if (bOpen.contains(input.touchX, input.touchY)) {
#if defined(__APPLE__) && !defined(__3DS__)
                    std::string cmd = "open \"" + activeUrl + "\" >/dev/null 2>&1 &";
                    (void)std::system(cmd.c_str());
                    lastToast = "Opened in browser";
#elif defined(__3DS__)
                    // Launch Nintendo 3DS Internet Browser applet (NS_APPID_WEB)
                    u8 buf[0x400];
                    std::memset(buf, 0, sizeof(buf));
                    std::strncpy(reinterpret_cast<char*>(buf), activeUrl.c_str(), sizeof(buf) - 1);
                    aptLaunchLibraryApplet(APPID_WEB, buf, sizeof(buf), 0);
#endif
                    urlOverlay = false;
                } else if (bBack.contains(input.touchX, input.touchY)) {
                    urlOverlay = false;
                }
            }
            renderUrlOverlay();
            continue;
        }

        // Handle Sign in with ChatGPT Dual-Screen Overlay
        if (loginOverlay) {
            llmHost.poll(session);
            if (llmHost.oauth().state() == OAuthState::Completed) {
                loginOverlay = false;
                lastToast = "Signed in with ChatGPT!";
            }
            if (input.keysDown & InputState::BTN_B) {
                llmHost.cancelLogin();
                loginOverlay = false;
            }
            if (input.touchUp) {
                Rect b1{16, 36,  288, 32};
                Rect b2{16, 78,  288, 32};
                Rect b3{16, 120, 288, 32};
                Rect b4{16, 178, 288, 34};
                if (b1.contains(input.touchX, input.touchY)) {
                    if (llmHost.isSignedInWithChatGPT()) {
                        if (llmHost.availableModels().empty()) llmHost.fetchAvailableModels();
                        else llmHost.selectNextModel();
                    } else {
                        std::string code;
                        if (canvas.openKeyboard("Paste OAuth code or callback URL", "", code) && !code.empty()) {
                            if (llmHost.submitManualOAuthCode(code)) {
                                llmHost.fetchAvailableModels();
                                loginOverlay = false;
                                lastToast = "Signed in with ChatGPT!";
                            }
                        }
                    }
                } else if (b2.contains(input.touchX, input.touchY)) {
                    if (llmHost.isSignedInWithChatGPT()) {
                        llmHost.fetchAvailableModels();
                    } else {
                        std::string cid = llmHost.clientId();
                        if (canvas.openKeyboard("OpenAI OAuth Client ID", cid, cid) && !cid.empty()) {
                            llmHost.setClientId(cid);
                            llmHost.startChatGPTLogin();
                        }
                    }
                } else if (b3.contains(input.touchX, input.touchY)) {
                    if (llmHost.isSignedInWithChatGPT()) {
                        llmHost.signOut();
                        lastToast = "Signed out";
                    } else {
                        std::string key = llmHost.apiKey();
                        if (canvas.openKeyboard("OpenAI API Key (sk-...)", key, key)) {
                            llmHost.setApiKey(key);
                            loginOverlay = false;
                            lastToast = "Saved API Key";
                        }
                    }
                } else if (b4.contains(input.touchX, input.touchY)) {
                    llmHost.cancelLogin();
                    loginOverlay = false;
                }
            }
            renderSignInOverlay();
            continue;
        }

        // First-run setup wizard (SELECT reopens it)
        if (setup.active()) {
            if (setup.handleInput(input) == SetupWizard::Request::ChatGPTSignIn) {
                loginOverlay = true;
                llmHost.startChatGPTLogin();
            }
            if (setup.active()) setup.render();
            continue;
        }

        // Voice prompt: record -> Whisper -> review -> send
        if (voice.active()) {
            std::string spoken;
            if (voice.handleInput(input, spoken)) sendPrompt(spoken);
            if (voice.active()) voice.render();
            continue;
        }

        renderer.setSignedInBadge(llmHost.isSignedInWithChatGPT());

        // L / R: Switch between showcase demos (with progressive streaming!)
        if (input.keysDown & InputState::BTN_R) {
            loadDemo((demoIdx + 1) % demos.size(), true);
        } else if (input.keysDown & InputState::BTN_L) {
            loadDemo((demoIdx + demos.size() - 1) % demos.size(), true);
        }

        // X: Replay progressive streaming animation
        if (input.keysDown & InputState::BTN_X) {
            if (liveAiMode) openAskAIPrompt();
            else loadDemo(demoIdx, true);
        }

        // SELECT: Apply incremental OpenUI patch on Demo 0, or configure saved LLM endpoint
        if (input.keysDown & InputState::BTN_SELECT) {
            if (!liveAiMode && !demos[demoIdx].patchSource.empty() && !patchApplied) {
                streamer.stop();
                session.applyPatch(demos[demoIdx].patchSource);
                patchApplied = true;
                lastToast = "Applied OpenUI Patch!";
            } else {
                setup.open(1);
            }
        }

        // Y: Toggle Bottom Screen between Control Deck and Live Stream/$state Inspector
        if (input.keysDown & InputState::BTN_Y) {
            renderer.cycleBottomMode();
        }

        // Advance active streams & timed OpenUI 1.0 Query refreshes
        bool wasLlmStreaming = llmHost.isStreaming();
        streamer.tick(nowMs, session);
        llmHost.poll(session);
        if (wasLlmStreaming && !llmHost.isStreaming()) {
            if (!llmHost.lastError().empty()) {
                lastToast = llmHost.lastError();
            } else {
                lastToast = "Ready";
            }
        }
        session.tick(nowMs);

        // Process 3DS touch & physical button input for OpenUI widgets
        renderer.handleInput(input, session, canvas);

        // Update live loading status (Connecting -> Thinking -> Searching the web -> Streaming OpenUI)
        bool isLoading = llmHost.isStreaming() || streamer.active();
        std::string loadMsg = llmHost.isStreaming() ? llmHost.activityStatus() : "Streaming OpenUI...";
        renderer.setLoadingState(isLoading, loadMsg, liveAiMode ? activePrompt : demos[demoIdx].name);

        // Update Top Screen status bar
        std::string leftStatus = liveAiMode ? "Live AI" : demos[demoIdx].name;
        if (llmHost.isStreaming() && !llmHost.activityStatus().empty()) {
            leftStatus += " - " + llmHost.activityStatus();
        } else if (!lastToast.empty()) {
            leftStatus += " - " + lastToast;
        }
        char rightBuf[48];
        if (liveAiMode) {
            std::snprintf(rightBuf, sizeof(rightBuf), "Turn %zu | [SEL] Setup",
                          (llmHost.history().size() + 1) / 2);
        } else {
            std::snprintf(rightBuf, sizeof(rightBuf), "[L/R] %zu/%zu [X]Stream",
                          demoIdx + 1, demos.size());
        }
        renderer.setStatusBanner(leftStatus, rightBuf);

        // Render Top (Stereoscopic 3D + Gyro Parallax) + Bottom (Touch Control Deck)
        renderer.renderFrame(canvas, session, input.slider3D,
                             hardware.smoothedTiltX(), hardware.smoothedTiltY());
    }

    // --screenshot doubles as a render check for CI: fail on errors or components we can't draw
    int exitCode = 0;
#ifndef __3DS__
    if (!argShot.empty()) {
        auto problems = renderProblems();
        reportProblems(demos[demoIdx].name, problems);
        if (!problems.empty()) exitCode = 1;
    }
#endif

    llmHost.cancel();
    renderer.releaseResources(canvas);
    hardware.shutdown();
    canvas.shutdown();
    HttpStreamClient::shutdownNetwork();
    return exitCode;
}
