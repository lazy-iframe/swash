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
    case Unit::Second:         return "a time";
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

    Step step(const Statement& s)
    {
        return std::visit(Overload{
            [&](const Let& l) -> Step {
                Let out{ l.name, { value(l.value), l.value.at } };
                if (const VehicleList* g = std::get_if<VehicleList>(&out.value.value))
                    ranges_ordered(*g, l.value.at);
                vars_[out.name] = out.value.value;
                return out;
            },
            [&](const Help& h) -> Step {
                if (help_text(h.topic).empty())
                    throw Failure{ s.at, "There is no command called \"" + h.topic + "\"" };
                return h;
            },
            [](const Vars& v) -> Step { return v; },
            [](const Vehicles& v) -> Step { return v; },
            [&](const VehicleCommand& c) -> Step { return command(c, s.at); },
        }, s.body);
    }

private:
    Value value(const Operand& o) const
    {
        const Variable* v = std::get_if<Variable>(&o.value);
        if (!v) return o.value;
        const auto it = vars_.find(v->name);
        if (it == vars_.end())
            throw Failure{ o.at, "\"" + v->name + "\" has not been set. Set it with let " +
                                 v->name + " = ..." };
        return it->second;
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

        const Value        v = value(*target);
        const VehicleList* l = std::get_if<VehicleList>(&v);
        if (!l)
            throw Failure{ target->at, std::string("Vehicles are needed here, not ") + kind_of(v) };
        if (l->all) {
            if (connected_.empty()) throw Failure{ target->at, "No vehicle is connected" };
            return { connected_.begin(), connected_.end() };
        }

        ranges_ordered(*l, target->at);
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
        const Value   v = value(o);
        const Number* n = std::get_if<Number>(&v);
        double        scale = 0.0;
        if (n) {
            switch (n->unit) {
            case Unit::None: case Unit::Metre: scale = 1.0;    break;
            case Unit::Kilometre:              scale = 1000.0; break;
            case Unit::Foot:                   scale = 0.3048; break;
            default: break;
            }
        }
        if (scale == 0.0)
            throw Failure{ o.at, std::string("A length is needed here, not ") + kind_of(v) };
        const double m = n->value * scale;
        if (!std::isfinite(m)) throw Failure{ o.at, "The length is too large" };
        return { Number{ m, Unit::Metre }, o.at };
    }

    static double number(const Operand& o) { return std::get<Number>(o.value).value; }

    Operand plain(const Operand& o) const
    {
        const Value   v = value(o);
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
        static constexpr const char* OPPOSITE[] = { "south", "north", "west", "east",
                                                    "tail",  "nose",  "starboard", "port" };
        if (o) o->length = distance(o->length, OPPOSITE[(int)o->direction]);
    }

    // ── Commands ──────────────────────────────────────────────────────────────

    Send command(const VehicleCommand& c, Span at) const
    {
        Send out{ targets(c.target, at), c.action };

        // Whether the host can do this at all. A goto may need the pose too.
        const auto need = [&](bool there) {
            if (!there) throw Failure{ at, "\"" + to_string(c.action) + "\" is not supported here" };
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
                const Value v = value(m.name);
                if (!std::holds_alternative<std::string>(v))
                    throw Failure{ m.name.at, std::string("A mode's name is needed here, not ") + kind_of(v) };
                m.name.value = v;
            },
            [&](Goto& g)         { need((bool)host_.go_to); destination(g, at); },
            [&](Mission& m)      { need((bool)(m.start ? host_.mission_start : host_.mission_pause)); },
            [&](ParamGet&)       { need((bool)host_.param_get); },
            [&](ParamSet& p)     { need((bool)host_.param_set); p.value = plain(p.value); },
            [&](Status&)         { need((bool)host_.status); },
        }, out.action);

        if (is_critical(out.action) && !host_.confirm)
            throw Failure{ at, "\"" + to_string(out.action) + "\" has to be confirmed, "
                               "and there is no way to do that here" };
        if (host_.unsupported)
            for (const uint32_t v : out.vehicles) {
                const std::string why = host_.unsupported(v, out.action);
                if (!why.empty()) throw Failure{ at, "Vehicle " + std::to_string(v) + ": " + why };
            }
        return out;
    }

    void destination(Goto& g, Span at) const
    {
        bool from_here = !g.vertical;   // keeping the height means knowing it
        std::visit(Overload{
            [&](std::monostate&) { from_here = true; },
            [&](Compass& c)      { resolve(c.north_south); resolve(c.east_west); from_here = true; },
            [&](Body& b)         { resolve(b.nose_tail); resolve(b.port_starboard); from_here = true; },
            [&](Position& p) {
                p.lat = degrees(p.lat, 90.0, "lat");
                p.lon = degrees(p.lon, 180.0, "lon");
            },
        }, g.to);
        if (g.vertical) {
            Vertical& v = *g.vertical;
            if (v.kind == Vertical::Kind::Alt) {
                v.length = metres(v.length);
            } else {
                v.length  = distance(v.length, v.kind == Vertical::Kind::Up ? "down" : "up");
                from_here = true;
            }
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
        for (const Statement& s : statements) plan.steps.push_back(checker.step(s));
    } catch (Failure& f) {
        plan.steps.clear();
        plan.error = locate(source, f.at, std::move(f.message));
    }
    return plan;
}

} // namespace swash
