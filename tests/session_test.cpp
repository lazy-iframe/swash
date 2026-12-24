/**************************************************************************
 * Copyright (C) 2026  Azhar Tanweer
 * Contact: azhar.tanweer404@gmail.com
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 **************************************************************************/


#include <cmath>
#include <fstream>
#include <iostream>
#include <iterator>
#include <map>
#include <random>
#include <string>
#include <vector>

#include "swash/session.hpp"

// The checks and the running of a line, against a host with no vehicles behind it.
namespace {

int s_failures = 0;

void check(bool ok, const std::string& what)
{
    if (ok) return;
    ++s_failures;
    std::cout << "FAIL  " << what << "\n";
}

struct Fake {
    std::vector<uint32_t>          connected{ 1, 2, 3, 4, 5, 6, 7, 8, 9 };
    std::optional<uint32_t>        selected = 1;
    std::map<uint32_t, swash::Pose> poses;
    std::vector<std::string>       calls;      // "arm 2"
    std::vector<swash::GotoTarget> targets;
    std::vector<swash::Pending>    replies;    // unanswered, when `hold`
    std::vector<swash::Confirmation> asked;
    std::optional<swash::Pending>  question;   // unanswered, when `hold_question`
    std::string                    out, errors;
    std::string                    refuse;     // the call to turn down
    bool                           hold = false, hold_question = false, say_yes = true;

    swash::Pending call(const std::string& what)
    {
        calls.push_back(what);
        if (hold) {
            replies.emplace_back();
            return replies.back();
        }
        if (what == refuse) return swash::Pending::refused("denied");
        return swash::Pending::accepted();
    }

    swash::Host host()
    {
        using V = uint32_t;
        const auto simple = [this](const char* name) {
            return [this, name](V v) { return call(std::string(name) + " " + std::to_string(v)); };
        };
        swash::Host h;
        h.vehicles = [this] { return connected; };
        h.selected = [this] { return selected; };
        h.pose     = [this](V v) {
            const auto it = poses.find(v);
            return it != poses.end() ? it->second : swash::Pose{ { { 47.4, 8.5 } }, 0.0, 10.0 };
        };
        h.print = [this](std::string_view s, swash::Tone t) {
            (t == swash::Tone::Error ? errors : out) += std::string(s) + "\n";
        };
        h.confirm = [this](const swash::Confirmation& c) {
            asked.push_back(c);
            if (hold_question) {
                question.emplace();
                return *question;
            }
            return say_yes ? swash::Pending::accepted() : swash::Pending::refused("");
        };
        h.arm              = simple("arm");
        h.disarm           = simple("disarm");
        h.land             = simple("land");
        h.return_to_launch = simple("rtl");
        h.mission_start    = simple("start");
        h.mission_pause    = simple("pause");
        h.status           = simple("status");
        h.interlock = [this](V v, bool high) { return call((high ? "high " : "low ") + std::to_string(v)); };
        h.takeoff   = [this](V v, double m) { return call("takeoff " + std::to_string(v) + " " + std::to_string(m)); };
        h.set_mode  = [this](V v, const std::string& m) { return call("mode " + std::to_string(v) + " " + m); };
        h.go_to     = [this](V v, const swash::GotoTarget& t) {
            targets.push_back(t);
            return call("goto " + std::to_string(v));
        };
        h.param_get = [this](V v, const std::string& n) { return call("get " + std::to_string(v) + " " + n); };
        h.param_set = [this](V v, const std::string& n, double x) {
            return call("set " + std::to_string(v) + " " + n + " " + std::to_string(x));
        };
        return h;
    }

    std::string all_calls() const
    {
        std::string s;
        for (const std::string& c : calls) s += (s.empty() ? "" : ", ") + c;
        return s;
    }
};

// A line that runs, and exactly what the host is asked to do.
void does(const std::string& line, const std::string& calls)
{
    Fake           f;
    swash::Session s(f.host());
    const bool     ran = s.run(line);
    check(ran && !s.busy() && f.errors.empty() && f.all_calls() == calls,
          line + "  →  " + f.all_calls() + "  " + f.errors);
}

// A line that is turned down with `part` in the message, and nothing sent or asked.
void refused(const std::string& line, const std::string& part, Fake f = {})
{
    swash::Session s(f.host());
    const bool     ran = s.run(line);
    check(!ran && !s.busy() && f.calls.empty() && f.asked.empty() && s.variables().empty() &&
              f.errors.find(part) != std::string::npos,
          line + "  →  " + f.all_calls() + "  " + f.errors);
}

void examples()
{
    std::ifstream     valid(SWASH_EXAMPLES "/valid.swash"), invalid(SWASH_EXAMPLES "/invalid.swash");
    const std::string all{ std::istreambuf_iterator<char>(valid), {} };
    Fake              f;
    swash::Session    s(f.host());
    check(s.run(all) && !s.busy() && f.errors.empty() && f.calls.size() > 40,
          "valid.swash runs  " + f.errors);

    std::string line;
    int         n = 0;
    while (std::getline(invalid, line)) {
        if (line.empty() || line[0] == '#') continue;
        refused(line, "column ");
        ++n;
    }
    check(n > 25, "invalid.swash was read");
}

void goes(const std::string& line, const swash::Pose& from, double lat, double lon, double height)
{
    Fake f;
    f.poses[1] = from;
    swash::Session s(f.host());
    s.run(line);
    if (f.targets.size() != 1) return check(false, line + "  →  no goto  " + f.errors);
    const swash::GotoTarget& t = f.targets[0];
    check(std::fabs(t.lat - lat) < 1e-7 && std::fabs(t.lon - lon) < 1e-7 &&
              std::fabs(t.height_m - height) < 1e-6,
          line + "  →  " + std::to_string(t.lat) + ", " + std::to_string(t.lon) + ", " +
              std::to_string(t.height_m));
}

void gotos()
{
    // Metres in a degree at 47.4 N, from the standard WGS84 series rather than
    // the code being tested.
    const double p = 47.4 * 3.14159265358979323846 / 180.0;
    const double N = 1.0 / (111132.92 - 559.82 * std::cos(2 * p) + 1.175 * std::cos(4 * p));
    const double E = 1.0 / (111412.84 * std::cos(p) - 93.5 * std::cos(3 * p) + 0.118 * std::cos(5 * p));
    const auto   facing = [](double deg) { return swash::Pose{ { { 47.4, 8.5 } }, deg, 10.0 }; };

    goes("goto north 20 east 10 alt 50", facing(77), 47.4 + 20 * N, 8.5 + 10 * E, 50);
    goes("goto south 20 west 10",        facing(77), 47.4 - 20 * N, 8.5 - 10 * E, 10);
    goes("goto nose 10 starboard 5",     facing(0),   47.4 + 10 * N, 8.5 + 5 * E, 10);
    goes("goto nose 10 starboard 5",     facing(90),  47.4 - 5 * N,  8.5 + 10 * E, 10);
    goes("goto nose 10 starboard 5",     facing(180), 47.4 - 10 * N, 8.5 - 5 * E, 10);
    goes("goto tail 10 port 5",          facing(180), 47.4 + 10 * N, 8.5 + 5 * E, 10);
    goes("goto nose 100",                facing(30),  47.4 + 86.6025404 * N, 8.5 + 50 * E, 10);
    goes("goto up 5",                    facing(0),   47.4, 8.5, 15);
    goes("goto down 15",                 facing(0),   47.4, 8.5, -5);
    goes("goto alt 100ft",               facing(0),   47.4, 8.5, 30.48);
    goes("goto lat 1.5 lon -2.5 alt 3",  {},          1.5, -2.5, 3);
    goes("goto east 100",                { { { 0.0, 179.9999 } }, 0.0, 0.0 },
         0.0, 179.9999 + 100 / 111319.4908 - 360.0, 0);

    const auto unknown = [](const char* line, const swash::Pose& pose, const char* part) {
        Fake f;
        f.poses[2] = pose;
        swash::Session s(f.host());
        s.run(line);
        check(f.calls.empty() && !s.busy() && f.errors.find(part) != std::string::npos,
              std::string(line) + "  →  " + f.all_calls() + "  " + f.errors);
    };
    // Vehicle 1 could go, but 2 cannot, so neither is sent it.
    unknown("@[1,2] goto north 5", {}, "position is not known");
    unknown("@[1,2] goto nose 5", { { { 1.0, 1.0 } }, {}, 5.0 }, "heading is not known");
    unknown("@[1,2] goto north 5", { { { 1.0, 1.0 } }, 0.0, {} }, "height is not known");
    unknown("@[1,2] goto lat 1 lon 1", {}, "height is not known");
    unknown("@[1,2] goto east 5", { { { 90.0, 1.0 } }, 0.0, 5.0 }, "not lead to a place");
    unknown("@[1,2] goto north 5", { { { std::nan(""), 1.0 } }, 0.0, 5.0 }, "not lead to a place");
    unknown("@[1,2] goto north 900km", { { { 85.0, 1.0 } }, 0.0, 5.0 }, "not lead to a place");
}

void waiting()
{
    {   // One command at a time, to every vehicle at once.
        Fake f;
        f.hold = true;
        swash::Session s(f.host());
        s.run("@[1,2] mode guided; land");
        check(f.all_calls() == "mode 1 guided, mode 2 guided" && s.busy(), "waits for answers");
        check(!s.run("rtl") && f.calls.size() == 2, "one line at a time");
        f.replies[1].accept();
        s.poll();
        check(f.calls.size() == 2, "waits for all of them");
        f.replies[0].accept();
        s.poll();
        check(f.all_calls() == "mode 1 guided, mode 2 guided, land 1", "then goes on");
        f.replies[2].accept("on the ground");
        s.poll();
        check(!s.busy() && f.out.find("vehicle 1: on the ground") != std::string::npos, "and ends");
    }
    {   // A refusal drops the rest, and is remembered while others are waited for.
        Fake f;
        f.hold = true;
        swash::Session s(f.host());
        s.run("@[1,2] land; rtl; let h = 5");
        f.replies[0].refuse("denied");
        s.poll();
        check(s.busy(), "a refusal waits for the other vehicle");
        f.replies[1].accept();
        s.poll();
        check(!s.busy() && f.calls.size() == 2 && s.variables().empty() &&
                  f.errors.find("vehicle 1: land refused: denied") != std::string::npos &&
                  f.errors.find("1 more command was not sent") != std::string::npos,
              "a refusal drops the rest  " + f.errors);
        f.replies.clear();
        check(s.run("rtl") && f.calls.size() == 3, "the next line runs");
    }
    {   // An answer that can no longer come is a refusal.
        Fake f;
        f.hold = true;
        swash::Session s(f.host());
        s.run("land; rtl");
        f.replies.clear();
        s.poll();
        check(!s.busy() && f.calls.size() == 1 && f.errors.find("no answer") != std::string::npos,
              "a lost answer");
    }
    {   // Ctrl-C.
        Fake f;
        f.hold = true;
        swash::Session s(f.host());
        s.run("land; rtl");
        s.cancel();
        check(!s.busy() && f.calls.size() == 1 && f.out.find("not undone") != std::string::npos, "cancel");
        f.replies[0].accept();   // late
        s.poll();
        check(f.calls.size() == 1 && s.run("rtl"), "a late answer changes nothing");
    }
    {   // A vehicle lost on the way: the other is not sent the command either.
        Fake f;
        f.hold = true;
        swash::Session s(f.host());
        s.run("land; @[1-3] rtl");
        f.connected = { 1, 3 };
        f.replies[0].accept();
        s.poll();
        check(!s.busy() && f.calls.size() == 1 &&
                  f.errors.find("vehicle 2: it is no longer connected") != std::string::npos,
              "a vehicle lost on the way");
    }
    {   // A host that calls back in.
        Fake        f;
        swash::Host h = f.host();
        std::unique_ptr<swash::Session> s;
        h.land = [&](uint32_t v) {
            f.calls.push_back("land " + std::to_string(v));
            check(!s->run("rtl"), "run from inside");
            s->poll();
            s->cancel();
            return swash::Pending::accepted();
        };
        s = std::make_unique<swash::Session>(h);
        s->run("@[1-3] land; rtl");
        check(!s->busy() && f.all_calls() == "land 1", "cancel from inside  " + f.all_calls());
    }
}

void confirming()
{
    {
        Fake f;
        f.hold_question = true;
        swash::Session s(f.host());
        s.run("mode guided; arm; @all interlock high; takeoff 5");
        check(f.calls.empty() && s.busy() && f.asked.size() == 1, "asks once, before anything is sent");
        const auto& items = f.asked.at(0).items;
        check(items.size() == 2 && items[0].action == "arm" &&
                  items[0].vehicles == std::vector<uint32_t>{ 1 } &&
                  items[1].action == "interlock high" && items[1].vehicles == f.connected,
              "names what and whom");

        // What was agreed to is what is sent, whatever happened meanwhile.
        f.selected = 2;
        f.connected.push_back(10);
        f.question->accept();
        s.poll();
        check(f.all_calls().find("mode 1 guided, arm 1, high 1") == 0 &&
                  f.all_calls().find("10") == std::string::npos && f.calls.back().find("takeoff 1 ") == 0,
              "to the vehicles agreed to  " + f.all_calls());
    }
    {
        Fake f;
        f.say_yes = false;
        swash::Session s(f.host());
        s.run("let h = 5; mode guided; disarm");
        check(!s.busy() && f.calls.empty() && s.variables().empty(), "no drops the whole line");
    }
    {
        Fake f;
        f.hold_question = true;
        swash::Session s(f.host());
        s.run("arm");
        f.question.reset();
        s.poll();
        check(!s.busy() && f.calls.empty(), "a question that goes away is a no");
        s.run("arm");
        s.cancel();
        f.question->accept();
        s.poll();
        check(!s.busy() && f.calls.empty(), "a yes after Ctrl-C is a no");
    }
    {
        Fake f;
        swash::Session s(f.host());
        s.run("land; @all rtl; takeoff 5");
        check(f.asked.empty(), "nothing else asks");
    }
}

void hosts()
{
    Fake        f;
    swash::Host h;
    h.print = [&](std::string_view s, swash::Tone t) {
        (t == swash::Tone::Error ? f.errors : f.out) += std::string(s) + "\n";
    };
    swash::Session bare(h);
    check(!bare.run("arm") && bare.run("let h = 5m; vars; vehicles; help") &&
              f.out.find("let h = 5m") != std::string::npos,
          "a host with nothing but print");

    h.vehicles = [] { return std::vector<uint32_t>{ 1 }; };
    h.selected = [] { return std::optional<uint32_t>(1); };
    h.land     = [&](uint32_t) { return f.call("land"); };
    h.arm      = [&](uint32_t) { return f.call("arm"); };
    swash::Session some(h);
    check(!some.run("land; rtl") && f.calls.empty(), "a missing command stops the line before it starts");
    check(!some.run("arm") && f.calls.empty() && f.errors.find("confirmed") != std::string::npos,
          "without a way to ask, nothing critical is sent");
    check(some.run("land") && f.calls.size() == 1, "what is there works");

    std::string mode;
    h.set_mode    = [&](uint32_t, const std::string&) { return f.call("mode"); };
    h.unsupported = [&](uint32_t, const swash::Action& a) {
        const auto* m = std::get_if<swash::SetMode>(&a);
        if (!m) return std::string();
        mode = std::get<std::string>(m->name.value);
        return std::string(mode == "guided" ? "" : "it has no mode called " + mode);
    };
    swash::Session picky(h);
    check(!picky.run("let m = sideways; land; mode $m") && mode == "sideways" && f.calls.size() == 1,
          "unsupported() sees values, and stops the line");
    check(!swash::Session(swash::Host{}).run("arm"), "an empty host");
}

// Any words in any order, answered at random: never stuck, never sent unasked.
void noise()
{
    static const char* const PIECES[] = {
        "arm", "disarm", "land", "goto", "north", "nose", "starboard", "alt", "up", "lat", "lon",
        "takeoff", "mode", "guided", "let", "x", "=", ";", ";", "10", "10m", "5s", "$x", "@2",
        "@[1-4,6]", "@$x", "@all", "@[1-4000000000]", "param set A 1", "vars", "status",
        "let x = 5;", "let x = @[1-3];", "goto nose 5", "takeoff 5;", "interlock high;",
    };
    std::mt19937 rng(1);
    int          ran = 0;
    for (int i = 0; i < 40000; ++i) {
        Fake f;
        f.hold = f.hold_question = true;
        swash::Session s(f.host());
        std::string    line;
        for (unsigned k = 1 + rng() % 7; k > 0; --k)
            line += std::string(PIECES[rng() % (sizeof(PIECES) / sizeof(*PIECES))]) + " ";
        ran += s.run(line);
        bool yes = false;
        for (int turn = 0; s.busy() && turn < 100; ++turn) {
            if (f.question && !yes) {
                check(f.calls.empty(), "sent before the answer: " + line);
                yes = rng() % 4 != 0;
                if (yes) f.question->accept();
                else     f.question->refuse("");
                if (!yes) f.question.reset();
            }
            for (swash::Pending& r : f.replies)
                if (rng() % 2) rng() % 9 ? r.accept() : r.refuse("no");
            s.poll();
        }
        check(!s.busy(), "stuck: " + line);
        for (const std::string& c : f.calls)
            if (c.rfind("arm", 0) == 0 || c.rfind("disarm", 0) == 0 || c.rfind("high", 0) == 0)
                check(yes, "critical without a yes: " + line);
    }
    check(ran > 2000, "enough of the noise ran");
}

} // namespace

int main()
{
    examples();
    gotos();
    waiting();
    confirming();
    hosts();

    does("land", "land 1");
    does("@[6-7,2,1-2] rtl", "rtl 1, rtl 2, rtl 6, rtl 7");
    does("takeoff 100ft", "takeoff 1 30.480000");
    does("let h = 0.02km; takeoff $h", "takeoff 1 20.000000");
    does("let t = @[1-2]; let u = @$t; @$u land", "land 1, land 2");
    does("mode altitude hold", "mode 1 altitude hold");
    does("@3 param set WPNAV_SPEED 500; param get A_B", "set 3 WPNAV_SPEED 500.000000, get 1 A_B");
    does("@2 interlock low; mission pause", "low 2, pause 1");

    refused("land; takeoff $h", "column 15: \"h\" has not been set");
    refused("arm\nland\n@12 arm", "line 3, column 1: Vehicle 12 is not connected");
    refused("@[1-4000000000] arm", "Vehicle 10 is not connected");
    refused("let t = @[4-1]", "backwards");
    refused("takeoff 10s", "not a time");
    refused("let s = 5m; param set A $s", "without a unit");
    refused("let s = 5; mode $s", "mode's name");
    refused("goto north -20", "south");
    refused("goto lat 95 lon 8", "between -90 and 90");
    refused("help fly", "no command");
    refused("let h = 5; land; fly", "not a command");
    {
        Fake f;
        f.selected.reset();
        refused("arm", "No vehicle is selected", f);
        f.selected = 12;   // gone
        refused("arm", "No vehicle is selected", f);
        f.connected.clear();
        refused("@all land", "No vehicle is connected", f);
    }

    noise();
    std::cout << (s_failures ? "FAILED" : "ok") << "\n";
    return s_failures ? 1 : 0;
}
