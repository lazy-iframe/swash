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

#include "check.hpp"

#include <algorithm>
#include <cmath>
#include <set>
#include <utility>

#include "help.hpp"
#include "locate.hpp"
#include "overload.hpp"

namespace swash {
namespace {

struct Failure {
    Span        at;
    std::string message;
};

const char* kind_of(const Value& v)
{
    if (std::holds_alternative<std::string>(v)) return "text";
    if (std::holds_alternative<VehicleList>(v)) return "a group of vehicles";
    switch (std::get<Number>(v).unit) {
    case Unit::None:           return "a number";
    case Unit::MetrePerSecond: return "a speed";
    case Unit::Second:
    case Unit::Minute:         return "a time";
    case Unit::Percent:        return "a percentage";
    case Unit::Degree:         return "an angle";
    default:                   return "a length";
    }
}

class Checker {
public:
    Checker(std::map<std::string, Value> variables, const Host& host)
        : vars_(std::move(variables)), host_(host)
    {
        if (host.vehicles)
            for (const uint32_t v : host.vehicles()) connected_.insert(v);
    }

    void step(const Statement& s, std::vector<Step>& out)
    {
        std::visit(Overload{
            [&](const Assignment& a) {
                Assignment done{ a.name, value(a.value) };
                vars_[done.name] = done.value.value;
                out.push_back(std::move(done));
            },
            [&](const Help& h) {
                if (help_text(h.topic).empty())
                    throw Failure{ s.at, "There is no help on \"" + h.topic + "\"" };
                out.push_back(h);
            },
            [&](const Vars& v)           { out.push_back(v); },
            [&](const Vehicles& v)       { out.push_back(v); },
            [&](const VehicleCommand& c) {
                // Time passes without a vehicle.
                const Wait* w    = std::get_if<Wait>(&c.action);
                const bool  none = w && !w->until && !c.target;
                out.push_back(command(none ? std::vector<uint32_t>{} : targets(c.target, s.at), c.action, s.at));
            },
            [&](const Block& b) {
                const std::vector<uint32_t> to = targets(b.target, s.at);
                for (const Block::Command& c : b.commands) out.push_back(command(to, c.action, c.at));
            },
        }, s.body);
    }

private:
    // ── Values ────────────────────────────────────────────────────────────────

    const Value& variable(const std::string& name, Span at) const
    {
        const auto it = vars_.find(name);
        if (it == vars_.end())
            throw Failure{ at, "Nothing called \"" + name + "\" has been set. Set it with " + name +
                               " = ..., or put text in quotes" };
        return it->second;
    }

    // Worked out: no variables, arithmetic or named groups left in it.
    Operand value(const Operand& o) const
    {
        return { std::visit(Overload{
            [&](const Variable& v)    { return variable(v.name, o.at); },
            [&](const VehicleList& l) { return Value(vehicles(l, o.at)); },
            [&](const Arithmetic& a)  { return Value(work_out(a, o.at)); },
            [](const auto& known)     { return Value(known); },
        }, o.value), o.at };
    }

    VehicleList vehicles(const VehicleList& l, Span at) const
    {
        ranges_ordered(l, at);
        VehicleList out{ l.all, l.ranges, {} };
        for (const std::string& name : l.groups) {
            const Value&       v = variable(name, at);
            const VehicleList* g = std::get_if<VehicleList>(&v);
            if (!g)
                throw Failure{ at, "\"" + name + "\" is " + kind_of(v) + ", not a group of vehicles" };
            out.all = out.all || g->all;
            for (const VehicleRange& r : g->ranges) {
                // Once each: t = @[t,t] over and over would double it every time.
                const auto same = [&](const VehicleRange& o) { return o.first == r.first && o.last == r.last; };
                if (std::none_of(out.ranges.begin(), out.ranges.end(), same)) out.ranges.push_back(r);
            }
        }
        if (out.all) out.ranges.clear();
        return out;
    }

    Number number_of(const Operand& o) const
    {
        const Value v = value(o).value;
        if (const Number* n = std::get_if<Number>(&v)) return *n;
        throw Failure{ o.at, std::string("Arithmetic works on numbers, not on ") + kind_of(v) };
    }

    static bool is_length(Unit u) { return u == Unit::Metre || u == Unit::Kilometre || u == Unit::Foot; }

    // A length in metres, a time in seconds, and anything else as it is.
    static Number standard(Number n)
    {
        if (n.unit == Unit::Kilometre) return { n.value * 1000.0, Unit::Metre };
        if (n.unit == Unit::Minute)    return { n.value * 60.0, Unit::Second };
        if (n.unit == Unit::Foot)      return { n.value * 0.3048, Unit::Metre };
        return n;
    }

    Number work_out(const Arithmetic& a, Span at) const
    {
        using Op = Arithmetic::Op;
        Number l = number_of(*a.left);
        if (a.op == Op::Negate) return { -l.value, l.unit };
        Number r = number_of(*a.right);

        const auto cannot = [&](const char* what) {
            return Failure{ at, std::string("Cannot ") + what + " " + kind_of(l) + " and " + kind_of(r) +
                                (l.unit == Unit::None || r.unit == Unit::None ? ". Give both a unit" : "") };
        };
        Number out;
        if (a.op == Op::Add || a.op == Op::Subtract) {
            if (l.unit != r.unit) { l = standard(l); r = standard(r); }
            if (l.unit != r.unit) throw cannot(a.op == Op::Add ? "add" : "subtract");
            out = { a.op == Op::Add ? l.value + r.value : l.value - r.value, l.unit };
        } else if (a.op == Op::Multiply) {
            if (l.unit == Unit::None || r.unit == Unit::None) {
                out = { l.value * r.value, l.unit == Unit::None ? r.unit : l.unit };
            } else if (l = standard(l), r = standard(r);
                       (l.unit == Unit::MetrePerSecond && r.unit == Unit::Second) ||
                       (l.unit == Unit::Second && r.unit == Unit::MetrePerSecond)) {
                out = { l.value * r.value, Unit::Metre };
            } else {
                throw cannot("multiply");
            }
        } else {
            if (r.value == 0.0) throw Failure{ a.right->at, "This is a division by zero" };
            if (l.unit != r.unit && r.unit != Unit::None) { l = standard(l); r = standard(r); }
            if (r.unit == Unit::None)      out = { l.value / r.value, l.unit };
            else if (l.unit == r.unit)     out = { l.value / r.value, Unit::None };
            else if (l.unit == Unit::Metre && r.unit == Unit::Second)
                out = { l.value / r.value, Unit::MetrePerSecond };
            else if (l.unit == Unit::Metre && r.unit == Unit::MetrePerSecond)
                out = { l.value / r.value, Unit::Second };
            else
                throw Failure{ at, std::string("Cannot divide ") + kind_of(l) + " by " + kind_of(r) };
        }
        if (!std::isfinite(out.value)) throw Failure{ at, "The result is too large" };
        return out;
    }

    static void ranges_ordered(const VehicleList& l, Span at)
    {
        for (const VehicleRange& r : l.ranges)
            if (r.last < r.first)
                throw Failure{ at, "The range " + std::to_string(r.first) + "-" +
                                   std::to_string(r.last) + " runs backwards" };
    }

    // ── Vehicles ──────────────────────────────────────────────────────────────

    std::vector<uint32_t> targets(const std::optional<Operand>& target, Span statement) const
    {
        if (!target) {
            const std::optional<uint32_t> v = host_.selected ? host_.selected() : std::nullopt;
            if (!v || !connected_.count(*v))
                throw Failure{ statement, "No vehicle is selected. Name one, such as @2" };
            return { *v };
        }

        const Value        v = value(*target).value;
        const VehicleList* l = &std::get<VehicleList>(v);
        if (l->all) {
            if (connected_.empty()) throw Failure{ target->at, "No vehicle is connected" };
            return { connected_.begin(), connected_.end() };
        }

        std::set<uint32_t> out;
        for (const VehicleRange& r : l->ranges) {
            // Along the connected ones, so that a range costs no more than they do.
            auto it = connected_.lower_bound(r.first);
            for (uint64_t want = r.first; want <= r.last; ++want, ++it) {
                if (it == connected_.end() || *it != want)
                    throw Failure{ target->at, "Vehicle " + std::to_string(want) +
                                               " is not connected. Nothing was sent" };
                out.insert(*it);
            }
        }
        return { out.begin(), out.end() };
    }

    // ── Operands ──────────────────────────────────────────────────────────────

    Operand metres(const Operand& o) const
    {
        const Value   v = value(o).value;
        const Number* n = std::get_if<Number>(&v);
        if (!n || (n->unit != Unit::None && !is_length(n->unit)))
            throw Failure{ o.at, std::string("A length is needed here, not ") + kind_of(v) };
        const double m = standard(*n).value;
        if (!std::isfinite(m)) throw Failure{ o.at, "The length is too large" };
        return { Number{ m, Unit::Metre }, o.at };
    }

    // In `unit`, which has to be written: a bare number could be meant as another.
    Operand in_unit(const Operand& o, Unit unit, const std::string& needed) const
    {
        const Value   v = value(o).value;
        const Number* n = std::get_if<Number>(&v);
        if (!n || standard(*n).unit != unit)
            throw Failure{ o.at, needed + " is needed here, not " + kind_of(v) };
        const Number out = standard(*n);
        if (!std::isfinite(out.value)) throw Failure{ o.at, "The number is too large" };
        return { out, o.at };
    }

    // The same, for something that never leaves `limit`: past it, a wait has no end.
    Operand up_to(const Operand& o, Unit unit, double limit, const std::string& needed) const
    {
        Operand out = in_unit(o, unit, needed);
        if (number(out) < 0.0 || number(out) > limit)
            throw Failure{ o.at, "This is always from 0 to " + std::to_string((int)limit) };
        return out;
    }

    static double number(const Operand& o) { return std::get<Number>(o.value).value; }

    Operand plain(const Operand& o) const
    {
        const Value   v = value(o).value;
        const Number* n = std::get_if<Number>(&v);
        if (!n || n->unit != Unit::None)
            throw Failure{ o.at, std::string("A number without a unit is needed here, not ") + kind_of(v) };
        return { *n, o.at };
    }

    Operand degrees(const Operand& o, double limit, const char* what) const
    {
        Operand d = plain(o);
        if (std::fabs(number(d)) > limit)
            throw Failure{ o.at, std::string(what) + " is between -" + std::to_string((int)limit) +
                                 " and " + std::to_string((int)limit) };
        return d;
    }

    Operand distance(const Operand& o, const char* opposite) const
    {
        Operand d = metres(o);
        if (number(d) < 0.0)
            throw Failure{ o.at, std::string("A distance cannot be negative. The other way is \"") +
                                 opposite + "\"" };
        return d;
    }

    void resolve(std::optional<Offset>& o) const
    {
        static constexpr const char* OPPOSITE[] = { "south", "north", "west", "east" };
        if (o) o->length = distance(o->length, OPPOSITE[(int)o->direction]);
    }

    // ── Commands ──────────────────────────────────────────────────────────────

    Send command(std::vector<uint32_t> vehicles, const Action& action, Span at) const
    {
        Send out{ std::move(vehicles), action };

        // Whether the host can do this at all. A goto may need the pose too.
        const auto need = [&](bool there) {
            if (!there) throw Failure{ at, "\"" + to_string(action) + "\" is not supported here" };
        };
        std::visit(Overload{
            [&](Arm&)            { need((bool)host_.arm); },
            [&](Disarm&)         { need((bool)host_.disarm); },
            [&](Interlock&)      { need((bool)host_.interlock); },
            [&](Takeoff& t) {
                need((bool)host_.takeoff);
                t.height = metres(t.height);
                if (number(t.height) <= 0.0)
                    throw Failure{ t.height.at, "A takeoff needs a height above 0" };
            },
            [&](Land&)           { need((bool)host_.land); },
            [&](ReturnToLaunch&) { need((bool)host_.return_to_launch); },
            [&](SetMode& m) {
                need((bool)host_.set_mode);
                m.name = mode_name(m.name);
            },
            [&](Goto& g)         { need((bool)host_.go_to); destination(g, at); },
            [&](Mission& m)      { need((bool)(m.start ? host_.mission_start : host_.mission_pause)); },
            [&](ParamSet& p)     { need((bool)host_.param_set); p.value = plain(p.value); },
            [&](Report&)         { need((bool)host_.report); },
            [&](Wait& w)         { wait(w, need); },
        }, out.action);

        if (is_critical(out.action) && !host_.confirm)
            throw Failure{ at, "\"" + to_string(out.action) + "\" has to be confirmed, "
                               "and there is no way to do that here" };
        if (host_.unsupported)
            for (const uint32_t v : out.vehicles) {
                std::string why = host_.unsupported(v, out.action);
                if (why.empty()) continue;
                // `mode m` is the mode called m, whatever the variable m holds.
                const SetMode* m = std::get_if<SetMode>(&action);
                const Wait*    w = std::get_if<Wait>(&action);
                const Operand* mode = m ? &m->name : w && w->until ? &w->until->value : nullptr;
                if (const std::string* name = mode ? std::get_if<std::string>(&mode->value) : nullptr;
                    name && vars_.count(*name))
                    why += ". For the variable, write mode (" + *name + ")";
                throw Failure{ at, "[vehicle " + std::to_string(v) + "] " + why };
            }
        return out;
    }

    Operand mode_name(const Operand& o) const
    {
        Operand out = value(o);
        if (!std::holds_alternative<std::string>(out.value))
            throw Failure{ o.at, std::string("A mode's name is needed here, not ") + kind_of(out.value) };
        return out;
    }

    template <class Need> void wait(Wait& w, const Need& need) const
    {
        if (w.time) {
            w.time = in_unit(*w.time, Unit::Second, "A time, such as 8s or 2min,");
            if (number(*w.time) <= 0.0) throw Failure{ w.time->at, "A wait needs a time above 0" };
        }
        if (!w.until) return;
        if (!w.time) w.time = Operand{ Number{ WAIT_LIMIT_S, Unit::Second }, {} };

        Condition& c = *w.until;
        need((bool)(c.what == Condition::What::Mode ? (bool)host_.in_mode : (bool)host_.readings));
        switch (c.what) {
        case Condition::What::Alt:     c.value = metres(c.value); break;
        case Condition::What::Speed:   c.value = in_unit(c.value, Unit::MetrePerSecond, "A speed, such as 2m/s,"); break;
        case Condition::What::Battery: c.value = up_to(c.value, Unit::Percent, 100.0, "A percentage, such as 25%,"); break;
        case Condition::What::Heading: c.value = up_to(c.value, Unit::Degree, 360.0, "An angle, such as 90deg,"); break;
        case Condition::What::Mode:    c.value = mode_name(c.value); break;
        case Condition::What::Armed:   break;
        }
    }

    void destination(Goto& g, Span at) const
    {
        bool from_here = !g.vertical;   // keeping the height means knowing it
        std::visit(Overload{
            [&](std::monostate&) { from_here = true; },
            [&](Compass& c)      { resolve(c.north_south); resolve(c.east_west); from_here = true; },
            [&](Body& b) {
                if (b.surge) b.surge = metres(*b.surge);
                if (b.sway)  b.sway  = metres(*b.sway);
                from_here = true;
            },
            [&](Position& p) {
                p.lat = degrees(p.lat, 90.0, "lat");
                p.lon = degrees(p.lon, 180.0, "lon");
            },
        }, g.to);
        if (g.vertical) {
            Vertical& v = *g.vertical;
            if (v.kind == Vertical::Kind::Up)        v.length = distance(v.length, "down");
            else if (v.kind == Vertical::Kind::Down) v.length = distance(v.length, "up");
            else                                     v.length = metres(v.length);
            if (v.kind != Vertical::Kind::Alt) from_here = true;
        }
        if (from_here && !host_.pose)
            throw Failure{ at, "Where the vehicle is cannot be told here, so only "
                               "\"goto lat ... lon ... alt ...\" works" };
    }

    std::map<std::string, Value> vars_;
    const Host&                  host_;
    std::set<uint32_t>           connected_;
};

} // namespace

Plan check(std::string_view source, const std::vector<Statement>& statements,
           std::map<std::string, Value> variables, const Host& host)
{
    Plan    plan;
    Checker checker(std::move(variables), host);
    try {
        for (const Statement& s : statements) checker.step(s, plan.steps);
    } catch (Failure& f) {
        plan.steps.clear();
        plan.error = locate(source, f.at, std::move(f.message));
    }
    return plan;
}

} // namespace swash
