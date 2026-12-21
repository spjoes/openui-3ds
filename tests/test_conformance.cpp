#include "openui/evaluator.hpp"
#include "openui/lexer.hpp"
#include "openui/parser.hpp"
#include "openui/runtime.hpp"
#include "openui/schema.hpp"
#include "openui/value.hpp"
#include "app/demos.hpp"
#include "openui3ds/markdown.hpp"
#include "openui3ds/normalize.hpp"
#include "openui3ds/sse_decoder.hpp"
#include "tests/interactions.hpp"

#include <algorithm>
#include <cassert>
#include <cctype>
#include <filesystem>
#include <map>
#include <random>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <regex>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using namespace openui;

using interactions::jsonValuesEqual;
using interactions::readFile;
using interactions::toJsonValue;

static void runUnitTests() {
    std::cout << "[Unit Tests] Running libopenui unit tests...\n";
    LibrarySpec lib = createStandard3DSLibrary();

    // Streaming equals a batch parse
    std::string progText =
        "root = Stack([hdr, kpis, chart])\n"
        "hdr = Header(\"3DS Telemetry\", \"Live Stream\")\n"
        "kpis = Stack([m1, m2], \"row\")\n"
        "m1 = Metric(\"FPS\", 60)\n"
        "m2 = Metric(\"Nodes\", @Count(items))\n"
        "items = [1, 2, 3, 4]\n"
        "chart = BarChart([\"Q1\", \"Q2\"], [Series(\"Rev\", [10, 25])])\n";

    StreamingParser sp(lib);
    for (size_t i = 0; i < progText.size(); i += 7) {
        Program partial = sp.push(progText.substr(i, 7));
        EvalContext ctx;
        ctx.program = &partial;
        ctx.library = &lib;
        ctx.isStreaming = true;
        EvalResult er = evaluateProgram(ctx);
        (void)er; // any chunk split must not crash
    }
    Program streamed = sp.finish();
    Program batched = parseProgram(progText, lib, false);

    EvalResult sr = evaluateProgram({&streamed, &lib, nullptr, nullptr, nullptr, false});
    EvalResult br = evaluateProgram({&batched, &lib, nullptr, nullptr, nullptr, false});
    assert(sr.root.toConformanceJson() == br.root.toConformanceJson());
    assert(sr.errors.empty());

    // Built-in functions: @Filter, @Sort, @Count, @Sum, @Avg, @Min, @Max, @Round, @Each
    std::string funcProg =
        "$minScore = 50\n"
        "data = [{name: \"Zelda\", score: 95}, {name: \"Mario\", score: 88}, {name: \"Goomba\", score: 20}]\n"
        "good = @Filter(data, \"score\", \">=\", $minScore)\n"
        "sorted = @Sort(good, \"name\", \"asc\")\n"
        "rows = @Each(sorted, \"item\", Text(item.name + \": \" + @Round(item.score / 10, 1)))\n"
        "root = Stack(rows)\n";
    Session sess(lib);
    sess.setProgram(funcProg);
    assert(sess.rootTree().isComponent());
    const Value* children = sess.rootTree().getProp("children");
    assert(children && children->isArray() && children->arrVal->size() == 2);
    assert((*children->arrVal)[0].getPropString("text") == "Mario: 8.8");
    assert((*children->arrVal)[1].getPropString("text") == "Zelda: 9.5");

    // State and actions (@Set, @Reset, @ToAssistant)
    sess.setState("$minScore", Value::makeNumber(90));
    children = sess.rootTree().getProp("children");
    assert(children && children->isArray() && children->arrVal->size() == 1);
    assert((*children->arrVal)[0].getPropString("text") == "Zelda: 9.5");

    bool gotEvent = false;
    sess.setEventCallback([&](const HostEvent& ev) {
        if (ev.type == "continue_conversation" && ev.humanFriendlyMessage == "Reset done") {
            gotEvent = true;
        }
    });
    ActionList actList;
    actList.actions.push_back({"Reset", {Value::makeString("$minScore")}});
    actList.actions.push_back({"ToAssistant", {Value::makeString("Reset done")}});
    assert(sess.dispatchAction(actList));
    assert(gotEvent);
    assert(sess.getState("$minScore").toNumber() == 50.0);

    // Edit merge (mergeStatements)
    std::string base =
        "root = Stack([a, b])\n"
        "a = Text(\"Hello\")\n"
        "b = Text(\"World\")\n";
    std::string patch =
        "root = Stack([a, c])\n"
        "c = Text(\"3DS\")\n";
    std::string merged = mergeStatements(base, patch);
    assert(merged.find("b =") == std::string::npos); // unreachable 'b' pruned
    assert(merged.find("c =") != std::string::npos);

    // Validation rules
    Value rules = Value::makeObject({
        {"required", Value::makeBool(true)},
        {"email", Value::makeBool(true)},
        {"minLength", Value::makeNumber(5)}
    });
    assert(!validateValue(Value::makeString(""), rules).valid);
    assert(!validateValue(Value::makeString("bad-email"), rules).valid);
    assert(validateValue(Value::makeString("a@b.co"), rules).valid);

    Value numRules = Value::makeObject({
        {"numeric", Value::makeBool(true)},
        {"min", Value::makeNumber(10)},
        {"max", Value::makeNumber(20)}
    });
    assert(validateValue(Value::makeString("15"), numRules).valid);
    assert(!validateValue(Value::makeString("25"), numRules).valid);

    Value urlRules = Value::makeObject({{"url", Value::makeBool(true)}});
    assert(validateValue(Value::makeString("https://openui.com"), urlRules).valid);
    assert(!validateValue(Value::makeString("not a url"), urlRules).valid);

    // Query and Mutation lifecycle
    std::string qProg =
        "$status = \"open\"\n"
        "tickets = Query(\"listTickets\", {status: $status}, {rows: []})\n"
        "save = Mutation(\"closeTicket\", {id: 1})\n"
        "root = Stack([Metric(\"Open\", @Count(tickets.rows)), Text(save.status)])\n";
    Session qSess(lib);
    qSess.registerTool("listTickets", [](const Value& args) {
        std::string st = args.getField("status") ? args.getField("status")->toDisplayString() : "";
        Array rows;
        if (st == "open") {
            rows.push_back(Value::makeObject({{"id", Value::makeNumber(1)}}));
            rows.push_back(Value::makeObject({{"id", Value::makeNumber(2)}}));
        }
        return ToolCallResult{true, Value::makeObject({{"rows", Value::makeArray(rows)}}), ""};
    });
    qSess.registerTool("closeTicket", [](const Value&) {
        return ToolCallResult{true, Value::makeObject({{"closed", Value::makeBool(true)}}), ""};
    });
    qSess.setProgram(qProg);
    const Value* qc = qSess.rootTree().getProp("children");
    assert(qc && qc->isArray() && (*qc->arrVal)[0].getPropNumber("value") == 2.0);
    assert((*qc->arrVal)[1].getPropString("text") == "idle");

    ActionList runMut;
    runMut.actions.push_back({"Run", {Value::makeString("save")}});
    assert(qSess.dispatchAction(runMut));
    qc = qSess.rootTree().getProp("children");
    assert((*qc->arrVal)[1].getPropString("text") == "success");

    // Spec 4: queries and mutations MUST NOT run while streaming. A tap on a streamed button
    // with @Run does nothing, and later steps in the same action don't run either.
    int created = 0, fetched = 0;
    Session sSess(lib);
    sSess.registerTool("createTicket", [&](const Value&) {
        ++created;
        return ToolCallResult{true, Value::makeObject(), ""};
    });
    sSess.registerTool("listTickets", [&](const Value&) {
        ++fetched;
        return ToolCallResult{true, Value::makeObject({{"rows", Value::makeArray({})}}), ""};
    });
    sSess.pushChunk("$title = \"Bug\"\nroot = Stack([create])\n"
                    "newTicket = Mutation(\"createTicket\", {title: $title})\n"
                    "tickets = Query(\"listTickets\", {}, {rows: []})\n"
                    "create = Button(\"Create\", Action([@Run(newTicket), @Reset($title)]))\n");
    assert(sSess.isStreaming() && fetched == 0);
    sSess.setState("$title", Value::makeString("Typed"));
    ActionList runCreate, runFetch;
    runCreate.actions.push_back({"Run", {Value::makeString("newTicket")}});
    runCreate.actions.push_back({"Reset", {Value::makeString("$title")}});
    runFetch.actions.push_back({"Run", {Value::makeString("tickets")}});
    assert(!sSess.dispatchAction(runCreate) && !sSess.dispatchAction(runFetch));
    assert(created == 0 && fetched == 0);
    assert(sSess.getState("$title").strVal == "Typed");
    sSess.finishStream();
    assert(fetched == 1);
    assert(sSess.dispatchAction(runCreate) && created == 1);
    assert(sSess.getState("$title").strVal == "Bug");

    // Spec 6.3: @Set evaluates its value when the action runs, so a second step sees the first.
    // Inside @Each, the value still reads the item it was written for.
    Session aSess(lib);
    aSess.setProgram("$n = 0\n$log = \"\"\nitems = [{id: \"a\"}, {id: \"b\"}]\n"
                     "add = Button(\"Add\", Action([@Set($n, $n + 1), @Set($n, $n + 1)]))\n"
                     "picks = @Each(items, \"item\", Button(item.id, Action([@Set($log, $log + item.id), @Set($log, $log + \"!\")])))\n"
                     "root = Stack([add, Stack(picks)])\n");
    auto actionOf = [](const Value& comp) {
        const Value* act = comp.getProp("action");
        assert(act && act->isAction());
        return *act->actVal;
    };
    const Value* aKids = aSess.rootTree().getProp("children");
    assert(aKids && aKids->isArray() && aKids->arrVal->size() == 2);
    assert(aSess.dispatchAction(actionOf((*aKids->arrVal)[0])));
    assert(aSess.getState("$n").toNumber() == 2.0);
    aKids = aSess.rootTree().getProp("children");
    const Value* pickKids = (*aKids->arrVal)[1].getProp("children");
    assert(pickKids && pickKids->isArray() && pickKids->arrVal->size() == 2);
    assert(aSess.dispatchAction(actionOf((*pickKids->arrVal)[1])));
    assert(aSess.getState("$log").strVal == "b!");

    // Spec 6.1: a query that reads another query's result waits for it, even when declared first
    std::vector<double> secondArgs;
    Session dSess(lib);
    dSess.registerTool("first", [](const Value&) {
        return ToolCallResult{true, Value::makeObject({{"value", Value::makeNumber(7)}}), ""};
    });
    dSess.registerTool("second", [&](const Value& args) {
        double v = args.getField("value") ? args.getField("value")->toNumber() : -1;
        secondArgs.push_back(v);
        return ToolCallResult{true, Value::makeObject({{"value", Value::makeNumber(v * 10)}}), ""};
    });
    dSess.setProgram("b = Query(\"second\", {value: a.value}, {value: 0})\n"
                     "a = Query(\"first\", {}, {value: 1})\n"
                     "root = Stack([Text(\"\" + b.value)])\n");
    assert(secondArgs.size() == 1 && secondArgs[0] == 7.0);
    assert((*dSess.rootTree().getProp("children")->arrVal)[0].getPropString("text") == "70");

    // Spec 8.2 and 8.3: a failed query keeps its error until it succeeds. Neither a query that
    // succeeds nor an unrelated state change clears it.
    auto toolErrs = [](const Session& s) {
        std::vector<std::string> out;
        for (const auto& e : s.lastEval().errors) {
            if (e.code == "tool-not-found" || e.code == "tool-error") out.push_back(e.code + " " + e.statementId);
        }
        return out;
    };
    Session errSess(lib);
    errSess.registerTool("success", [](const Value&) { return ToolCallResult{true, Value::makeObject(), ""}; });
    errSess.setProgram("root = Stack([])\nfail = Query(\"missing\", {}, null)\nok = Query(\"success\", {}, null)\n");
    assert(toolErrs(errSess) == std::vector<std::string>{"tool-not-found fail"});
    for (const auto& e : errSess.lastEval().errors) {
        if (e.code != "tool-not-found") continue;
        assert(e.source == "query" && e.toolName == "missing" && e.hint == "Available tools: success");
    }
    errSess.setState("$unrelated", Value::makeNumber(1));
    assert(toolErrs(errSess) == std::vector<std::string>{"tool-not-found fail"});
    errSess.tick(1000);
    assert(toolErrs(errSess) == std::vector<std::string>{"tool-not-found fail"});
    // A patch that removes the query removes its error. Recovery is an empty list.
    errSess.applyPatch("fail = null");
    assert(toolErrs(errSess).empty());

    // A tool-error stays while the query keeps failing, and goes once it succeeds
    Session flakySess(lib);
    flakySess.registerTool("flaky", [](const Value& args) {
        bool good = args.getField("good") && args.getField("good")->boolVal;
        return good ? ToolCallResult{true, Value::makeObject({{"v", Value::makeNumber(1)}}), ""}
                    : ToolCallResult{false, Value::makeNull(), "offline"};
    });
    flakySess.setProgram("$good = false\nq = Query(\"flaky\", {good: $good}, {v: 0})\nroot = Stack([Text(\"\" + q.v)])\n");
    assert(toolErrs(flakySess) == std::vector<std::string>{"tool-error q"});
    flakySess.setState("$other", Value::makeNumber(2));
    assert(toolErrs(flakySess) == std::vector<std::string>{"tool-error q"});
    flakySess.setState("$good", Value::makeBool(true));
    assert(toolErrs(flakySess).empty());
    assert((*flakySess.rootTree().getProp("children")->arrVal)[0].getPropString("text") == "1");

    // A failed mutation reports its error until a later run succeeds
    Session mutSess(lib);
    bool saveWorks = false;
    mutSess.registerTool("save", [&](const Value&) {
        return saveWorks ? ToolCallResult{true, Value::makeObject(), ""} : ToolCallResult{false, Value::makeNull(), "disk full"};
    });
    mutSess.setProgram("m = Mutation(\"save\", {})\nroot = Stack([Button(\"Save\", @Run(m))])\n");
    auto saveAction = [&]() { return *(*mutSess.rootTree().getProp("children")->arrVal)[0].getProp("action")->actVal; };
    mutSess.dispatchAction(saveAction());
    assert(toolErrs(mutSess) == std::vector<std::string>{"tool-error m"});
    mutSess.setState("$x", Value::makeNumber(1));
    assert(toolErrs(mutSess) == std::vector<std::string>{"tool-error m"});
    saveWorks = true;
    mutSess.dispatchAction(saveAction());
    assert(toolErrs(mutSess).empty());

    // Spec 6.1: refresh intervals too large for an integer, infinite or not a number don't
    // refresh, and don't overflow a cast (-fsanitize=float-cast-overflow checks it in CI)
    for (const char* interval : {"1e300", "1e999", "-1e999", "0 / 0", "-5", "0"}) {
        Session refreshSess(lib);
        int calls = 0;
        refreshSess.registerTool("hello", [&](const Value&) { ++calls; return ToolCallResult{true, Value::makeObject(), ""}; });
        refreshSess.setProgram(std::string("root = Stack([])\nq = Query(\"hello\", {}, {}, ") + interval + ")\n");
        refreshSess.tick(1000);
        refreshSess.tick(5000000);
        refreshSess.tick(UINT64_MAX);
        assert(calls <= 2);
    }

    // Spec prompt.md 7.3: reading a stored message
    struct MsgCase { const char* raw; bool streaming; const char* want; };
    const MsgCase msgCases[] = {
        {"]]>openui:content\nA\n]]>openui:context\n{}\n]]>openui:content\nB\n]]>openui:end", false, "B"},  // last content wins
        {"junk\n]]>openui:content\nB", false, "B"},                       // text before the first marker is ignored
        {"A\n]]>openui:context\n{\"x\":1}", false, "A"},                  // ... unless there's no content marker
        {"]]>openui:content\nA = \"cut]]>openui:content?library=x%401\nB", false, "B"},  // mid-line content marker
        {"]]>openui:content\nA = \"x]]>openui:contents\"", false, "A = \"x]]>openui:contents\""},  // not a marker
        {"]]>openui:content\nA\n]]>openui:end\nB", false, "A\nB"},        // text after end stays
        {"]]>openui:content\nA\n]]>openui:note?x=1\nzzz", false, "A"},   // unknown kind is stripped
        {"]]>openui:content\r\nA\r\n]]>openui:end\r\n", false, "A"},
        {"A = 1\n]]>open", true, "A = 1"},                                // partial marker line held back
        {"A = 1\n]", true, "A = 1"},
        {"m = [[1, 2], [3, 4]]", true, "m = [[1, 2], [3, 4]]"},           // a line ending in ]] isn't held
        {"]]>openui:content\nA\n]]>openui:Note\nB", false, "A\n]]>openui:Note\nB"},  // not a lowercase kind
        {"A = 1]]>openui:cont", true, "A = 1"},                           // partial mid-line content marker
        {"A = 1\n]]>openui:content?library=x", true, "A = 1"},
    };
    for (const auto& mc : msgCases) {
        std::string got = prepareSourceText(mc.raw, mc.streaming);
        if (got != mc.want) std::cerr << "message case " << Value::makeString(mc.raw).toJson() << " gave " << Value::makeString(got).toJson() << "\n";
        assert(got == mc.want);
    }
    Session mSess(lib);
    mSess.setProgram("]]>openui:content\nroot = Stack([Text(\"obsolete\")])\n]]>openui:context\n{}\n"
                     "]]>openui:content\nnewroot = Stack([Text(\"latest\")])\n]]>openui:end\n");
    assert((*mSess.rootTree().getProp("children")->arrVal)[0].getPropString("text") == "latest");

    // Number to string follows ECMA-262 Number::toString (spec 3.1)
    const std::pair<double, const char*> numCases[] = {
        {0.000001, "0.000001"}, {1e-7, "1e-7"}, {10000000000000000.0, "10000000000000000"},
        {1e21, "1e+21"}, {1.2345678901234567, "1.2345678901234567"}, {0.1 + 0.2, "0.30000000000000004"},
        {-1.5, "-1.5"}, {-0.0, "0"}, {123e-20, "1.23e-18"}, {5e-324, "5e-324"},
        {1.7976931348623157e308, "1.7976931348623157e+308"}, {9007199254740994.0, "9007199254740994"},
        {100.0, "100"}, {4.35, "4.35"},
    };
    for (const auto& nc : numCases) assert(jsNumberToString(nc.first) == nc.second);
    Session nSess(lib);
    nSess.setProgram("root = Stack([Text(\"\" + 0.000001)])\n");
    assert((*nSess.rootTree().getProp("children")->arrVal)[0].getPropString("text") == "0.000001");

    // Timed Query refresh (spec 6.1, 4th argument refreshSeconds)
    int pollCount = 0;
    Session tSess(lib);
    tSess.registerTool("3ds_hardware", [&](const Value&) {
        pollCount++;
        return ToolCallResult{true, Value::makeObject({{"batteryPercent", Value::makeNumber(80 + pollCount)}}), ""};
    });
    tSess.setProgram("hw = Query(\"3ds_hardware\", {}, {batteryPercent: 0}, 1)\nroot = Stack([Metric(\"Batt\", hw.batteryPercent)])\n");
    assert(pollCount == 1);
    tSess.tick(1000); // the first tick always refreshes
    assert(pollCount == 2);
    tSess.tick(1500); // 500 ms later: too soon
    assert(pollCount == 2);
    tSess.tick(2100); // 1100 ms later: refreshes
    assert(pollCount == 3);
    const Value* tc = tSess.rootTree().getProp("children");
    assert(tc && tc->isArray() && (*tc->arrVal)[0].getPropNumber("value") == 83.0);

    // Async tools (spec 6.1 to 6.3): the handler returns at once and the host delivers the result
    // later with completeToolCall
    {
        struct Call { ToolCallId id; Value args; };
        std::vector<Call> calls;
        auto later = [&](ToolCallId id, const Value& args) { calls.push_back({id, args}); };
        auto ok = [](Value data) { return ToolCallResult{true, std::move(data), ""}; };
        auto textAt = [](const Session& s, size_t i) {
            return (*s.rootTree().getProp("children")->arrVal)[i].getPropString("text");
        };

        // A pending query shows its defaults, then its result
        Session s(lib);
        s.registerAsyncTool("lookup", later);
        const std::string prog = "$city = \"Kyoto\"\n"
                                 "w = Query(\"lookup\", {city: $city}, {summary: \"...\"})\n"
                                 "root = Stack([Text(w.summary)])\n";
        s.setProgram(prog);
        assert(calls.size() == 1 && textAt(s, 0) == "...");
        assert(s.isQueryLoading("w") && !s.isQueryRefetching("w") && s.pendingToolCalls() == 1);
        assert(s.completeToolCall(calls[0].id, ok(Value::makeObject({{"summary", Value::makeString("Kyoto: rain")}}))));
        assert(textAt(s, 0) == "Kyoto: rain" && !s.isQueryLoading("w") && s.pendingToolCalls() == 0);
        assert(!s.completeToolCall(calls[0].id, ok(Value::makeObject())));  // delivered once only

        // A stale result is discarded; the previous result stays visible while a fetch is in flight
        s.setState("$city", Value::makeString("Oslo"));
        s.setState("$city", Value::makeString("Lima"));
        assert(calls.size() == 3 && s.isQueryRefetching("w") && textAt(s, 0) == "Kyoto: rain");
        assert(!s.completeToolCall(calls[1].id, ok(Value::makeObject({{"summary", Value::makeString("Oslo: snow")}}))));
        assert(textAt(s, 0) == "Kyoto: rain");
        assert(s.completeToolCall(calls[2].id, ok(Value::makeObject({{"summary", Value::makeString("Lima: sun")}}))));
        assert(textAt(s, 0) == "Lima: sun" && s.pendingToolCalls() == 0);

        // A timed refresh doesn't start a second fetch while one is in flight
        calls.clear();
        Session r(lib);
        r.registerAsyncTool("lookup", later);
        r.setProgram("w = Query(\"lookup\", {}, {n: 0}, 1)\nroot = Stack([Text(\"\" + w.n)])\n");
        r.tick(1000);
        r.tick(5000);
        assert(calls.size() == 1);

        // A dependent query waits for its async prerequisite
        calls.clear();
        std::vector<double> secondSeen;
        Session d(lib);
        d.registerAsyncTool("first", later);
        d.registerTool("second", [&](const Value& args) {
            double v = args.getField("value") ? args.getField("value")->toNumber() : -1;
            secondSeen.push_back(v);
            return ToolCallResult{true, Value::makeObject({{"value", Value::makeNumber(v * 10)}}), ""};
        });
        d.setProgram("b = Query(\"second\", {value: a.value}, {value: 0})\n"
                     "a = Query(\"first\", {}, {value: 1})\n"
                     "root = Stack([Text(\"\" + b.value)])\n");
        assert(calls.size() == 1 && secondSeen.empty() && textAt(d, 0) == "0");
        assert(d.completeToolCall(calls[0].id, ok(Value::makeObject({{"value", Value::makeNumber(7)}}))));
        assert(secondSeen.size() == 1 && secondSeen[0] == 7.0 && textAt(d, 0) == "70");

        // An action pauses on an async mutation and continues when it succeeds. A second run
        // while it's loading is rejected (spec 6.2).
        calls.clear();
        Session m(lib);
        m.registerAsyncTool("save", later);
        const std::string mProg = "$done = \"no\"\n"
                                  "save = Mutation(\"save\", {})\n"
                                  "root = Stack([Text(save.status), Text($done)])\n";
        m.setProgram(mProg);
        ActionList saveThenSet;
        saveThenSet.actions.push_back({"Run", {Value::makeString("save")}});
        saveThenSet.actions.push_back({"Set", {Value::makeString("$done"), Value::makeString("yes")}});
        assert(m.dispatchAction(saveThenSet));
        assert(calls.size() == 1 && textAt(m, 0) == "loading" && m.getState("$done").strVal == "no");
        assert(!m.dispatchAction(saveThenSet) && calls.size() == 1);
        assert(m.completeToolCall(calls[0].id, ok(Value::makeObject())));
        assert(textAt(m, 0) == "success" && m.getState("$done").strVal == "yes" && textAt(m, 1) == "yes");

        // An action stops after an async mutation fails
        m.setState("$done", Value::makeString("no"));
        assert(m.dispatchAction(saveThenSet) && calls.size() == 2 && textAt(m, 0) == "loading");
        assert(m.completeToolCall(calls[1].id, ToolCallResult{false, Value::makeNull(), "offline"}));
        assert(textAt(m, 0) == "error" && m.getState("$done").strVal == "no");

        // A late result after reset() or setProgram() is ignored
        calls.clear();
        Session l(lib);
        l.registerAsyncTool("lookup", later);
        l.registerAsyncTool("save", later);
        l.setProgram(prog);
        l.reset();
        assert(!l.completeToolCall(calls[0].id, ok(Value::makeObject({{"summary", Value::makeString("old")}}))));
        assert(l.pendingToolCalls() == 0);
        const std::string lProg = "$city = \"Kyoto\"\n$done = \"no\"\n"
                                  "w = Query(\"lookup\", {city: $city}, {summary: \"...\"})\n"
                                  "save = Mutation(\"save\", {})\n"
                                  "root = Stack([Text(w.summary), Text(save.status), Text($done)])\n";
        l.setProgram(lProg);
        assert(calls.size() == 2);
        assert(l.dispatchAction(saveThenSet) && calls.size() == 3);
        l.setProgram(lProg);  // the query in flight runs again for the new program
        assert(calls.size() == 4 && l.pendingToolCalls() == 1);
        assert(!l.completeToolCall(calls[1].id, ok(Value::makeObject({{"summary", Value::makeString("old")}}))));
        assert(!l.completeToolCall(calls[2].id, ok(Value::makeObject())));
        assert(textAt(l, 0) == "..." && textAt(l, 1) == "idle" && textAt(l, 2) == "no" && l.getState("$done").strVal == "no");
        assert(l.completeToolCall(calls[3].id, ok(Value::makeObject({{"summary", Value::makeString("new")}}))));
        assert(textAt(l, 0) == "new");

        // A result for arguments that changed is discarded, even when the new tool is missing and
        // no new call starts. The missing-tool error stays (spec 6.1 and 8.2).
        calls.clear();
        Session st(lib);
        st.registerAsyncTool("ok", later);
        st.setProgram("$tool = \"ok\"\nq = Query($tool, {}, {result: \"default\"})\nroot = Stack([Text(q.result)])\n");
        assert(calls.size() == 1 && st.pendingToolCalls() == 1);
        st.setState("$tool", Value::makeString("missing"));
        assert(toolErrs(st) == std::vector<std::string>{"tool-not-found q"} && st.pendingToolCalls() == 0);
        assert(!st.completeToolCall(calls[0].id, ok(Value::makeObject({{"result", Value::makeString("STALE")}}))));
        assert(textAt(st, 0) == "default" && toolErrs(st) == std::vector<std::string>{"tool-not-found q"});

        // A query whose latest fetch failed keeps the queries that read it waiting until a fetch
        // succeeds (spec 6.1). The upstream query runs first in either declaration order.
        for (bool upstreamFirst : {true, false}) {
            int downstream = 0;
            Session f(lib);
            f.registerTool("first", [](const Value& args) {
                const Value* x = args.getField("x");
                if (x && x->strVal == "bad") return ToolCallResult{false, Value::makeNull(), "bad input"};
                return ToolCallResult{true, Value::makeObject({{"v", Value::makeNumber(1)}}), ""};
            });
            f.registerTool("second", [&](const Value&) { ++downstream; return ok(Value::makeString("done")); });
            const std::string a = "a = Query(\"first\", {x: $x}, 0)\n";
            const std::string b = "b = Query(\"second\", {a: a, x: $x}, \"default\")\n";
            f.setProgram("$x = \"ok\"\n" + (upstreamFirst ? a + b : b + a) + "root = Stack([Text(b)])\n");
            assert(downstream == 1);
            f.setState("$x", Value::makeString("bad"));
            assert(downstream == 1 && toolErrs(f) == std::vector<std::string>{"tool-error a"});
            f.tick(1000);
            assert(downstream == 1);
            f.setState("$x", Value::makeString("fine"));  // the retry succeeds, so b runs again
            assert(downstream == 2 && toolErrs(f).empty());
        }

        // A new stream replaces the program. A call made for the old program can't land in the
        // new one, and the query runs again when the stream ends.
        calls.clear();
        Session ns(lib);
        ns.registerAsyncTool("ok", later);
        ns.setProgram("q = Query(\"ok\", {}, {result: \"default1\"})\nroot = Stack([Text(q.result)])\n");
        assert(calls.size() == 1 && ns.pendingToolCalls() == 1);
        ns.pushChunk("q = Query(\"ok\", {}, {result: \"default2\"})\nroot = Stack([Text(q.result)])\n");
        assert(ns.pendingToolCalls() == 0);
        ns.finishStream();
        assert(calls.size() == 2 && textAt(ns, 0) == "default2");
        assert(!ns.completeToolCall(calls[0].id, ok(Value::makeObject({{"result", Value::makeString("OLD")}}))));
        assert(textAt(ns, 0) == "default2");
        assert(ns.completeToolCall(calls[1].id, ok(Value::makeObject({{"result", Value::makeString("NEW")}}))));
        assert(textAt(ns, 0) == "NEW");

        // A sync tool and an async tool that completes inside its handler behave the same
        Session i(lib);
        i.registerAsyncTool("lookup", [&](ToolCallId id, const Value&) {
            assert(i.completeToolCall(id, ToolCallResult{true, Value::makeObject({{"summary", Value::makeString("now")}}), ""}));
        });
        i.setProgram(prog);
        assert(textAt(i, 0) == "now" && i.pendingToolCalls() == 0);
    }

    // \uXXXX surrogate pairs combine into one code point (4-byte UTF-8), in JSON and in
    // OpenUI Lang string literals; an unpaired surrogate becomes U+FFFD
    Value js;
    assert(parseJson("\"a\\uD83D\\uDE00b\"", js) && js.strVal == "a\xF0\x9F\x98\x80" "b");
    assert(parseJson("\"\\u00e9\\u20AC\"", js) && js.strVal == "\xC3\xA9\xE2\x82\xAC");
    assert(parseJson("\"\\uD83Dx\\uDE00\"", js) && js.strVal == "\xEF\xBF\xBDx\xEF\xBF\xBD");
    std::vector<Token> toks = tokenize("s = \"\\uD83D\\uDE00!\"");
    assert(toks.size() >= 3 && toks[2].type == TokenType::String && toks[2].strVal == "\xF0\x9F\x98\x80!");
    Session uSess(lib);
    uSess.setProgram("root = Stack([Text(\"\\uD83C\\uDF89 done\")])\n");
    const Value* uc = uSess.rootTree().getProp("children");
    assert(uc && uc->isArray() && (*uc->arrVal)[0].getPropString("text") == "\xF0\x9F\x8E\x89 done");

    // The host event log keeps only the most recent events
    Session eSess(lib);
    eSess.setProgram("root = Stack([])\n");
    for (int i = 0; i < 70; ++i) {
        ActionList say;
        say.actions.push_back({"ToAssistant", {Value::makeString("msg " + std::to_string(i))}});
        eSess.dispatchAction(say);
    }
    assert(eSess.emittedEvents().size() == Session::MAX_EMITTED_EVENTS);
    assert(eSess.emittedEvents().back().humanFriendlyMessage == "msg 69");
    assert(eSess.emittedEvents().front().humanFriendlyMessage == "msg 6");

    std::cout << "[Unit Tests] All core unit tests PASSED!\n";
}

// Parse a program with the 3DS library, require zero diagnostics, and return the normalized root.
static Value parseNormalized(const std::string& src) {
    LibrarySpec lib = createStandard3DSLibrary();
    Session sess(lib);
    sess.setProgram(src);
    if (!sess.lastEval().errors.empty()) {
        for (const auto& e : sess.lastEval().errors) {
            std::cerr << "  unexpected diagnostic [" << e.code << "] " << e.statementId << ": " << e.message << "\n";
        }
        assert(false && "program produced diagnostics");
    }
    return openui3ds::normalizeTree(sess.rootTree());
}

static const Value& child(const Value& node, const char* prop, size_t i) {
    const Value* arr = node.getProp(prop);
    assert(arr && arr->isArray() && arr->arrVal && i < arr->arrVal->size());
    return (*arr->arrVal)[i];
}

static std::string typeOf(const Value& v) { return v.isComponent() ? v.compVal->type : "<not a component>"; }

static void runNormalizeTests() {
    std::cout << "[Unit Tests] Official OpenUI signatures -> 3DS renderer shapes...\n";

    // Sample from burnthechat.com
    Value root = parseNormalized(
        "root = Card([h, s, b])\n"
        "h = CardHeader(\"All green\")\n"
        "s = Stat(\"Tests\", \"188\")\n"
        "b = Button(\"Ship it\")\n");
    assert(typeOf(root) == "Card");
    assert(typeOf(child(root, "children", 0)) == "CardHeader");
    assert(typeOf(child(root, "children", 1)) == "Metric");
    assert(child(root, "children", 1).getPropString("value") == "188");
    assert(typeOf(child(root, "children", 2)) == "Button");

    // openuiLibrary charts, code, tags, tables, forms
    root = parseNormalized(
        "root = Stack([pie, hbar, code, oldCode, tag, tbl, form])\n"
        "pie = PieChart([\"A\", \"B\", \"C\"], [1, 2, 3], \"donut\")\n"
        "hbar = HorizontalBarChart([\"x\", \"y\"], [Series(\"s\", [1, 2])], \"stacked\")\n"
        "code = CodeBlock(\"python\", \"print(1)\")\n"
        "oldCode = CodeBlock(\"root = Stack([a])\", \"openui\")\n"
        "tag = Tag(\"Hot\", null, \"sm\", \"danger\")\n"
        "tbl = Table([\"Name\", \"Year\"], [[\"Go\", 2009], [\"Rust\", 2010]])\n"
        "form = Form(\"f\", Buttons([Button(\"Send\")]), [FormControl(\"Name\", Input(\"name\")), FormControl(\"Bio\", TextArea(\"bio\", \"...\", 3))])\n");
    const Value& pie = child(root, "children", 0);
    assert(typeOf(pie) == "PieChart" && pie.getProp("slices")->arrVal->size() == 3);
    assert(child(pie, "slices", 2).getPropNumber("value") == 3.0);
    const Value& hbar = child(root, "children", 1);
    assert(hbar.getPropBool("horizontal") && hbar.getPropBool("stacked"));
    assert(child(hbar, "series", 0).getPropString("name") == "s");
    assert(child(root, "children", 2).getPropString("code") == "print(1)");
    assert(child(root, "children", 3).getPropString("code") == "root = Stack([a])");
    assert(child(root, "children", 4).getPropString("color") == "red");
    const Value& tbl = child(root, "children", 5);
    assert(child(tbl, "columns", 1).getPropString("label") == "Year");
    assert(child(child(tbl, "columns", 0), "data", 1).toDisplayString() == "Rust");
    const Value& form = child(root, "children", 6);
    assert(form.getProp("children")->arrVal->size() == 2);
    assert(typeOf(*form.getProp("buttons")) == "Buttons");
    assert(typeOf(*child(form, "children", 1).getProp("input")) == "Input");
    assert(child(form, "children", 1).getProp("input")->getPropNumber("rows") == 3.0);

    // Radar and radial charts get their own renderers
    root = parseNormalized(
        "root = Stack([radar, radial])\n"
        "radar = RadarChart([\"Speed\", \"Power\", \"Range\"], [Series(\"A\", [3, 5, 2])])\n"
        "radial = RadialChart([\"Done\", \"Left\"], [7, 3])\n");
    const Value& radar = child(root, "children", 0);
    assert(typeOf(radar) == "RadarChart" && radar.getProp("labels")->arrVal->size() == 3);
    assert(child(radar, "series", 0).getPropString("name") == "A");
    const Value& radial = child(root, "children", 1);
    assert(typeOf(radial) == "PieChart" && radial.getPropString("variant") == "radial");
    assert(radial.getProp("slices")->arrVal->size() == 2);

    // Inputs: Slider, RadioGroup, CheckBoxGroup, Steps, Accordion
    root = parseNormalized(
        "root = Stack([sl, rg, cb, st, acc])\n"
        "sl = Slider(\"vol\", \"continuous\", 0, 100, 5, [60], \"Volume\")\n"
        "rg = RadioGroup(\"t\", [RadioItem(\"Dark\", \"d\", \"dark\"), RadioItem(\"Light\", \"l\", \"light\")], \"dark\")\n"
        "cb = CheckBoxGroup(\"n\", [CheckBoxItem(\"A\", \"first\", \"a\", true)])\n"
        "st = Steps([StepsItem(\"One\", \"Do it\")])\n"
        "acc = Accordion([AccordionItem(\"x\", \"Section\", [TextContent(\"Body\")])])\n");
    const Value& sl = child(root, "children", 0);
    assert(sl.getPropNumber("max") == 100.0 && sl.getPropNumber("defaultValue") == 60.0);
    assert(sl.getPropString("label") == "Volume");
    assert(typeOf(child(root, "children", 1)) == "RadioGroup");
    const Value& cbItem = child(child(root, "children", 2), "children", 0);
    assert(typeOf(cbItem) == "Switch" && cbItem.getPropString("style") == "checkbox" && cbItem.getPropBool("defaultValue"));
    const Value& steps = child(root, "children", 3);
    assert(typeOf(steps) == "Steps");
    assert(child(steps, "items", 0).getPropString("title") == "One");
    assert(child(steps, "items", 0).getPropString("subtitle") == "Do it");
    assert(typeOf(child(root, "children", 4)) == "Accordion");
    assert(child(child(root, "children", 4), "items", 0).getPropString("label") == "Section");

    // Overlay and paging components keep their own types: Modal, Carousel, DatePicker
    root = parseNormalized(
        "root = Stack([m, car, f])\n"
        "$open = false\n"
        "m = Modal(\"Saved\", $open, [TextContent(\"Done\")], \"sm\")\n"
        "car = Carousel([[TextContent(\"One\")], [TextContent(\"Two\"), TextContent(\"More\")], TextContent(\"Three\")], \"sunk\")\n"
        "f = Form(\"trip\", Buttons([Button(\"Go\")]), [FormControl(\"When\", DatePicker(\"dates\", \"range\"))])\n");
    const Value& modal = child(root, "children", 0);
    assert(typeOf(modal) == "Modal" && modal.getPropString("title") == "Saved");
    assert(modal.getProp("open") && modal.getProp("open")->isBinding());
    assert(modal.getPropString("size") == "sm" && modal.getProp("children")->arrVal->size() == 1);
    const Value& car = child(root, "children", 1);
    assert(typeOf(car) == "Carousel" && car.getPropString("variant") == "sunk");
    assert(car.getProp("slides")->arrVal->size() == 3);
    assert(typeOf(child(car, "slides", 1)) == "Stack" && child(child(car, "slides", 1), "children", 1).isComponent());
    assert(typeOf(child(car, "slides", 2)) == "Markdown");
    const Value& dp = *child(child(root, "children", 2), "children", 0).getProp("input");
    assert(typeOf(dp) == "DatePicker" && dp.getPropString("mode") == "range" && dp.getPropString("name") == "dates");

    // TextContent and MarkDownRenderer keep their Markdown for the Markdown renderer
    root = parseNormalized("root = Stack([TextContent(\"**Hi** there\", \"large\"), MarkDownRenderer(\"# T\", \"card\")])\n");
    assert(typeOf(child(root, "children", 0)) == "Markdown");
    assert(child(root, "children", 0).getPropString("text") == "**Hi** there");
    assert(child(root, "children", 0).getPropString("size") == "large");
    assert(typeOf(child(root, "children", 1)) == "Card");
    assert(typeOf(child(child(root, "children", 1), "children", 0)) == "Markdown");

    // Framework-example components: Row(children), Card(title, children), Chart(type, ...)
    root = parseNormalized(
        "root = Stack([r, c])\n"
        "r = Row([Stat(\"A\", \"1\"), Stat(\"B\", \"2\")])\n"
        "c = Card(\"Weekly\", [Chart(\"bar\", [\"W1\", \"W2\"], [{name: \"Rev\", values: [1, 2]}])])\n");
    assert(typeOf(child(root, "children", 0)) == "Stack");
    const Value& card = child(root, "children", 1);
    assert(card.getPropString("title") == "Weekly");
    assert(typeOf(child(card, "children", 0)) == "BarChart");

    // 3DS-only argument orders
    root = parseNormalized(
        "root = Stack([c, l, p])\n"
        "c = Card([Text(\"hi\")], \"Profile\", \"accent\")\n"
        "l = ListBlock([ListItem(\"Row\", \"sub\", Tag(\"new\", \"green\"), @ToAssistant(\"go\"))], \"Tickets\")\n"
        "p = PieChart([Slice(\"x\", 1), Slice(\"y\", 2)], \"Share\")\n");
    const Value& oldCard = child(root, "children", 0);
    assert(oldCard.getPropString("title") == "Profile" && oldCard.getPropString("variant") == "accent");
    const Value& lb = child(root, "children", 1);
    assert(lb.getPropString("title") == "Tickets");
    const Value& li = child(lb, "items", 0);
    assert(li.getProp("action") && li.getProp("action")->isAction());
    assert(typeOf(*li.getProp("trailing")) == "Tag");
    assert(child(root, "children", 2).getPropString("title") == "Share");

    // Cards, Chips / OptionCards, IconButton, EditableTable and ScatterChart (openui PR #1182)
    root = parseNormalized(
        "root = Stack([snip, chips, oc, ib, et, sc, ov])\n"
        "snip = SnippetCardBlock([SnippetCardItem(\"a\", IconText(Icon(\"map-pin\"), \"info\", \"s\", \"Capital\"), Text(\"text\", \"Paris\")), "
        "SnippetCardItem(\"b\", ImageText(\"x.png\", null, \"Pop\"), BoldText(\"number\", \"68M\", \"+2%\", \"metric\"))], \"grid\", true, @ToAssistant(\"More\"))\n"
        "chips = Chips(\"topics\", null, [ChipItem(\"t\", \"Tech\", Icon(\"code\"))], null, [\"t\"])\n"
        "oc = OptionCards(\"plan\", null, [OptionCard(\"pro\", \"Pro\", \"All\", Image(\"Pro\", \"p.png\"))])\n"
        "ib = IconButton(\"Delete\", Icon(\"trash\"), null, \"tertiary\", \"small\", \"circle\")\n"
        "et = EditableTable(\"inv\", [{type: \"number\", key: \"qty\", header: \"Qty\"}], [{id: \"r1\", values: [3]}])\n"
        "sc = ScatterChart([ScatterSeries(\"A\", [Point(1, 2), Point(3, 4, 5)]), {name: \"B\", points: [{x: 0, y: 1}]}], \"X\", \"Y\")\n"
        "ov = OverviewCardBlock([OverviewCardItem(\"o1\", Text(\"text\", \"Churn\")), "
        "OverviewCardItem(\"o2\", Text(\"text\", \"MRR\"), MetricIndicatorInline(\"$4k\", null, {direction: \"down\", value: 3}))], \"carousel\")\n");
    const Value& snip = child(root, "children", 0);
    assert(typeOf(snip) == "CardGrid" && snip.getPropNumber("columns") == 2.0);
    const Value& snipA = child(snip, "items", 0);
    assert(typeOf(snipA) == "CardItem" && snipA.getPropString("kind") == "snippet" && snipA.getPropString("title") == "Capital");
    assert(typeOf(child(snipA, "parts", 0)) == "MediaText" && child(snipA, "parts", 0).getPropString("icon") == "map-pin");
    const Value& paris = child(snipA, "parts", 1);
    assert(typeOf(paris) == "TextBlock" && paris.getPropString("text") == "Paris" && paris.getPropString("align") == "right");
    const Value* itemAct = snipA.getProp("action"); // the block's action, with this item's context
    assert(itemAct && itemAct->isAction() && itemAct->actVal->actions[0].args.size() == 2);
    std::string ctx = itemAct->actVal->actions[0].args[1].toDisplayString();
    assert(ctx.find("Selected item: ") == 0 && ctx.find("Capital") != std::string::npos);
    const Value& pop = child(child(snip, "items", 1), "parts", 1);
    assert(pop.getPropBool("bold") && pop.getPropString("tone") == "positive" && pop.getPropString("subtext") == "+2%");
    const Value& chips = child(root, "children", 1);
    assert(typeOf(chips) == "ChoiceGroup" && chips.getPropBool("multiple") && chips.getPropString("style") == "chips");
    assert(child(chips, "items", 0).getPropString("icon") == "code" && chips.getProp("defaultValue")->isArray());
    const Value& oc = child(root, "children", 2);
    assert(typeOf(oc) == "ChoiceGroup" && !oc.getPropBool("multiple") && oc.getPropString("style") == "cards");
    assert(child(oc, "items", 0).getPropString("label") == "Pro" && child(oc, "items", 0).getPropString("src") == "p.png");
    const Value& ib = child(root, "children", 3);
    assert(typeOf(ib) == "Button" && ib.getPropString("label") == "Delete" && ib.getPropString("icon") == "trash");
    assert(ib.getPropString("variant") == "secondary" && ib.getPropString("shape") == "circle");
    assert(typeOf(child(root, "children", 4)) == "EditableTable" && child(root, "children", 4).getPropString("name") == "inv");
    const Value& sc = child(root, "children", 5);
    assert(typeOf(sc) == "ScatterChart" && sc.getProp("datasets")->arrVal->size() == 2);
    assert(child(child(sc, "datasets", 0), "points", 1).getField("z")->toNumber() == 5.0);
    assert(child(sc, "datasets", 1).getPropString("name") == "B" && child(sc, "datasets", 1).getProp("points")->arrVal->size() == 1);
    const Value& ov = child(root, "children", 6); // layout "carousel" pages through the cards
    assert(typeOf(ov) == "Carousel" && ov.getProp("slides")->arrVal->size() == 2);
    const Value& metric = child(child(ov, "slides", 1), "parts", 1);
    assert(typeOf(metric) == "MetricIndicator" && metric.getPropString("trend") == "down");
    assert(metric.getPropNumber("trendValue") == 3.0 && metric.getPropBool("inline"));

    // CompositeCardItem's footer is a plain object, so its price and button are normalized too
    root = parseNormalized(
        "root = CompositeCardBlock([p1, p2])\n"
        "p1 = CompositeCardItem(\"p1\", ImageTextLarge(\"a.png\", null, \"Pro\"), [Text(\"text\", \"Fast\")], "
        "{price: MetricIndicatorWithStrikethrough(\"$49\", null, \"$59\"), button: Button(\"Buy\", null, \"tertiary\")})\n"
        "p2 = CompositeCardItem(\"p2\")\n");
    const Value& p1 = child(root, "items", 0);
    assert(p1.getPropString("kind") == "composite" && p1.getProp("parts")->arrVal->size() == 2);
    assert(child(p1, "parts", 0).getPropString("layout") == "banner");
    assert(typeOf(*p1.getProp("price")) == "MetricIndicator" && p1.getProp("price")->getPropString("previous") == "$59");
    assert(typeOf(*p1.getProp("button")) == "Button" && p1.getProp("button")->getPropString("variant") == "secondary");
    assert(child(root, "items", 1).getProp("parts")->arrVal->empty());

    // Every bundled example program parses without diagnostics
    for (const char* dir : {"examples", "../examples"}) {
        if (!fs::exists(dir)) continue;
        for (const auto& entry : fs::directory_iterator(dir)) {
            if (entry.path().extension() != ".oui") continue;
            Value r = parseNormalized(readFile(entry.path()));
            assert(r.isComponent());
        }
        break;
    }

    std::cout << "[Unit Tests] Normalization tests PASSED!\n";
}

static void testMarkdown() {
    namespace md = openui3ds::md;
    std::cout << "[Unit Tests] Markdown parser...\n";

    auto spans = md::parseInline("a **bold** and *it* `code` [link](https://x.y) ~~old~~ snake_case_name");
    auto find = [&](const std::string& text) -> const md::Span* {
        for (const auto& sp : spans) if (sp.text == text) return &sp;
        return nullptr;
    };
    assert(find("bold") && find("bold")->style == md::Bold);
    assert(find("it") && find("it")->style == md::Italic);
    assert(find("code") && find("code")->style == md::Code);
    assert(find("link") && (find("link")->style & md::Link) && find("link")->url == "https://x.y");
    assert(find("old") && find("old")->style == md::Strike);
    assert(md::plainText(spans).find("snake_case_name") != std::string::npos); // no italics inside words

    auto nested = md::parseInline("**bold *both***");
    assert(nested.size() == 2 && nested[1].style == (md::Bold | md::Italic));
    assert(md::plainText(md::parseInline("2 * 3 * 4")) == "2 * 3 * 4");
    assert(md::plainText(md::parseInline("\\*not italic\\*")) == "*not italic*");

    auto blocks = md::parse(
        "# Title\n"
        "Line one\nline two\n\n"
        "- a\n  - nested\n* b\n"
        "1. first\n2) second\n"
        "> quoted\n> more\n"
        "```cpp\nint x;\n```\n"
        "---\n"
        "| A | B |\n|---|:-:|\n| 1 | 2 |\n| 3 | 4 |\n");
    std::vector<md::BlockType> types;
    for (const auto& b : blocks) types.push_back(b.type);
    using BT = md::BlockType;
    std::vector<BT> want = {BT::Heading, BT::Paragraph, BT::Bullet, BT::Bullet, BT::Bullet,
                            BT::Numbered, BT::Numbered, BT::Quote, BT::CodeBlock, BT::Rule, BT::Table};
    assert(types == want);
    assert(blocks[0].level == 1 && md::plainText(blocks[0].spans) == "Title");
    assert(md::plainText(blocks[1].spans) == "Line one\nline two"); // single newline = line break
    assert(blocks[3].level == 1);
    assert(blocks[6].number == 2);
    assert(md::plainText(blocks[7].spans) == "quoted\nmore");
    assert(blocks[8].language == "cpp" && blocks[8].code == "int x;");
    assert(blocks[10].rows.size() == 3 && blocks[10].rows[2].size() == 2);
    assert(md::plainText(blocks[10].rows[2][1]) == "4");

    // An unclosed fence (mid-stream) still renders what has arrived
    auto streaming = md::parse("```\npartial");
    assert(streaming.size() == 1 && streaming[0].code == "partial");

    std::cout << "[Unit Tests] Markdown tests PASSED!\n";
}

// Level 2 at the Session level: a click dispatches the Button's action and typing writes the
// Input's bound $variable and form field, as the renderer's widgets do. test_render_stream
// replays the same cases by tapping the drawn widgets.

struct Mounted {
    std::string type;
    const Value* node;
    std::string formName;
};

static void collectMounted(const Value& v, const std::string& formName, std::map<std::string, Mounted>& out) {
    if (v.isComponent()) {
        std::string form = formName;
        if (v.compVal->type == "Form") form = v.getPropString("name");
        if (!v.compVal->statementId.empty()) out[v.compVal->statementId] = {v.compVal->type, &v, form};
        for (const auto& kv : v.compVal->props) collectMounted(kv.second, form, out);
    } else if (v.isArray() && v.arrVal) {
        for (const auto& x : *v.arrVal) collectMounted(x, formName, out);
    } else if (v.isObject() && v.objVal) {
        for (const auto& kv : *v.objVal) collectMounted(kv.second, formName, out);
    }
}

class SessionDriver : public interactions::Driver {
public:
    bool click(Session& session, const std::string& id, std::string& reason) override {
        std::map<std::string, Mounted> mounted;
        collectMounted(session.rootTree(), "", mounted);
        auto it = mounted.find(id);
        if (it == mounted.end() || it->second.type != "Button") {
            reason += "no Button named " + id + "\n";
            return false;
        }
        const Value* action = it->second.node->getProp("action");
        if (action && action->isAction() && action->actVal) {
            // Copy first, like the renderer's widgets do: @Set re-evaluates and frees the tree.
            ActionList actions = *action->actVal;
            std::string formName = it->second.formName;
            session.dispatchAction(actions, formName);
        }
        return true;
    }

    bool type(Session& session, const std::string& id, const std::string& text, std::string& reason) override {
        std::map<std::string, Mounted> mounted;
        collectMounted(session.rootTree(), "", mounted);
        auto it = mounted.find(id);
        if (it == mounted.end() || it->second.type != "Input") {
            reason += "no Input named " + id + "\n";
            return false;
        }
        Value node = *it->second.node;  // setState re-evaluates and frees the tree
        std::string formName = it->second.formName;
        // Same writes as the renderer's Input: the bound $variable and the form field.
        const Value* bound = node.getProp("value");
        if (bound && bound->isBinding() && bound->bindVal) session.setState(bound->bindVal->stateName, Value::makeString(text));
        const Value* rules = node.getProp("rules");
        Value rulesVal = rules ? *rules : Value::makeNull();
        session.setFormField(formName, node.getPropString("name"), Value::makeString(text), "input", rulesVal);
        return true;
    }
};

static bool runInteractionCase(const fs::path& caseDir, const LibrarySpec& lib, std::string& reason) {
    SessionDriver driver;
    return interactions::runCase(caseDir, lib, driver, reason);
}

static std::string fieldStr(const Value& obj, const char* key) {
    const Value* f = obj.getField(key);
    return f && f->isString() ? f->strVal : "";
}

static std::set<std::string> stringSet(const Value* arr) {
    std::set<std::string> out;
    if (arr && arr->isArray() && arr->arrVal)
        for (const auto& x : *arr->arrVal) out.insert(x.strVal);
    return out;
}

static std::string joinSet(const std::set<std::string>& s) {
    std::string out = "[";
    for (const auto& x : s) out += (out.size() > 1 ? ", " : "") + x;
    return out + "]";
}

// Compares one parsed program against expected.json using the rules in
// spec/fixtures/1.0/README.md. Returns "" on a match, otherwise what differed.
// streaming: the program is a prefix of a stream that hasn't ended, evaluated the way Session
// evaluates it mid-stream (enum and no-root checks wait for the end, section 8.2).
static std::string checkProgram(const Program& prog, const LibrarySpec& lib, const Value& expected,
                                const std::string& mergedText, const std::string& caseName,
                                bool streaming = false) {
    EvalResult er = evaluateProgram({&prog, &lib, nullptr, nullptr, nullptr, streaming});
    std::string reason;

    Value gotRoot;
    parseJson(er.root.toConformanceJson(), gotRoot);
    if (const Value* expRoot = expected.getField("root"); expRoot && !jsonValuesEqual(gotRoot, *expRoot))
        reason += "root mismatch:\n    got: " + gotRoot.toJson() + "\n    exp: " + expRoot->toJson() + "\n";

    // *-roundtrip-* cases: serialize the rendered tree, parse it again, expect the same root.
    if (caseName.find("-roundtrip-") != std::string::npos) {
        std::string text = serializeTree(er.root, lib);
        Program again = parseProgram(text, lib, false);
        EvalResult er2 = evaluateProgram({&again, &lib, nullptr, nullptr, nullptr, streaming});
        Value root2;
        parseJson(er2.root.toConformanceJson(), root2);
        if (!jsonValuesEqual(root2, gotRoot)) reason += "roundtrip changed root; serialized as:\n" + text + "\n";
    }

    if (const Value* e = expected.getField("unresolved"); e && stringSet(e) != er.unresolved)
        reason += "unresolved: got " + joinSet(er.unresolved) + ", expected " + joinSet(stringSet(e)) + "\n";
    if (const Value* e = expected.getField("orphans"); e && stringSet(e) != er.orphans)
        reason += "orphans: got " + joinSet(er.orphans) + ", expected " + joinSet(stringSet(e)) + "\n";
    if (const Value* e = expected.getField("incomplete"); e && e->toBoolean() != er.incomplete)
        reason += std::string("incomplete: got ") + (er.incomplete ? "true" : "false") + "\n";

    // errors: a multiset of { code, statementId }; an entry without statementId matches any.
    if (const Value* expErrs = expected.getField("errors"); expErrs && expErrs->isArray() && expErrs->arrVal) {
        std::vector<OpenUIError> remaining = er.errors;
        for (const auto& ee : *expErrs->arrVal) {
            std::string code = fieldStr(ee, "code");
            const Value* stmt = ee.getField("statementId");
            bool anyStmt = !stmt || stmt->isNull();
            auto it = std::find_if(remaining.begin(), remaining.end(), [&](const OpenUIError& g) {
                return g.code == code && (anyStmt || g.statementId == stmt->strVal);
            });
            if (it == remaining.end()) reason += "missing error: " + ee.toJson() + "\n";
            else remaining.erase(it);
        }
        for (const auto& g : remaining) reason += "unexpected error: " + g.code + " (" + g.statementId + ")\n";
    }

    // errorObjects: only the listed structural keys are compared.
    if (const Value* objs = expected.getField("errorObjects"); objs && objs->isArray() && objs->arrVal) {
        std::vector<const OpenUIError*> pool;
        for (const auto& g : er.errors) pool.push_back(&g);
        for (const auto& eo : *objs->arrVal) {
            auto matches = [&](const OpenUIError* g) {
                if (!eo.isObject() || !eo.objVal) return false;
                for (const auto& kv : *eo.objVal) {
                    const std::string& k = kv.first;
                    std::string got = k == "source" ? g->source : k == "code" ? g->code
                                    : k == "statementId" ? g->statementId : k == "component" ? g->component
                                    : k == "path" ? g->path : std::string("\x01");
                    if (kv.second.isNull() ? !got.empty() : got != kv.second.strVal) return false;
                }
                return true;
            };
            auto it = std::find_if(pool.begin(), pool.end(), matches);
            if (it == pool.end()) {
                reason += "no error matches " + eo.toJson() + "; got:";
                for (const auto& g : er.errors)
                    reason += " {" + g.source + " " + g.code + " " + g.statementId + " " + g.component + " " + g.path + "}";
                reason += "\n";
            } else {
                pool.erase(it);
            }
        }
    }

    // state: the state defaults after the stream ends, matched exactly.
    if (const Value* expState = expected.getField("state"); expState && expState->isObject() && expState->objVal) {
        std::set<std::string> expKeys;
        for (const auto& kv : *expState->objVal) {
            expKeys.insert(kv.first);
            auto it = er.stateDefaults.find(kv.first);
            Value got = it == er.stateDefaults.end() ? Value() : toJsonValue(it->second);
            if (it == er.stateDefaults.end()) reason += "state " + kv.first + ": missing\n";
            else if (!jsonValuesEqual(got, kv.second))
                reason += "state " + kv.first + ": got " + got.toJson() + ", expected " + kv.second.toJson() + "\n";
        }
        for (const auto& kv : er.stateDefaults)
            if (!expKeys.count(kv.first)) reason += "state " + kv.first + ": not expected\n";
    }

    // statements (editing cases): each line of the merged text starting with `name =` at column 0.
    if (const Value* expStmts = expected.getField("statements"); expStmts && expStmts->isArray() && expStmts->arrVal) {
        std::vector<std::string> got;
        std::istringstream lines(mergedText);
        for (std::string line; std::getline(lines, line);) {
            size_t n = 0;
            while (n < line.size() && (std::isalnum(static_cast<unsigned char>(line[n])) || line[n] == '_' || line[n] == '$')) ++n;
            size_t eq = line.find_first_not_of(' ', n);
            if (n > 0 && eq != std::string::npos && line[eq] == '=' && (eq + 1 >= line.size() || line[eq + 1] != '='))
                got.push_back(line.substr(0, n));
        }
        std::vector<std::string> exp;
        for (const auto& x : *expStmts->arrVal) exp.push_back(x.strVal);
        if (got != exp) {
            reason += "statements: got";
            for (const auto& x : got) reason += " " + x;
            reason += "; expected";
            for (const auto& x : exp) reason += " " + x;
            reason += "\n";
        }
    }
    return reason;
}

// Spec section 10: generated content must never crash the host. Feeds mangled programs
// (cut, spliced, with random tokens dropped in) through the whole 3DS pipeline: streaming in
// random chunk sizes, evaluation, edits and normalization. Fixed seed, so failures repeat.
// OPENUI_FUZZ_ITERS sets the number of programs (default 3000). OPENUI_FUZZ_DUMP names a
// folder to also write them to, for the renderer (make render-fuzz).
static void fuzzPipeline(const fs::path& fixturesRoot) {
    std::vector<std::string> corpus;
    for (const fs::path& dir : {fixturesRoot, fs::path("examples"), fs::path("tests/render")}) {
        if (!fs::exists(dir)) continue;
        for (const auto& e : fs::recursive_directory_iterator(dir)) {
            std::string ext = e.path().extension().string();
            if (ext == ".oui") corpus.push_back(readFile(e.path()));
        }
    }
    if (corpus.empty()) return;
    static const char* tokens[] = {"(", ")", "[", "]", "{", "}", ",", ":", "\"", "'", "\\", "\n", "=", "==",
                                   "?", "@", "$", ".", "-", "!", "&&", "||", "null", "root = ", "Card(",
                                   "@Each(", "@Set(", "Query(", "Mutation(", "Action([", "\xF0\x9F", "\xC3",
                                   "1e308", "-0", "$x = ", "```", "\"\\u", "@Run(", "x.y.z", "[0]",
                                   "1e300", "-1e300", "1e999", "-1e999", "4294967296", "-2147483649", "0 / 0"};
    const char* env = std::getenv("OPENUI_FUZZ_ITERS");
    int iters = env ? std::atoi(env) : 3000;
    const char* dump = std::getenv("OPENUI_FUZZ_DUMP");
    if (dump) fs::create_directories(dump);
    std::mt19937 rng(20261218);
    auto pick = [&](size_t n) { return n ? static_cast<size_t>(rng() % n) : 0; };
    LibrarySpec lib = createStandard3DSLibrary();
    // Every tool the corpus names answers with its arguments, so queries and their refresh
    // timers run on the mangled numbers too
    std::set<std::string> toolNames;
    static const std::regex toolRe("(?:Query|Mutation)\\(\\s*\"([A-Za-z_][A-Za-z0-9_]*)\"");
    for (const auto& c : corpus) {
        for (std::sregex_iterator it(c.begin(), c.end(), toolRe), e; it != e; ++it) toolNames.insert((*it)[1]);
    }

    for (int i = 0; i < iters; ++i) {
        std::string src = corpus[pick(corpus.size())];
        for (int m = 0, edits = 1 + static_cast<int>(pick(6)); m < edits && !src.empty(); ++m) {
            size_t at = pick(src.size() + 1);
            switch (pick(5)) {
                case 0: src.erase(at, pick(40)); break;                                       // drop a range
                case 1: src.insert(at, tokens[pick(std::size(tokens))]); break;                // insert a token
                case 2: src.resize(at); break;                                                // cut short
                case 3: { const std::string& o = corpus[pick(corpus.size())];                // splice another program
                          size_t from = pick(o.size()); src.insert(at, o.substr(from, pick(200))); break; }
                case 4: src[at < src.size() ? at : 0] = static_cast<char>(rng()); break;      // flip a byte
            }
        }
        if (dump) std::ofstream(fs::path(dump) / ("fuzz" + std::to_string(i) + ".oui"), std::ios::binary) << src;
        Session session(lib);
        for (const auto& name : toolNames) {
            session.registerTool(name, [](const Value& args) {
                return ToolCallResult{true, Value::makeObject({{"args", args}, {"rows", Value::makeArray({args})}}), ""};
            });
        }
        for (size_t pos = 0; pos < src.size();) {
            size_t n = 1 + pick(24);
            session.pushChunk(src.substr(pos, n));
            openui3ds::normalizeTree(session.rootTree());
            pos += n;
        }
        session.finishStream();
        session.tick(1000);
        session.tick(UINT64_MAX / 2);
        session.applyPatch(corpus[pick(corpus.size())].substr(0, pick(300)));
        openui3ds::normalizeTree(session.rootTree());
    }
    std::cout << "[Fuzz] " << iters << " mangled programs through stream, evaluate, edit and normalize: no crash\n";

    // Deeply nested input: each would overflow the stack without the depth limits in the
    // parser and evaluator. Each runs batch, streamed in 4 KB chunks, and as an edit.
    auto repeat = [](const std::string& s, int n) { std::string out; for (int k = 0; k < n; ++k) out += s; return out; };
    // n is the nesting level, far past kMaxExprDepth. Long operator chains use 10n.
    auto deepPrograms = [&](int n) {
        std::string refChain = "root = Stack([s0])\n";
        for (int k = 0; k < n; ++k) refChain += "s" + std::to_string(k) + " = Stack([s" + std::to_string(k + 1) + "])\n";
        refChain += "s" + std::to_string(n) + " = Text(\"end\")\n";
        return std::vector<std::pair<std::string, std::string>>{
            {"brackets", "root = Stack(" + repeat("[", n) + repeat("]", n) + ")\n"},
            {"brackets-unclosed", "root = Stack(" + repeat("[", n)},
            {"components", "root = " + repeat("Stack([", n) + "Text(\"x\")" + repeat("])", n) + "\n"},
            {"parens", "x = " + repeat("(", n) + "1" + repeat(")", n) + "\nroot = Text(x)\n"},
            {"objects", "x = " + repeat("{a: ", n) + "1" + repeat("}", n) + "\nroot = Text(x)\n"},
            {"unary-minus", "x = " + repeat("-", 4 * n) + "1\nroot = Text(x)\n"},
            {"unary-not", "x = " + repeat("!", 4 * n) + "true\nroot = Text(x)\n"},
            {"plus-chain", "x = 1" + repeat(" + 1", 10 * n) + "\nroot = Text(x)\n"},
            {"ternary-chain", "x = " + repeat("true ? 1 : ", n) + "0\nroot = Text(x)\n"},
            {"member-chain", "x = {a: 1}" + repeat(".a", 10 * n) + "\nroot = Text(x)\n"},
            {"index-chain", "x = [1]" + repeat("[0]", 10 * n) + "\nroot = Text(x)\n"},
            {"each-nesting", "root = Stack(" + repeat("@Each([1], \"i\", ", n) + "Text(\"x\")" + repeat(")", n) + ")\n"},
            {"ref-chain", refChain},
        };
    };
    const auto deep = deepPrograms(5000);
    for (const auto& [name, src] : deep) {
        Session batch(lib);
        batch.setProgram(src);
        openui3ds::normalizeTree(batch.rootTree());
        Session streamed(lib);
        for (size_t pos = 0; pos < src.size(); pos += 4096) streamed.pushChunk(src.substr(pos, 4096));
        streamed.finishStream();
        openui3ds::normalizeTree(streamed.rootTree());
        streamed.applyPatch(src);
        openui3ds::normalizeTree(streamed.rootTree());
    }
    // The renderer streams in 16-byte chunks, so it gets shorter versions, still twice the limit.
    if (dump)
        for (const auto& [name, src] : deepPrograms(2 * kMaxExprDepth))
            std::ofstream(fs::path(dump) / ("deep-" + name + ".oui"), std::ios::binary) << src;
    std::cout << "[Fuzz] " << deep.size() << " deeply nested programs (5,000 to 50,000 levels deep): no crash\n";
}

// Each line of the file is { id, text } or { id, chunks, complete }, plus the expected
// result from lang-core, compared with the official rules (checkProgram). Prints a count per
// kind of case and the first few differences of each kind.
//
// knownPath, if given, lists the ids of cases known to differ (one per line). Then only a
// difference that isn't listed fails the run, so CI catches regressions while the listed
// cases (where libopenui follows the spec text and lang-core doesn't) stay visible.
static int runDifferential(const std::string& path, const LibrarySpec& lib, const std::string& knownPath) {
    std::set<std::string> known;
    if (!knownPath.empty()) {
        std::ifstream kf(knownPath);
        for (std::string l; std::getline(kf, l);) if (!l.empty() && l[0] != '#') known.insert(l);
    }
    int newDifferences = 0, nowAgree = 0;
    std::ifstream in(path);
    if (!in) {
        std::cerr << "Cannot read " << path << "\n";
        return 1;
    }
    std::map<std::string, std::pair<int, int>> byKind;  // kind -> (cases, differences)
    int total = 0, differences = 0;
    for (std::string line; std::getline(in, line);) {
        if (line.empty()) continue;
        Value c;
        if (!parseJson(line, c)) {
            std::cerr << "Bad line in " << path << "\n";
            return 1;
        }
        std::string id = fieldStr(c, "id");
        std::string kind = id.substr(0, id.find(' '));
        const Value* expected = c.getField("expected");
        Program prog;
        bool streaming = false;
        if (const Value* chunks = c.getField("chunks"); chunks && chunks->isArray() && chunks->arrVal) {
            StreamingParser sp(lib);
            for (const auto& ch : *chunks->arrVal) prog = sp.push(ch.strVal);
            const Value* complete = c.getField("complete");
            if (complete && complete->toBoolean()) prog = sp.finish();
            else streaming = true;
        } else {
            prog = parseProgram(fieldStr(c, "text"), lib, false);
        }
        std::string why = expected ? checkProgram(prog, lib, *expected, "", id, streaming) : "no expected result";
        auto& k = byKind[kind];
        ++k.first;
        ++total;
        if (!why.empty()) {
            ++k.second;
            ++differences;
            bool isNew = !knownPath.empty() && !known.count(id);
            newDifferences += isNew;
            if (std::getenv("OPENUI_DIFF_IDS")) std::cout << id << "\n";
            else if (isNew || std::getenv("OPENUI_DIFF_ALL") || (knownPath.empty() && k.second <= 5))
                std::cout << "  DIFF " << (isNew ? "(new) " : "") << id << ":\n  " << why;
        } else if (known.count(id)) {
            ++nowAgree;
        }
    }
    std::cout << "\n[Differential vs lang-core] " << total << " programs, " << differences << " differences\n";
    for (const auto& [kind, k] : byKind)
        std::cout << "  " << kind << ": " << k.first - k.second << " / " << k.first << " agree\n";
    if (!knownPath.empty()) {
        std::cout << "  " << newDifferences << " differences not in " << knownPath << "\n";
        if (nowAgree) std::cout << "  " << nowAgree << " listed cases now agree; regenerate the list\n";
        return newDifferences == 0 ? 0 : 1;
    }
    return differences == 0 ? 0 : 1;
}

// The decoder between curl and the Session. Each body is fed whole, one byte at a time and
// in random chunks, and must give the same text every time. Returns the number of failures.
static int testSseDecoder() {
    using openui3ds::SseDecoder;
    std::cout << "[Unit Tests] SSE decoder...\n";
    const std::string program =
        "root = Stack([title, chart])\n"
        "title = TextContent(\"Sales \\u00e9t\u00e9 \xF0\x9F\x93\x88 \\\"Q3\\\"\")\n"
        "chart = BarChart([\"a\", \"b\"], [Series(\"x\", [1, 2])])\n";
    auto js = [](const std::string& t) { return openui::Value::makeString(t).toJson(); };
    // The program split into model tokens of 1 to 7 bytes
    std::vector<std::string> tokens;
    for (size_t i = 0, n = 1; i < program.size(); i += n, n = n % 7 + 1) tokens.push_back(program.substr(i, n));

    std::string chat = ": keep-alive\r\n\r\ndata: {\"choices\":[{\"delta\":{\"role\":\"assistant\"}}]}\r\n\r\n";
    for (const auto& t : tokens) chat += "data: {\"choices\":[{\"index\":0,\"delta\":{\"content\":" + js(t) + "}}]}\r\n\r\n";
    chat += "data: {\"choices\":[{\"delta\":{},\"finish_reason\":\"stop\"}]}\r\n\r\ndata: [DONE]\r\n\r\n";

    std::string responses = "event: response.created\ndata: {\"type\":\"response.created\"}\n\n"
                            "event: response.reasoning_summary_text.delta\ndata: {\"type\":\"response.reasoning_summary_text.delta\",\"delta\":\"hmm\"}\n\n";
    for (const auto& t : tokens) responses += "event: response.output_text.delta\ndata: {\"type\":\"response.output_text.delta\",\"delta\":" + js(t) + "}\n\n";
    responses += "event: response.completed\ndata: {\"type\":\"response.completed\"}\n\n";

    // Raw OpenUI Lang whose first statement is named data, with "data:" inside a string later on
    const std::string raw = "data = TextContent(\"data: not an event\")\nroot = Stack([data])\n";
    const std::string plain = "{\"choices\":[{\"message\":{\"role\":\"assistant\",\"content\":" + js(program) + "}}]}";
    const std::string httpError = "{\"error\":{\"message\":\"Incorrect API key provided\",\"type\":\"invalid_request_error\"}}";
    const std::string sseError = "data: {\"choices\":[{\"delta\":{\"content\":\"root = \"}}]}\n\n"
                                 "data: {\"type\":\"error\",\"code\":\"rate_limit\",\"message\":\"Rate limit reached\"}\n\n";
    const std::string noFinalNewline = "data: {\"choices\":[{\"delta\":{\"content\":\"root = Text(\\\"hi\\\")\"}}]}";
    // One event whose JSON spans two data: lines. The lines join with \n into one payload.
    const std::string multiLine = "data: {\"choices\":[\ndata: {\"delta\":{\"content\":\"hi\"}}]}\n\n";
    // Lines that end with \r alone, which the SSE standard allows
    const std::string crOnly = "data: {\"choices\":[{\"delta\":{\"content\":\"ro\"}}]}\r\r"
                               "data: {\"choices\":[{\"delta\":{\"content\":\"ot\"}}]}\r\rdata: [DONE]\r\r";
    // Two JSON objects on back-to-back data: lines with no blank line between them
    const std::string noBlankLine = "data: {\"choices\":[{\"delta\":{\"content\":\"a\"}}]}\n"
                                    "data: {\"choices\":[{\"delta\":{\"content\":\"b\"}}]}\n\n";

    struct Case {
        const char* name;
        std::string body;
        std::string text;   // decoded text
        bool sse, done;
        std::string error;  // decoder error, or the held body for an HTTP error
    };
    const std::vector<Case> cases = {
        {"chat completions", chat, program, true, true, ""},
        {"responses api", responses, program, true, true, ""},
        {"raw OpenUI Lang", raw, raw, false, false, ""},
        {"non-streaming JSON", plain, program, false, false, ""},
        {"HTTP error body", httpError, "", false, false, httpError},
        {"error event", sseError, "root = ", true, false, "Rate limit reached"},
        {"last event without a newline", noFinalNewline, "root = Text(\"hi\")", true, false, ""},
        {"two-byte raw body", "ro", "ro", false, false, ""},
        {"event split over two data: lines", multiLine, "hi", true, false, ""},
        {"lines ending in \\r", crOnly, "root", true, true, ""},
        {"data: lines with no blank line between", noBlankLine, "ab", true, false, ""},
    };

    std::mt19937 rng(7);
    int failures = 0;
    for (const auto& c : cases) {
        for (int split = 0; split < 3; ++split) {
            SseDecoder d;
            std::string got;
            if (split == 0) {
                d.feed(c.body);
            } else {
                for (size_t i = 0, n; i < c.body.size(); i += n) {
                    n = split == 1 ? 1 : 1 + rng() % 40;
                    d.feed(c.body.substr(i, n));
                    got += d.takeText();
                }
            }
            d.finish();
            got += d.takeText();
            const std::string& err = c.name == std::string("HTTP error body") ? d.heldBody() : d.error();
            if (got != c.text || d.isSse() != c.sse || d.done() != c.done || err != c.error) {
                std::cout << "  FAIL " << c.name << " (" << (split == 0 ? "whole" : split == 1 ? "1 byte at a time" : "random chunks")
                          << "): got " << openui::Value::makeString(got).toJson() << ", sse " << d.isSse()
                          << ", done " << d.done() << ", error " << openui::Value::makeString(err).toJson() << "\n";
                ++failures;
            }
        }
    }
    if (!failures) std::cout << "[Unit Tests] SSE decoder: " << cases.size() << " bodies, each whole, 1 byte at a time and in random chunks: PASSED\n";
    return failures;
}

// Incremental streaming (StreamingParser reuses work, Session builds the tree once) against the
// full recompute it replaced: the whole buffer prepared and parsed per chunk, a batch parse at
// the end, and every program evaluated twice with the state defaults applied in between. Each
// program streams in random chunk sizes, and every intermediate and final result must match.
namespace incremental {

std::string dumpExpr(const ExprPtr& e) {
    if (!e) return "~";
    std::string out = "(" + std::to_string(static_cast<int>(e->kind)) + " " + escapeJsonString(e->strVal) + " " +
                      jsNumberToString(e->numVal) + (e->boolVal ? " T" : " F");
    for (const auto& a : e->args) out += " " + dumpExpr(a);
    for (const auto& kv : e->entries) out += " " + kv.first + ":" + dumpExpr(kv.second);
    return out + " L" + dumpExpr(e->left) + " R" + dumpExpr(e->right) + " X" + dumpExpr(e->third) + ")";
}

std::string dumpValue(const Value& v) {
    switch (v.kind) {
        case ValueKind::Null: return "null";
        case ValueKind::Unresolved: return "unresolved";
        case ValueKind::Bool: return v.boolVal ? "true" : "false";
        case ValueKind::Number: return jsNumberToString(v.numVal);
        case ValueKind::String: return escapeJsonString(v.strVal);
        case ValueKind::Binding: return "bind:" + (v.bindVal ? v.bindVal->stateName : "~");
        case ValueKind::Array: {
            std::string out = "[";
            if (v.arrVal) for (const auto& x : *v.arrVal) out += dumpValue(x) + ",";
            return out + "]";
        }
        case ValueKind::Object: {
            std::string out = "{";
            if (v.objVal) for (const auto& kv : *v.objVal) out += kv.first + ":" + dumpValue(kv.second) + ",";
            return out + "}";
        }
        case ValueKind::Component: {
            if (!v.compVal) return "comp~";
            std::string out = v.compVal->type + "#" + v.compVal->statementId + "(";
            for (const auto& kv : v.compVal->props) out += kv.first + ":" + dumpValue(kv.second) + ",";
            return out + ")";
        }
        case ValueKind::Action: {
            std::string out = "act[";
            if (v.actVal)
                for (const auto& a : v.actVal->actions) {
                    out += "@" + a.name + "(";
                    for (const auto& x : a.args) out += dumpValue(x) + ",";
                    out += ")" + (a.setValueExpr ? dumpExpr(a.setValueExpr) : "");
                    if (a.setLocals)
                        for (const auto& kv : std::map<std::string, Value>(a.setLocals->begin(), a.setLocals->end()))
                            out += " " + kv.first + "=" + dumpValue(kv.second);
                }
            return out + "]";
        }
    }
    return "?";
}

std::string dumpErrors(const std::vector<OpenUIError>& errs) {
    std::string out;
    for (const auto& e : errs)
        out += e.source + "|" + e.code + "|" + e.statementId + "|" + e.component + "|" + e.path + "|" + e.message +
               "|" + e.hint + "|" + e.toolName + "|" + e.severity + "\n";
    return out;
}

std::string dumpProgram(const Program& p) {
    std::string out = "entry=" + p.entryId + (p.hasRootStmt ? " root" : "") + (p.usedFallbackEntry ? " fallback" : "") +
                      (p.incomplete ? " incomplete" : "") + "\n";
    for (const auto& id : p.statementOrder) {
        auto it = p.statements.find(id);
        if (it == p.statements.end()) {
            out += id + " missing\n";
            continue;
        }
        const Statement& st = it->second;
        out += st.id + " k" + std::to_string(static_cast<int>(st.kind)) + (st.fromPending ? " pending" : "") +
               (st.tooDeep ? " deep" : "") + " partial=" + st.partialStateName + " " + dumpExpr(st.expr) + "\n";
    }
    if (p.statements.size() != p.statementOrder.size()) out += "statement count differs from order\n";
    for (const auto& q : p.queries) out += "query " + q.id + "\n";
    for (const auto& m : p.mutations) out += "mutation " + m.id + "\n";
    return out + dumpErrors(p.parseErrors);
}

template <class Map>
std::string dumpMap(const Map& m) {
    std::string out;
    for (const auto& kv : std::map<std::string, Value>(m.begin(), m.end())) out += kv.first + "=" + dumpValue(kv.second) + ";";
    return out;
}

std::string dumpSet(const std::set<std::string>& s) {
    std::string out;
    for (const auto& x : s) out += x + ",";
    return out;
}

std::string dumpEval(const EvalResult& r) {
    return dumpValue(r.root) + "\n" + dumpErrors(r.errors) + "unresolved " + dumpSet(r.unresolved) + "\norphans " +
           dumpSet(r.orphans) + "\ndefaults " + dumpMap(r.stateDefaults) + (r.incomplete ? "\nincomplete" : "");
}

// Session::reevaluate as it was: evaluate, apply the defaults, evaluate again
EvalResult twoPassEval(const Program& p, const LibrarySpec& lib, std::unordered_map<std::string, Value>& store,
                       bool streaming) {
    static const std::unordered_map<std::string, Value> none;
    EvalContext ctx{&p, &lib, &store, &none, &none, streaming};
    EvalResult first = evaluateProgram(ctx);
    for (const auto& kv : first.stateDefaults) store[kv.first] = kv.second;
    for (auto it = store.begin(); it != store.end();) {
        if (!first.stateDefaults.count(it->first)) it = store.erase(it);
        else ++it;
    }
    return evaluateProgram(ctx);
}

// Returns the first difference, or "" when every step matched
std::string streamAndCompare(const std::string& src, const LibrarySpec& lib, std::mt19937& rng, size_t maxChunk) {
    Session session(lib);
    StreamingParser ref(lib);
    ref.setReuseWork(false);
    StreamingSourcePrep prep;
    std::unordered_map<std::string, Value> refStore;
    std::string raw;
    auto mismatch = [&](const char* what, const std::string& a, const std::string& b) {
        return std::string(what) + " differs after " + std::to_string(raw.size()) + " bytes of " +
               escapeJsonString(src.substr(0, 120)) + "\n    new: " + escapeJsonString(a.substr(0, 400)) +
               "\n    ref: " + escapeJsonString(b.substr(0, 400)) + "\n";
    };
    for (size_t pos = 0; pos < src.size();) {
        size_t n = 1 + static_cast<size_t>(rng() % maxChunk);
        std::string chunk = src.substr(pos, n);
        pos += n;
        raw += chunk;
        std::string want = prepareSourceText(raw, true);
        std::string got = prep.update(raw, true);
        if (got != want) return mismatch("prepared text", got, want);

        session.pushChunk(chunk);
        Program refProg = ref.push(chunk);
        std::string a = dumpProgram(session.program()), b = dumpProgram(refProg);
        if (a != b) return mismatch("program", a, b);
        EvalResult refEval = twoPassEval(refProg, lib, refStore, true);
        a = dumpEval(session.lastEval());
        b = dumpEval(refEval);
        if (a != b) return mismatch("evaluation", a, b);
        a = dumpMap(session.stateStore());
        b = dumpMap(refStore);
        if (a != b) return mismatch("state store", a, b);
    }
    std::string got = prep.update(raw, false), want = prepareSourceText(raw, false);
    if (got != want) return mismatch("final prepared text", got, want);

    session.finishStream();
    Program refProg = ref.finish();
    std::string a = dumpProgram(session.program()), b = dumpProgram(refProg);
    if (a != b) return mismatch("final program", a, b);
    b = dumpProgram(parseProgram(raw, lib, false));
    if (a != b) return mismatch("final program against a batch parse", a, b);
    // finishStream also runs queries, which can change what the tree reads
    if (refProg.queries.empty() && refProg.mutations.empty()) {
        EvalResult refEval = twoPassEval(refProg, lib, refStore, false);
        a = dumpEval(session.lastEval());
        b = dumpEval(refEval);
        if (a != b) return mismatch("final evaluation", a, b);
    }
    Session batch(lib);
    batch.setProgram(raw);
    a = dumpEval(session.lastEval());
    b = dumpEval(batch.lastEval());
    if (a != b) return mismatch("final evaluation against a batch session", a, b);
    return "";
}

} // namespace incremental

static int testIncrementalStreaming(const fs::path& fixturesRoot) {
    std::vector<std::string> corpus = {
        // Content markers (spec/prompt.md 7.3): the last content section wins
        "Some intro text\n]]>openui:content\nroot = Stack([a])\na = TextContent(\"one\")\n]]>openui:end\nchatter\n"
        "]]>openui:content\nroot = Stack([b])\nb = TextContent(\"two\")\n",
        "root = Stack([a])\na = TextContent(\"before any marker\")\n$s = 3\n]]>openui:content\nroot = Stack([b])\n"
        "b = TextContent(\"after \" + $s)\n",
        "text before ]]>openui:content\nroot = TextContent(\"x\")\n]]>openui:content?\nroot = TextContent(\"y\")\n",
        "root = TextContent(\"a\")\n]]",
        "root = TextContent(\"a\")]]>openui:conte",
        "root = TextContent(\"a ]] b\")\nc = 1\n]]>openui:end\nd = 2\n",
        // Code fences
        "Here you go:\n```openui\nroot = Stack([t])\nt = TextContent(\"in fence\")\n```\nmore text\n",
        "root = Stack([a])\na = TextContent(\"pre\")\n```\nroot = Stack([b])\nb = TextContent(\"fenced\")\n```\n",
        "intro\n```openui-js\nconsole.log(1)\n```\n```\nroot = TextContent(\"ok\")\n``` trailing",
        "root = TextContent(\"``` in a string\")\nx = 1\n",
        // Comments
        "// header\nroot = Stack([a, b]) # trailing\n# full line\na = TextContent(\"has // not a comment\")\n"
        "b = TextContent('has # inside') // c\n$x = 5 // cmt\nc = $x / 2 / 1\n",
        "// header\r\nroot = Stack([a, b]) # trailing\r\n# full line\r\na = TextContent(\"x // y\")\r\n"
        "b = TextContent('z')\r\n",
        "\n\n   \n// only a comment\n\n   root = TextContent(\"hi\")   \n\n",
        "root = TextContent(\"abc // def",
        "a = \"line1\nline2 // still a string\"\nroot = TextContent(a)\n# done\n",
        "a = \"esc \\\" // quote\" // real comment\nroot = TextContent(a)\n",
        // Statements redefined later, and state defaults cut off mid-stream
        "root = Stack([a])\na = TextContent(\"first\")\n$s = 1\na = TextContent(\"second\" + $s)\n$s = 2\n"
        "root = Stack([a, c])\nc = Card([TextContent(\"c\")])\n",
        "$name = \"Jonathan Doe\"\n$count = 12345\n$flag = true\nroot = Stack([TextContent($name), "
        "TextContent(\"\" + $count), TextContent($flag ? \"on\" : \"off\")])\n",
        "x = $flag\n  ? \"yes\"\n  : \"no\"\nroot = TextContent(x)\n$flag = true\n",
        "a = [1, 2)\nroot = TextContent(\"\" + a)\nb = TextContent(\"tail\")\n",
        // A "/" after a finished statement reads as a token until a second "/" makes it a
        // comment, and then the "?" line continues that statement
        "a = 1\n// note\n? 2 : 3\nroot = TextContent(\"\" + a)\n",
        "a = \"unclosed\nroot = TextContent(a)\nb = 2\n",
    };
    for (const auto& d : openui3ds::getShowcaseDemos()) {
        corpus.push_back(d.source);
        if (!d.patchSource.empty()) corpus.push_back(d.source + d.patchSource);
    }
    for (const fs::path& dir : {fixturesRoot, fs::path("examples"), fs::path("tests/render")}) {
        if (!fs::exists(dir)) continue;
        std::vector<fs::path> files;
        for (const auto& e : fs::recursive_directory_iterator(dir))
            if (e.path().extension() == ".oui") files.push_back(e.path());
        std::sort(files.begin(), files.end());
        for (const auto& f : files) corpus.push_back(readFile(f));
    }
    // Wrapped in markers and fences too, since those take the slow path
    size_t base = corpus.size();
    for (size_t i = 0; i < base; i += 3) {
        corpus.push_back("Sure.\n```openui\n" + corpus[i] + "\n```\nDone.");
        corpus.push_back(corpus[i] + "\n]]>openui:content\n" + corpus[(i + 1) % base]);
    }

    LibrarySpec lib = createStandard3DSLibrary();
    std::mt19937 rng(20261220);
    const size_t chunkSizes[] = {1, 3, 16, 64};
    int runs = 0, failures = 0;
    auto run = [&](const std::string& src) {
        for (size_t maxChunk : chunkSizes) {
            if (maxChunk == 1 && src.size() > 1200) continue;  // quadratic: every step dumps everything
            ++runs;
            std::string why = incremental::streamAndCompare(src, lib, rng, maxChunk);
            if (!why.empty() && failures++ < 5) std::cout << "  FAIL incremental streaming: " << why;
        }
    };
    for (const auto& src : corpus) run(src);

    // Mangled programs, as in the fuzz run
    static const char* tokens[] = {"(", ")", "[", "]", "{", "}", "\"", "'", "\\", "\n", "\r\n", "=", "?", ":",
                                   "$x = ", "```", "// ", "#", "]]>openui:content\n", "]]>openui:end\n", "]]",
                                   "root = ", "a = TextContent(\"r\")\n", "$x = 9\n"};
    const char* env = std::getenv("OPENUI_FUZZ_ITERS");
    int mangled = env ? std::min(300, std::max(1, std::atoi(env) / 20)) : 150;
    auto pick = [&](size_t n) { return n ? static_cast<size_t>(rng() % n) : 0; };
    for (int i = 0; i < mangled; ++i) {
        std::string src = corpus[pick(corpus.size())];
        for (int m = 0, edits = 1 + static_cast<int>(pick(5)); m < edits; ++m) {
            size_t at = pick(src.size() + 1);
            switch (pick(3)) {
                case 0: src.erase(at, pick(30)); break;
                case 1: src.insert(at, tokens[pick(std::size(tokens))]); break;
                case 2: src.insert(at, corpus[pick(corpus.size())].substr(0, pick(200))); break;
            }
        }
        run(src);
    }
    std::cout << "[Incremental] " << corpus.size() << " programs and " << mangled << " mangled ones, "
              << runs << " random chunkings, against the full recompute: "
              << (failures ? std::to_string(failures) + " differ" : "all identical") << "\n";
    return failures ? 1 : 0;
}

int main(int argc, char** argv) {
    runUnitTests();
    runNormalizeTests();
    testMarkdown();
    if (testSseDecoder()) return 1;

    if (argc < 2) {
        std::cerr << "usage: test_conformance <path to spec/fixtures/1.0>\n"
                     "The conformance cases come from the upstream repo, so a run without them fails.\n";
        return 2;
    }

    fs::path fixturesRoot(argv[1]);
    fs::path libPath = fixturesRoot / "library.json";
    if (!fs::exists(libPath)) {
        std::cerr << "library.json not found at " << libPath << "\n";
        return 1;
    }

    LibrarySpec lib;
    std::string err;
    if (!interactions::loadFixtureLibrary(fixturesRoot, lib, err)) {
        std::cerr << "Failed to load library.json: " << err << "\n";
        return 1;
    }

    // --differential <cases.jsonl>: check against what the official lang-core makes of
    // generated programs (tools/differential/oracle.mjs writes the file).
    if (argc >= 4 && std::string(argv[2]) == "--differential")
        return runDifferential(argv[3], lib, argc >= 5 ? argv[4] : "");

    if (testIncrementalStreaming(fixturesRoot)) return 1;

    int passed = 0;
    int failed = 0;
    int total = 0;
    int l2Passed = 0;
    int l2Total = 0;

    std::vector<fs::path> areas = {"grammar", "entry", "evaluation", "streaming", "editing", "state", "errors", "actions"};
    for (const auto& area : areas) {
        fs::path areaDir = fixturesRoot / area;
        if (!fs::exists(areaDir)) continue;
        std::vector<fs::path> cases;
        for (const auto& entry : fs::directory_iterator(areaDir)) {
            if (entry.is_directory()) cases.push_back(entry.path());
        }
        std::sort(cases.begin(), cases.end());

        for (const auto& caseDir : cases) {
            std::string caseName = area.string() + "/" + caseDir.filename().string();
            fs::path valPath = caseDir / "validation.json";
            fs::path expPath = caseDir / "expected.json";

            if (fs::exists(valPath)) {
                total++;
                Value vDoc;
                parseJson(readFile(valPath), vDoc);
                bool ok = true;
                if (const Value* arr = vDoc.getField("cases")) {
                    if (arr->isArray() && arr->arrVal) {
                        for (const auto& tc : *arr->arrVal) {
                            const Value* rules = tc.getField("rules");
                            const Value* val = tc.getField("value");
                            const Value* expValid = tc.getField("valid");
                            if (!rules || !val || !expValid) continue;
                            ValidationResult vr = validateValue(*val, *rules);
                            if (vr.valid != expValid->toBoolean()) {
                                ok = false;
                                std::cout << "  FAIL validation in " << caseName
                                          << " val=" << val->toJson()
                                          << " rules=" << rules->toJson()
                                          << " got=" << vr.valid << " exp=" << expValid->toBoolean() << "\n";
                            }
                        }
                    }
                }
                if (ok) passed++;
                else failed++;
                continue;
            }

            if (!fs::exists(expPath)) continue;
            total++;

            Value expected;
            if (!parseJson(readFile(expPath), expected)) {
                std::cout << "  FAIL (bad expected.json): " << caseName << "\n";
                failed++;
                continue;
            }

            Program prog;
            bool isStreamingCase = fs::exists(caseDir / "chunks.json");
            bool isEditingCase = fs::exists(caseDir / "patch.oui");
            std::string mergedText;
            std::string joined;

            if (isStreamingCase) {
                Value chunksVal;
                parseJson(readFile(caseDir / "chunks.json"), chunksVal);
                StreamingParser sp(lib);
                if (chunksVal.isArray() && chunksVal.arrVal) {
                    for (const auto& ch : *chunksVal.arrVal) {
                        sp.push(ch.strVal);
                        joined += ch.strVal;
                    }
                }
                prog = sp.finish();
            } else if (isEditingCase) {
                mergedText = mergeStatements(readFile(caseDir / "input.oui"), readFile(caseDir / "patch.oui"));
                prog = parseProgram(mergedText, lib, false);
            } else if (fs::exists(caseDir / "input.oui")) {
                prog = parseProgram(readFile(caseDir / "input.oui"), lib, false);
            } else {
                total--;
                continue;
            }

            bool ok = true;
            std::string reason;
            auto check = [&](const Program& p, const std::string& label) {
                std::string why = checkProgram(p, lib, expected, mergedText, caseName);
                if (!why.empty()) {
                    ok = false;
                    reason += label + why;
                }
            };
            check(prog, isStreamingCase ? "[streamed] " : "");
            // Streaming equals parsing (language.md section 4): the joined chunks parsed in
            // one go must give the same result.
            if (isStreamingCase) check(parseProgram(joined, lib, false), "[batch] ");
            // The same rule for every other program case, in the worst case for a parser:
            // one character per chunk, with each partial frame evaluated as a renderer would.
            if (!isStreamingCase && !isEditingCase) {
                std::string text = readFile(caseDir / "input.oui");
                StreamingParser sp(lib);
                for (char c : text) {
                    Program frame = sp.push(std::string(1, c));
                    evaluateProgram({&frame, &lib, nullptr, nullptr, nullptr, true});
                }
                check(sp.finish(), "[1-char chunks] ");
            }

            if (ok) {
                passed++;
            } else {
                failed++;
                std::cout << "  FAIL " << caseName << ":\n  " << reason;
            }

            if (fs::exists(caseDir / "interactions.json")) {
                l2Total++;
                std::string why;
                if (runInteractionCase(caseDir, lib, why)) {
                    l2Passed++;
                } else {
                    std::cout << "  FAIL (interactions) " << caseName << ":\n  " << why;
                }
            }
        }
    }

    fuzzPipeline(fixturesRoot);

    std::cout << "\n[Conformance Suite] Passed " << passed << " / " << total
              << " cases (" << failed << " failed)\n";
    std::cout << "[Conformance Suite] Level 2 interactions: passed " << l2Passed << " / " << l2Total << "\n";
    return (failed == 0 && l2Passed == l2Total) ? 0 : 1;
}
