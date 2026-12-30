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
        h.scripts   = [] { return swash::Scripts{}; };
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
    does("wait until alt == 10m; wait until speed == 0.5m/s; wait until battery == 80%; "
         "wait until heading == 90deg; land", "land 1");
    {   // Equal is to the precision of a report, and headings go round.
        using R = swash::Readings;
        const auto so = [](const char* condition, std::optional<double> R::*what, double is) {
            Fake f;
            f.readings[1].*what = is;
            swash::Session s(f.host());
            check(s.run(std::string("wait until ") + condition), std::string("runs: ") + condition);
            return !s.busy();
        };
        check(so("alt == 10m", &R::height_m, 10.04) && so("alt == 10m", &R::height_m, 9.96), "alt near enough");
        check(!so("alt == 10m", &R::height_m, 10.06) && !so("alt == 10m", &R::height_m, 9.94), "alt too far off");
        check(!so("alt == 10m", &R::speed_mps, 10.0), "what is not known equals nothing");
        check(so("alt == -2m", &R::height_m, -2.0), "below home");
        check(so("heading == 0deg", &R::heading_deg, 359.8) && so("heading == 360deg", &R::heading_deg, 0.2), "round north");
        check(!so("heading == 0deg", &R::heading_deg, 180.0) && !so("heading == 0deg", &R::heading_deg, 359.0), "not north");
        check(so("speed == 0m/s", &R::speed_mps, 0.04) && !so("speed == 0m/s", &R::speed_mps, 0.06), "at rest");
        check(!so("battery == 25%", &R::battery_percent, 26.0), "another percentage");
    }
    refused("land; wait until heading == 5m", "an angle and a length");
    does("d = 5m/s * 1min; param set A (d / 1m)", "set 1 A 300.000000");
    does("d = 1min + 30s; param set A (d / 1s)", "set 1 A 90.000000");
    does("wait until not alt > 90m; wait until alt != 90m; wait until 9 < alt; land", "land 1");
    does("h = 4m; wait until alt > h + 5m; wait until alt / 2 == 5m; wait until alt / 1m == 10; land", "land 1");
    does("wait until (mode loiter) == armed; wait until !armed; land", "land 1");
    refused("land; wait until armed == nope", "Nothing called");
    refused("land; wait until 5m > 2m", "never changes");
    refused("ok = true; wait until ok", "never changes");
    refused("land; wait until alt", "true or false, such as alt > 9m, not a length");
    refused("land; wait until alt > 5s", "a length and a time");
    refused("land; wait until -10% < battery", "from 0 to 100");
    refused("land; h = alt", "not used here");
    refused("land; takeoff (alt + 5m)", "not used here");
    refused("land; wait 8", "A time, such as 8s or 2min, is needed here, not a number");
    refused("land; wait until battery < 25", "Give both a unit");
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

// What an expression comes to, as it is shown.
void expressions()
{
    const auto shows = [](const std::string& line, const std::string& expected) {
        Fake           f;
        swash::Session s(f.host());
        const bool     ran = s.run(line);
        check(ran && !s.busy() && f.errors.empty() && f.calls.empty() && f.out == expected + "\n",
              line + "  →  " + f.out + f.errors);
    };
    shows("4+2", "6");
    shows("(4*2)", "8");
    shows("not 4", "false");
    shows("!4", "false");
    shows("d = 5; d", "5");
    shows("d = 5; !d", "false");
    shows("d = 5; d == 5", "true");
    shows("d = 5; d != 5", "false");
    shows("true", "true");
    shows("false", "false");

    shows("not 0", "true");
    shows("!0m", "true");
    shows("!!4", "true");
    shows("d = 5; not d == 5", "false");
    shows("d = 0; !d == true", "true");      // ! is of d alone
    shows("1 + 2 * 3 == 7", "true");
    shows("1 < 2; 2 <= 2; 1 > 2; 2 >= 3", "true\ntrue\nfalse\nfalse");
    shows("(1 < 2) == (3 < 4)", "true");
    shows("1km == 1000m; 2min > 90s; 10ft < 3m", "true\ntrue\nfalse");
    shows("0.1 + 0.2 == 0.3; 0.1 + 0.2 <= 0.3; 0.1 + 0.2 > 0.3", "true\ntrue\nfalse");
    shows("1 == 1.000001", "false");
    shows("\"a\" == \"a\"; \"a\" != \"A\"", "true\ntrue");
    shows("ok = 5m > 2m; ok; not ok", "true\nfalse");
    shows("ok = 1 == 2; report vars", "ok = false");
    shows("0.1 + 0.2; 10ft + 1m; 1234567890123 + 0; 0 * -5; 1 / 3", "0.3\n4.048m\n1234567890123\n0\n0.333333333333333");
    shows("\"a b\"", "\"a b\"");

    shows("true and true; true and false; false or true; false or false", "true\nfalse\ntrue\nfalse");
    shows("true or true and false; (true or true) and false", "true\nfalse");
    shows("not true or true; not (true or true)", "true\nfalse");
    shows("d = 5; d > 1 and d < 9; ok = d == 4 or d == 5; ok", "true\ntrue");
    refused("4 and 5", "column 1: and goes between things that are true or false, not a number");
    refused("false and \"a\"", "not text");          // though the left settles it
    refused("true or 1 / 0 == 1", "division by zero");
    refused("wait until heading == 90deg or 180deg", "column 32: or goes between");
    refused("wait until armed or true", "never changes");
    refused("wait until alt > 5m and false", "never changes");
    refused("wait until armed and 5m > 5s", "a length and a time");
    does("wait until alt > 9m and speed < 1m/s and not armed; land", "land 1");
    does("wait until alt > 90m or mode guided; land", "land 1");
    {   // One side can settle it when the other is not known, or cannot be worked out.
        const auto of = [](const std::string& line, const swash::Readings& r) {
            Fake f;
            f.readings[1] = r;
            swash::Session s(f.host());
            s.run(line);
            return f.out + f.errors;
        };
        swash::Readings r;
        r.armed = true;
        check(of("alt > 5m or armed", r) == "[vehicle 1] true\n", "true or unknown");
        check(of("armed or alt > 5m", r) == "[vehicle 1] true\n", "either way round");
        check(of("not armed and alt > 5m", r) == "[vehicle 1] false\n", "false and unknown");
        check(of("armed and alt > 5m", r).find("alt is not known") != std::string::npos, "true and unknown");
        check(of("not armed or alt > 5m", r).find("alt is not known") != std::string::npos, "false or unknown");
        r.height_m = 0.0;
        check(of("alt > 0m and 5m / alt > 1", r) == "[vehicle 1] false\n", "the right is not worked out");
        Fake f;
        f.readings[1] = r;
        swash::Session s(f.host());
        s.run("wait until alt > 9m and not armed for 5s; land");
        f.readings[1].height_m = 10.0;
        s.poll();
        check(s.busy(), "one is not both");
        f.clock += 5;
        s.poll();
        check(!s.busy() && f.calls.empty() && f.errors.find("not so after 5 s. alt is 10.00 m. It is armed") != std::string::npos,
              "says how both stand  " + f.errors);
    }

    // With readings: of the vehicle on screen, as they are when the turn comes.
    shows("alt", "[vehicle 1] 10m");
    shows("alt > 5m", "[vehicle 1] true");
    shows("alt == 10; alt + 1ft", "[vehicle 1] true\n[vehicle 1] 10.3m");
    shows("not armed", "[vehicle 1] true");
    shows("(mode guided); not mode guided", "[vehicle 1] true\n[vehicle 1] false");
    shows("battery / 2", "[vehicle 1] 40%");
    {
        Fake f;
        f.readings[1] = {};
        swash::Session s(f.host());
        check(s.run("alt > 5m; not armed; land") && f.errors.empty() && f.calls.size() == 1 &&
                  f.out.find("alt is not known\n[vehicle 1] Whether it is armed is not known\n") != std::string::npos,
              "not known, and the line goes on  " + f.out + f.errors);
        f.readings[1].height_m = 0.0;
        check(s.run("5m / alt") && f.errors.find("division by zero") != std::string::npos, "a reading of 0");
        check(s.run("wait until 5m / alt > 1 for 1s") && s.busy(), "which a wait outlasts");
        f.readings[1].height_m = 2.0;
        s.poll();
        check(!s.busy(), "until it is another");
        f.readings[1].height_m = 12.300000190734863;
        f.out.clear();
        check(s.run("wait 1s; alt") && s.busy() && f.out.find("12") == std::string::npos, "not looked at yet");
        f.readings[1].height_m = 15.0;
        f.clock += 1;
        s.poll();
        check(f.out.find("[vehicle 1] 15m\n") != std::string::npos, "looked at in its turn  " + f.out);
        f.readings[1].height_m = 12.300000190734863;
        check(s.run("alt") && f.out.find("12.3m\n") != std::string::npos, "to two decimals");
        f.selected.reset();
        check(!s.run("alt") && s.run("4 + 2"), "only readings need a vehicle");
    }

    refused("land; fly", "column 7: \"fly\" is not a command, and nothing called that has been set");
    refused("fly == 5", "Nothing called \"fly\"");
    refused("5m == 5", "Cannot compare a length and a number. Give both a unit");
    refused("5m < 5s", "Cannot compare a length and a time");
    refused("true == 1", "Cannot compare true or false and a number");
    refused("true < false", "Only numbers have an order");
    refused("not \"a\"", "not on text");
    refused("true + 1", "Arithmetic works on numbers");
    refused("land; takeoff (5m > 2m)", "A length is needed here, not true or false");
    refused("land; 1 / 0", "division by zero");

    swash::Host h;   // needs no vehicles, nor anything of the host
    check(swash::Session(h).run("4 + 2 == 6"), "a host with nothing");
}

// Whose readings an expression goes by.
void prefixes()
{
    const auto at = [](double height, bool armed) { return swash::Readings{ height, 90.0, 0.5, 80.0, armed }; };
    Fake three;
    three.readings = { { 1, at(10, true) }, { 2, at(2, false) }, { 3, at(20, true) } };
    three.selected = 3;
    const auto prints = [&](const std::string& line, const std::string& expected) {
        Fake           f = three;
        swash::Session s(f.host());
        const bool     ran = s.run(line);
        check(ran && f.errors.empty() && f.calls.empty() && f.out == expected, line + "  →  " + f.out + f.errors);
    };
    const auto no = [&](const std::string& line, const std::string& part) { refused(line, part, three); };

    prints("@1 alt", "[vehicle 1] 10m\n");
    prints("@1 alt; alt", "[vehicle 1] 10m\n[vehicle 3] 20m\n");      // until the ;
    prints("@1 alt\nalt", "[vehicle 1] 10m\n[vehicle 3] 20m\n");      // or the line end
    prints("@[1-3] alt > 5m and armed", "[vehicle 1] true\n[vehicle 2] false\n[vehicle 3] true\n");
    prints("t = @[1,2]; @t armed", "[vehicle 1] true\n[vehicle 2] false\n");
    prints("@[1,2] { alt; not armed }", "[vehicle 1] 10m\n[vehicle 2] 2m\n[vehicle 1] false\n[vehicle 2] true\n");
    prints("@1 (mode guided)", "[vehicle 1] true\n");
    prints("h = 5m; @2 h < alt", "[vehicle 2] false\n");

    // Between vehicles, each reading with its own.
    prints("@1 alt > @2 alt", "true\n");      // of both
    prints("@1 alt - @2 alt", "8m\n");
    prints("@[1,2] alt > @3 alt - 12m", "[vehicle 1] true\n[vehicle 2] false\n");
    prints("@1 alt > @2 alt + 5m and @1 armed", "true\n");
    prints("@1 alt > 5m and @1 armed", "[vehicle 1] true\n");
    prints("t = @[2]; @1 armed and not @t armed", "true\n");
    no("@1 alt > @2 alt + 5m and armed", "column 26: Ambiguous statement: add a prefix before \"armed\", such as @1 armed");
    no("@1 5m < alt and @2 armed", "before \"alt\"");
    no("@1 5m < @2 alt", "Nothing here is about @1");
    no("alt > @2 alt", "column 1: Ambiguous statement: add a prefix before \"alt\"");
    refused("alt > @2 alt", "before \"alt\"\n", three);   // and not "such as @2 alt"
    const std::string itself = "Warning: both sides are \"alt\" of the same vehicle. If another is meant, add its prefix\n";
    prints("t = @[1,2]; @t alt > alt", "column 22: " + itself + "[vehicle 1] false\n[vehicle 2] false\n");
    prints("alt == alt", "column 8: " + itself + "[vehicle 3] true\n");
    prints("@1 alt > @1 alt", "column 10: " + itself + "[vehicle 1] false\n");
    prints("wait until alt == alt", "column 19: " + itself + "alt == alt: already so\n");
    prints("@3 if @1 alt > @1 alt { land }",
           "column 16: Warning: both sides are \"@1 alt\" of the same vehicle. If another is meant, add its prefix\n"
           "[vehicle 3] if @1 alt > @1 alt: false\n");
    no("wait until armed and @1 alt - 1m < @1 alt - 1m", "before \"armed\"");
    prints("@1 alt > @1 alt - 5m and @1 alt < @3 alt", "true\n");
    no("alt > @[2,3] alt", "column 7: Invalid comparison: \"@[2,3] alt\" is 2 values");
    no("@1 alt > @[2,3] alt", "Invalid comparison");
    no("wait until @[1,2] alt > @3 alt", "Invalid comparison");
    no("land; @2 4 + 2", "Nothing here is about a vehicle");
    no("h = 5; @2 { land; h == 5 }", "Nothing here is about a vehicle");
    no("land; @1 alt > @12 alt", "column 16: Vehicle 12 is not connected");
    no("x = @1 alt", "not used here");
    no("h = 5; @1 armed and @h armed", "not a group");
    no("@1 alt == @2 speed", "a length and a speed");
    no("wait until @2 battery < 200%", "from 0 to 100");

    // One prefix, though not in front: it is assumed for what follows, and that is said.
    prints("wait until @1 alt > 5m and armed",
           "column 28: Warning: \"armed\" has no prefix, so @1 is assumed\nalt > 5m and armed: already so\n");
    prints("(@1 alt) > 5m and armed and armed",
           "column 19: Warning: \"armed\" has no prefix, so @1 is assumed\n[vehicle 1] true\n");
    prints("wait until @[1,3] alt > 5m", "alt > 5m: already so\n");
    no("wait until armed and @1 alt > 5m", "before \"armed\"");
    no("wait until @1 alt > @2 alt and armed", "before \"armed\"");
    no("wait until @1 alt > 5m and armed; nope", "nothing called that");
    {
        Fake f = three;
        f.selected.reset();
        swash::Session s(f.host());
        check(s.run("@1 alt") && s.run("wait until @1 alt > @2 alt") && !s.busy(), "no vehicle on screen needed  " + f.errors);
        s.run("wait until @1 alt < @2 alt and @2 armed for 5s; @1 land");
        f.readings[2].height_m = 11.0;
        s.poll();
        check(s.busy(), "one of two");
        f.clock += 5;
        s.poll();
        check(!s.busy() && f.calls.empty() &&
                  f.errors.find("@1 alt is 10.00 m. @2 alt is 11.00 m. Vehicle 2 is disarmed") != std::string::npos,
              "says how each stands  " + f.errors);
        s.run("wait until @1 alt < @2 alt and @2 armed; @1 land");
        f.readings[2].armed = true;
        s.poll();
        check(!s.busy() && f.all_calls() == "land 1", "goes on");
        f.errors.clear();
        s.run("@1 wait until alt > @2 alt; @1 land");
        check(s.busy(), "waits");
        f.connected = { 1, 3 };
        s.poll();
        check(!s.busy() && f.calls.size() == 1 && f.errors.find("[vehicle 2] ") != std::string::npos,
              "the other one lost  " + f.errors);
    }
    {   // Each vehicle is asked about its own modes only.
        Fake        f = three;
        swash::Host h = f.host();
        h.unsupported = [](uint32_t v, const swash::Action& a) {
            const auto* w = std::get_if<swash::Wait>(&a);
            for (const std::string& m : w && w->until ? modes_named(*w->until) : std::vector<std::string>{})
                if (m != (v == 1 ? "loiter" : "hold")) return "it has no mode " + m;
            return std::string();
        };
        swash::Session s(h);
        check(s.run("@1 (mode loiter) or @2 mode hold") && f.errors.empty(), "modes of each  " + f.errors);
        check(!s.run("@[1,2] (mode hold)") && f.errors.find("[vehicle 1] it has no mode hold") != std::string::npos, "or not");
    }
}

void ifs()
{
    const auto at = [](double height, double battery, bool armed) {
        return swash::Readings{ height, 90.0, 0.5, battery, armed };
    };
    Fake three;
    three.readings = { { 1, at(10, 80, true) }, { 2, at(2, 20, false) }, { 3, at(20, 25, true) } };
    const auto sends = [&](const std::string& line, const std::string& calls) {
        Fake           f = three;
        swash::Session s(f.host());
        const bool     ran = s.run(line);
        check(ran && !s.busy() && f.errors.empty() && f.all_calls() == calls, line + "  →  " + f.all_calls() + "  " + f.errors);
        return f.out;
    };
    const auto no = [&](const std::string& line, const std::string& part) { refused(line, part, three); };

    check(sends("@[1-3] if battery < 30% { rtl }", "rtl 2, rtl 3").find(
              "[vehicle 1] if battery < 30%: false\n[vehicle 2] if battery < 30%: true\n") == 0, "says how it went");
    sends("@[1-3] if battery < 30% { rtl } else { land }; land", "rtl 2, rtl 3, land 1, land 1");
    sends("@[1-3] if alt > 15m { land } else if armed { rtl } else { disarm }", "land 3, rtl 1, disarm 2");
    sends("@[1-3] if armed { if alt > 15m { land }; rtl }", "land 3, rtl 1, rtl 3");
    sends("@[1,2] { land; if armed { rtl }; land }", "land 1, land 2, rtl 1, land 1, land 2");
    sends("if alt > 5m { land }", "land 1");
    sends("if alt > 50m { land }", "");
    sends("d = 5; if d == 5 { land } else { rtl }", "land 1");
    sends("d = 4; if d == 5 { land } else { rtl }", "rtl 1");
    check(sends("d = 5; if d == 5 { d + 1 } else { d }", "") == "6\n", "a value inside");
    check(sends("@[1,2] if armed { alt } else { battery }", "").find("[vehicle 1] 10m\n[vehicle 2] 20%\n") != std::string::npos,
          "of those it is for");
    sends("@3 if @1 battery > 50% { land }", "land 3");
    sends("@[2,3] if @1 armed and @2 alt < 5m { land }", "land 2, land 3");
    sends("@[1-3] if armed { wait until alt > 5m; land }", "land 1, land 3");   // not held up by 2

    no("if @1 alt > 5m { land }", "in front of the if, such as @1 if");
    no("@3 if @1 armed and alt > 5m { land }", "Ambiguous statement: add a prefix before \"alt\"");
    no("if alt { land }", "An if needs something true or false");
    no("land; if 4 { land }", "not a number");
    no("land; if armed { land } else { takeoff nope }", "Nothing called");
    no("land; if armed { nope }", "nothing called that");
    no("land; if battery < 200% { land }", "from 0 to 100");
    no("land; @[1,12] if armed { land }", "Vehicle 12");

    {   // Not known is neither side, for any of them.
        Fake f = three;
        f.readings[2] = {};
        swash::Session s(f.host());
        s.run("@[1,2] if battery < 30% { rtl } else { land }; land");
        check(!s.busy() && f.calls.empty() &&
                  f.errors.find("[vehicle 2] if battery < 30%: battery is not known. Nothing in it was sent") != std::string::npos &&
                  f.errors.find("1 more command was not sent") != std::string::npos, "not known  " + f.errors);
    }
    {   // Decided in its turn, and by then one may have gone.
        Fake f = three;
        swash::Session s(f.host());
        s.run("wait 1s; @[1,2] if alt > 5m { land }");
        f.readings[2].height_m = 9.0;
        f.clock += 1;
        s.poll();
        check(!s.busy() && f.all_calls() == "land 1, land 2", "in its turn  " + f.all_calls());
        f.calls.clear();
        s.run("wait 1s; @[1,2] if alt > 5m { land }");
        f.connected = { 1, 3 };
        f.clock += 1;
        s.poll();
        check(!s.busy() && f.calls.empty() && f.errors.find("[vehicle 2] if alt > 5m: it is no longer connected") != std::string::npos,
              "one lost  " + f.errors);
    }
    {   // A refusal on one side ends the line, the other side with it.
        Fake f = three;
        f.refuse = "rtl 2";
        swash::Session s(f.host());
        s.run("@[1-3] if battery < 30% { rtl } else { land }; land");
        check(!s.busy() && f.all_calls() == "rtl 2, rtl 3" && f.errors.find("2 more commands") != std::string::npos,
              "refused  " + f.all_calls() + f.errors);
    }
    {   // Asked about once, at the start, and saying it may not come to that.
        Fake f = three;
        swash::Session s(f.host());
        s.run("@[1,2] if alt > 5m { if armed { disarm } } else { arm }");
        check(f.asked.size() == 1 && f.asked[0].items.size() == 2 &&
                  f.asked[0].items[0].action == "disarm, only if alt > 5m and armed" &&
                  f.asked[0].items[1].action == "arm, only if not alt > 5m" &&
                  f.all_calls() == "disarm 1, arm 2", "confirmed  " + f.all_calls());
        f = three;
        f.say_yes = false;
        swash::Session t(f.host());
        t.run("land; if armed { disarm }");
        check(!t.busy() && f.calls.empty(), "or not");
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
    h.in_mode = [](uint32_t, const std::string&) { return std::optional<bool>(true); };
    h.unsupported = [](uint32_t, const swash::Action& a) {
        const auto* w = std::get_if<swash::Wait>(&a);
        const std::vector<std::string> modes = w && w->until ? modes_named(*w->until) : std::vector<std::string>{};
        for (const std::string& m : modes)
            if (m != "guided") return "it has no mode called " + m;
        return std::string();
    };
    swash::Session asks(h);
    f.errors.clear();
    check(!asks.run("wait until not mode sideways") &&
              !asks.run("(mode sideways)") && asks.run("(mode guided)"), "modes in expressions");
    check(!asks.run("alt") && f.errors.find("\"alt\" is not supported here") != std::string::npos, "nor readings");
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
        "x = 5;", "x = true;", "x ==", "!=", "!", "not", "true", "<", "x = @[1-3];", "goto surge 5", "takeoff 5;", "interlock high;", "wait 8s;", "alt", "armed", "@2 alt", "@[1,2] armed", "if armed { land }", "script", "list", "run", "script run", "script check x", "script show x", "repeat 2 {", "@[1,2] repeat 3 while alt > 5m {", "repeat x while armed { land }", "@[1,2] if alt > 5m {", "}", "else {", "-", "/", "wait until not", "and", "or",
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

void arriving()
{
    const auto has = [](const std::string& s, const char* part) { return s.find(part) != std::string::npos; };
    // Vehicle `v` where its last goto took it, but for so many metres north and up.
    const auto put = [](Fake& f, uint32_t v, size_t target, double north, double up, double speed) {
        const swash::GotoTarget& t = f.targets[target];
        f.poses[v]    = { { { t.lat + north / 111200.0, t.lon } }, 0.0, t.height_m + up };
        f.readings[v] = { t.height_m + up, 0.0, speed, 80.0, true };
    };
    {   // A flight in two legs.
        Fake           f;
        swash::Session s(f.host());
        check(s.run("goto north 50 alt 20; wait until arrived; goto east 50; wait until arrived; land") && s.busy() &&
                  f.all_calls() == "goto 1", "waits on the way  " + f.errors);
        put(f, 1, 0, 0.0, 0.0, 3.0);  s.poll();
        check(f.calls.size() == 1, "flying through is not arriving");
        put(f, 1, 0, 2.5, 0.0, 0.1);  s.poll();
        check(f.calls.size() == 1, "2.5 m off is not there");
        put(f, 1, 0, 0.0, -1.5, 0.1); s.poll();
        check(f.calls.size() == 1, "nor 1.5 m below");
        put(f, 1, 0, 0.0, -0.9, 0.0); f.readings[1].climb_mps = 1.5; s.poll();
        check(f.calls.size() == 1, "nor still climbing");
        f.poses[1].position.reset();  s.poll();
        check(f.calls.size() == 1, "nor where it is not known");
        put(f, 1, 0, -1.5, 0.8, 0.4); s.poll();
        check(f.all_calls() == "goto 1, goto 1" && s.busy(), "the next leg, and not there at once  " + f.all_calls());
        put(f, 1, 1, 0.0, -30.0, 0.1); s.poll();   // it gave no height, so that is not looked at
        check(f.all_calls() == "goto 1, goto 1, land 1" && !s.busy() && f.errors.empty(), "arrives  " + f.errors);
    }
    {   // Each at its own place, all at once.
        Fake           f;
        f.poses[2] = { { { 47.5, 8.6 } }, 0.0, 10.0 };
        swash::Session s(f.host());
        s.run("@[1,2] { goto north 50 alt 20; wait until arrived; land }");
        put(f, 1, 0, 0.0, 0.0, 0.0); s.poll();
        check(s.busy() && f.calls.size() == 2, "one of two");
        put(f, 1, 0, 9.0, 0.0, 0.0); put(f, 2, 1, 0.0, 0.0, 0.0); s.poll();
        check(s.busy() && f.calls.size() == 2, "the other, the first having left");
        put(f, 1, 0, 0.0, 0.0, 0.0); s.poll();
        check(!s.busy() && f.calls.size() == 4, "both");
    }
    {   // It says how far off it is.
        Fake           f;
        swash::Session s(f.host());
        s.run("goto north 50 alt 20; wait until arrived for 5s; land");
        f.clock += 6.0; s.poll();
        check(!s.busy() && f.all_calls() == "goto 1" &&
                  has(f.errors, "arrived: not so after 5 s. It is 50.0 m from where it was sent, 10.0 m below the height "
                                "and moving at 0.5 m/s"), "too late  " + f.errors);
        f.errors.clear();
        f.poses[1] = {};
        s.run("goto lat 1 lon 2 alt 3; arrived; wait until arrived for 5s");
        f.clock += 6.0; s.poll();
        check(has(f.out, "Whether it has arrived is not known") && has(f.errors, "Whether it has arrived is not known"),
              "not known  " + f.out + f.errors);
        f.errors.clear();
        s.run("@1 goto lat 1 lon 2 alt 3; @2 goto up 0; wait until @2 arrived and @1 arrived for 5s");
        f.clock += 6.0; s.poll();
        check(has(f.errors, "Vehicle 2 has arrived. Whether vehicle 1 has arrived is not known"), "of others  " + f.errors);
    }
    {   // Across the date line.
        Fake           f;
        f.poses[1] = { { { 0.0, 179.99999 } }, 0.0, 10.0 };
        swash::Session s(f.host());
        s.run("goto lat 0 lon -179.99999 alt 10; wait until not arrived for 5s; land");
        check(s.busy() == false && f.all_calls() == "goto 1, land 1", "2.2 m is too far  " + f.errors);
        f.calls.clear();
        s.run("goto lat 0 lon -179.999995 alt 10; wait until arrived for 5s; land");
        check(!s.busy() && f.all_calls() == "goto 1, land 1", "1.7 m is not  " + f.errors);
    }
    does("goto up 0; wait until arrived; land", "goto 1, land 1");
    does("goto up 0; param set A 1; report alt; @2 land; wait until arrived", "goto 1, set 1 A 1.000000, 1 report alt, land 2");
    does("goto up 0; if alt > 5m { goto up 0 } else { land; goto up 0 }; wait until arrived", "goto 1, goto 1");
    does("if alt > 5m { goto up 0; wait until arrived; land }", "goto 1, land 1");

    refused("wait until arrived", "arrived\" is about a goto. Vehicle 1 needs one");
    refused("arrived", "about a goto");
    refused("arrived = 5", "word of the language");
    refused("goto up 0; wait until @2 arrived", "Vehicle 2 needs one");
    refused("goto up 0; @[1,2] wait until arrived", "Vehicle 2 needs one");
    refused("wait until arrived; goto up 0", "about a goto");
    refused("goto up 0; if arrived == 5m { land }", "true or false and a length");
    for (const char* c : { "takeoff 5m", "land", "rtl", "mode guided", "mission start", "mission pause" })
        refused(std::string("goto up 0; ") + c + "; wait until arrived", "about a goto");
    refused("goto up 0; if alt > 5m { land }; wait until arrived", "about a goto");
    refused("if alt > 5m { goto up 0 }; wait until arrived", "about a goto");
    refused("if alt > 5m { goto up 0 } else { wait until arrived }", "about a goto");
    {   // Not carried from one line to the next.
        Fake           f;
        swash::Session s(f.host());
        s.run("goto up 0");
        check(!s.run("wait until arrived"), "the goto of an earlier line");
    }
}

void repeating()
{
    const auto has = [](const std::string& s, const char* part) { return s.find(part) != std::string::npos; };
    does("repeat 3 { land }; rtl", "land 1, land 1, land 1, rtl 1");
    does("n = 2; @[1,2] repeat n { land; rtl }", "land 1, land 2, rtl 1, rtl 2, land 1, land 2, rtl 1, rtl 2");
    does("@2 { mode guided; repeat 2 { land }; rtl }", "mode 2 guided, land 2, land 2, rtl 2");
    does("if alt > 5m { repeat 2 { land } }; repeat 2 { if alt > 50m { rtl } else { land } }", "land 1, land 1, land 1, land 1");
    does("repeat 2 while alt > 50m { land }; rtl", "rtl 1");
    does("@1 repeat 2 while @2 alt > 5m and @1 alt > 5m { land }", "land 1, land 1");
    does("repeat 100 { land }", [] { std::string s = "land 1"; for (int i = 1; i < 100; ++i) s += ", land 1"; return s; }());
    does("repeat 2 { goto up 0; wait until arrived }; wait until arrived; land", "goto 1, goto 1, land 1");
    does("goto up 0; repeat 3 while arrived { report alt }; wait until arrived", "goto 1, 1 report alt, 1 report alt, 1 report alt");

    refused("land; repeat 0 { land }", "column 14: repeat takes a whole number from 1 to 100");
    refused("repeat -1 { land }", "from 1 to 100");
    refused("repeat 2.5 { land }", "whole number");
    refused("repeat 101 { land }", "from 1 to 100");
    refused("repeat m { land }", "Nothing called");
    refused("t = 5s; repeat t { land }", "without a unit");
    refused("repeat 2 { repeat 2 { land } }", "inside another");
    refused("repeat 2 { if armed { land } else { repeat 2 { land } } }", "inside another");
    for (const char* c : { "arm", "disarm", "interlock low", "if armed { disarm }" })
        refused(std::string("land; repeat 2 { ") + c + " }", "cannot be repeated");
    refused("repeat 2 while true { land }", "never changes");
    refused("repeat 2 while alt { land }", "true or false");
    refused("repeat 2 while @2 alt > 5m { land }", "in front of the repeat, such as @2 repeat");
    refused("repeat 2 { land; takeoff nope }", "Nothing called");
    refused("goto up 0; repeat 2 { wait until arrived; land }", "The second time round: \"arrived\" is about a goto");
    refused("repeat 2 while alt > 5m { goto up 0 }; wait until arrived", "about a goto");
    does("goto up 0; repeat 1 { wait until arrived; land }", "goto 1, land 1");

    {   // Each vehicle leaves when it is false for it, and all come back for what follows.
        Fake f;
        const auto battery = [&](uint32_t v, double b) { f.readings[v] = swash::Readings{ 10.0, 0.0, 0.0, b, true }; };
        battery(1, 80); battery(2, 40); battery(3, 20);
        swash::Session s(f.host());
        s.run("@[1-3] repeat 3 while battery > 30% { land; wait 5s }; @[1-3] rtl");
        check(f.all_calls() == "land 1, land 2" && s.busy(), "first pass  " + f.all_calls());
        battery(2, 10); s.poll();
        check(f.calls.size() == 2, "not looked at during a pass");
        f.clock += 5; s.poll();
        check(f.all_calls() == "land 1, land 2, land 1", "second pass  " + f.all_calls());
        battery(2, 90); f.clock += 5; s.poll();
        check(f.all_calls() == "land 1, land 2, land 1, land 1", "it does not come back  " + f.all_calls());
        f.clock += 5; s.poll();
        check(!s.busy() && f.all_calls() == "land 1, land 2, land 1, land 1, rtl 1, rtl 2, rtl 3", "after  " + f.all_calls());
        check(has(f.out, "[vehicle 3] repeat while battery > 30%: false after 0 of 3\nrepeat 1 of 3") &&
                  has(f.out, "[vehicle 2] repeat while battery > 30%: false after 1 of 3\nrepeat 2 of 3"), "says so  " + f.out);
    }
    {   // Not known: nothing is sent to any.
        Fake f;
        f.readings[2] = {};
        swash::Session s(f.host());
        s.run("@[1,2] repeat 3 while battery > 30% { land }; rtl");
        check(!s.busy() && f.calls.empty() && has(f.errors, "[vehicle 2] repeat while battery > 30%: battery is not known. Nothing"),
              "not known  " + f.errors);
    }
    {   // A refusal ends all of it.
        Fake f;
        f.refuse = "rtl 1";
        swash::Session s(f.host());
        s.run("repeat 5 { land; rtl }; land");
        check(!s.busy() && f.all_calls() == "land 1, rtl 1" && has(f.errors, "2 more commands were not sent"), "refused  " + f.errors);
        check(s.run("land"), "and the next line runs");
    }
    {   // So does a wait that runs out, a lost vehicle, and Ctrl-C.
        Fake           f;
        swash::Session s(f.host());
        s.run("repeat 5 { land; wait until alt > 90m for 5s }");
        f.clock += 6; s.poll();
        check(!s.busy() && f.calls.size() == 1, "a wait runs out");
        s.run("@2 repeat 5 { land; wait 5s }");
        f.connected = { 1 };
        f.clock += 6; s.poll();
        check(!s.busy() && f.calls.size() == 2, "a vehicle is lost");
        s.run("repeat 5 { land; wait 5s }");
        s.cancel();
        f.clock += 60; s.poll();
        check(!s.busy() && f.calls.size() == 3 && has(f.out, "Stopped"), "Ctrl-C");
    }
    {   // One warning, though it is checked twice.
        Fake           f;
        swash::Session s(f.host());
        s.run("repeat 2 { wait until alt == alt }");
        const size_t first = f.out.find("Warning");
        check(first != std::string::npos && f.out.find("Warning", first + 1) == std::string::npos, "one warning  " + f.out);
    }
}

void scripts()
{
    std::map<std::string, std::string> files;
    const auto host = [&files](Fake& f) {
        swash::Host h = f.host();
        h.scripts = [&files] {
            swash::Scripts s{ "/here", {}, {} };
            for (const auto& [name, text] : files) s.names.push_back(name);
            return s;
        };
        h.script = [&files](const std::string& name) {
            const auto it = files.find(name);
            return it != files.end() ? swash::Script{ it->second, {} } : swash::Script{ {}, "No script " + name };
        };
        return h;
    };
    const auto runs = [&](const char* line, bool ran, const char* calls, const char* errors) {
        Fake           f;
        swash::Session s(host(f));
        s.run("h = 20m");
        check(s.run(line) == ran && !s.busy() && f.all_calls() == calls && f.errors == errors,
              std::string(line) + "  →  " + f.all_calls() + "  " + f.errors);
    };
    {
        Fake           f;
        swash::Session s(host(f));
        s.run("script list");
        files = { { "b", "" }, { "a", "" } };
        s.run("script list; land");
        check(f.out == "No scripts in /here\nScripts in /here:\n  a\n  b\n[vehicle 1] WILCO: land\n", "script list  " + f.out);
    }
    files = {
        { "good", "# two\r\nn = 2\r\n@[1,2] {\r\n  arm\r\n  takeoff h }\r\nrepeat n { land }" },
        { "one", "land" }, { "empty", "# nothing\n\n" }, { "typo", "land\n  lnad 5\nland 5" }, { "short", "lnad" },
        { "unset", "land\ntakeoff nope" }, { "outer", "script run one" }, { "list", "script list\nland" },
        { "warns", "land\nwait until alt == alt" }, { "off", "rtl\nland\nland" },
    };
    runs("script run good", true, "arm 1, arm 2, takeoff 1 20.000000, takeoff 2 20.000000, land 1, land 1", "");
    runs("script run \"one\" # so", true, "land 1", "");
    runs("script run list", true, "land 1", "");
    runs("script run none", false, "", "No script none\n");
    runs("script run empty", false, "", "empty: there is nothing in it to run\n");
    runs("script run outer", false, "", "outer: line 1, column 1: script run goes on a line by itself, and not in a script\n");
    runs("script run one; land", false, "", "column 1: script run goes on a line by itself, and not in a script\n");
    {
        Fake           f;
        swash::Session s(host(f));
        check(!s.run("script run typo") && f.calls.empty() && f.errors.find("typo: line 2, column 3: ") == 0 &&
                  f.errors.find("\ntypo: line 3, column 6: ") != std::string::npos, "mistakes  " + f.errors);
        f.errors.clear();
        check(!s.run("script run short") && f.errors.find("short: line 1, column 1: ") == 0, "one line  " + f.errors);
        f.errors.clear();
        check(!s.run("script run unset") && f.calls.empty() && f.errors.find("unset: line 2, column 9: ") == 0, "checked first  " + f.errors);
        f.errors.clear();
        check(!s.run("lnad") && f.errors.find("column 1: ") == 0, "and typed again  " + f.errors);
        s.run("script run warns");
        check(f.out.find("warns: line 2, column 19: Warning: ") != std::string::npos, "warning  " + f.out);
        s.cancel();
    }
    {   // Only looked at.
        files["many"]   = "land 1m\n";
        files["wrong"]  = "land\n@77 land\ngoto up nope\nwait until arrived\n@1 { repeat 2 { arm } }\nrepeat 2 { land }\nland; script run one\nm = nope\ntakeoff m";
        files["shown"]  = "\r\n# a\r\n\tland\n\n\n\n\n\n\nrtl\n";
        Fake           f;
        swash::Session s(host(f));
        check(!s.run("script check good") && f.errors.find("good: line 5, column 11: Nothing called \"h\"") == 0, "check goes by the variables  " + f.errors);
        s.run("h = 20m");
        f.errors.clear();
        check(s.run("script check good") && !s.busy() && f.calls.empty() && f.asked.empty() && !s.variables().count("n") &&
                  f.errors.empty() && f.out == "good: script ok\n", "check  " + f.out + f.errors);
        check(!s.run("script check typo") && f.errors.find("typo: line 2, ") == 0 && f.errors.find("\ntypo: line 3, ") != std::string::npos,
              "check, grammar  " + f.errors);
        f.errors.clear();
        const bool  ok = s.run("script check wrong");
        std::string at;
        for (size_t i = 0; (i = f.errors.find("wrong: line ", i)) != std::string::npos; ++i) at += f.errors[i + 12];
        check(!ok && at == "23578" && f.calls.empty() && f.out == "good: script ok\n", "check, all of them  " + at + "  " + f.errors);
        f.errors.clear();
        check(!s.run("script check empty") && !s.run("script check none") && !s.run("script show none") && !s.run("land; script show one") &&
                  f.errors.find("script show goes on a line by itself") != std::string::npos, "check and show, refused  " + f.errors);
        f.out.clear();
        check(s.run("script show shown") && !s.busy() && f.calls.empty() &&
                  f.out == " 1  \n 2  # a\n 3  \tland\n 4  \n 5  \n 6  \n 7  \n 8  \n 9  \n10  rtl\n", "show  " + f.out);
        check(s.run("land") && f.all_calls() == "land 1", "and the next line runs");
    }
    {   // Its variables stay, a refusal ends it, and it is confirmed once.
        Fake           f;
        swash::Session s(host(f));
        s.run("h = 20m");
        s.run("script run good");
        check(s.variables().count("n") == 1 && f.asked.size() == 1, "shared with the console");
        f.calls.clear();
        f.refuse = "land 1";
        s.run("script run off");
        check(!s.busy() && f.all_calls() == "rtl 1, land 1" && f.errors.find("1 more command was not sent") != std::string::npos,
              "ended  " + f.errors);
    }
    {
        Fake           f;
        swash::Host    h = f.host();
        h.scripts        = {};
        swash::Session s(h);
        check(!s.run("land; script list") && f.calls.empty() && f.errors.find("no scripts here") != std::string::npos, "a host without");
    }
    refused("script run a", "There are no scripts here");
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
    expressions();
    prefixes();
    ifs();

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

    arriving();
    repeating();
    scripts();
    noise();
    std::cout << (s_failures ? "FAILED" : "ok") << "\n";
    return s_failures ? 1 : 0;
}
