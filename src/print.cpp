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

#include <iomanip>
#include <locale>
#include <sstream>
#include <string>

#include "swash/ast.hpp"

namespace swash {
namespace {

template <class... F> struct Overload : F... { using F::operator()...; };
template <class... F> Overload(F...) -> Overload<F...>;

// The fewest decimals that read back as the same number: the language has no
// exponents, so the usual shortest form will not do.
std::string text(double v)
{
    std::string s;
    for (int decimals = 0; decimals <= 1100; ++decimals) {
        std::ostringstream out;
        out.imbue(std::locale::classic());
        out << std::fixed << std::setprecision(decimals) << v;
        s = out.str();
        std::istringstream in(s);
        in.imbue(std::locale::classic());
        double back = 0.0;
        if (in >> back && back == v) break;
    }
    return s;
}

const char* text(Unit u)
{
    switch (u) {
    case Unit::None:           return "";
    case Unit::Metre:          return "m";
    case Unit::Kilometre:      return "km";
    case Unit::Foot:           return "ft";
    case Unit::MetrePerSecond: return "m/s";
    case Unit::Second:         return "s";
    case Unit::Degree:         return "deg";
    }
    return "";
}

const char* text(Direction d)
{
    switch (d) {
    case Direction::North:     return "north";
    case Direction::South:     return "south";
    case Direction::East:      return "east";
    case Direction::West:      return "west";
    case Direction::Nose:      return "nose";
    case Direction::Tail:      return "tail";
    case Direction::Port:      return "port";
    case Direction::Starboard: return "starboard";
    }
    return "";
}

std::string text(const VehicleList& l)
{
    if (l.all) return "@all";
    const auto range = [](const VehicleRange& r) {
        return r.first == r.last ? std::to_string(r.first)
                                 : std::to_string(r.first) + "-" + std::to_string(r.last);
    };
    if (l.ranges.size() == 1 && l.ranges[0].first == l.ranges[0].last)
        return "@" + range(l.ranges[0]);
    std::string s = "@[";
    for (size_t i = 0; i < l.ranges.size(); ++i) s += (i ? "," : "") + range(l.ranges[i]);
    return s + "]";
}

std::string text(const Operand& o)
{
    return std::visit(Overload{
        [](const Number& n)      { return text(n.value) + text(n.unit); },
        [](const Variable& v)    { return "$" + v.name; },
        [](const VehicleList& l) { return text(l); },
        [](const std::string& s) {
            std::string out = "\"";
            for (const char c : s) {
                if (c == '"' || c == '\\') out += '\\';
                out += c;
            }
            return out + "\"";
        },
    }, o.value);
}

std::string text(const std::optional<Offset>& o)
{
    return o ? std::string(" ") + text(o->direction) + " " + text(o->length) : std::string();
}

std::string text(const Goto& g)
{
    std::string s = "goto";
    std::visit(Overload{
        [](const std::monostate&) {},
        [&](const Compass& c)  { s += text(c.north_south) + text(c.east_west); },
        [&](const Body& b)     { s += text(b.nose_tail) + text(b.port_starboard); },
        [&](const Position& p) { s += " lat " + text(p.lat) + " lon " + text(p.lon); },
    }, g.to);
    if (g.vertical)
        s += (g.vertical->kind == Vertical::Kind::Alt  ? " alt "
              : g.vertical->kind == Vertical::Kind::Up ? " up " : " down ") +
             text(g.vertical->length);
    return s;
}

} // namespace

bool is_critical(const Action& action)
{
    return std::holds_alternative<Arm>(action) || std::holds_alternative<Disarm>(action) ||
           std::holds_alternative<Interlock>(action);
}

std::string to_string(const Action& action)
{
    return std::visit(Overload{
        [](const Arm&)            { return std::string("arm"); },
        [](const Disarm&)         { return std::string("disarm"); },
        [](const Interlock& i)    { return std::string(i.high ? "interlock high" : "interlock low"); },
        [](const Takeoff& t)      { return "takeoff " + text(t.height); },
        [](const Land&)           { return std::string("land"); },
        [](const ReturnToLaunch&) { return std::string("rtl"); },
        [](const SetMode& m)      { return "mode " + text(m.name); },
        [](const Goto& g)         { return text(g); },
        [](const Mission& m)      { return std::string(m.start ? "mission start" : "mission pause"); },
        [](const ParamGet& p)     { return "param get " + p.name; },
        [](const ParamSet& p)     { return "param set " + p.name + " " + text(p.value); },
        [](const Status&)         { return std::string("status"); },
    }, action);
}

std::string to_string(const Statement& statement)
{
    return std::visit(Overload{
        [](const Let& l)      { return "let " + l.name + " = " + text(l.value); },
        [](const Help& h)     { return h.topic.empty() ? std::string("help") : "help " + h.topic; },
        [](const Vars&)       { return std::string("vars"); },
        [](const Vehicles&)   { return std::string("vehicles"); },
        [](const VehicleCommand& c) {
            // A group's variable is written @$name here, and $name as a value.
            std::string target;
            if (c.target)
                target = (std::holds_alternative<Variable>(c.target->value) ? "@" : "") +
                         text(*c.target) + " ";
            return target + to_string(c.action);
        },
    }, statement.body);
}

} // namespace swash
