#pragma once

#include <string>
#include <vector>

namespace openui3ds {

struct DemoProgram {
    std::string name;
    std::string subtitle;
    std::string source;
    std::string patchSource; // Optional incremental edit patch demo
};

inline std::vector<DemoProgram> getShowcaseDemos() {
    return {
        // 1. Stereoscopic 3D Analytics Dashboard
        {
            "3D Analytics",
            "Slide 3D depth! Charts & KPIs react live to $boost",
            R"OUI(root = Stack([hdr, kpis, controls, barChart, pieChart])
hdr = Header("3DS Telemetry Studio", "Native OpenUI Lang + Stereoscopic 3D")
$boost = 100
rawRev = [14, 19, 17, 24, 29, 34]
scaledRev = @Round(@Each(rawRev, "v", v * $boost / 100), 1)
kpis = Stack([mTotal, mAvg, mPeak], "row")
mTotal = Metric("Total ($k)", @Round(@Sum(scaledRev), 1), "+18%", "up")
mAvg = Metric("Avg ($k)", @Round(@Avg(scaledRev), 1), "Live", "neutral")
mPeak = Metric("Peak ($k)", @Max(scaledRev), "Jun", "up")
controls = Card([Slider("boost", "continuous", 50, 200, 10, [100], "Scale %", null, $boost), Buttons([Button("100%", @Set($boost, 100), "secondary"), Button("160%", @Set($boost, 160), "primary"), Button("Reset", @Reset($boost), "secondary")])], "Interactive $boost")
barChart = BarChart(months, [Series("Revenue", scaledRev)], "Monthly Revenue (3D Bars)")
months = ["Jan", "Feb", "Mar", "Apr", "May", "Jun"]
pieChart = PieChart([Slice("3DS Native", 52), Slice("Emulator", 31), Slice("Web", 17)], "Platform Share")
)OUI",
            // Patch switches Monthly -> Weekly and prunes unused statements
            R"OUI(barChart = BarChart(weeks, [Series("Weekly", [12, 18, 15, 22])], "Weekly Revenue (Patched!)")
weeks = ["W1", "W2", "W3", "W4"]
)OUI"
        },

        // 2. Reactive Support Dashboard with Query, Mutation, @Filter, @Sort, @Each
        {
            "Live Queries",
            "Reactive @Filter/@Sort/@Each + Query & Mutation tools",
            R"OUI($status = "open"
$urgentOnly = false
tickets = Query("listTickets", {status: $status}, {rows: []})
resolveMut = Mutation("resolveTop", {status: $status})
filtered = $urgentOnly ? @Filter(tickets.rows, "priority", "==", "high") : tickets.rows
sorted = @Sort(filtered, "score", "desc")
root = Stack([hdr, stats, filters, list, actions])
hdr = Header("Support Queue", "OpenUI 1.0 Query + Reactive State")
stats = Stack([Metric("Showing", @Count(sorted)), Metric("Status", resolveMut.status)], "row")
filters = Card([Select("status", [SelectItem("open", "Open Tickets"), SelectItem("closed", "Closed Tickets")], "Status", null, $status), Switch("urgent", "High priority only", $urgentOnly)], "Filters")
list = ListBlock(@Each(sorted, "t", Row(t.title, Tag(t.priority, t.priority == "high" ? "red" : "blue"))), "Tickets")
actions = Buttons([Button("Resolve Top", Action([@Run(resolveMut), @Run(tickets)]), "primary"), Button("Reset", @Reset($status, $urgentOnly), "secondary")])
)OUI",
            ""
        },

        // 3. Interactive Form with 9 Validation Rules + Native 3DS swkbd
        {
            "3DS Form + swkbd",
            "Tap Inputs to open native 3DS keyboard & test validation",
            R"OUI($name = ""
$email = ""
$plan = "pro"
root = Stack([hdr, preview, note, signupForm])
hdr = Header("Account Setup", "Top: Live Preview | Bottom: 3DS swkbd Form")
preview = Card([Text("Name: " + ($name == "" ? "(not entered)" : $name), "bold"), Text("Email: " + ($email == "" ? "(not entered)" : $email), "body"), Tag("Plan: " + $plan, "blue")], "Live Profile Card", "accent")
note = Callout("info", "Try submitting empty!", "Required + Email rules run natively in C++")
signupForm = Form("signup", [fName, fEmail, fPlan], Buttons([submitBtn, clearBtn]))
fName = FormControl("Display Name", Input("name", "Tap to enter name...", "text", {required: true, minLength: 2}, $name))
fEmail = FormControl("Email Address", Input("email", "you@nintendo.dev", "email", {required: true, email: true}, $email))
fPlan = FormControl("Tier", Select("plan", [SelectItem("starter", "Starter"), SelectItem("pro", "Pro 3DS"), SelectItem("team", "Team")], null, null, $plan))
submitBtn = Button("Create Account", @ToAssistant("Submit signup", {plan: $plan}), "primary")
clearBtn = Button("Clear", @Reset($name, $email, $plan), "secondary")
)OUI",
            ""
        },

        // 4. Tabs, LineChart, Table & CodeBlock Showcase
        {
            "Components",
            "Tabs, LineChart, Table, ProgressBar, TagBlock & Code",
            R"OUI($tab = "charts"
root = Stack([hdr, tabs])
hdr = Header("OpenUI 3DS Catalog", "3DS-specific components")
tabs = Tabs([tCharts, tTable, tCode], $tab)
tCharts = TabItem("charts", "Charts", [line, prog, tags])
line = LineChart(["00s", "10s", "20s", "30s", "40s"], [Series("FPS", [60, 59, 60, 60, 58]), Series("Parse", [12, 18, 15, 22, 19])], "Frame & Parse Telemetry")
prog = ProgressBar("Spec 1.0 Conformance", 59, 59, "green")
tags = TagBlock([Tag("C++17", "blue"), Tag("Citro2D", "purple"), Tag("3D Stereo", "green"), Tag("Zero Deps", "amber")])
tTable = TabItem("table", "Table", [tbl])
tbl = Table([Col("Screen", ["Top LCD", "Bottom LCD"]), Col("Res", ["400x240", "320x240"]), Col("Feature", ["Stereo 3D", "Touchscreen"])])
tCode = TabItem("code", "Code", [code, callout])
code = CodeBlock("root = Stack([hdr, chart])\nchart = BarChart(x, [s])", "openui")
callout = Callout("success", "100% Native", "No browser, no WebView, no JS engine!")
)OUI",
            ""
        },

        // 5. Official openuiLibrary signatures, unchanged from the web renderer
        {
            "Standard Library",
            "openuiLibrary components: charts, Steps, RadioGroup, CheckBoxGroup",
            R"OUI(root = Stack([title, kpis, tabs, prefs])
title = TextContent("OpenUI standard library", "large-heavy")
kpis = Stack([Stat("Spec fixtures", "59/59", "pass", "up"), Stat("Frame time", "4 ms", "-1 ms", "up")], "row")
tabs = Tabs([tCharts, tData, tSteps])
tCharts = TabItem("charts", "Charts", [hbar, area, share])
hbar = HorizontalBarChart(["Pokemon X/Y", "Sun/Moon", "Omega Ruby/AS", "Ultra Sun/Moon"], [Series("Units (M)", [16.7, 16.2, 14.5, 8.6])])
area = AreaChart(["Mon", "Tue", "Wed", "Thu", "Fri"], [Series("Plays", [3, 5, 4, 7, 9]), Series("Shares", [1, 2, 2, 3, 5])], "natural")
share = SingleStackedBarChart(["Top screen", "Bottom screen", "Both"], [52, 31, 17])
tData = TabItem("data", "Data", [tbl, specs, tags])
tbl = Table(["Screen", "Size", "Input"], [["Top", "400x240", "3D slider"], ["Bottom", "320x240", "Touch"]])
specs = EntityList([{left: "CPU", right: "ARM11 268 MHz"}, {left: "RAM", right: "128 MB"}, {left: "Wi-Fi", right: "802.11 b/g"}])
tags = TagBlock(["C++17", "Citro2D", "Stereo 3D"])
tSteps = TabItem("steps", "Steps", [steps, note])
steps = Steps([StepsItem("Parse", "The streaming parser re-reads the buffer on every chunk"), StepsItem("Normalize", "Official signatures map onto the 3DS component shapes"), StepsItem("Draw", "Citro2D draws both eyes and the touchscreen")])
note = TextCallout("success", "Same syntax as the web", "This program uses openuiLibrary signatures unchanged.")
prefs = Form("prefs", btns, [fTheme, fNotify, fDepth])
fTheme = FormControl("Theme", RadioGroup("theme", [RadioItem("Dark", "Easy on the eyes", "dark"), RadioItem("Light", "For bright rooms", "light")], "dark"))
fNotify = FormControl("Notify me", CheckBoxGroup("notify", [CheckBoxItem("Streams", "When a stream finishes", "streams", true), CheckBoxItem("Errors", "When parsing fails", "errors")]))
fDepth = FormControl("3D depth", Slider("depth", "continuous", 0, 100, 5, [60], "Depth %"))
btns = Buttons([Button("Save", @ToAssistant("Save my preferences"), "primary"), Button("Cancel", null, "tertiary")])
)OUI",
            ""
        },

        // 6. Live On-Device 3DS Hardware Telemetry via OpenUI 1.0 Query(..., refreshSeconds)
        {
            "3DS Hardware",
            "Live Query(\"3ds_hardware\", {}, ..., 1) + Gyro 3D Parallax",
            R"OUI(hw = Query("3ds_hardware", {}, {platform: "Nintendo 3DS", batteryPercent: 0, charging: false, wifiLevel: 0, slider3D: 0, accelX: 0, accelY: 0, uptimeSeconds: 0}, 1)
root = Stack([hdr, kpis, bars, tiltInfo, actions])
hdr = Header("3DS Hardware Live", hw.platform + " | OpenUI 1.0 Query Timer")
kpis = Stack([Metric("Battery", hw.batteryPercent + "%", hw.charging ? "CHG" : "BAT", hw.charging ? "up" : "neutral"), Metric("3D Depth", hw.slider3D + "%"), Metric("Wi-Fi", hw.wifiLevel + "/3")], "row")
bars = Card([ProgressBar("Battery Level", hw.batteryPercent, 100, "green"), ProgressBar("3D Slider", hw.slider3D, 100, "blue")], "Live Console Gauges", "elevated")
tiltInfo = Callout("info", "Tilt your 3DS!", "Accel X: " + hw.accelX + "  Y: " + hw.accelY + "  | Uptime: " + hw.uptimeSeconds + "s")
actions = Card([Buttons([Button("Refresh Now", @Run(hw), "primary"), Button("Ask AI to Analyze", @ToAssistant("Analyze my 3DS hardware telemetry and suggest optimizations", {battery: hw.batteryPercent, wifi: hw.wifiLevel, slider3D: hw.slider3D}), "secondary")])], "Hardware Actions")
)OUI",
            ""
        },

        // 7. Images, Markdown, Carousel, DatePicker and Modal
        {
            "Trip Planner",
            "Images over Wi-Fi, Markdown, Carousel, DatePicker, Modal",
            R"OUI(root = Stack([hdr, photos, plan, booking, confirm])
hdr = Header("Bavaria in Winter", "Two days, mostly on foot")
photos = Carousel([[ImageBlock("https://picsum.photos/id/1040/800/450", "Neuschwanstein Castle"), TextContent("**Day 1.** Neuschwanstein before the crowds, then Füssen.")], [ImageBlock("https://picsum.photos/id/1047/800/450", "Old town alley"), TextContent("**Day 2.** Munich old town and the Christmas market.")], [TextContent("## Packing\n- Layers, it's *cold*\n- A Bayern-Ticket for the trains\n- Cash for small shops")]])
plan = MarkDownRenderer("## Budget\n| Item | Euro |\n|---|---|\n| Hotel | 180 |\n| Food | 90 |\n| Trains | 32 |\n\n> Castle tickets sell out. Book a time slot the night before.", "card")
$confirmOpen = false
booking = Form("trip", Buttons([Button("Book it", @Set($confirmOpen, true), "primary")]), [FormControl("Dates", DatePicker("dates", "range", {required: true})), FormControl("Travelers", Select("people", [SelectItem("1", "Just me"), SelectItem("2", "Two"), SelectItem("4", "Family of four")]))])
confirm = Modal("Trip saved", $confirmOpen, [TextContent("See you in **Bavaria**. The plan is on your top screen."), Buttons([Button("Done", @Set($confirmOpen, false), "secondary")])]))OUI",
            ""
        },
    };
}

} // namespace openui3ds
