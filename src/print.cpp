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

constexpr int COMPARISON = 4;

// How tightly it holds together: a looser one inside a tighter one needs brackets.
int binding(const Operand& o)
{
    using Op = Operation::Op;
    const Operation* a = std::get_if<Operation>(&o.value);
    if (!a) return 8;
    switch (a->op) {
    case Op::Or:                                          return 1;
    case Op::And:                                         return 2;
    case Op::Not:                                         return 3;
    case Op::Equal: case Op::NotEqual:
    case Op::Less: case Op::LessEqual:
    case Op::Greater: case Op::GreaterEqual:              return COMPARISON;
    case Op::Add: case Op::Subtract:                      return 5;
    case Op::Multiply: case Op::Divide:                   return 6;
    case Op::Negate:                                      return 7;
    }
    return 8;
}

const char* text(Operation::Op op)
{
    using Op = Operation::Op;
    switch (op) {
    case Op::Add:          return " + ";
    case Op::Subtract:     return " - ";
    case Op::Multiply:     return " * ";
    case Op::Divide:       return " / ";
    case Op::Equal:        return " == ";
    case Op::NotEqual:     return " != ";
    case Op::Less:         return " < ";
    case Op::LessEqual:    return " <= ";
    case Op::Greater:      return " > ";
    case Op::GreaterEqual: return " >= ";
    case Op::Negate:       return "-";
    case Op::Not:          return "not ";
    case Op::And:          return " and ";
    case Op::Or:           return " or ";
    }
    return "";
}

std::string mode_text(const Operand& o);

// As it is written after "=", or in brackets.
std::string expression(const Operand& o)
{
    const auto part = [](const Operand& p, int at_least) {
        return binding(p) < at_least ? "(" + expression(p) + ")" : expression(p);
    };
    return std::visit(Overload{
        [](const Number& n)      { return text(n.value) + text(n.unit); },
        [](const Boolean& b)     { return std::string(b.value ? "true" : "false"); },
        [](const std::string& s) { return quoted(s); },
        [](const Variable& v)    { return v.name; },
        [](const VehicleList& l) { return text(l); },
        [](const Reading& r) {
            if (r.of) return expression(*r.of) + " " + expression({ Reading{ r.what, r.mode, {} }, {} });
            switch (r.what) {
            case Reading::What::Alt:     return std::string("alt");
            case Reading::What::Heading: return std::string("heading");
            case Reading::What::Speed:   return std::string("speed");
            case Reading::What::Battery: return std::string("battery");
            case Reading::What::Armed:   return std::string("armed");
            case Reading::What::Arrived: return std::string("arrived");
            case Reading::What::Mode:    return "mode " + mode_text(*r.mode);
            }
            return std::string();
        },
        [&](const Operation& a) {
            const int own = binding(o);
            if (!a.right) return text(a.op) + part(*a.left, own);
            // A comparison does not go on into another, on either side.
            return part(*a.left, own == COMPARISON ? own + 1 : own) + text(a.op) + part(*a.right, own + 1);
        },
    }, o.value);
}

// As it is written among a command's words.
std::string text(const Operand& o)
{
    if (std::holds_alternative<Number>(o.value) || std::holds_alternative<Variable>(o.value))
        return expression(o);
    const Operation* a = std::get_if<Operation>(&o.value);
    if (a && a->op == Operation::Op::Negate && std::holds_alternative<Variable>(a->left->value))
        return expression(o);
    return "(" + expression(o) + ")";
}

// A mode's name is text as it stands, so there it is a variable that needs brackets.
std::string mode_text(const Operand& o)
{
    const std::string* s = std::get_if<std::string>(&o.value);
    return s ? quoted(*s) : "(" + expression(o) + ")";
}

// By itself. One that would start with mode, which is the command, or with vehicles, which
// would then be for all of it, goes in brackets.
std::string statement_text(const Operand& o)
{
    const Operand* first = &o;
    while (const Operation* a = std::get_if<Operation>(&first->value)) {
        if (!a->right) break;
        first = a->left.get();
    }
    const Reading* r = std::get_if<Reading>(&first->value);
    const bool     brackets = std::holds_alternative<VehicleList>(first->value) || (r && (r->mode || r->of));
    return brackets ? "(" + expression(o) + ")" : expression(o);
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

std::string text(const std::vector<Command>& commands)
{
    std::string s;
    for (const Command& c : commands) s += (s.empty() ? "" : "; ") + to_string(c.action);
    return "{ " + s + " }";
}

std::string text(const If& f)
{
    std::string s = "if " + expression(f.condition) + " " + text(f.then->list);
    if (!f.otherwise) return s;
    const std::vector<Command>& other = f.otherwise->list;
    const bool chained = other.size() == 1 && std::holds_alternative<If>(other[0].action);
    return s + " else " + (chained ? to_string(other[0].action) : text(other));
}

std::string text(const Repeat& r)
{
    return "repeat " + text(r.count) + (r.condition ? " while " + expression(*r.condition) : "") + " " + text(r.body->list);
}

} // namespace

std::string to_string(const Operand& o) { return expression(o); }

bool is_critical(const Action& action)
{
    const auto any = [](const std::shared_ptr<const Commands>& side) {
        if (side)
            for (const Command& c : side->list)
                if (is_critical(c.action)) return true;
        return false;
    };
    if (const If* f = std::get_if<If>(&action))         return any(f->then) || any(f->otherwise);
    if (const Repeat* r = std::get_if<Repeat>(&action)) return any(r->body);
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
        [](const Evaluate& e)     { return statement_text(e.value); },
        [](const If& f)           { return text(f); },
        [](const Repeat& r)       { return text(r); },
    }, action);
}

std::string to_string(const Statement& statement)
{
    return std::visit(Overload{
        [](const Assignment& a) { return a.name + " = " + expression(a.value); },
        [](const Help& h)     { return h.topic.empty() ? std::string("help") : "help " + h.topic; },
        [](const Vars&)       { return std::string("report vars"); },
        [](const Vehicles&)   { return std::string("report vehicles"); },
        [](const ScriptList&) { return std::string("script list"); },
        [](const ScriptUse& u) {
            const char* const what = u.what == ScriptUse::What::Run ? "run " : u.what == ScriptUse::What::Check ? "check " : "show ";
            return std::string("script ") + what + quoted(u.name);
        },
        [](const VehicleCommand& c) {
            return (c.target ? expression(*c.target) + " " : std::string()) + to_string(c.action);
        },
        [](const Block& b) {
            return expression(b.target) + " " + text(b.commands);
        },
    }, statement.body);
}

} // namespace swash
