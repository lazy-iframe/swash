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
    std::map<uint32_t, swash::Readings> readings;   // else those of READY
    double                         clock = 100.0;
    std::vector<std::string>       calls;      // "arm 2"
    std::vector<swash::GotoTarget> targets;
    std::vector<swash::Pending>    replies;    // unanswered, when `hold`
    std::vector<swash::Confirmation> asked;
    std::optional<swash::Pending>  question;   // unanswered, when `hold_question`
    std::string                    out, errors, brought_out;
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
        h.now      = [this] { return clock; };
        h.readings = [this](V v) {
            const auto it = readings.find(v);
            return it != readings.end() ? it->second : swash::Readings{ 10.0, 90.0, 0.5, 80.0, false };
        };
        h.in_mode  = [](V, const std::string& m) { return std::optional<bool>(m == "guided"); };
        h.print = [this](std::string_view s, swash::Tone t, swash::Span strong) {
            if (strong.end > strong.begin) brought_out += std::string(s.substr(strong.begin, strong.end - strong.begin)) + " ";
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
        h.interlock = [this](V v, bool high) { return call((high ? "high " : "low ") + std::to_string(v)); };
        h.takeoff   = [this](V v, double m) { return call("takeoff " + std::to_string(v) + " " + std::to_string(m)); };
        h.set_mode  = [this](V v, const std::string& m) { return call("mode " + std::to_string(v) + " " + m); };
        h.go_to     = [this](V v, const swash::GotoTarget& t) {
            targets.push_back(t);
            return call("goto " + std::to_string(v));
        };
        h.report    = [this](V v, const swash::Report& r) { return call(std::to_string(v) + " " + to_string(swash::Action(r))); };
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
    const bool        ran = s.run(all);
    for (int i = 0; i < 100 && s.busy(); ++i) { f.clock += 1.0; s.poll(); }
    check(ran && !s.busy() && f.errors.empty() && f.calls.size() > 40,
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
    goes("goto surge 10 sway 5",     facing(0),   47.4 + 10 * N, 8.5 + 5 * E, 10);
    goes("goto surge 10 sway 5",     facing(90),  47.4 - 5 * N,  8.5 + 10 * E, 10);
    goes("goto surge 10 sway 5",     facing(180), 47.4 - 10 * N, 8.5 - 5 * E, 10);
    goes("goto surge -10 sway -5",          facing(180), 47.4 + 10 * N, 8.5 + 5 * E, 10);
    goes("goto surge 100",                facing(30),  47.4 + 86.6025404 * N, 8.5 + 50 * E, 10);
    goes("goto surge 100 sway 0 heave -4", facing(30), 47.4 + 86.6025404 * N, 8.5 + 50 * E, 6);
    goes("goto heave 5",                 facing(0),   47.4, 8.5, 15);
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
    unknown("@[1,2] goto surge 5", { { { 1.0, 1.0 } }, {}, 5.0 }, "heading is not known");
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
        check(!s.busy() && f.out.find("[vehicle 1] WILCO: on the ground") != std::string::npos, "and ends");
    }
    {   // A refusal drops the rest, and is remembered while others are waited for.
        Fake f;
        f.hold = true;
        swash::Session s(f.host());
        s.run("@[1,2] land; rtl; h = 5");
        f.replies[0].refuse("denied");
        s.poll();
        check(s.busy(), "a refusal waits for the other vehicle");
        f.replies[1].accept();
        s.poll();
        check(!s.busy() && f.calls.size() == 2 && s.variables().empty() &&
                  f.errors.find("[vehicle 1] UNABLE: land: denied") != std::string::npos &&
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
                  f.errors.find("[vehicle 2] it is no longer connected") != std::string::npos,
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

void timed()
{
    const auto has = [](const std::string& s, const char* part) { return s.find(part) != std::string::npos; };
    const auto at  = [](double alt) { return swash::Readings{ alt, 0.0, 0.0, 50.0, true }; };
    {
        Fake f;
        swash::Session s(f.host());
        s.run("land; wait 8s; rtl");
        f.clock += 7.9;
        s.poll();
        check(s.busy() && f.all_calls() == "land 1" && has(f.out, "Waiting 8 s"), "a time  " + f.out);
        f.clock += 0.1;
        s.poll();
        check(!s.busy() && f.all_calls() == "land 1, rtl 1" && f.errors.empty(), "then goes on");
    }
    {   // Every vehicle, at the same moment, and only those named.
        Fake f;
        f.readings = { { 1, at(0) }, { 2, at(0) }, { 3, at(0) } };
        swash::Session s(f.host());
        s.run("@[2,3] { takeoff 10m; wait until alt > 9m; land }");
        const auto still = [&](const char* what) { s.poll(); check(s.busy() && f.calls.size() == 2, what); };
        still("not yet");
        f.clock += 5;
        f.readings[2] = at(9.5);
        still("one of two");
        f.readings[2] = at(8.5);
        f.readings[3] = at(9.5);
        still("each, but not together");
        f.readings[3] = {};
        f.readings[2] = at(9.5);
        still("not known is not there");
        f.readings[3] = at(9.0);
        still("9 is not over 9");
        f.readings[3] = at(9.1);
        s.poll();
        check(!s.busy() && f.calls.size() == 4 && has(f.out, "alt > 9m after 5 s"), "all of them  " + f.out);
    }
    {   // The usual limit, and one given.
        Fake f;
        f.readings = { { 1, at(9.5) }, { 2, at(4) } };
        swash::Session s(f.host());
        s.run("@[1,2] wait until alt > 9m; land; wait 5s; rtl");
        f.clock += 59.9;
        s.poll();
        check(s.busy(), "waits 60 s");
        f.clock += 0.1;
        s.poll();
        check(!s.busy() && f.calls.empty() && !has(f.errors, "vehicle 1") &&
                  has(f.errors, "[vehicle 2] alt > 9m: not so after 60 s. alt is 4.00 m") &&
                  has(f.errors, "2 more commands were not sent"), "and no longer  " + f.errors);
        s.run("@2 wait until not armed for 2min");
        f.clock += 119;
        s.poll();
        check(s.busy(), "a limit given");
        f.clock += 1;
        s.poll();
        check(!s.busy() && has(f.errors, "It is armed"), "runs out  " + f.errors);
        f.readings[2] = {};
        s.run("@2 wait until not armed for 1s");
        f.clock += 1;
        s.poll();
        check(!s.busy() && has(f.errors, "not known"), "not known is not disarmed either");
    }
    {   // Lost, and Ctrl-C.
        Fake f;
        swash::Session s(f.host());
        s.run("@[1,2] wait until alt > 90m; land");
        f.connected = { 1, 3 };
        s.poll();
        check(!s.busy() && f.calls.empty() && has(f.errors, "[vehicle 2] wait until alt > 90m"), "a vehicle lost");
        s.run("wait until alt > 90m; land");
        s.cancel();
        check(!s.busy() && f.calls.empty(), "cancelled");
        f.clock += 100;
        s.poll();
        check(f.calls.empty() && s.run("land") && f.calls.size() == 1, "for good");
        f.selected.reset();
        check(s.run("wait 1s") && s.busy(), "a time needs no vehicle");
        f.clock += 1;
        s.poll();
        check(!s.busy(), "and ends");
    }
    does("wait until mode guided; land", "land 1");
    does("wait until not mode loiter; wait until not armed; land", "land 1");
    does("wait until speed <= 0.5m/s; wait until battery >= 80%; wait until heading < 91deg; land", "land 1");
    does("d = 5m/s * 1min; param set A (d / 1m)", "set 1 A 300.000000");
    does("d = 1min + 30s; param set A (d / 1s)", "set 1 A 90.000000");
    refused("land; wait 8", "A time, such as 8s or 2min, is needed here, not a number");
    refused("land; wait until battery < 25", "A percentage");
    refused("land; wait until battery > 120%", "from 0 to 100");
    refused("m = 5; wait until mode (m)", "mode's name");

    Fake        f;
    swash::Host h = f.host();
    h.readings = {};
    check(!swash::Session(h).run("land; wait until armed") && f.calls.empty(), "a host without readings");
}

// What the operator reads for each kind of answer, and whether the line goes on.
void answers()
{
    const auto says = [](const char* line, void (*settle)(swash::Pending&), const std::string& out,
                         const std::string& errors) {
        Fake f;
        f.hold = true;
        swash::Session s(f.host());
        s.run(line);
        settle(f.replies.at(0));
        s.poll();
        const std::string word = (out + errors).find("WILCO") != std::string::npos    ? "WILCO "
                                 : (out + errors).find("UNABLE") != std::string::npos ? "UNABLE " : "";
        check(!s.busy() && f.out == out && f.errors == errors && f.brought_out == word, std::string(line) + "  →  " + f.out + f.errors);
    };
    using P = swash::Pending;
    says("land",       [](P& p) { p.accept(); },               "[vehicle 1] WILCO: land\n", "");
    says("arm",        [](P& p) { p.accept("armed"); },        "[vehicle 1] WILCO: armed\n", "");
    says("arm",        [](P& p) { p.refuse("not level"); },    "", "[vehicle 1] UNABLE: arm: not level\n");
    says("arm",        [](P& p) { p.refuse(""); },             "", "[vehicle 1] UNABLE: arm: no reason given\n");
    says("land",       [](P& p) { p.fail("no answer"); },      "", "[vehicle 1] land: no answer\n");
    says("land",       [](P& p) { p = P(); },                  "", "[vehicle 1] land: no answer\n");
    says("goto up 5",  [](P& p) { p.unacknowledged("sent"); }, "[vehicle 1] sent\n", "");
    says("report alt", [](P& p) { p.accept("alt 5 m"); },      "[vehicle 1] alt 5 m\n", "");
    says("report alt", [](P& p) { p.refuse("no"); },           "", "[vehicle 1] report alt: no\n");

    Fake f;
    f.hold = true;
    swash::Session s(f.host());
    s.run("goto up 5; land; rtl");
    f.replies.at(0).unacknowledged("sent");
    s.poll();
    check(f.calls.size() == 2, "goes on after a command that is never acknowledged");
    f.replies.at(1).fail("no answer");
    s.poll();
    check(!s.busy() && f.calls.size() == 2, "and stops after a failure");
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
        s.run("h = 5; mode guided; disarm");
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
    h.print = [&](std::string_view s, swash::Tone t, swash::Span) {
        (t == swash::Tone::Error ? f.errors : f.out) += std::string(s) + "\n";
    };
    swash::Session bare(h);
    check(!bare.run("arm") && bare.run("h = 5m; report vars; report vehicles; help") &&
              f.out.find("h = 5m") != std::string::npos,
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
    check(!picky.run("m = \"sideways\"; land; mode (m)") && mode == "sideways" && f.calls.size() == 1,
          "unsupported() sees values, and stops the line");
    f.errors.clear();
    check(!picky.run("sideways = \"guided\"; mode sideways") &&
              f.errors.find("write mode (sideways)") != std::string::npos, "a variable taken for a mode");
    std::string doubling = "t = @[1-2]";
    for (int i = 0; i < 100; ++i) doubling += "; t = @[t,t]";
    check(picky.run(doubling), "a group added to itself stays small");
    check(!swash::Session(swash::Host{}).run("arm"), "an empty host");
}

// Any words in any order, answered at random: never stuck, never sent unasked.
void noise()
{
    static const char* const PIECES[] = {
        "arm", "disarm", "land", "goto", "north", "surge", "sway", "heave", "alt", "up", "lat", "lon",
        "takeoff", "mode", "guided", "x", "x =", "=", "(", ")", "+", "*", "@2 {", "}", ";", ";", "10", "10m", "5s", "-5", "@2",
        "@[1-4,6]", "@x", "@[x,2]", "@all", "@[1-4000000000]", "param set A 1", "report vars", "report alt",
        "x = 5;", "x = @[1-3];", "goto surge 5", "takeoff 5;", "interlock high;", "wait 8s;",
        "wait until alt > 9m;", "wait until alt > 90m;", "wait until not armed for 9s;", "wait", "until", ">", "for",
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
            f.clock += 5.0;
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
    answers();
    timed();
    confirming();
    hosts();

    does("land", "land 1");
    does("@[6-7,2,1-2] rtl", "rtl 1, rtl 2, rtl 6, rtl 7");
    does("takeoff 100ft", "takeoff 1 30.480000");
    does("h = 0.02km; takeoff h", "takeoff 1 20.000000");
    does("t = @[1-2]; u = @t; @u land", "land 1, land 2");
    does("h = 10m; takeoff (h * 2 + 5m)", "takeoff 1 25.000000");
    does("h = 2 + 3 * 4 - 6 / 2; param set A h", "set 1 A 11.000000");
    does("h = 10 - 4 - 3; param set A -h", "set 1 A -3.000000");
    does("takeoff (10ft + 1m)", "takeoff 1 4.048000");
    does("takeoff (5m/s * 4s)", "takeoff 1 20.000000");
    does("t = 1km / 100m; param set A t", "set 1 A 10.000000");
    does("t = 100m / 5m/s; v = 60m / t; takeoff (v * 1s)", "takeoff 1 3.000000");
    does("t = @[1-2]; @[t,4] land", "land 1, land 2, land 4");
    does("t = @all; @[t,4] { land }",
         "land 1, land 2, land 3, land 4, land 5, land 6, land 7, land 8, land 9");
    does("@[2,3] {\n mode guided\n arm; takeoff 5m\n}; land",
         "mode 2 guided, mode 3 guided, arm 2, arm 3, takeoff 2 5.000000, takeoff 3 5.000000, land 1");
    does("m = \"loiter\"; mode m; mode (m)", "mode 1 m, mode 1 loiter");
    does("mode altitude hold", "mode 1 altitude hold");
    does("@3 param set WPNAV_SPEED 500; report param A_B", "set 3 WPNAV_SPEED 500.000000, 1 report param A_B");
    does("@[1,2] { report alt; report armed }",
         "1 report alt, 2 report alt, 1 report armed, 2 report armed");
    does("@2 interlock low; mission pause", "low 2, pause 1");

    refused("land; takeoff h", "column 15: Nothing called \"h\" has been set");
    refused("h = 5m + 2", "Give both a unit");
    refused("h = 5m / (1 - 1)", "division by zero");
    refused("h = 2m * 3m", "Cannot multiply");
    refused("h = @2 + 1", "not on a group");
    refused("g = 5; @[1,g] arm", "not a group");
    refused("@2 { land; takeoff h }", "column 20");
    refused("@12 { land }", "Vehicle 12 is not connected");
    refused("arm\nland\n@12 arm", "line 3, column 1: Vehicle 12 is not connected");
    refused("@[1-4000000000] arm", "Vehicle 10 is not connected");
    refused("t = @[4-1]", "backwards");
    refused("takeoff 10s", "not a time");
    refused("s = 5m; param set A s", "without a unit");
    refused("s = 5; mode (s)", "mode's name");
    refused("goto north -20", "south");
    refused("goto lat 95 lon 8", "between -90 and 90");
    refused("help fly", "no help on");
    refused("h = 5; land; fly", "not a command");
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
