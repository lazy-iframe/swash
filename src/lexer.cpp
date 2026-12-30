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

#include "lexer.hpp"

#include <cmath>
#include <limits>
#include <locale>
#include <optional>
#include <sstream>
#include <utility>

namespace swash {
namespace {

bool is_digit(char c)  { return c >= '0' && c <= '9'; }
bool is_letter(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
bool is_word(char c)   { return is_letter(c) || is_digit(c) || c == '_'; }
bool is_blank(char c)  { return c == ' ' || c == '\t'; }

std::optional<Unit> unit_of(std::string_view s)
{
    if (s == "m")   return Unit::Metre;
    if (s == "km")  return Unit::Kilometre;
    if (s == "ft")  return Unit::Foot;
    if (s == "m/s") return Unit::MetrePerSecond;
    if (s == "s")   return Unit::Second;
    if (s == "min") return Unit::Minute;
    if (s == "deg") return Unit::Degree;
    return std::nullopt;
}

// Thrown inside the lexer only, and turned into a Bad token.
struct Failure {
    Span        at;
    std::string message;
};

class Lexer {
public:
    explicit Lexer(std::string_view s) : s_(s) {}

    std::vector<Token> run()
    {
        while (true) {
            const bool gap = skip_blanks();
            if (pos_ >= s_.size()) break;
            const size_t start = pos_;
            try {
                Token t = next();
                const bool joins = t.kind == Token::Kind::Symbol || t.kind == Token::Kind::Newline;
                if (!gap && !joins && touchy_)
                    throw Failure{ { start, pos_ }, "A space is needed before " + quoted(start) };
                touchy_ = !joins;
                t.at    = { start, pos_ };
                out_.push_back(std::move(t));
            } catch (Failure& f) {
                Token t;
                t.kind = Token::Kind::Bad;
                t.at   = f.at;
                t.text = std::move(f.message);
                out_.push_back(std::move(t));
                touchy_ = false;
            }
        }
        Token end;
        end.at = { s_.size(), s_.size() };
        out_.push_back(std::move(end));
        return std::move(out_);
    }

private:
    char peek(size_t ahead = 0) const { return pos_ + ahead < s_.size() ? s_[pos_ + ahead] : '\0'; }
    bool at_line_end() const { return peek() == '\n' || (peek() == '\r' && peek(1) == '\n'); }

    std::string quoted(size_t start) const
    {
        return "\"" + std::string(s_.substr(start, pos_ - start)) + "\"";
    }

    // Past blanks and a comment. True if there were any.
    bool skip_blanks()
    {
        const size_t start = pos_;
        while (is_blank(peek())) ++pos_;
        if (peek() == '#')
            while (pos_ < s_.size() && !at_line_end()) ++pos_;
        return pos_ != start;
    }

    Token next()
    {
        const char c = peek();
        Token t;
        if (at_line_end()) {
            pos_ += c == '\r' ? 2 : 1;
            t.kind = Token::Kind::Newline;
        } else if (c == '<' || c == '>' || c == '=' || c == '!') {
            ++pos_;
            t.kind = Token::Kind::Symbol;
            t.text = c;
            if (peek() == '=') {
                ++pos_;
                t.text += '=';
            }
        } else if (c != '\0' && std::string_view(";(){}+-*/").find(c) != std::string_view::npos) {
            ++pos_;
            t.kind = Token::Kind::Symbol;
            t.text = c;
        } else if ((c == '&' || c == '|') && peek(1) == c) {
            pos_ += 2;
            throw Failure{ { pos_ - 2, pos_ }, c == '&' ? "Write and, not &&" : "Write or, not ||" };
        } else if (c == '"') {
            t.kind  = Token::Kind::String;
            t.value = string();
        } else if (c == '$') {
            const size_t start = pos_++;
            const std::string name = word();
            throw Failure{ { start, pos_ }, "$ is not used" + (name.empty() ? "" : ": write " + name) };
        } else if (c == '@') {
            t.kind  = Token::Kind::Target;
            t.value = target();
        } else if (is_digit(c)) {
            const Number n = number();
            t.kind  = n.unit == Unit::None ? Token::Kind::Number : Token::Kind::Quantity;
            t.value = n;
        } else if (is_letter(c) || c == '_') {
            t.kind = Token::Kind::Word;
            t.text = word();
        } else {
            const size_t start = pos_++;
            while ((peek() & 0xC0) == 0x80) ++pos_;   // the rest of a UTF-8 character
            const bool control = (c >= 0 && c < ' ') || c == 0x7F;
            throw Failure{ { start, pos_ },
                           control ? "A control character is not allowed here"
                                   : quoted(start) + " is not allowed here" };
        }
        return t;
    }

    std::string word()
    {
        const size_t start = pos_;
        while (is_word(peek())) ++pos_;
        return std::string(s_.substr(start, pos_ - start));
    }

    std::string string()
    {
        const size_t start = pos_++;
        std::string  out;
        while (pos_ < s_.size() && !at_line_end() && peek() != '\n') {
            const char c = s_[pos_++];
            if (c == '"') return out;
            if (c != '\\') {
                out += c;
                continue;
            }
            if (peek() != '"' && peek() != '\\')
                throw Failure{ { pos_ - 1, pos_ }, "In quotes, \\ can only come before \" or \\" };
            out += s_[pos_++];
        }
        throw Failure{ { start, pos_ }, "The closing \" is missing" };
    }

    Number number()
    {
        const size_t start = pos_;
        while (is_digit(peek())) ++pos_;
        if (peek() == '.') {
            ++pos_;
            if (!is_digit(peek()))
                throw Failure{ { start, pos_ }, "A digit is needed after the decimal point" };
            while (is_digit(peek())) ++pos_;
        }

        // Not strtod: it follows the locale, which decides what a decimal point is.
        Number             n;
        std::istringstream in{ std::string(s_.substr(start, pos_ - start)) };
        in.imbue(std::locale::classic());
        in >> n.value;
        if (!std::isfinite(n.value) ||
            std::fabs(n.value) >= std::numeric_limits<double>::max())
            throw Failure{ { start, pos_ }, "The number is too large" };

        if (peek() == '%') {
            ++pos_;
            n.unit = Unit::Percent;
            return n;
        }
        if (!is_letter(peek()) && peek() != '_') return n;
        const size_t unit_at = pos_;
        while (is_word(peek())) ++pos_;
        // 10m/s is a speed, but 10m/2 and 10m/span are divisions.
        if (pos_ == unit_at + 1 && s_[unit_at] == 'm' && peek() == '/' && peek(1) == 's' && !is_word(peek(2)))
            pos_ += 2;
        const std::optional<Unit> unit = unit_of(s_.substr(unit_at, pos_ - unit_at));
        if (!unit)
            throw Failure{ { unit_at, pos_ },
                           quoted(unit_at) + " is not a unit. Units are m, km, ft, m/s, s, min, deg and %" };
        n.unit = *unit;
        return n;
    }

    uint32_t vehicle_number()
    {
        const size_t start = pos_;
        uint64_t     n     = 0;
        while (is_digit(peek())) {
            n = n * 10 + (uint64_t)(peek() - '0');
            ++pos_;
            if (n > std::numeric_limits<uint32_t>::max()) {
                while (is_digit(peek())) ++pos_;
                throw Failure{ { start, pos_ }, "The vehicle number is too large" };
            }
        }
        if (pos_ == start)
            throw Failure{ { start, start }, "A vehicle number is needed here" };
        return (uint32_t)n;
    }

    // A group's name, or true for "all".
    bool group(VehicleList& list)
    {
        const size_t      start = pos_;
        const std::string name  = word();
        if (lower(name) == "all") return true;
        if (is_reserved(name) || is_keyword(name))
            throw Failure{ { start, pos_ }, "\"" + name + "\" cannot be the name of a group" };
        list.groups.push_back(name);
        return false;
    }

    Value target()
    {
        const size_t start = pos_++;
        VehicleList  list;
        if (peek() == '[') {
            do {
                ++pos_;   // the "[" or a ","
                skip_spaces();
                if (starts_word()) {
                    const size_t at = pos_;
                    if (group(list)) throw Failure{ { at, pos_ }, "all goes by itself: @all" };
                    skip_spaces();
                    continue;
                }
                VehicleRange r;
                r.first = r.last = vehicle_number();
                skip_spaces();
                if (peek() == '-') {
                    ++pos_;
                    skip_spaces();
                    r.last = vehicle_number();
                    skip_spaces();
                }
                list.ranges.push_back(r);
            } while (peek() == ',');
            if (peek() != ']')
                throw Failure{ { start, pos_ }, "The list of vehicles needs a closing ]" };
            ++pos_;
            return list;
        }
        if (is_digit(peek())) {
            const uint32_t n = vehicle_number();
            list.ranges.push_back({ n, n });
            if (peek() == '-' || peek() == ',')
                throw Failure{ { start, pos_ }, "A list of vehicles needs brackets, such as @[1-4,6]" };
            return list;
        }
        if (starts_word()) {
            list.all = group(list);
            return list;
        }
        if (peek() == '$') {
            ++pos_;
            const std::string name = word();
            throw Failure{ { start, pos_ }, "$ is not used" + (name.empty() ? "" : ": write @" + name) };
        }
        throw Failure{ { start, pos_ }, "@ needs vehicles after it: @2, @[1-4,6], @all or a group, @team" };
    }

    bool starts_word() const { return is_letter(peek()) || peek() == '_'; }
    void skip_spaces() { while (is_blank(peek())) ++pos_; }

    std::string_view   s_;
    size_t             pos_    = 0;
    bool               touchy_ = false;   // the last token needs a gap after it
    std::vector<Token> out_;
};

} // namespace

std::string lower(std::string_view s)
{
    std::string out(s);
    for (char& c : out)
        if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
    return out;
}

template <size_t N>
static bool one_of(std::string_view word, const std::string_view (&words)[N])
{
    const std::string w = lower(word);
    for (const std::string_view each : words)
        if (w == each) return true;
    return false;
}

bool is_reserved(std::string_view word)
{
    static constexpr std::string_view RESERVED[] = {
        "let", "if", "else", "when", "while", "for", "in", "repeat", "end",
        "def", "return", "and", "or", "not", "true", "false",
    };
    return one_of(word, RESERVED);
}

bool is_keyword(std::string_view word)
{
    static constexpr std::string_view KEYWORDS[] = {
        "arm", "disarm", "interlock", "takeoff", "land", "rtl", "mode", "goto", "mission", "param",
        "help", "all", "report", "status", "vars", "vehicles", "heading", "speed", "battery",
        "position", "armed", "arrived", "wait", "until", "script",
        "north", "south", "east", "west", "surge", "sway", "heave", "lat", "lon", "alt", "up", "down",
    };
    return one_of(word, KEYWORDS);
}

std::vector<Token> lex(std::string_view source) { return Lexer(source).run(); }

} // namespace swash
