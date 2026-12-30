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
#include <optional>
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
                skip();
                while (at('}')) { ++i_; skip(); }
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
        return tokens_[i].kind == Kind::Symbol && tokens_[i].text.size() == 1 && tokens_[i].text[0] == symbol;
    }
    bool is_word(std::string_view word) const { return at(Kind::Word) && lower(cur().text) == word; }

    using Op = Operation::Op;
    std::optional<Op> comparison(size_t i) const
    {
        struct Sign { const char* text; Op op; };
        static constexpr Sign SIGNS[] = {
            { "==", Op::Equal },   { "!=", Op::NotEqual },
            { "<",  Op::Less },    { "<=", Op::LessEqual },
            { ">",  Op::Greater }, { ">=", Op::GreaterEqual },
        };
        if (tokens_[i].kind == Kind::Symbol)
            for (const Sign& s : SIGNS)
                if (tokens_[i].text == s.text) return s.op;
        return std::nullopt;
    }
    bool at_end_of_statement() const
    {
        return at(';') || at(Kind::Newline) || at(Kind::End) || (nested_ > 0 && at('}'));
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
        if (++depth_ > 64) fail("This is too long. Split it up with a variable");
    }

    static Operand operation(Op op, Operand left, Operand right)
    {
        const Span at{ left.at.begin, right.at.end };
        return { Operation{ op, std::make_shared<const Operand>(std::move(left)),
                             std::make_shared<const Operand>(std::move(right)) }, at };
    }

    static Operand negative(size_t begin, Operand o)
    {
        const Span at{ begin, o.at.end };
        if (Number* n = std::get_if<Number>(&o.value)) {
            n->value = -n->value;
            return { *n, at };
        }
        return { Operation{ Operation::Op::Negate, std::make_shared<const Operand>(std::move(o)), {} }, at };
    }

    static Operand inverse(size_t begin, Operand o)
    {
        const Span at{ begin, o.at.end };
        return { Operation{ Op::Not, std::make_shared<const Operand>(std::move(o)), {} }, at };
    }

    Operand value()
    {
        Operand left = both();
        while (is_word("or")) {
            deeper();
            ++i_;
            left = operation(Op::Or, std::move(left), both());
        }
        return left;
    }

    Operand both()
    {
        Operand left = condition();
        while (is_word("and")) {
            deeper();
            ++i_;
            left = operation(Op::And, std::move(left), condition());
        }
        return left;
    }

    // `not` takes in a whole comparison, not d == 5, where ! takes one value, !d.
    Operand condition()
    {
        if (is_word("not")) {
            const size_t begin = cur().at.begin;
            deeper();
            ++i_;
            return inverse(begin, condition());
        }
        Operand left = sum();
        if (const std::optional<Op> op = comparison(i_)) {
            deeper();
            ++i_;
            left = operation(*op, std::move(left), sum());
            if (comparison(i_)) fail("Only two values are compared at a time. Put one comparison in brackets");
        }
        return left;
    }

    Operand sum()
    {
        Operand left = product();
        while (at('+') || at('-')) {
            const Op op = at('+') ? Op::Add : Op::Subtract;
            deeper();
            ++i_;
            left = operation(op, std::move(left), product());
        }
        return left;
    }

    Operand product()
    {
        Operand left = factor();
        while (at('*') || at('/')) {
            const Op op = at('*') ? Op::Multiply : Op::Divide;
            deeper();
            ++i_;
            left = operation(op, std::move(left), factor());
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
        if (at('!')) {
            const size_t begin = cur().at.begin;
            deeper();
            ++i_;
            return inverse(begin, factor());
        }
        if (is_word("true") || is_word("false")) {
            const Token& t = tokens_[i_++];
            return { Boolean{ lower(t.text) == "true" }, t.at };
        }
        if (at(Kind::Target)) {
            Operand of = take();
            if (is_word("not")) fail("Write not in front of the vehicle, such as not @2 armed");
            if (at('(')) fail("In an expression, vehicles go straight in front of what they report, such as @2 alt");
            if (!reading() && !is_word("mode")) return of;
            Operand o = factor();
            std::get<Reading>(o.value).of = std::make_shared<const Operand>(of);
            o.at.begin = of.at.begin;
            return o;
        }
        if (const std::optional<Reading::What> what = reading()) {
            const Token& t = tokens_[i_++];
            return { Reading{ *what, {}, {} }, t.at };
        }
        if (is_word("mode")) {
            const size_t begin = cur().at.begin;
            ++i_;
            if (comparison(i_)) fail("mode takes its name with nothing between, such as mode guided");
            Operand    mode = mode_name();
            const Span at{ begin, mode.at.end };
            return { Reading{ Reading::What::Mode, std::make_shared<const Operand>(std::move(mode)), {} }, at };
        }
        if (is_word("not")) fail("not goes in brackets here, or write !");
        if (at(Kind::Number) || at(Kind::Quantity) || at(Kind::String)) return take();
        if (at('(')) return bracketed();
        if (at_name()) return variable();
        if (at(Kind::Word)) fail("\"" + cur().text + "\" is a word of the language, not a value");
        fail("A value is needed here");
    }

    // One that is a word by itself, so not mode.
    std::optional<Reading::What> reading() const
    {
        struct Word { const char* word; Reading::What what; };
        static constexpr Word WORDS[] = {
            { "alt",     Reading::What::Alt },     { "speed", Reading::What::Speed },
            { "battery", Reading::What::Battery }, { "armed", Reading::What::Armed },
            { "heading", Reading::What::Heading }, { "arrived", Reading::What::Arrived },
        };
        for (const Word& w : WORDS)
            if (is_word(w.word)) return w.what;
        return std::nullopt;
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
        Operand o = value();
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
        const std::string word = before.kind == Kind::Word ? lower(before.text) : std::string();
        const bool report = i_ > 1 && lower(tokens_[i_ - 2].text) == "report";
        if (!report && (at(Kind::Number) || at(Kind::Quantity)) &&
            (word == "alt" || word == "speed" || word == "battery" || word == "heading"))
            fail("A comparison is needed after " + word + ", such as > or ==");
        if (at('+') || at('-') || at('*') || at('/'))
            fail("Arithmetic goes in brackets here, such as takeoff (h + 5m)");
        if (is_word("and") || is_word("or"))
            fail(lower(cur().text) + " goes between conditions. Between commands, write ;");
        if (at('=')) fail("= sets a variable, h = 10m. To compare, write ==");
        if (is_word("else")) fail("else goes straight after the } of an if");
        if (at('{')) fail("{ goes straight after the vehicles, such as @2 { arm; takeoff 10m }");
        if (at('}')) fail("There is no { for this }");
        fail("Unexpected \"" + source_of(cur()) + "\"");
    }

    Statement statement()
    {
        Statement s;
        s.at.begin = cur().at.begin;
        nested_    = 0;
        if (at(Kind::Word) && lower(cur().text) == "let")
            fail("let is not used. Write h = 10m");
        if (at(Kind::Word) && is(i_ + 1, '=')) s.body = assignment();
        else if (accept("help"))     s.body = help();
        else if (console_report("vars"))     s.body = Vars{};
        else if (console_report("vehicles")) s.body = Vehicles{};
        else if (accept("script")) {
            if (accept("list"))     s.body = ScriptList{};
            else if (accept("run"))   s.body = ScriptUse{ ScriptUse::What::Run, script_name("run") };
            else if (accept("check")) s.body = ScriptUse{ ScriptUse::What::Check, script_name("check") };
            else if (accept("show"))  s.body = ScriptUse{ ScriptUse::What::Show, script_name("show") };
            else fail("script needs list, or run, check or show and a name: script run survey");
        }
        else {
            VehicleCommand c;
            if (at(Kind::Target)) c.target = take();
            if (c.target && at('{')) {
                s.body = block(std::move(*c.target));
            } else {
                c.action = action(c.target.has_value());
                s.body   = std::move(c);
            }
        }
        s.at.end = tokens_[i_ - 1].at.end;
        return s;
    }

    Action action(bool targeted)
    {
        if (accept("if")) return condition_and_sides(targeted);
        if (accept("repeat")) return repeat(targeted);
        if (is_word("while")) fail("while goes with repeat, which gives it a limit, such as repeat 10 while alt > 5m { }");
        if (is_word("else")) fail("else goes straight after the } of an if");
        if (is_word("script")) fail("script takes no vehicles and does not go in { }. The vehicles are named in the script");
        if (!at_expression(targeted)) return vehicle_command(targeted);
        depth_ = 0;
        return Evaluate{ value() };
    }

    // Whether a statement that starts here is a value to work out. A name or a reading is, by itself
    // or in front of an operator. In front of anything else it is a mistyped command,
    // and so is a lone name after vehicles: a variable is about none.
    bool at_expression(bool targeted) const
    {
        if (at(Kind::Number) || at(Kind::Quantity) || at(Kind::String)) return true;
        if (at('(') || at('-') || at('!')) return true;
        if (is_word("not") || is_word("true") || is_word("false")) return true;
        if (!at_name() && !reading()) return false;
        const Token& next = tokens_[i_ + 1];   // there is always an End
        if (next.kind == Kind::Word && (lower(next.text) == "and" || lower(next.text) == "or")) return true;
        if (next.kind == Kind::Bad) return true;   // for what the lexer had to say, such as on &&
        if (next.kind == Kind::End || next.kind == Kind::Newline || is(i_ + 1, ';') || (nested_ > 0 && is(i_ + 1, '}')))
            return !targeted || reading();
        return comparison(i_ + 1) || is(i_ + 1, '+') || is(i_ + 1, '-') || is(i_ + 1, '*') || is(i_ + 1, '/');
    }

    Assignment assignment()
    {
        if (is_reserved(cur().text) || is_keyword(cur().text))
            fail("\"" + cur().text + "\" is a word of the language and cannot be a name");
        Assignment a;
        a.name = cur().text;
        i_ += 2;   // and the "="
        depth_  = 0;
        a.value = value();
        return a;
    }

    // Reports its own mistakes, so that one inside does not make nonsense of the
    // lines after it.
    Block block(Operand target)
    {
        return { std::move(target), commands(true) };
    }

    // What is between { and }, from the {.
    std::vector<Command> commands(bool targeted)
    {
        std::vector<Command> out;
        const size_t open   = i_;
        const size_t before = errors_.size();
        if (++nested_ > 30) fail("There are too many { inside one another");
        ++i_;
        while (!at('}') && !at(Kind::End)) {
            const int depth = nested_;
            try {
                if (!at_end_of_statement()) {
                    Command c;
                    c.at.begin = cur().at.begin;
                    if (at(Kind::Target)) fail("Vehicles go in front of the {, not inside");
                    if (at(Kind::Word) && is(i_ + 1, '=')) fail("Set variables before the {");
                    c.action = action(targeted);
                    c.at.end = tokens_[i_ - 1].at.end;
                    if (!at_end_of_statement()) unexpected();
                    out.push_back(std::move(c));
                }
                if (!at('}') && !at(Kind::End)) ++i_;   // ";" or the line end
            } catch (Failure& f) {
                note(f);
                nested_ = depth;
                skip();
            }
        }
        --nested_;
        if (at('}')) ++i_;
        else if (errors_.size() == before) throw Failure{ tokens_[open].at, "The closing } is missing" };
        if (out.empty() && errors_.size() == before)
            throw Failure{ tokens_[open].at, "There is no command between { and }" };
        return out;
    }

    // From a mistake to the end of its line, or to the } it is in front of. Goes over whole
    // { }, with an `else` after, so that what is inside makes no mistakes of its own.
    void skip()
    {
        int inside = 0;
        for (; !at(Kind::End); ++i_) {
            if (at('{')) ++inside;
            if (at('}') && inside-- == 0) return;
            if (at(Kind::Newline) && inside == 0) {
                if (!before_else()) return;
            }
        }
    }

    // Whether only line ends are between here and an `else`.
    bool before_else() const
    {
        size_t i = i_;
        while (tokens_[i].kind == Kind::Newline) ++i;
        return tokens_[i].kind == Kind::Word && lower(tokens_[i].text) == "else";
    }

    // After the word.
    If condition_and_sides(bool targeted)
    {
        const int depth = nested_;
        if (++nested_ > 30) fail("There are too many ifs inside one another");
        if (at('{') || at_end_of_statement()) fail("if needs a condition, such as if alt > 5m { land }");
        If f;
        depth_      = 0;
        f.condition = value();
        if (at('=')) fail("To compare, write ==");
        if (!at('{')) fail("What to do goes in { } after the condition, such as if alt > 5m { land }");
        f.then = side(commands(targeted));
        if (before_else()) {
            while (at(Kind::Newline)) ++i_;
            ++i_;
            if (is_word("if")) {
                Command c;
                c.at.begin = cur().at.begin;
                ++i_;
                c.action    = condition_and_sides(targeted);
                c.at.end    = tokens_[i_ - 1].at.end;
                f.otherwise = side({ std::move(c) });
            } else {
                if (!at('{')) fail("else is followed by { } or another if");
                f.otherwise = side(commands(targeted));
            }
        }
        nested_ = depth;
        return f;
    }

    // After the word.
    Repeat repeat(bool targeted)
    {
        if (is_word("while")) fail("repeat needs a limit too, such as repeat 10 while alt > 5m { }");
        Repeat r;
        r.count = plain("repeat");
        if (accept("while")) {
            if (at('{') || at_end_of_statement()) fail("while needs a condition, such as repeat 10 while alt > 5m { }");
            depth_      = 0;
            r.condition = value();
            if (at('=')) fail("To compare, write ==");
        }
        if (!at('{')) fail("What to repeat goes in { }, such as repeat 4 { goto surge 20; wait until arrived }");
        r.body = side(commands(targeted));
        return r;
    }

    static std::shared_ptr<const Commands> side(std::vector<Command> list)
    {
        return std::make_shared<const Commands>(Commands{ std::move(list) });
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
        if (accept("if")) return { "if" };
        if (accept("repeat") || accept("while")) return { "repeat" };
        return { name("help takes the name of a command") };
    }

    // A file's name, which without quotes may be what is no word or several: 2-legs, survey.swash.
    std::string script_name(const std::string& after)
    {
        if (at(Kind::String)) return std::get<std::string>(take().value);
        // Not where the token begins: a Bad one is only the part that is wrong.
        size_t begin = tokens_[i_ - 1].at.end;
        while (begin < source_.size() && (source_[begin] == ' ' || source_[begin] == '\t')) ++begin;
        size_t end = begin;
        const auto fits = [](char c) {
            return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                   c == '_' || c == '-' || c == '.' || (c & 0x80);
        };
        while (end < source_.size() && fits(source_[end])) ++end;
        if (end == begin) fail("script " + after + " needs a name, such as script " + after + " survey");
        while (!at(Kind::End) && cur().at.begin < end) ++i_;
        if (tokens_[i_ - 1].at.end != end) {
            --i_;
            throw Failure{ { begin, tokens_[i_].at.end }, "Put quotes around the script's name" };
        }
        return std::string(source_.substr(begin, end - begin));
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
        if (accept("mode")) {
            depth_ = 0;
            return SetMode{ mode_name() };
        }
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
            if (at_end_of_statement()) fail("until needs something to wait for, such as alt > 9m");
            depth_  = 0;
            w.until = value();
            if (accept("for")) w.time = argument("for needs a time, such as 2min");
        } else {
            w.time = argument("wait needs a time, such as 8s, or until, such as wait until alt > 9m");
        }
        if (at(Kind::Word)) {
            const std::string next = lower(cur().text);
            if (next == "for") fail("for goes with until. Write wait 8s");
        }
        return w;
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
        if (at('(')) return bracketed();
        Operand     o;
        std::string mode = name("mode needs a mode's name");
        o.at = tokens_[i_ - 1].at;
        // Words that go on with the expression, or a wait, that the mode is in.
        while (at(Kind::Word) && !is_word("for") && !is_word("and") && !is_word("or")) {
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
    int                nested_   = 0;       // { and if, around what is being read
};

} // namespace

ParseResult parse(std::string_view source) { return Parser(source).program(); }

} // namespace swash
