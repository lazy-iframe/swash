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
#include "evaluate.hpp"
#include "geo.hpp"
#include "help.hpp"
#include "overload.hpp"
#include "swash/parser.hpp"

namespace swash {
namespace {

// What counts as having arrived. As close as a hover in some wind holds, and all but
// still, so that flying through the place is not enough.
constexpr double ARRIVED_WITHIN_M        = 2.0;
constexpr double ARRIVED_HEIGHT_WITHIN_M = 1.0;
constexpr double ARRIVED_BELOW_MPS       = 0.5;

} // namespace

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

    // Where a goto took a vehicle.
    struct Going {
        GotoTarget to;
        bool       to_height = false;   // it named one. If not the height is not looked at: a
                                        // rover's changes with the ground
    };
    // And how far it has come.
    struct Progress {
        double away_m   = 0.0;
        double above_m  = 0.0;   // of the height it was given, or if negative below
        double speed_mps = 0.0;
        bool arrived() const
        {
            return away_m <= ARRIVED_WITHIN_M && std::fabs(above_m) <= ARRIVED_HEIGHT_WITHIN_M &&
                   speed_mps <= ARRIVED_BELOW_MPS;
        }
    };

    explicit Impl(Host h) : host(std::move(h)) {}

    Host                         host;
    std::map<std::string, Value> vars;

    std::vector<Step>      steps;           // of the line being run
    size_t                 next = 0;
    std::optional<Pending> confirming;
    std::vector<Waiting>   waiting;         // for the command last sent
    std::optional<Timer>   timer;
    std::map<uint32_t, Going> going;        // the last goto of each vehicle on this line
    std::string            sent;            // and what it was
    std::string            script;          // the one it came from, for mistakes in it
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

    void error(const Error& e, bool lines)
    {
        located(e, lines, "", Tone::Error);
    }

    void located(const Error& e, bool lines, const char* kind, Tone tone)
    {
        if (host.print)
            host.print((script.empty() ? "" : script + ": ") + (lines ? "line " + std::to_string(e.line) + ", " : std::string()) + "column " +
                       std::to_string(e.column) + ": " + kind + e.message, tone, {});
    }

    void finish()
    {
        steps.clear();
        waiting.clear();
        going.clear();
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
            left += std::holds_alternative<Branch>(steps[i]) || std::holds_alternative<Loop>(steps[i]);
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
        script.clear();
        const ParseResult parsed = parse(source);
        if (parsed.ok() && parsed.statements.size() == 1)
            if (const ScriptUse* u = std::get_if<ScriptUse>(&parsed.statements[0].body)) return start(*u);
        return start(source, parsed);
    }

    // To run it is as if what is in it had been entered here.
    bool start(const ScriptUse& u)
    {
        const Script found = host.script ? host.script(u.name) : Script{ {}, "There are no scripts here" };
        if (!found.error.empty()) {
            error(found.error);
            return false;
        }
        if (u.what == ScriptUse::What::Show) {
            say(numbered(found.text));
            return true;
        }
        script = u.name;
        const ParseResult parsed = parse(found.text);
        if (parsed.ok() && parsed.statements.empty()) {
            error(script + ": there is nothing in it to run");
            return false;
        }
        return start(found.text, parsed, u.what == ScriptUse::What::Check);
    }

    // With the line numbers that mistakes are given by.
    static std::string numbered(std::string_view text)
    {
        std::vector<std::string_view> lines;
        while (!text.empty()) {
            const size_t     end  = text.find('\n');
            std::string_view line = text.substr(0, end);
            if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
            lines.push_back(line);
            text.remove_prefix(end == std::string_view::npos ? text.size() : end + 1);
        }
        if (lines.empty()) return "It is empty";
        const size_t width = std::to_string(lines.size()).size();
        std::string  out;
        for (size_t i = 0; i < lines.size(); ++i) {
            const std::string n = std::to_string(i + 1);
            out += (i ? "\n" : "") + std::string(width - n.size(), ' ') + n + "  ";
            out += lines[i];
        }
        return out;
    }

    // `only_check`: nothing is sent, asked or set.
    bool start(std::string_view source, const ParseResult& parsed, bool only_check = false)
    {
        const bool lines = !script.empty() || source.find('\n') != std::string_view::npos;
        for (const Error& e : parsed.errors) error(e, lines);
        if (!parsed.ok()) return false;

        Plan plan = check(source, parsed.statements, vars, host, only_check);
        for (const Error& e : plan.errors) error(e, lines);
        if (!plan.errors.empty()) return false;
        for (const Error& w : plan.warnings) located(w, lines, "Warning: ", Tone::Warning);
        if (only_check) {
            say(script + ": script ok");
            return true;
        }
        steps = std::move(plan.steps);
        busy  = true;

        Confirmation ask;
        critical(steps, {}, ask);
        if (!ask.items.empty()) confirming = host.confirm(ask);
        return true;
    }

    // What is to be confirmed. `when`: the ifs around it, which may come to nothing.
    static void critical(const std::vector<Step>& steps, const std::optional<Operand>& when, Confirmation& ask)
    {
        using Op = Operation::Op;
        for (const Step& s : steps) {
            if (const Send* c = std::get_if<Send>(&s); c && is_critical(c->action))
                ask.items.push_back({ to_string(c->action) + (when ? ", only if " + to_string(*when) : ""), c->vehicles });
            const Branch* b = std::get_if<Branch>(&s);
            if (!b) continue;
            const auto with = [&](const Operand& o) {
                if (!when) return o;
                return Operand{ Operation{ Op::And, std::make_shared<const Operand>(*when),
                                           std::make_shared<const Operand>(o) }, {} };
            };
            critical(b->then->list, with(b->condition), ask);
            critical(b->otherwise->list,
                     with({ Operation{ Op::Not, std::make_shared<const Operand>(b->condition), {} }, {} }), ask);
        }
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
        std::vector<uint32_t> needed = timer->vehicles;
        if (timer->wait.until)
            for_each_reading(*timer->wait.until, [&](const Reading& r) {
                const std::optional<uint32_t> v = vehicle_of(r);
                if (v && std::find(needed.begin(), needed.end(), *v) == needed.end()) needed.push_back(*v);
            });
        for (const uint32_t v : needed)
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
        const Operand                                 c    = *timer->wait.until;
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

    // Empty if any of it is not known.
    std::optional<Progress> progress(uint32_t v, const Readings& r) const
    {
        const auto it = going.find(v);
        if (it == going.end() || !r.speed_mps) return std::nullopt;
        const Pose pose = host.pose ? host.pose(v) : Pose{};
        if (!pose.position) return std::nullopt;
        const Going& g = it->second;
        Progress     p{ distance_between(*pose.position, { g.to.lat, g.to.lon }), 0.0, *r.speed_mps };
        if (g.to_height) {
            if (!pose.height_m) return std::nullopt;
            p.above_m   = *pose.height_m - g.to.height_m;
            p.speed_mps = std::hypot(p.speed_mps, r.climb_mps.value_or(0.0));   // speed is over the ground
        }
        if (!std::isfinite(p.away_m) || !std::isfinite(p.above_m) || !std::isfinite(p.speed_mps)) return std::nullopt;
        return p;
    }

    // As things are now, with this vehicle where no other is named. All the readings are of
    // one moment.
    Result look(const Operand& o, uint32_t v) const
    {
        std::map<uint32_t, Readings> of;
        return evaluate(o, [&](const Reading& what) {
            const uint32_t  whose = vehicle_of(what).value_or(v);
            if (!of.count(whose)) of[whose] = host.readings ? host.readings(whose) : Readings{};
            const Readings& r     = of[whose];
            Result     out    = unknown(what);
            const auto number = [&](const std::optional<double>& x) {
                if (!x || !std::isfinite(*x)) return;
                std::get<Number>(out.value).value = *x;
                out.known = true;
            };
            const auto truth = [&](const std::optional<bool>& x) {
                if (!x) return;
                out.value = Boolean{ *x };
                out.known = true;
            };
            switch (what.what) {
            case Reading::What::Alt:     number(r.height_m);        break;
            case Reading::What::Heading: number(r.heading_deg);     break;
            case Reading::What::Speed:   number(r.speed_mps);       break;
            case Reading::What::Battery: number(r.battery_percent); break;
            case Reading::What::Armed:   truth(r.armed);            break;
            case Reading::What::Arrived:
                if (const auto p = progress(whose, r)) truth(p->arrived());
                break;
            case Reading::What::Mode:
                truth(host.in_mode ? host.in_mode(whose, std::get<std::string>(what.mode->value)) : std::nullopt);
                break;
            }
            return out;
        });
    }

    // `is` says how it stands instead. What is not known does not hold, negated or not.
    bool holds(const Operand& c, uint32_t v, std::string& is) const
    {
        try {
            const Result r = look(c, v);
            if (r.known && std::get<Boolean>(r.value).value) return true;
            is = standing(c, v);
        } catch (const Failure& f) {   // a division by a reading that is 0
            is = standing(c, v) + ". " + f.message;
        }
        return false;
    }

    // Each reading in it once: "alt is 4.00 m. It is armed".
    std::string standing(const Operand& c, uint32_t v) const
    {
        std::vector<std::string> said;
        for_each_reading(c, [&](const Reading& what) {
            const Result      r    = look({ what, {} }, v);
            const std::string name = to_string(Operand{ what, {} });
            std::string       s;
            if (const Number* n = std::get_if<Number>(&r.value)) {
                const char* unit = n->unit == Unit::Metre          ? " m"
                                 : n->unit == Unit::MetrePerSecond ? " m/s"
                                 : n->unit == Unit::Degree         ? " deg" : "%";
                char b[64];
                std::snprintf(b, sizeof b, " is %.2f%s", n->value, unit);
                s = name + (r.known ? b : " is not known");
            } else {
                const bool armed = what.what == Reading::What::Armed;
                const bool yes   = std::get<Boolean>(r.value).value;
                const std::optional<uint32_t> other = vehicle_of(what);
                const std::string it   = other ? "vehicle " + std::to_string(*other) : "it";
                const std::string It   = other ? "Vehicle " + std::to_string(*other) : "It";
                const std::string mode = to_string(Operand{ Reading{ what.what, what.mode, {} }, {} });
                if (what.what == Reading::What::Arrived) {
                    const uint32_t whose = other.value_or(v);
                    const auto     p     = progress(whose, host.readings ? host.readings(whose) : Readings{});
                    s = p ? It + how_far(*p) : "Whether " + it + " has arrived is not known";
                }
                else if (!r.known) s = armed ? "Whether " + it + " is armed is not known"
                                  : other ? "The mode of " + it + " is not known" : "Its mode is not known";
                else if (armed) s = It + (yes ? " is armed" : " is disarmed");
                else            s = It + (yes ? " is in " : " is not in ") + mode;
            }
            if (std::find(said.begin(), said.end(), s) == said.end()) said.push_back(s);
        });
        std::string out;
        for (const std::string& s : said) out += (out.empty() ? "" : ". ") + s;
        return out;
    }

    // " is 34.2 m from where it was sent, 3.0 m below the height and moving at 2.1 m/s"
    static std::string how_far(const Progress& p)
    {
        if (p.arrived()) return " has arrived";
        char b[96];
        std::snprintf(b, sizeof b, " is %.1f m from where it was sent", p.away_m);
        std::string out = b;
        if (std::fabs(p.above_m) > ARRIVED_HEIGHT_WITHIN_M) {
            std::snprintf(b, sizeof b, ", %.1f m %s the height", std::fabs(p.above_m), p.above_m > 0.0 ? "above" : "below");
            out += b;
        }
        std::snprintf(b, sizeof b, " and moving at %.1f m/s", p.speed_mps);
        return out + b;
    }

    void execute(const Assignment& a) { vars[a.name] = a.value.value; }
    void execute(const Show& e)
    {
        if (e.vehicles.empty()) {
            Operand o{ evaluate(e.value, unknown).value, {} };
            if (Number* n = std::get_if<Number>(&o.value)) n->value = shown(n->value);
            return say(to_string(o));
        }
        for (const uint32_t v : e.vehicles) show(e, v);
    }

    // For which of the vehicles it is so, before anything is sent to one. What is not known is
    // neither true nor false, and to take it for either could be the dangerous side: then none are,
    // and the line has failed. `what` is what it is asked for.
    struct Sides { std::vector<uint32_t> yes, no; };
    Sides decide(const Operand& condition, const std::vector<uint32_t>& vehicles, const std::string& what)
    {
        const std::vector<uint32_t> here = connected();
        Sides                       out;
        for (const uint32_t v : vehicles) {
            std::string why;
            if (!std::binary_search(here.begin(), here.end(), v)) {
                why = "it is no longer connected";
            } else {
                try {
                    const Result r = look(condition, v);
                    if (r.known) (std::get<Boolean>(r.value).value ? out.yes : out.no).push_back(v);
                    else         why = standing(condition, v);
                } catch (const Failure& f) {
                    why = standing(condition, v) + ". " + f.message;
                }
            }
            if (why.empty()) continue;
            failed = true;
            answer(v, "", what + ": " + why + ". Nothing in it was sent", Tone::Error);
        }
        return out;
    }

    // The steps of an `if` or `repeat`, for those of its vehicles that they are for.
    static void take(const Steps& from, const std::vector<uint32_t>& vehicles, std::vector<Step>& out)
    {
        if (vehicles.empty()) return;
        for (Step s : from.list) {
            if (Send* c = std::get_if<Send>(&s))     c->vehicles = vehicles;
            if (Branch* c = std::get_if<Branch>(&s)) c->vehicles = vehicles;
            if (Loop* c = std::get_if<Loop>(&s))     c->vehicles = vehicles;
            if (Show* c = std::get_if<Show>(&s); c && !c->vehicles.empty()) c->vehicles = vehicles;
            out.push_back(std::move(s));
        }
    }

    // One pass, with what is left of the repeat after it.
    void execute(const Loop& l)
    {
        const std::string of  = " of " + std::to_string(l.count);
        Loop              rest = l;
        if (l.condition) {
            const std::string what  = "repeat while " + to_string(*l.condition);
            const Sides       sides = decide(*l.condition, l.vehicles, what);
            if (failed) return;
            for (const uint32_t v : sides.no)
                answer(v, "", what + ": false after " + std::to_string(l.pass) + of, Tone::Normal);
            rest.vehicles = sides.yes;
            if (rest.vehicles.empty()) return;
        }
        say("repeat " + std::to_string(++rest.pass) + of);
        std::vector<Step> now;
        take(*l.body, rest.vehicles, now);
        if (rest.pass < rest.count) now.push_back(std::move(rest));
        steps.erase(steps.begin(), steps.begin() + (std::ptrdiff_t)next);   // or every pass would stay
        next = 0;
        steps.insert(steps.begin(), now.begin(), now.end());
    }

    void execute(const Branch& b)
    {
        const std::string what = "if " + to_string(b.condition);
        const auto [yes, no]   = decide(b.condition, b.vehicles, what);
        if (failed) return;
        if (has_reading(b.condition))
            for (const uint32_t v : b.vehicles)
                answer(v, "", what + (std::find(yes.begin(), yes.end(), v) != yes.end() ? ": true" : ": false"), Tone::Normal);

        std::vector<Step> chosen;
        take(*b.then, yes, chosen);
        take(*b.otherwise, no, chosen);
        steps.insert(steps.begin() + (std::ptrdiff_t)next, chosen.begin(), chosen.end());
    }

    void show(const Show& e, uint32_t v)
    {
        try {
            Operand      o;
            const Result r = look(e.value, v);
            if (!r.known) return answer(v, "", standing(e.value, v), Tone::Normal);
            o.value = r.value;
            // More decimals than a reading is good for would only be noise.
            if (Number* n = std::get_if<Number>(&o.value))
                if (std::fabs(n->value) < 1e12) n->value = shown(std::round(n->value * 100.0) / 100.0);
            // Of several vehicles together, it is not of this one.
            bool mixed = false;
            for_each_reading(e.value, [&](const Reading& what) { mixed = mixed || vehicle_of(what).value_or(v) != v; });
            if (mixed && e.vehicles.size() == 1) say(to_string(o));
            else                                 answer(v, "", to_string(o), Tone::Normal);
        } catch (const Failure& f) {
            answer(v, "", to_string(e.value) + ": " + f.message, Tone::Error);
        }
    }

    // To 15 digits, so that 0.1 + 0.2 reads 0.3.
    static double shown(double v)
    {
        if (v == 0.0) return 0.0;   // never -0
        const double scale   = std::pow(10.0, 14.0 - std::floor(std::log10(std::fabs(v))));
        const double rounded = std::round(v * scale) / scale;
        return std::isfinite(rounded) && rounded != 0.0 ? rounded : v;
    }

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

    void execute(const ScriptList&)
    {
        const Scripts found = host.scripts();
        if (!found.error.empty()) {
            failed = true;
            return error(found.error);
        }
        std::string out = found.names.empty() ? "No scripts" : "Scripts";
        if (!found.folder.empty()) out += " in " + found.folder;
        if (!found.names.empty()) out += ":";
        for (const std::string& n : found.names) out += "\n  " + n;
        say(out);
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
            for (size_t i = 0; i < to.size(); ++i) going[c.vehicles[i]] = { to[i], g->vertical.has_value() };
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
                [&](const If&)             { return Pending::accepted(); },   // a Branch
                [&](const Repeat&)         { return Pending::accepted(); },   // a Loop
                [&](const Evaluate&)       { return Pending::accepted(); },   // a Show, never sent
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
