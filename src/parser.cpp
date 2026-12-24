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

#include <utility>

#include "lexer.hpp"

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
                line(result.statements);
            } catch (Failure& f) {
                result.errors.push_back(located(std::move(f)));
                while (!at(Kind::Newline) && !at(Kind::End)) ++i_;
            }
            if (at(Kind::End)) break;
            ++i_;   // the line end
        }
        if (!result.ok()) result.statements.clear();
        return result;
    }

private:
    const Token& cur() const { return tokens_[i_]; }
    bool         at(Kind k) const { return cur().kind == k; }
    bool at_end_of_statement() const
    {
        return at(Kind::Semicolon) || at(Kind::Newline) || at(Kind::End);
    }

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

    Operand length(const std::string& what)
    {
        if (!at(Kind::Number) && !at(Kind::Quantity) && !at(Kind::Variable))
            fail(what + " needs a length, such as 10m");
        return take();
    }

    Operand plain(const std::string& what)
    {
        if (at(Kind::Quantity)) fail(what + " takes a number without a unit");
        if (!at(Kind::Number) && !at(Kind::Variable)) fail(what + " needs a number");
        return take();
    }

    void line(std::vector<Statement>& out)
    {
        while (true) {
            if (!at_end_of_statement()) {
                out.push_back(statement());
                if (!at_end_of_statement()) unexpected();
            }
            if (!at(Kind::Semicolon)) return;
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
        fail("Unexpected \"" + source_of(cur()) + "\"");
    }

    Statement statement()
    {
        Statement s;
        s.at.begin = cur().at.begin;
        if (accept("let"))           s.body = assignment();
        else if (accept("help"))     s.body = help();
        else if (accept("vars"))     s.body = Vars{};
        else if (accept("vehicles")) s.body = Vehicles{};
        else {
            VehicleCommand c;
            if (at(Kind::Target)) c.target = take();
            c.action = vehicle_command(c.target.has_value());
            s.body   = std::move(c);
        }
        s.at.end = tokens_[i_ - 1].at.end;
        return s;
    }

    Let assignment()
    {
        Let l;
        if (at(Kind::Variable)) fail("let takes the name without the $");
        l.name = name("let needs a name, such as let h = 10m");
        if (!at(Kind::Equals)) fail("= is needed after \"let " + l.name + "\"");
        ++i_;
        switch (cur().kind) {
        case Kind::Number: case Kind::Quantity: case Kind::String:
        case Kind::Variable: case Kind::Target:
            l.value = take();
            break;
        default: {
            const Span where = cur().at;
            l.value = { name("A value is needed after ="), where };
        }
        }
        return l;
    }

    Help help()
    {
        if (at_end_of_statement()) return {};
        if (accept("let")) return { "let" };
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
        if (accept("status"))    return Status{};

        if (targeted && at_end_of_statement()) fail("A command is needed after the vehicles");
        if (at(Kind::Variable)) fail("A variable cannot be a command. For a group of vehicles, use @$name");
        if (!at(Kind::Word)) fail("A command is needed here, not \"" + source_of(cur()) + "\"");
        const std::string w = lower(cur().text);
        if (targeted && (w == "let" || w == "help" || w == "vars" || w == "vehicles"))
            fail("\"" + w + "\" is for the console, so it takes no vehicles");
        i_ = first;
        fail("\"" + cur().text + "\" is not a command. help lists them");
    }

    Interlock interlock()
    {
        if (accept("high")) return { true };
        if (accept("low"))  return { false };
        fail("interlock is set to high or low");
    }

    Operand mode_name()
    {
        if (at(Kind::String) || at(Kind::Variable)) return take();
        Operand     o;
        std::string mode = name("mode needs a mode's name");
        o.at = tokens_[i_ - 1].at;
        while (at(Kind::Word)) {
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
            { "nose",  Direction::Nose  }, { "tail",  Direction::Tail  },
            { "port",  Direction::Port  }, { "starboard", Direction::Starboard },
        };

        Goto g;
        while (at(Kind::Word)) {
            const std::string word = lower(cur().text);
            const Word*       dir  = nullptr;
            for (const Word& d : DIRECTIONS)
                if (word == d.word) dir = &d;

            if (word == "alt" || word == "up" || word == "down") {
                if (g.vertical) fail("Give one height only: alt, up or down");
                ++i_;
                g.vertical = Vertical{ word == "alt" ? Vertical::Kind::Alt
                                       : word == "up" ? Vertical::Kind::Up
                                                      : Vertical::Kind::Down,
                                       length(word) };
            } else if (dir || word == "lat") {
                if (g.vertical) fail("The height comes last");
                if (dir) offset(g, dir->direction, word);
                else     position(g);
            } else {
                break;
            }
        }
        if (g.to.index() == 0 && !g.vertical) {
            if (at(Kind::Word) && lower(cur().text) == "lon") fail("lat comes before lon");
            fail("goto needs somewhere to go, such as north 20 east 10");
        }
        return g;
    }

    void offset(Goto& g, Direction d, const std::string& word)
    {
        const bool compass = d <= Direction::West;
        const bool first   = compass ? d <= Direction::South : d <= Direction::Tail;
        if (g.to.index() == 0) {
            if (compass) g.to = Compass{};
            else         g.to = Body{};
        }

        std::optional<Offset>* slot = nullptr;
        if (Compass* c = std::get_if<Compass>(&g.to); c && compass)
            slot = first ? &c->north_south : &c->east_west;
        if (Body* b = std::get_if<Body>(&g.to); b && !compass)
            slot = first ? &b->nose_tail : &b->port_starboard;
        if (!slot) mixed();
        if (*slot)
            fail(std::string("Give one of ") +
                 (compass ? (first ? "north and south" : "east and west")
                          : (first ? "nose and tail" : "port and starboard")) + " only");
        ++i_;
        *slot = Offset{ d, length(word) };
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
        fail("A goto uses north/south/east/west, nose/tail/port/starboard or lat/lon, not a mix");
    }

    Mission mission()
    {
        if (accept("start")) return { true };
        if (accept("pause")) return { false };
        fail("mission takes start or pause");
    }

    Action param()
    {
        if (accept("get")) return ParamGet{ name("param get needs a parameter's name") };
        if (accept("set")) {
            ParamSet p;
            p.name  = name("param set needs a parameter's name");
            p.value = plain("param set");
            return p;
        }
        fail("param takes get or set");
    }

    Error located(Failure f) const
    {
        Error e;
        e.at      = f.at;
        e.message = std::move(f.message);
        for (size_t i = 0; i < f.at.begin && i < source_.size(); ++i) {
            if (source_[i] == '\n') {
                ++e.line;
                e.column = 1;
            } else if ((source_[i] & 0xC0) != 0x80) {   // the start of a character
                ++e.column;
            }
        }
        return e;
    }

    std::string_view   source_;
    std::vector<Token> tokens_;
    size_t             i_ = 0;
};

} // namespace

ParseResult parse(std::string_view source) { return Parser(source).program(); }

} // namespace swash
