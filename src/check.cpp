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
#include <iterator>
#include <set>
#include <utility>

#include "evaluate.hpp"
#include "help.hpp"
#include "locate.hpp"
#include "overload.hpp"

namespace swash {
namespace {

using Targets = std::vector<uint32_t>;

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
            [&](const ScriptList& l) {
                if (!host_.scripts) throw Failure{ s.at, "There are no scripts here" };
                out.push_back(l);
            },
            // One by itself never gets here: the session runs what is in it instead.
            [&](const ScriptUse& u) {
                const char* const what = u.what == ScriptUse::What::Run ? "run" : u.what == ScriptUse::What::Check ? "check" : "show";
                throw Failure{ s.at, std::string("script ") + what + " goes on a line by itself, and not in a script" };
            },
            [&](const VehicleCommand& c) {
                Targets to;
                if (c.target) to = targets(*c.target);
                out.push_back(act(to, c.target, c.action, s.at));
            },
            [&](const Block& b) {
                const Targets to = targets(b.target);
                for (const Command& c : b.commands) out.push_back(act(to, b.target, c.action, c.at));
            },
        }, s.body);
    }

    // Goes on after a mistake, for more of them.
    void past_mistake()
    {
        in_if_     = {};
        in_repeat_ = false;
        mistaken_  = true;
    }

    struct Warning { Span at; std::string message; };
    const std::vector<Warning>& warnings() const { return warnings_; }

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

    // With variables and named groups filled in, and worked out as far as it can be before
    // the vehicle's readings are looked at.
    Operand resolve(const Operand& o) const
    {
        return { std::visit(Overload{
            [&](const Variable& v)    { return variable(v.name, o.at); },
            [&](const VehicleList& l) { return Value(vehicles(l, o.at)); },
            [&](const Reading& r) {
                Reading done{ r.what, {}, {} };
                if (r.mode) done.mode = std::make_shared<const Operand>(mode_name(*r.mode));
                if (r.of)   done.of   = std::make_shared<const Operand>(value(*r.of));
                return Value(done);
            },
            [&](const Operation& a) {
                Operation done{ a.op, std::make_shared<const Operand>(resolve(*a.left)), {} };
                if (a.right) done.right = std::make_shared<const Operand>(resolve(*a.right));
                const Operand all{ done, o.at };
                if (has_reading(all)) {
                    possible(done);
                    return all.value;
                }
                return evaluate(all, unknown).value;
            },
            [](const auto& known)     { return Value(known); },
        }, o.value), o.at };
    }

    // Worked out completely.
    Operand value(const Operand& o) const
    {
        Operand out = resolve(o);
        if (has_reading(out))
            throw Failure{ o.at, "What a vehicle reports changes, so it can be shown or waited for, "
                                 "but not used here" };
        return out;
    }

    // A percentage or a heading compared with what it can never be: that wait has no end.
    static void possible(const Operation& a)
    {
        using Op = Operation::Op;
        if (a.op == Op::Not || a.op == Op::Negate || a.op == Op::Add || a.op == Op::Subtract ||
            a.op == Op::Multiply || a.op == Op::Divide || a.op == Op::And || a.op == Op::Or)
            return;
        const auto check = [](const Operand& reading, const Operand& with) {
            const Reading* r = std::get_if<Reading>(&reading.value);
            const Number*  n = std::get_if<Number>(&with.value);
            if (!r || !n) return;
            const double limit = r->what == Reading::What::Battery && n->unit == Unit::Percent ? 100.0
                               : r->what == Reading::What::Heading && n->unit == Unit::Degree  ? 360.0 : 0.0;
            if (limit > 0.0 && (n->value < 0.0 || n->value > limit))
                throw Failure{ with.at, "This is always from 0 to " + std::to_string((int)limit) };
        };
        check(*a.left, *a.right);
        check(*a.right, *a.left);
    }

    // @team alt > alt: the prefix is for both, so each vehicle is compared with itself.
    // Another one was probably meant. For after address(), when the same vehicle is written the same way.
    void warn_of_itself(const Operand& o)
    {
        using Op = Operation::Op;
        const Operation* a = std::get_if<Operation>(&o.value);
        if (!a) return;
        warn_of_itself(*a->left);
        if (!a->right) return;
        warn_of_itself(*a->right);
        const bool compares = a->op == Op::Equal || a->op == Op::NotEqual || a->op == Op::Less ||
                              a->op == Op::LessEqual || a->op == Op::Greater || a->op == Op::GreaterEqual;
        if (compares && has_reading(*a->left) && to_string(*a->left) == to_string(*a->right))
            warnings_.push_back({ a->right->at, "both sides are \"" + to_string(*a->left) +
                                                "\" of the same vehicle. If another is meant, add its prefix" });
    }

    // Whether the host can say what is asked for, of each vehicle it is asked of.
    void readable(const Operand& o, const Targets& vehicles, Span at)
    {
        warn_of_itself(o);
        for_each_reading(o, [&](const Reading& r) {
            const bool arrived = r.what == Reading::What::Arrived;
            if (r.what == Reading::What::Mode ? !host_.in_mode : !host_.readings || (arrived && !host_.pose))
                throw Failure{ at, "\"" + to_string(o) + "\" is not supported here" };
            const std::optional<uint32_t> one  = vehicle_of(r);
            const Wait                    asks{ Operand{ Reading{ r.what, r.mode, {} }, {} }, {} };
            Targets asked = vehicles;
            if (one) asked.assign(1, *one);
            for (const uint32_t v : asked) {
                if (arrived && !going_.count(v) && !mistaken_)
                    throw Failure{ at, "\"arrived\" is about a goto. Vehicle " + std::to_string(v) + " needs one "
                                       "earlier on the line, with no takeoff, land, rtl, mode or mission after it" };
                possible_for(v, asks, modes_named(*asks.until), at);
            }
        });
    }

    // ── Whose readings ────────────────────────────────────────────────────────

    // The readings of an expression, in the order they are written.
    static void readings(Operand& o, std::vector<Operand*>& out)
    {
        if (std::holds_alternative<Reading>(o.value)) out.push_back(&o);
        Operation* a = std::get_if<Operation>(&o.value);
        if (!a) return;
        // Of its own, to be written to.
        const auto own = [&](std::shared_ptr<const Operand>& p) {
            const auto copy = std::make_shared<Operand>(*p);
            p = copy;
            readings(*copy, out);
        };
        own(a->left);
        if (a->right) own(a->right);
    }

    // Settles which vehicles an expression is worked out for. Vehicles in front of the statement,
    // or the only ones named in it, are for all of it. Where different ones are named, each
    // reading has to say whose it is: only the first may go by the front of the statement.
    // After this a reading has one vehicle in front of it, or none. `acts`: the vehicles in front
    // are to do something as well, so the expression need not be about them.
    Targets address(Operand& o, const Targets& front, const std::optional<Operand>& front_as, Span at,
                    bool acts = false)
    {
        std::vector<Operand*> all;
        readings(o, all);

        struct Named { Operand* reading; Targets vehicles; };
        std::vector<Named> named;
        for (Operand* r : all) {
            const Reading& reading = std::get<Reading>(r->value);
            named.push_back({ r, reading.of ? targets(*reading.of) : Targets{} });
        }
        const Targets* first    = front.empty() ? nullptr : &front;
        std::string      first_as = front.empty() ? "" : to_string(value(*front_as));
        bool             several  = false;
        for (const Named& n : named) {
            if (n.vehicles.empty()) continue;
            if (first && n.vehicles != *first) several = true;
            if (!first) {
                first    = &n.vehicles;
                first_as = to_string(*std::get<Reading>(n.reading->value).of);
            }
        }
        const auto bare = [](const Named& n) {
            Reading& r = std::get<Reading>(n.reading->value);
            r.of = nullptr;
        };
        const auto ambiguous = [&](const Named& n) {
            const std::string name = to_string(*n.reading);
            return Failure{ n.reading->at, "Ambiguous statement: add a prefix before \"" + name + "\", such as " +
                                           (first->size() == 1 ? first_as : "@" + std::to_string(first->front())) +
                                           " " + name };
        };
        const auto too_many = [&](const Named& n) {
            return Failure{ n.reading->at, "Invalid comparison: \"" + to_string(*n.reading) + "\" is " +
                                           std::to_string(n.vehicles.size()) + " values, and only one can go here" };
        };

        if (!first) return targets(at);
        if (!several) {
            bool seen = !front.empty();
            for (size_t i = 0; i < named.size(); ++i) {
                const Named& n = named[i];
                if (!n.vehicles.empty()) {
                    seen = true;
                } else if (!seen) {
                    // alt > @2 alt: not vehicle 2 with itself.
                    for (const Named& later : named)
                        if (later.vehicles.size() > 1) throw too_many(later);
                    throw Failure{ n.reading->at, "Ambiguous statement: add a prefix before \"" + to_string(*n.reading) + "\"" };
                } else if (front.empty()) {
                    const std::string name = to_string(*n.reading);
                    if (warned_.insert({ at.begin, name }).second)
                        warnings_.push_back({ n.reading->at, "\"" + name + "\" has no prefix, so " + first_as + " is assumed" });
                }
            }
            const Targets out = *first;
            for (const Named& n : named) bare(n);
            return out;
        }

        // What an expression starts with has the front of the statement straight before it.
        const Operand* start = &o;
        while (const Operation* a = std::get_if<Operation>(&start->value)) start = a->left.get();
        bool front_used = front.empty() || acts;
        for (const Named& n : named) {
            if (n.vehicles.empty()) {
                if (front.empty() || n.reading != start) throw ambiguous(n);
                front_used = true;
            } else if (n.vehicles == front) {
                front_used = true;
                bare(n);
            } else if (n.vehicles.size() > 1) {
                throw too_many(n);
            }
        }
        if (!front_used) throw Failure{ front_as->at, "Nothing here is about " + first_as };
        const Targets out = *first;
        for (const Named& n : named) {   // @team, of one vehicle, by its number
            Reading& r = std::get<Reading>(n.reading->value);
            if (r.of) r.of = std::make_shared<const Operand>(
                Operand{ VehicleList{ false, { { n.vehicles[0], n.vehicles[0] } }, {} }, r.of->at });
        }
        return out;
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

    static void ranges_ordered(const VehicleList& l, Span at)
    {
        for (const VehicleRange& r : l.ranges)
            if (r.last < r.first)
                throw Failure{ at, "The range " + std::to_string(r.first) + "-" +
                                   std::to_string(r.last) + " runs backwards" };
    }

    // ── Vehicles ──────────────────────────────────────────────────────────────

    // The one on screen.
    Targets targets(Span statement) const
    {
        const std::optional<uint32_t> v = host_.selected ? host_.selected() : std::nullopt;
        if (!v || !connected_.count(*v))
            throw Failure{ statement, "No vehicle is selected. Name one, such as @2" };
        return { *v };
    }

    Targets targets(const Operand& target) const
    {
        const Value        v = value(target).value;
        const VehicleList* l = &std::get<VehicleList>(v);
        if (l->all) {
            if (connected_.empty()) throw Failure{ target.at, "No vehicle is connected" };
            return { connected_.begin(), connected_.end() };
        }

        std::set<uint32_t> out;
        for (const VehicleRange& r : l->ranges) {
            // Along the connected ones, so that a range costs no more than they do.
            auto it = connected_.lower_bound(r.first);
            for (uint64_t want = r.first; want <= r.last; ++want, ++it) {
                if (it == connected_.end() || *it != want)
                    throw Failure{ target.at, "Vehicle " + std::to_string(want) +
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

    // `front` is empty if no vehicles are named in front.
    Step act(const Targets& front, const std::optional<Operand>& front_as, const Action& action, Span at)
    {
        if (const Evaluate* e = std::get_if<Evaluate>(&action)) return show(front, front_as, *e, at);
        if (const If* f = std::get_if<If>(&action))             return branch(front, front_as, *f, at);
        if (const Repeat* r = std::get_if<Repeat>(&action))     return loop(front, front_as, *r, at);
        return command(front, front_as, action, at);
    }

    // Whom an `if` or `repeat` is for, if no vehicles are in front of it.
    Targets on_screen(const std::optional<Operand>& condition, std::optional<Operand>& front_as,
                      const std::string& word, Span at) const
    {
        // Not a matter to guess at, with commands to send.
        if (condition)
            for_each_reading(*condition, [&](const Reading& r) {
                if (r.of)
                    throw Failure{ at, "Say which vehicles this is for, in front of the " + word + ", such as " +
                                       to_string(*r.of) + " " + word + " ..." };
            });
        const Targets out = targets(at);
        front_as = Operand{ VehicleList{ false, { { out[0], out[0] } }, {} }, at };
        return out;
    }

    Loop loop(const Targets& front, std::optional<Operand> front_as, const Repeat& r, Span at)
    {
        if (in_repeat_) throw Failure{ at, "A repeat cannot go inside another" };
        const double count = number(plain(r.count));
        if (count != std::floor(count) || count < 1.0 || count > REPEAT_LIMIT)
            throw Failure{ r.count.at, "repeat takes a whole number from 1 to " + std::to_string(REPEAT_LIMIT) };

        Loop out{ (int)count, 0, {}, front, {} };
        if (r.condition) out.condition = resolve(*r.condition);
        if (front.empty()) out.vehicles = on_screen(out.condition, front_as, "repeat", at);

        const auto pass = [&] {
            if (r.condition) {
                Operand c = resolve(*r.condition);
                if (has_reading(c)) {
                    address(c, out.vehicles, front_as, at, true);
                    readable(c, out.vehicles, at);
                }
                const Result kind = evaluate(c, unknown);
                if (kind.known)
                    throw Failure{ r.condition->at, "This never changes. Repeat while something the vehicle reports is so, "
                                                    "such as battery > 30%" };
                condition(kind, "A repeat while", r.condition->at);
                out.condition = std::move(c);
            }
            Steps steps;
            for (const Command& c : r.body->list) steps.list.push_back(act(out.vehicles, front_as, c.action, c.at));
            return std::make_shared<const Steps>(std::move(steps));
        };
        const std::set<uint32_t> before = going_;
        in_repeat_ = true;
        ++in_if_;
        out.body = pass();
        // Again from where that leaves off: a goto from before the repeat may be over by then.
        // Later passes start as the second does.
        if (out.count > 1) {
            const size_t warned = warnings_.size();
            try {
                pass();
            } catch (Failure& f) {
                f.message = "The second time round: " + f.message;
                throw;
            }
            warnings_.erase(warnings_.begin() + (std::ptrdiff_t)warned, warnings_.end());
        }
        --in_if_;
        in_repeat_ = false;
        if (r.condition) keep_going(before);   // there may have been no pass at all
        return out;
    }

    // Leaves on a goto only those that are in `others` as well.
    void keep_going(const std::set<uint32_t>& others)
    {
        for (auto it = going_.begin(); it != going_.end();) it = others.count(*it) ? std::next(it) : going_.erase(it);
    }

    Branch branch(const Targets& front, std::optional<Operand> front_as, const If& f, Span at)
    {
        Branch out{ resolve(f.condition), front, {}, {} };
        if (front.empty()) out.vehicles = on_screen(out.condition, front_as, "if", at);
        if (has_reading(out.condition)) {
            address(out.condition, out.vehicles, front_as, at, true);
            readable(out.condition, out.vehicles, at);
        }
        condition(evaluate(out.condition, unknown), "An if", f.condition.at);

        const auto side = [&](const std::shared_ptr<const Commands>& commands) {
            Steps steps;
            if (commands)
                for (const Command& c : commands->list) steps.list.push_back(act(out.vehicles, front_as, c.action, c.at));
            return std::make_shared<const Steps>(std::move(steps));
        };
        // After it, only those on a goto whichever way it went.
        const std::set<uint32_t> before = going_;
        ++in_if_;
        out.then = side(f.then);
        const std::set<uint32_t> then = std::exchange(going_, before);
        out.otherwise = side(f.otherwise);
        --in_if_;
        keep_going(then);
        return out;
    }

    static void condition(const Result& r, const char* what, Span at)
    {
        if (!std::holds_alternative<Boolean>(r.value))
            throw Failure{ at, std::string(what) + " needs something true or false, such as alt > 9m, not " + kind_of(r.value) };
    }

    Show show(const Targets& front, const std::optional<Operand>& front_as, const Evaluate& e, Span at)
    {
        const Variable* v = std::get_if<Variable>(&e.value.value);
        if (v && !vars_.count(v->name))
            throw Failure{ at, "\"" + v->name + "\" is not a command, and nothing called that has been set" };
        Show out{ resolve(e.value), {} };
        if (has_reading(out.value)) {
            out.vehicles = address(out.value, front, front_as, at);
            readable(out.value, out.vehicles, at);
        } else if (!front.empty() && !in_if_) {
            throw Failure{ at, "Nothing here is about a vehicle, so it takes no prefix" };
        }
        evaluate(out.value, unknown);   // for mistakes in it
        return out;
    }

    Send command(const Targets& front, const std::optional<Operand>& front_as, const Action& action, Span at)
    {
        Send        out{ front, action };
        const Wait* waits = std::get_if<Wait>(&action);
        // Time passes without a vehicle, and `until` may name its own.
        if (front.empty() && !waits) out.vehicles = targets(at);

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
            [&](Wait& w)         { wait(w, out.vehicles, front_as, at); },
            [](Evaluate&)        {},   // see show()
            [](If&)              {},   // and branch()
            [](Repeat&)          {},   // and loop()
        }, out.action);

        if (is_critical(out.action) && in_repeat_)
            throw Failure{ at, "\"" + to_string(out.action) + "\" cannot be repeated, being asked about only once. "
                               "Put it outside the repeat" };
        if (is_critical(out.action) && !host_.confirm)
            throw Failure{ at, "\"" + to_string(out.action) + "\" has to be confirmed, "
                               "and there is no way to do that here" };
        if (!waits || !waits->until) {   // seen to by readable()
            // `mode m` is the mode called m, whatever the variable m holds.
            const SetMode*     m    = std::get_if<SetMode>(&action);
            const std::string* name = m ? std::get_if<std::string>(&m->name.value) : nullptr;
            for (const uint32_t v : out.vehicles)
                possible_for(v, out.action, name ? std::vector<std::string>{ *name } : std::vector<std::string>{}, at);
        }
        follow(out);
        return out;
    }

    // Which vehicles are on their way to a goto, once this has been sent.
    void follow(const Send& s)
    {
        const Action& a = s.action;
        if (std::holds_alternative<Goto>(a)) {
            going_.insert(s.vehicles.begin(), s.vehicles.end());
        } else if (std::holds_alternative<Takeoff>(a) || std::holds_alternative<Land>(a) ||
                   std::holds_alternative<ReturnToLaunch>(a) || std::holds_alternative<SetMode>(a) ||
                   std::holds_alternative<Mission>(a)) {
            for (const uint32_t v : s.vehicles) going_.erase(v);
        }
    }

    // Whether this vehicle can ever do it. `modes` are those named in it.
    void possible_for(uint32_t v, const Action& action, const std::vector<std::string>& modes, Span at) const
    {
        std::string why = host_.unsupported ? host_.unsupported(v, action) : std::string();
        if (why.empty()) return;
        for (const std::string& name : modes)
            if (vars_.count(name)) {
                why += ". For the variable, write mode (" + name + ")";
                break;
            }
        throw Failure{ at, "[vehicle " + std::to_string(v) + "] " + why };
    }

    Operand mode_name(const Operand& o) const
    {
        Operand out = value(o);
        if (!std::holds_alternative<std::string>(out.value))
            throw Failure{ o.at, std::string("A mode's name is needed here, not ") + kind_of(out.value) };
        return out;
    }

    void wait(Wait& w, Targets& vehicles, const std::optional<Operand>& front_as, Span at)
    {
        if (w.time) {
            w.time = in_unit(*w.time, Unit::Second, "A time, such as 8s or 2min,");
            if (number(*w.time) <= 0.0) throw Failure{ w.time->at, "A wait needs a time above 0" };
        }
        if (!w.until) return;
        if (!w.time) w.time = Operand{ Number{ WAIT_LIMIT_S, Unit::Second }, {} };

        const Span where = w.until->at;
        w.until = resolve(*w.until);
        if (has_reading(*w.until)) {
            vehicles = address(*w.until, vehicles, front_as, at);
            readable(*w.until, vehicles, at);
        }
        // Known already, with no reading in it or one that makes no difference: "armed or true".
        const Result kind = evaluate(*w.until, unknown);
        if (kind.known)
            throw Failure{ where, "This never changes. Wait for something the vehicle reports, such as alt > 9m" };
        condition(kind, "A wait", where);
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
    std::vector<Warning>         warnings_;
    int                          in_if_ = 0;
    bool                         in_repeat_ = false;
    bool                         mistaken_ = false;   // so a goto may be missing from going_
    std::set<uint32_t>           going_;     // on a goto, at this point of the line
    std::set<std::pair<size_t, std::string>> warned_;   // once for each name in a statement
};

} // namespace

Plan check(std::string_view source, const std::vector<Statement>& statements,
           std::map<std::string, Value> variables, const Host& host, bool all)
{
    Plan    plan;
    Checker checker(std::move(variables), host);
    for (const Statement& s : statements) {
        try {
            checker.step(s, plan.steps);
        } catch (Failure& f) {
            plan.errors.push_back(locate(source, f.at, std::move(f.message)));
            // Without the variable, what uses it would be wrong too.
            if (!all || std::holds_alternative<Assignment>(s.body)) break;
            checker.past_mistake();
        }
    }
    if (!plan.errors.empty()) plan.steps.clear();
    else
        for (const Checker::Warning& w : checker.warnings()) plan.warnings.push_back(locate(source, w.at, w.message));
    return plan;
}

} // namespace swash
