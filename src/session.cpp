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

#include "swash/session.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <utility>
#include <vector>

#include "check.hpp"
#include "geo.hpp"
#include "help.hpp"
#include "overload.hpp"
#include "swash/parser.hpp"

namespace swash {

struct Session::Impl {
    struct Waiting {
        uint32_t vehicle = 0;
        Pending  reply;
        bool     reported = false;
    };

    // A wait under way.
    struct Timer {
        Wait                  wait;
        std::vector<uint32_t> vehicles;
        double                since     = 0.0;
        bool                  announced = false;
    };

    explicit Impl(Host h) : host(std::move(h)) {}

    Host                         host;
    std::map<std::string, Value> vars;

    std::vector<Step>      steps;           // of the line being run
    size_t                 next = 0;
    std::optional<Pending> confirming;
    std::vector<Waiting>   waiting;         // for the command last sent
    std::optional<Timer>   timer;
    std::string            sent;            // and what it was
    bool                   asked     = false;   // it was a report
    bool                   failed    = false;
    bool                   busy      = false;
    bool                   cancelled = false;
    bool                   inside    = false;   // a host function may call back in

    void say(const std::string& s)   { if (host.print) host.print(s, Tone::Normal, {}); }
    void error(const std::string& s) { if (host.print) host.print(s, Tone::Error, {}); }

    // What a vehicle answered, with its `word`, if any, in front.
    void answer(uint32_t vehicle, const std::string& word, const std::string& text, Tone tone)
    {
        if (!host.print) return;
        const std::string who = "[vehicle " + std::to_string(vehicle) + "] ";
        host.print(who + (word.empty() ? "" : word + ": ") + text, tone,
                   word.empty() ? Span{} : Span{ who.size(), who.size() + word.size() });
    }

    void error(const Error& e, bool script)
    {
        error((script ? "line " + std::to_string(e.line) + ", " : std::string()) + "column " +
              std::to_string(e.column) + ": " + e.message);
    }

    void finish()
    {
        steps.clear();
        waiting.clear();
        timer.reset();
        confirming.reset();
        next = 0;
        failed = cancelled = busy = false;
    }

    // Ends the line early, saying what that leaves out.
    void stop()
    {
        size_t left = 0;
        for (size_t i = next; i < steps.size(); ++i) {
            const Send* s = std::get_if<Send>(&steps[i]);
            left += s && !std::holds_alternative<Wait>(s->action);
        }
        finish();
        if (left)
            error(std::to_string(left) + (left == 1 ? " more command was" : " more commands were") +
                  " not sent");
    }

    bool start(std::string_view source)
    {
        const bool        script = source.find('\n') != std::string_view::npos;
        const ParseResult parsed = parse(source);
        for (const Error& e : parsed.errors) error(e, script);
        if (!parsed.ok()) return false;

        Plan plan = check(source, parsed.statements, vars, host);
        if (plan.error) {
            error(*plan.error, script);
            return false;
        }
        steps = std::move(plan.steps);
        busy  = true;

        Confirmation ask;
        for (const Step& s : steps)
            if (const Send* c = std::get_if<Send>(&s); c && is_critical(c->action))
                ask.items.push_back({ to_string(c->action), c->vehicles });
        if (!ask.items.empty()) confirming = host.confirm(ask);
        return true;
    }

    // As far as it can go without waiting.
    void advance()
    {
        while (busy) {
            if (cancelled) {
                const bool undone = confirming.has_value();
                finish();
                say(undone ? "Stopped. Nothing was sent"
                           : "Stopped. What was already sent is not undone");
                return;
            }
            if (confirming) {
                if (!confirming->settled()) return;
                if (!confirming->ok()) {
                    const std::string why = confirming->text();
                    finish();
                    say("Not confirmed" + (why.empty() ? "" : ": " + why) + ". Nothing was sent");
                    return;
                }
                confirming.reset();
            }
            if (!waiting.empty()) {
                if (!replies()) return;
                waiting.clear();
                if (cancelled) continue;
            }
            if (timer) {
                if (!waited()) return;
                timer.reset();
                if (cancelled) continue;
            }
            if (failed) return stop();
            if (next == steps.size()) return finish();
            const Step step = steps[next++];   // a copy: the host may call back in
            std::visit([this](const auto& s) { execute(s); }, step);
        }
    }

    // Reports the answers that have come in. True once they all have.
    bool replies()
    {
        bool all = true;
        for (Waiting& w : waiting) {
            if (w.reported) continue;
            if (!w.reply.settled()) {
                all = false;
                continue;
            }
            w.reported = true;
            const std::string& text = w.reply.text();
            // WILCO and UNABLE are the vehicle's words, so only for what it said.
            if (w.reply.ok()) {
                answer(w.vehicle, w.reply.wilco() && !asked ? "WILCO" : "", text.empty() ? sent : text,
                       Tone::Normal);
            } else {
                failed = true;
                answer(w.vehicle, w.reply.unable() && !asked ? "UNABLE" : "",
                       sent + ": " + (!text.empty() ? text : w.reply.unable() ? "no reason given" : "no answer"),
                       Tone::Error);
            }
        }
        return all;
    }

    double now() const
    {
        if (host.now) return host.now();
        return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    }

    static std::string seconds(double s)
    {
        char b[40];
        std::snprintf(b, sizeof b, s < 10.0 && s != std::floor(s) ? "%.1f s" : "%.0f s", s);
        return b;
    }

    // Whether the wait is over, one way or the other.
    bool waited()
    {
        const std::vector<uint32_t> here = connected();
        for (const uint32_t v : timer->vehicles)
            if (!std::binary_search(here.begin(), here.end(), v)) {
                failed = true;
                answer(v, "", sent + ": it is no longer connected", Tone::Error);
            }
        if (failed) return true;

        const double passed = now() - timer->since;
        const double time   = number(*timer->wait.time);
        const bool   timeup = passed >= time;
        if (!timer->wait.until) {
            if (!timeup && !timer->announced) say("Waiting " + seconds(time));
            timer->announced = true;
            return timeup;
        }

        // All of them at once: one that was there and has left again is not there.
        const Condition&                              c    = *timer->wait.until;
        const std::string                             what = to_string(c);
        std::vector<std::pair<uint32_t, std::string>> not_yet;
        for (const uint32_t v : timer->vehicles) {
            std::string is;
            if (!holds(c, v, is)) not_yet.emplace_back(v, is);
        }
        if (not_yet.empty()) {
            say(what + (timer->announced ? " after " + seconds(passed) : ": already so"));
            return true;
        }
        if (timeup) {
            failed = true;
            for (const auto& [v, is] : not_yet)
                answer(v, "", what + ": not so after " + seconds(time) + ". " + is, Tone::Error);
            return true;
        }
        if (!timer->announced) say("Waiting until " + what + ", for " + seconds(time) + " at most");
        timer->announced = true;
        return false;
    }

    // `is` says how it stands instead. What is not known does not hold, negated or not.
    bool holds(const Condition& c, uint32_t v, std::string& is) const
    {
        if (c.what == Condition::What::Mode) {
            const std::optional<bool> in = host.in_mode(v, std::get<std::string>(c.value.value));
            is = !in ? "Its mode is not known" : *in ? "It is still in that mode" : "It is in another mode";
            return in && *in != c.negated;
        }
        const Readings r = host.readings(v);
        if (c.what == Condition::What::Armed) {
            is = !r.armed ? "Whether it is armed is not known" : *r.armed ? "It is armed" : "It is disarmed";
            return r.armed && *r.armed != c.negated;
        }

        std::optional<double> x;
        const char*           name = "";
        const char*           unit = "";
        switch (c.what) {
        case Condition::What::Alt:     x = r.height_m;        name = "alt";     unit = " m";   break;
        case Condition::What::Heading: x = r.heading_deg;     name = "heading"; unit = " deg"; break;
        case Condition::What::Speed:   x = r.speed_mps;       name = "speed";   unit = " m/s"; break;
        case Condition::What::Battery: x = r.battery_percent; name = "battery"; unit = "%";    break;
        default: break;
        }
        if (!x || !std::isfinite(*x)) {
            is = std::string(name) + " is not known";
            return false;
        }
        char b[64];
        std::snprintf(b, sizeof b, "%s is %.2f%s", name, *x, unit);
        is = b;
        const double want = number(c.value);
        switch (c.compare) {
        case Condition::Compare::Less:         return *x < want;
        case Condition::Compare::LessEqual:    return *x <= want;
        case Condition::Compare::Greater:      return *x > want;
        case Condition::Compare::GreaterEqual: return *x >= want;
        }
        return false;
    }

    void execute(const Assignment& a) { vars[a.name] = a.value.value; }
    void execute(const Help& h) { say(help_text(h.topic)); }

    void execute(const Vars&)
    {
        if (vars.empty()) return say("No variables. Set one with h = 10m");
        std::string out;
        for (const auto& [name, value] : vars)
            out += (out.empty() ? "" : "\n") + to_string(Statement{ Assignment{ name, { value, {} } }, {} });
        say(out);
    }

    std::vector<uint32_t> connected() const
    {
        std::vector<uint32_t> v = host.vehicles ? host.vehicles() : std::vector<uint32_t>{};
        std::sort(v.begin(), v.end());
        v.erase(std::unique(v.begin(), v.end()), v.end());
        return v;
    }

    void execute(const Vehicles&)
    {
        std::string out;
        for (const uint32_t v : connected())
            out += (out.empty() ? "" : "\n") +
                   (host.describe ? host.describe(v) : "vehicle " + std::to_string(v));
        say(out.empty() ? "No vehicle is connected" : out);
    }

    // To every vehicle or, if one cannot be sent it, to none.
    void execute(const Send& c)
    {
        sent  = to_string(c.action);
        asked = std::holds_alternative<Report>(c.action);
        const std::vector<uint32_t> here = connected();
        for (const uint32_t v : c.vehicles)
            if (!std::binary_search(here.begin(), here.end(), v))
                return unsendable(v, "it is no longer connected");

        if (const Wait* w = std::get_if<Wait>(&c.action)) {
            timer = Timer{ *w, c.vehicles, now(), false };
            return;
        }

        std::vector<GotoTarget> to;
        if (const Goto* g = std::get_if<Goto>(&c.action)) {
            for (const uint32_t v : c.vehicles) {
                GotoTarget t;
                const std::string why = target(*g, v, t);
                if (!why.empty()) return unsendable(v, why);
                to.push_back(t);
            }
        }

        std::vector<Waiting> out;
        for (size_t i = 0; i < c.vehicles.size() && !cancelled; ++i) {
            const uint32_t v = c.vehicles[i];
            out.push_back({ v, std::visit(Overload{
                [&](const Arm&)            { return host.arm(v); },
                [&](const Disarm&)         { return host.disarm(v); },
                [&](const Interlock& a)    { return host.interlock(v, a.high); },
                [&](const Takeoff& a)      { return host.takeoff(v, number(a.height)); },
                [&](const Land&)           { return host.land(v); },
                [&](const ReturnToLaunch&) { return host.return_to_launch(v); },
                [&](const SetMode& a)      { return host.set_mode(v, std::get<std::string>(a.name.value)); },
                [&](const Goto&)           { return host.go_to(v, to[i]); },
                [&](const Mission& a)      { return a.start ? host.mission_start(v) : host.mission_pause(v); },
                [&](const ParamSet& a)     { return host.param_set(v, a.name, number(a.value)); },
                [&](const Report& a)       { return host.report(v, a); },
                [&](const Wait&)           { return Pending::accepted(); },   // seen to above
            }, c.action), false });
        }
        waiting = std::move(out);
    }

    void unsendable(uint32_t v, const std::string& why)
    {
        failed = true;
        error("[vehicle " + std::to_string(v) + "] " + why + ". \"" + sent + "\" was not sent");
    }

    static double number(const Operand& o) { return std::get<Number>(o.value).value; }

    // Where this goto takes this vehicle, from where it is now. Or why it cannot be told.
    std::string target(const Goto& g, uint32_t v, GotoTarget& out) const
    {
        const Pose pose = host.pose ? host.pose(v) : Pose{};

        if (const Position* p = std::get_if<Position>(&g.to)) {
            out.lat = number(p->lat);
            out.lon = number(p->lon);
        } else {
            if (!pose.position) return "its position is not known";
            Pose::Point at = *pose.position;
            const Pose::Point here = at;
            if (const Compass* c = std::get_if<Compass>(&g.to)) at = moved(here, offset_of(*c));
            if (const Body* b = std::get_if<Body>(&g.to)) {
                if (!pose.heading_deg) return "its heading is not known";
                at = moved(here, offset_of(*b, *pose.heading_deg));
            }
            // Also false for a NaN.
            if (!(std::fabs(at.lat) <= 90.0) || !(std::fabs(at.lon) <= 180.0))
                return "that does not lead to a place on the earth";
            out.lat = at.lat;
            out.lon = at.lon;
        }

        if (g.vertical && g.vertical->kind == Vertical::Kind::Alt) {
            out.height_m = number(g.vertical->length);
            return {};
        }
        if (!pose.height_m) return "its height is not known";
        out.height_m = *pose.height_m;
        if (g.vertical)
            out.height_m += g.vertical->kind == Vertical::Kind::Down ? -number(g.vertical->length)
                                                                     : number(g.vertical->length);
        return std::isfinite(out.height_m) ? std::string() : "its height is not known";
    }
};

Session::Session(Host host) : impl_(std::make_unique<Impl>(std::move(host))) {}
Session::~Session() = default;
Session::Session(Session&&) noexcept = default;
Session& Session::operator=(Session&&) noexcept = default;

bool Session::run(std::string_view source)
{
    Impl& s = *impl_;
    if (s.busy || s.inside) {
        s.error("The last line is still running");
        return false;
    }
    s.inside = true;
    const bool started = s.start(source);
    if (started) s.advance();
    s.inside = false;
    return started;
}

void Session::poll()
{
    Impl& s = *impl_;
    if (s.inside) return;
    s.inside = true;
    s.advance();
    s.inside = false;
}

void Session::cancel()
{
    if (!impl_->busy) return;
    impl_->cancelled = true;
    poll();
}

bool Session::busy() const { return impl_->busy; }

const std::map<std::string, Value>& Session::variables() const { return impl_->vars; }

} // namespace swash
