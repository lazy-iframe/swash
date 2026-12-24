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

#include "overload.hpp"
#include "swash/ast.hpp"

namespace swash {
namespace {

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
    case Unit::Minute:         return "min";
    case Unit::Percent:        return "%";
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
    if (l.ranges.size() == 1 && l.groups.empty() && l.ranges[0].first == l.ranges[0].last)
        return "@" + range(l.ranges[0]);
    if (l.ranges.empty() && l.groups.size() == 1) return "@" + l.groups[0];
    std::string s;
    for (const VehicleRange& r : l.ranges) s += "," + range(r);
    for (const std::string& g : l.groups)  s += "," + g;
    return "@[" + s.substr(1) + "]";
}

std::string quoted(const std::string& s)
{
    std::string out = "\"";
    for (const char c : s) {
        if (c == '"' || c == '\\') out += '\\';
        out += c;
    }
    return out + "\"";
}

// How tightly it holds together: a looser one inside a tighter one needs brackets.
int binding(const Operand& o)
{
    const Arithmetic* a = std::get_if<Arithmetic>(&o.value);
    if (!a) return 4;
    switch (a->op) {
    case Arithmetic::Op::Add: case Arithmetic::Op::Subtract:    return 1;
    case Arithmetic::Op::Multiply: case Arithmetic::Op::Divide: return 2;
    case Arithmetic::Op::Negate:                                return 3;
    }
    return 4;
}

// As it is written after "=", or in brackets.
std::string expression(const Operand& o)
{
    const auto part = [](const Operand& p, int at_least) {
        return binding(p) < at_least ? "(" + expression(p) + ")" : expression(p);
    };
    return std::visit(Overload{
        [](const Number& n)      { return text(n.value) + text(n.unit); },
        [](const std::string& s) { return quoted(s); },
        [](const Variable& v)    { return v.name; },
        [](const VehicleList& l) { return text(l); },
        [&](const Arithmetic& a) {
            const int own = binding(o);
            switch (a.op) {
            case Arithmetic::Op::Add:      return part(*a.left, own) + " + " + part(*a.right, own + 1);
            case Arithmetic::Op::Subtract: return part(*a.left, own) + " - " + part(*a.right, own + 1);
            case Arithmetic::Op::Multiply: return part(*a.left, own) + " * " + part(*a.right, own + 1);
            case Arithmetic::Op::Divide:   return part(*a.left, own) + " / " + part(*a.right, own + 1);
            case Arithmetic::Op::Negate:   break;
            }
            return "-" + part(*a.left, own);
        },
    }, o.value);
}

// As it is written among a command's words.
std::string text(const Operand& o)
{
    if (std::holds_alternative<Number>(o.value) || std::holds_alternative<Variable>(o.value))
        return expression(o);
    const Arithmetic* a = std::get_if<Arithmetic>(&o.value);
    if (a && a->op == Arithmetic::Op::Negate && std::holds_alternative<Variable>(a->left->value))
        return expression(o);
    return "(" + expression(o) + ")";
}

// A mode's name is text as it stands, so there it is a variable that needs brackets.
std::string mode_text(const Operand& o)
{
    const std::string* s = std::get_if<std::string>(&o.value);
    return s ? quoted(*s) : "(" + expression(o) + ")";
}

std::string text(const std::optional<Offset>& o)
{
    return o ? std::string(" ") + text(o->direction) + " " + text(o->length) : std::string();
}

std::string text(const Report& r)
{
    switch (r.what) {
    case Report::What::Status:   return "report status";
    case Report::What::Alt:      return "report alt";
    case Report::What::Heading:  return "report heading";
    case Report::What::Speed:    return "report speed";
    case Report::What::Battery:  return "report battery";
    case Report::What::Mode:     return "report mode";
    case Report::What::Position: return "report position";
    case Report::What::Armed:    return "report armed";
    case Report::What::Param:    return "report param " + r.param;
    }
    return "";
}

std::string text(const Goto& g)
{
    std::string s = "goto";
    std::visit(Overload{
        [](const std::monostate&) {},
        [&](const Compass& c)  { s += text(c.north_south) + text(c.east_west); },
        [&](const Body& b) {
            if (b.surge) s += " surge " + text(*b.surge);
            if (b.sway)  s += " sway " + text(*b.sway);
        },
        [&](const Position& p) { s += " lat " + text(p.lat) + " lon " + text(p.lon); },
    }, g.to);
    if (g.vertical) {
        switch (g.vertical->kind) {
        case Vertical::Kind::Alt:   s += " alt ";   break;
        case Vertical::Kind::Up:    s += " up ";    break;
        case Vertical::Kind::Down:  s += " down ";  break;
        case Vertical::Kind::Heave: s += " heave "; break;
        }
        s += text(g.vertical->length);
    }
    return s;
}

std::string text(const Wait& w)
{
    const std::string time = w.time ? text(*w.time) : std::string();
    if (!w.until) return "wait " + time;
    return "wait until " + to_string(*w.until) + (time.empty() ? "" : " for " + time);
}

} // namespace

std::string to_string(const Condition& c)
{
    const char* word = "";
    switch (c.what) {
    case Condition::What::Armed:   return c.negated ? "not armed" : "armed";
    case Condition::What::Mode:    return (c.negated ? "not mode " : "mode ") + mode_text(c.value);
    case Condition::What::Alt:     word = "alt";     break;
    case Condition::What::Heading: word = "heading"; break;
    case Condition::What::Speed:   word = "speed";   break;
    case Condition::What::Battery: word = "battery"; break;
    }
    const char* sign = "";
    switch (c.compare) {
    case Condition::Compare::Less:         sign = " < ";  break;
    case Condition::Compare::LessEqual:    sign = " <= "; break;
    case Condition::Compare::Greater:      sign = " > ";  break;
    case Condition::Compare::GreaterEqual: sign = " >= "; break;
    }
    return word + std::string(sign) + text(c.value);
}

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
        [](const SetMode& m)      { return "mode " + mode_text(m.name); },
        [](const Goto& g)         { return text(g); },
        [](const Mission& m)      { return std::string(m.start ? "mission start" : "mission pause"); },
        [](const ParamSet& p)     { return "param set " + p.name + " " + text(p.value); },
        [](const Report& r)       { return text(r); },
        [](const Wait& w)         { return text(w); },
    }, action);
}

std::string to_string(const Statement& statement)
{
    return std::visit(Overload{
        [](const Assignment& a) { return a.name + " = " + expression(a.value); },
        [](const Help& h)     { return h.topic.empty() ? std::string("help") : "help " + h.topic; },
        [](const Vars&)       { return std::string("report vars"); },
        [](const Vehicles&)   { return std::string("report vehicles"); },
        [](const VehicleCommand& c) {
            return (c.target ? expression(*c.target) + " " : std::string()) + to_string(c.action);
        },
        [](const Block& b) {
            std::string s = expression(b.target) + " { ";
            for (size_t i = 0; i < b.commands.size(); ++i)
                s += (i ? "; " : "") + to_string(b.commands[i].action);
            return s + " }";
        },
    }, statement.body);
}

} // namespace swash
