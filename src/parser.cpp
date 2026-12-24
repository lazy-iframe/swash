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

#include "swash/parser.hpp"

#include <memory>
#include <utility>

#include "lexer.hpp"
#include "locate.hpp"

// One function for each rule of grammar.ebnf that needs one, under the rule's name.
namespace swash {
namespace {

using Kind = Token::Kind;

// Thrown inside the parser only: ends the line it is on.
struct Failure {
    Span        at;
    std::string message;
};

class Parser {
public:
    explicit Parser(std::string_view source) : source_(source), tokens_(lex(source)) {}

    ParseResult program()
    {
        ParseResult result;
        while (true) {
            try {
                // Left over from a block whose first line was wrong.
                if (!errors_.empty() && at('}')) ++i_;
                line(result.statements);
            } catch (Failure& f) {
                note(f);
                while (!at(Kind::Newline) && !at(Kind::End)) ++i_;
            }
            if (at(Kind::End)) break;
            ++i_;   // the line end
        }
        result.errors = std::move(errors_);
        if (!result.ok()) result.statements.clear();
        return result;
    }

private:
    const Token& cur() const { return tokens_[i_]; }
    bool         at(Kind k) const { return cur().kind == k; }
    bool         at(char symbol) const { return is(i_, symbol); }
    bool is(size_t i, char symbol) const
    {
        return tokens_[i].kind == Kind::Symbol && tokens_[i].text[0] == symbol;
    }
    bool at_end_of_statement() const
    {
        return at(';') || at(Kind::Newline) || at(Kind::End) || (in_block_ && at('}'));
    }

    void note(Failure& f) { errors_.push_back(locate(source_, f.at, std::move(f.message))); }

    std::string source_of(const Token& t) const
    {
        return std::string(source_.substr(t.at.begin, t.at.end - t.at.begin));
    }

    // At the current token. What the lexer had to say about it comes first.
    [[noreturn]] void fail(std::string message) const
    {
        if (at(Kind::Bad)) throw Failure{ cur().at, cur().text };
        throw Failure{ cur().at, std::move(message) };
    }

    // The next token if it is this word, in any case.
    bool accept(std::string_view word)
    {
        if (!at(Kind::Word) || lower(cur().text) != word) return false;
        ++i_;
        return true;
    }

    std::string name(const std::string& expected)
    {
        if (!at(Kind::Word)) fail(expected);
        if (is_reserved(cur().text))
            fail("\"" + cur().text + "\" is reserved and cannot be used here without quotes");
        return tokens_[i_++].text;
    }

    Operand take()
    {
        const Token& t = tokens_[i_++];
        return { t.value, t.at };
    }

    // ── Values ────────────────────────────────────────────────────────────────

    bool at_name() const
    {
        return at(Kind::Word) && !is_reserved(cur().text) && !is_keyword(cur().text);
    }

    // What one level of brackets, one sign or one operation adds to the depth of the
    // tree, which is walked by recursion.
    void deeper()
    {
        if (++depth_ > 200) fail("This is too long. Split it up with a variable");
    }

    static Operand arithmetic(Arithmetic::Op op, Operand left, Operand right)
    {
        const Span at{ left.at.begin, right.at.end };
        return { Arithmetic{ op, std::make_shared<const Operand>(std::move(left)),
                             std::make_shared<const Operand>(std::move(right)) }, at };
    }

    static Operand negative(size_t begin, Operand o)
    {
        const Span at{ begin, o.at.end };
        if (Number* n = std::get_if<Number>(&o.value)) {
            n->value = -n->value;
            return { *n, at };
        }
        return { Arithmetic{ Arithmetic::Op::Negate, std::make_shared<const Operand>(std::move(o)), {} }, at };
    }

    Operand sum()
    {
        Operand left = product();
        while (at('+') || at('-')) {
            const auto op = at('+') ? Arithmetic::Op::Add : Arithmetic::Op::Subtract;
            deeper();
            ++i_;
            left = arithmetic(op, std::move(left), product());
        }
        return left;
    }

    Operand product()
    {
        Operand left = factor();
        while (at('*') || at('/')) {
            const auto op = at('*') ? Arithmetic::Op::Multiply : Arithmetic::Op::Divide;
            deeper();
            ++i_;
            left = arithmetic(op, std::move(left), factor());
        }
        return left;
    }

    Operand factor()
    {
        if (at('-')) {
            const size_t begin = cur().at.begin;
            deeper();
            ++i_;
            return negative(begin, factor());
        }
        if (at(Kind::Number) || at(Kind::Quantity) || at(Kind::String) || at(Kind::Target)) return take();
        if (at('(')) return bracketed();
        if (at_name()) return variable();
        if (at(Kind::Word)) fail("\"" + cur().text + "\" is a word of the language, not a value");
        fail("A value is needed here");
    }

    Operand variable()
    {
        const Token& t = tokens_[i_++];
        return { Variable{ t.text }, t.at };
    }

    Operand bracketed()
    {
        const size_t begin = cur().at.begin;
        deeper();
        ++i_;
        Operand o = sum();
        if (!at(')')) fail("The closing ) is missing");
        o.at = { begin, tokens_[i_++].at.end };
        return o;
    }

    // One value among a command's words, so arithmetic has to be in brackets.
    Operand argument(const std::string& needed)
    {
        depth_ = 0;
        const size_t begin = cur().at.begin;
        const bool   minus = at('-');
        if (minus) ++i_;
        Operand o;
        if (at(Kind::Number) || at(Kind::Quantity)) o = take();
        else if (at('('))                           o = bracketed();
        else if (at_name())                         o = variable();
        else                                        fail(needed);
        return minus ? negative(begin, std::move(o)) : o;
    }

    Operand length(const std::string& what) { return argument(what + " needs a length, such as 10m"); }

    Operand plain(const std::string& what)
    {
        if (at(Kind::Quantity) || (at('-') && tokens_[i_ + 1].kind == Kind::Quantity))
            fail(what + " takes a number without a unit");
        return argument(what + " needs a number");
    }

    // ── Statements ────────────────────────────────────────────────────────────

    void line(std::vector<Statement>& out)
    {
        while (true) {
            if (!at_end_of_statement()) {
                out.push_back(statement());
                if (!at_end_of_statement()) unexpected();
            }
            if (!at(';')) return;
            ++i_;
        }
    }

    // Something is left over after a statement that was complete without it.
    [[noreturn]] void unexpected() const
    {
        const Token& before = tokens_[i_ - 1];
        if (at(Kind::Word) && before.kind == Kind::Number) {
            const std::string joined = source_of(before) + cur().text;
            const std::vector<Token> t = lex(joined);
            if (t[0].kind == Kind::Quantity)
                fail("The unit has to touch the number: " + joined);
        }
        if (at('+') || at('-') || at('*') || at('/'))
            fail("Arithmetic goes in brackets here, such as takeoff (h + 5m)");
        if (at('{')) fail("{ goes straight after the vehicles, such as @2 { arm; takeoff 10m }");
        if (at('}')) fail("There is no { for this }");
        fail("Unexpected \"" + source_of(cur()) + "\"");
    }

    Statement statement()
    {
        Statement s;
        s.at.begin = cur().at.begin;
        if (at(Kind::Word) && lower(cur().text) == "let")
            fail("let is not used. Write h = 10m");
        if (at(Kind::Word) && is(i_ + 1, '=')) s.body = assignment();
        else if (accept("help"))     s.body = help();
        else if (console_report("vars"))     s.body = Vars{};
        else if (console_report("vehicles")) s.body = Vehicles{};
        else {
            VehicleCommand c;
            if (at(Kind::Target)) c.target = take();
            if (c.target && at('{')) {
                s.body = block(std::move(*c.target));
            } else {
                c.action = vehicle_command(c.target.has_value());
                s.body   = std::move(c);
            }
        }
        s.at.end = tokens_[i_ - 1].at.end;
        return s;
    }

    Assignment assignment()
    {
        if (is_reserved(cur().text) || is_keyword(cur().text))
            fail("\"" + cur().text + "\" is a word of the language and cannot be a name");
        Assignment a;
        a.name = cur().text;
        i_ += 2;   // and the "="
        depth_  = 0;
        a.value = sum();
        return a;
    }

    // Reports its own mistakes, so that one inside does not make nonsense of the
    // lines after it.
    Block block(Operand target)
    {
        Block b{ std::move(target), {} };
        const size_t open   = i_++;
        const size_t before = errors_.size();
        in_block_ = true;
        while (!at('}') && !at(Kind::End)) {
            try {
                if (!at_end_of_statement()) {
                    Block::Command c;
                    c.at.begin = cur().at.begin;
                    if (at(Kind::Target)) fail("Vehicles are already named, in front of the {");
                    if (at(Kind::Word) && is(i_ + 1, '=')) fail("Set variables before the {");
                    c.action = vehicle_command(true);
                    c.at.end = tokens_[i_ - 1].at.end;
                    if (!at_end_of_statement()) unexpected();
                    b.commands.push_back(std::move(c));
                }
                if (!at('}') && !at(Kind::End)) ++i_;   // ";" or the line end
            } catch (Failure& f) {
                note(f);
                while (!at('}') && !at(Kind::Newline) && !at(Kind::End)) ++i_;
            }
        }
        in_block_ = false;
        if (at('}')) ++i_;
        else if (errors_.size() == before) throw Failure{ tokens_[open].at, "The closing } is missing" };
        if (b.commands.empty() && errors_.size() == before)
            throw Failure{ tokens_[open].at, "There is no command between { and }" };
        return b;
    }

    // "report vars" and "report vehicles", which are about the console.
    bool console_report(std::string_view what)
    {
        const Token& t = tokens_[i_];
        if (t.kind != Kind::Word || lower(t.text) != "report") return false;
        const Token& u = tokens_[i_ + 1];   // there is always an End
        if (u.kind != Kind::Word || lower(u.text) != what) return false;
        i_ += 2;
        return true;
    }

    Help help()
    {
        if (at_end_of_statement()) return {};
        return { name("help takes the name of a command") };
    }

    Action vehicle_command(bool targeted)
    {
        const size_t first = i_;
        if (accept("arm"))       return Arm{};
        if (accept("disarm"))    return Disarm{};
        if (accept("interlock")) return interlock();
        if (accept("takeoff"))   return Takeoff{ length("takeoff") };
        if (accept("land"))      return Land{};
        if (accept("rtl"))       return ReturnToLaunch{};
        if (accept("mode"))      return SetMode{ mode_name() };
        if (accept("goto"))      return destination();
        if (accept("mission"))   return mission();
        if (accept("param"))     return param();
        if (accept("report"))    return report();
        if (accept("wait"))      return wait();

        if (targeted && at_end_of_statement()) fail("A command is needed after the vehicles");
        if (!at(Kind::Word)) fail("A command is needed here, not \"" + source_of(cur()) + "\"");
        const std::string w = lower(cur().text);
        if (w == "status" || w == "vars" || w == "vehicles") fail("Write report " + w);
        if (targeted && w == "help") fail("help is for the console, so it takes no vehicles");
        i_ = first;
        fail("\"" + cur().text + "\" is not a command. help lists them");
    }

    Wait wait()
    {
        Wait w;
        if (accept("until")) {
            w.until = condition();
            if (accept("for")) w.time = argument("for needs a time, such as 2min");
        } else {
            w.time = argument("wait needs a time, such as 8s, or until, such as wait until alt > 9m");
        }
        if (at(Kind::Word)) {
            const std::string next = lower(cur().text);
            if (next == "and" || next == "or") fail("A wait takes one condition");
            if (next == "for") fail("for goes with until. Write wait 8s");
        }
        return w;
    }

    Condition condition()
    {
        struct Word { const char* word; Condition::What what; };
        static constexpr Word MEASURED[] = {
            { "alt",   Condition::What::Alt   }, { "heading", Condition::What::Heading },
            { "speed", Condition::What::Speed }, { "battery", Condition::What::Battery },
        };
        Condition c;
        c.negated = accept("not");
        if (accept("armed")) return c;
        if (accept("mode")) {
            c.what  = Condition::What::Mode;
            c.value = mode_name();
            return c;
        }
        for (const Word& m : MEASURED) {
            if (!accept(m.word)) continue;
            if (c.negated) {
                --i_;
                fail("not goes with armed or mode. Here, turn the < or > round");
            }
            const std::string word = m.word;
            if (!at('<') && !at('>')) fail("< or > is needed after " + word);
            const bool less = at('<'), equal = cur().text.size() == 2;
            c.what    = m.what;
            c.compare = less ? (equal ? Condition::Compare::LessEqual : Condition::Compare::Less)
                             : (equal ? Condition::Compare::GreaterEqual : Condition::Compare::Greater);
            ++i_;
            c.value = argument("A value to compare " + word + " with is needed here");
            return c;
        }
        fail("wait until takes alt, speed, battery or heading with < or >, armed, not armed, "
             "or mode and its name");
    }

    Interlock interlock()
    {
        if (accept("high")) return { true };
        if (accept("low"))  return { false };
        fail("interlock is set to high or low");
    }

    Operand mode_name()
    {
        if (at(Kind::String)) return take();
        depth_ = 0;
        if (at('(')) return bracketed();
        Operand     o;
        std::string mode = name("mode needs a mode's name");
        o.at = tokens_[i_ - 1].at;
        while (at(Kind::Word) && lower(cur().text) != "for") {   // which ends a wait's mode
            mode += " " + name("");
            o.at.end = tokens_[i_ - 1].at.end;
        }
        o.value = std::move(mode);
        return o;
    }

    Goto destination()
    {
        struct Word { const char* word; Direction direction; };
        static constexpr Word DIRECTIONS[] = {
            { "north", Direction::North }, { "south", Direction::South },
            { "east",  Direction::East  }, { "west",  Direction::West  },
        };

        Goto g;
        while (at(Kind::Word)) {
            const std::string word = lower(cur().text);
            const Word*       dir  = nullptr;
            for (const Word& d : DIRECTIONS)
                if (word == d.word) dir = &d;

            if (word == "alt" || word == "up" || word == "down" || word == "heave") {
                if (g.vertical) fail("Give one height only: alt, up, down or heave");
                if (word == "heave" && g.to.index() != 0 && !std::holds_alternative<Body>(g.to))
                    fail("heave goes with surge and sway. Use up or down here");
                ++i_;
                g.vertical = Vertical{ word == "alt"    ? Vertical::Kind::Alt
                                       : word == "up"   ? Vertical::Kind::Up
                                       : word == "down" ? Vertical::Kind::Down
                                                        : Vertical::Kind::Heave,
                                       length(word) };
            } else if (dir || word == "lat" || word == "surge" || word == "sway") {
                if (g.vertical) fail("The height comes last");
                if (dir)                offset(g, dir->direction, word);
                else if (word == "lat") position(g);
                else                    body(g, word);
            } else {
                break;
            }
        }
        if (g.to.index() == 0 && !g.vertical) {
            if (at(Kind::Word) && lower(cur().text) == "lon") fail("lat comes before lon");
            fail("goto needs somewhere to go, such as north 20 east 10 or surge 10 sway 5");
        }
        return g;
    }

    void offset(Goto& g, Direction d, const std::string& word)
    {
        const bool first = d <= Direction::South;
        if (g.to.index() == 0) g.to = Compass{};
        Compass* c = std::get_if<Compass>(&g.to);
        if (!c) mixed();
        std::optional<Offset>& slot = first ? c->north_south : c->east_west;
        if (slot) fail(std::string("Give one of ") + (first ? "north and south" : "east and west") + " only");
        ++i_;
        slot = Offset{ d, length(word) };
    }

    void body(Goto& g, const std::string& word)
    {
        if (g.to.index() == 0) g.to = Body{};
        Body* b = std::get_if<Body>(&g.to);
        if (!b) mixed();
        std::optional<Operand>& slot = word == "surge" ? b->surge : b->sway;
        if (slot) fail("Give " + word + " once only");
        ++i_;
        slot = length(word);
    }

    void position(Goto& g)
    {
        if (std::holds_alternative<Position>(g.to)) fail("Give one position only");
        if (g.to.index() != 0) mixed();
        ++i_;
        Position p;
        p.lat = plain("lat");
        if (!accept("lon")) fail("lon is needed after lat");
        p.lon = plain("lon");
        g.to  = std::move(p);
    }

    [[noreturn]] void mixed() const
    {
        fail("A goto uses north/south/east/west, surge/sway/heave or lat/lon, not a mix");
    }

    Mission mission()
    {
        if (accept("start")) return { true };
        if (accept("pause")) return { false };
        fail("mission takes start or pause");
    }

    Action param()
    {
        if (accept("set")) {
            ParamSet p;
            p.name  = name("param set needs a parameter's name");
            p.value = plain("param set");
            return p;
        }
        if (at(Kind::Word) && lower(cur().text) == "get") {
            const Token& t = tokens_[i_ + 1];
            fail("Write report param " + (t.kind == Kind::Word ? t.text : std::string("NAME")));
        }
        fail("param takes set, such as param set NAME 5");
    }

    Report report()
    {
        struct Word { const char* word; Report::What what; };
        static constexpr Word WORDS[] = {
            { "status",  Report::What::Status  }, { "alt",      Report::What::Alt      },
            { "heading", Report::What::Heading }, { "speed",    Report::What::Speed    },
            { "battery", Report::What::Battery }, { "mode",     Report::What::Mode     },
            { "armed",   Report::What::Armed   }, { "position", Report::What::Position },
        };
        for (const Word& w : WORDS)
            if (accept(w.word)) return { w.what, {} };
        if (accept("param")) return { Report::What::Param, name("report param needs a parameter's name") };
        if (at(Kind::Word)) {
            const std::string w = lower(cur().text);
            if (w == "vars" || w == "vehicles")
                fail("report " + w + " is for the console, so it takes no vehicles");
        }
        fail("report takes status, alt, heading, speed, battery, mode, position, armed, "
             "param NAME, vehicles or vars");
    }

    std::string_view   source_;
    std::vector<Token> tokens_;
    std::vector<Error> errors_;
    size_t             i_        = 0;
    int                depth_    = 0;       // of the value being read
    bool               in_block_ = false;
};

} // namespace

ParseResult parse(std::string_view source) { return Parser(source).program(); }

} // namespace swash
