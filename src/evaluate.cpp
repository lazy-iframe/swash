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

#include "evaluate.hpp"

#include <algorithm>
#include <cmath>
#include <optional>

#include "overload.hpp"

namespace swash {
namespace {

using Op = Operation::Op;

// Half of the last digit a report gives. A reading is never exactly anything.
double precision(Unit u) { return u == Unit::Metre || u == Unit::MetrePerSecond ? 0.05 : 0.5; }

bool compare(Op op, const Result& l, const Result& r, Span at)
{
    const auto cannot = [&](const char* more) {
        return Failure{ at, std::string("Cannot compare ") + kind_of(l.value) + " and " + kind_of(r.value) + more };
    };

    const Number *ln = std::get_if<Number>(&l.value), *rn = std::get_if<Number>(&r.value);
    if (ln && rn) {
        Number a = *ln, b = *rn;
        // Next to a height, as in a command, a bare number is in metres.
        if (l.reported && !r.reported && is_length(a.unit) && b.unit == Unit::None) b.unit = Unit::Metre;
        if (r.reported && !l.reported && is_length(b.unit) && a.unit == Unit::None) a.unit = Unit::Metre;
        const bool reported = l.reported || r.reported;
        if (a.unit != b.unit || reported) { a = standard(a); b = standard(b); }
        if (a.unit != b.unit)
            throw cannot(a.unit == Unit::None || b.unit == Unit::None ? ". Give both a unit" : "");

        // 0.1 + 0.2 is 0.3 to whoever typed it, though not to the last bit.
        const double slack = std::max(1e-12, 1e-9 * std::max(std::fabs(a.value), std::fabs(b.value)));
        const bool   same  = a.value == b.value || std::fabs(a.value - b.value) <= slack;
        if (op == Op::Equal || op == Op::NotEqual) {
            bool equal = same;
            if (reported && a.unit != Unit::None) {
                double off = std::fabs(a.value - b.value);
                if (a.unit == Unit::Degree) off = std::fabs(std::remainder(off, 360.0));   // 359.8 is 0
                equal = off <= precision(a.unit);
            }
            return equal == (op == Op::Equal);
        }
        switch (op) {
        case Op::Less:      return !same && a.value < b.value;
        case Op::LessEqual: return same || a.value < b.value;
        case Op::Greater:   return !same && a.value > b.value;
        default:            return same || a.value > b.value;
        }
    }

    std::optional<bool> same;
    if (l.value.index() == r.value.index()) {
        if (const Boolean* b = std::get_if<Boolean>(&l.value))
            same = b->value == std::get<Boolean>(r.value).value;
        else if (const std::string* s = std::get_if<std::string>(&l.value))
            same = *s == std::get<std::string>(r.value);
    }
    if (!same) throw cannot("");
    if (op != Op::Equal && op != Op::NotEqual)
        throw Failure{ at, std::string("Only numbers have an order. Compare ") + kind_of(l.value) + " with == or !=" };
    return *same == (op == Op::Equal);
}

// 0 is false, whatever its unit, and any other number true.
bool truth(const Result& r, Span at)
{
    if (const Boolean* b = std::get_if<Boolean>(&r.value)) return b->value;
    if (const Number* n = std::get_if<Number>(&r.value))   return n->value != 0.0;
    throw Failure{ at, std::string("not works on true, false and numbers, not on ") + kind_of(r.value) };
}

// Only true and false, or "heading == 90deg or 180deg" would always be so.
bool side(const Result& r, Op op, Span at)
{
    if (const Boolean* b = std::get_if<Boolean>(&r.value)) return b->value;
    throw Failure{ at, std::string(op == Op::And ? "and" : "or") + " goes between things that are true or false, not " +
                       kind_of(r.value) + ". Write each comparison out, such as alt > 5m and alt < 9m" };
}

Number number_of(const Result& r, Span at)
{
    if (const Number* n = std::get_if<Number>(&r.value)) return *n;
    throw Failure{ at, std::string("Arithmetic works on numbers, not on ") + kind_of(r.value) };
}

Number calculate(const Operation& a, const Result& left, const Result& right, Span at)
{
    Number l = number_of(left, a.left->at);
    Number r = number_of(right, a.right->at);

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
        if (right.known && r.value == 0.0) throw Failure{ a.right->at, "This is a division by zero" };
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
    if (!left.known || !right.known) return { 0.0, out.unit };
    if (!std::isfinite(out.value)) throw Failure{ at, "The result is too large" };
    return out;
}

} // namespace

const char* kind_of(const Value& v)
{
    if (std::holds_alternative<std::string>(v)) return "text";
    if (std::holds_alternative<Boolean>(v))     return "true or false";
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

bool is_length(Unit u) { return u == Unit::Metre || u == Unit::Kilometre || u == Unit::Foot; }

Number standard(Number n)
{
    if (n.unit == Unit::Kilometre) return { n.value * 1000.0, Unit::Metre };
    if (n.unit == Unit::Minute)    return { n.value * 60.0, Unit::Second };
    if (n.unit == Unit::Foot)      return { n.value * 0.3048, Unit::Metre };
    return n;
}

Result unknown(const Reading& r)
{
    Value v = Boolean{};
    switch (r.what) {
    case Reading::What::Alt:     v = Number{ 0.0, Unit::Metre };          break;
    case Reading::What::Speed:   v = Number{ 0.0, Unit::MetrePerSecond }; break;
    case Reading::What::Heading: v = Number{ 0.0, Unit::Degree };         break;
    case Reading::What::Battery: v = Number{ 0.0, Unit::Percent };        break;
    case Reading::What::Armed:
    case Reading::What::Arrived:
    case Reading::What::Mode:    break;
    }
    return { std::move(v), false, true };
}

Result evaluate(const Operand& o, const Readout& read)
{
    if (const Reading* r = std::get_if<Reading>(&o.value)) return read(*r);
    const Operation* a = std::get_if<Operation>(&o.value);
    if (!a) return { o.value };

    const Result l = evaluate(*a->left, read);
    if (a->op == Op::Not) return { Boolean{ !truth(l, a->left->at) }, l.known, l.reported };
    if (a->op == Op::Negate) {
        const Number n = number_of(l, a->left->at);
        return { Number{ -n.value, n.unit }, l.known, l.reported };
    }
    if (a->op == Op::And || a->op == Op::Or) {
        // One side can settle it, whatever the other is and even if that is not known.
        const bool settles = a->op == Op::Or;
        const bool left    = side(l, a->op, a->left->at);
        const bool settled = l.known && left == settles;
        // Then the right is only looked at for mistakes: alt > 0m and 5m / alt > 1
        const Result r     = evaluate(*a->right, settled ? Readout(unknown) : read);
        const bool   right = side(r, a->op, a->right->at);
        const bool   reported = l.reported || r.reported;
        if (settled || (r.known && right == settles)) return { Boolean{ settles }, true, reported };
        return { Boolean{ !settles }, l.known && r.known, reported };
    }
    const Result r = evaluate(*a->right, read);
    Result       out{ Boolean{}, l.known && r.known, l.reported || r.reported };
    switch (a->op) {
    case Op::Add: case Op::Subtract: case Op::Multiply: case Op::Divide:
        out.value = calculate(*a, l, r, o.at);
        break;
    default:
        out.value = Boolean{ compare(a->op, l, r, o.at) };
    }
    return out;
}

void for_each_reading(const Operand& o, const std::function<void(const Reading&)>& f)
{
    if (const Reading* r = std::get_if<Reading>(&o.value)) f(*r);
    if (const Operation* a = std::get_if<Operation>(&o.value)) {
        for_each_reading(*a->left, f);
        if (a->right) for_each_reading(*a->right, f);
    }
}

bool has_reading(const Operand& o)
{
    bool found = false;
    for_each_reading(o, [&](const Reading&) { found = true; });
    return found;
}

std::optional<uint32_t> vehicle_of(const Reading& r)
{
    const VehicleList* l = r.of ? std::get_if<VehicleList>(&r.of->value) : nullptr;
    if (!l || l->ranges.empty()) return std::nullopt;
    return l->ranges[0].first;
}

std::vector<std::string> modes_named(const Operand& o)
{
    std::vector<std::string> out;
    for_each_reading(o, [&](const Reading& r) {
        if (const std::string* s = r.mode ? std::get_if<std::string>(&r.mode->value) : nullptr) out.push_back(*s);
    });
    return out;
}

} // namespace swash
