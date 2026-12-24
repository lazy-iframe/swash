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

#include <fstream>
#include <iostream>
#include <random>
#include <string>

#include "swash/parser.hpp"

namespace {

int s_failures = 0;

void check(bool ok, const std::string& what)
{
    if (ok) return;
    ++s_failures;
    std::cout << "FAIL  " << what << "\n";
}

// `source` is one statement, whose standard spelling is `expected`.
void reads_as(const std::string& source, const std::string& expected)
{
    const swash::ParseResult r = swash::parse(source);
    if (!r.ok() || r.statements.size() != 1)
        return check(false, source + "  →  " + (r.ok() ? "not one statement" : r.errors[0].message));
    const std::string got = to_string(r.statements[0]);
    check(got == expected, source + "  →  " + got + ", not " + expected);
}

// `source` is refused at `column` of `line`, with `part` in the message.
void refused(const std::string& source, size_t line, size_t column, const std::string& part)
{
    const swash::ParseResult r = swash::parse(source);
    if (r.ok()) return check(false, source + "  →  accepted");
    const swash::Error& e = r.errors[0];
    check(e.line == line && e.column == column && e.message.find(part) != std::string::npos,
          source + "  →  " + std::to_string(e.line) + ":" + std::to_string(e.column) + " " + e.message);
    check(r.statements.empty(), source + "  →  statements kept beside an error");
}

// What parses has to survive being printed and parsed again.
void round_trip(const std::string& source)
{
    const swash::ParseResult r = swash::parse(source);
    for (const swash::Statement& s : r.statements) {
        const std::string        once  = to_string(s);
        const swash::ParseResult again = swash::parse(once);
        check(again.ok() && again.statements.size() == 1 && to_string(again.statements[0]) == once,
              "round trip of " + once);
    }
}

void examples()
{
    std::ifstream valid(SWASH_EXAMPLES "/valid.swash"), invalid(SWASH_EXAMPLES "/invalid.swash");
    check(valid && invalid, "the examples open");
    std::string line, all, reason;
    int         n = 0;
    while (std::getline(valid, line)) {
        const swash::ParseResult r = swash::parse(line);
        check(r.ok(), "valid.swash: " + line + (r.ok() ? "" : "  →  " + r.errors[0].message));
        round_trip(line);
        all += line + "\n";
        ++n;
    }
    check(swash::parse(all).ok(), "valid.swash as one script");
    while (std::getline(invalid, line)) {
        if (line.rfind("# syntax:", 0) == 0 || line.rfind("# check:", 0) == 0) reason = line;
        if (line.empty() || line[0] == '#') continue;
        const bool syntax = reason.rfind("# syntax:", 0) == 0;
        check(swash::parse(line).ok() != syntax, "invalid.swash: " + line + "  (" + reason + ")");
        ++n;
    }
    check(n > 60, "the examples were read");
}

// Words of the language in any order, and any bytes at all: neither may crash,
// and what does parse has to round trip.
void noise()
{
    static const char* const PIECES[] = {
        "arm", "goto", "north", "nose", "starboard", "alt", "up", "lat", "lon", "takeoff", "mode",
        "let", "x", "=", ";", "\n", "\r\n", "10", "10m", "-5", "2.5ft", "$x", "@2", "@[1-4,6]",
        "@$x", "@all", "@[", "\"", "\"a b\"", "#", "param", "set", "get", "while", "\\", "\xE2\x86\x92",
    };
    std::mt19937 rng(1);
    for (int i = 0; i < 60000; ++i) {
        std::string s;
        for (unsigned k = rng() % 9; k > 0; --k) {
            s += PIECES[rng() % (sizeof(PIECES) / sizeof(*PIECES))];
            if (rng() % 8) s += ' ';
        }
        round_trip(s);
        for (char& c : s)
            if (rng() % 6 == 0) c = (char)rng();
        round_trip(s);
    }
}

} // namespace

int main()
{
    examples();

    reads_as("@2 goto NOSE 10 starboard 5 alt 40", "@2 goto nose 10 starboard 5 alt 40");
    reads_as("goto east 10 north 20", "goto north 20 east 10");
    reads_as("@[ 1 - 4, 6-7 ] rtl", "@[1-4,6-7] rtl");
    reads_as("@[3] land", "@3 land");
    reads_as("let team=@[1-4]", "let team = @[1-4]");
    reads_as("@$team interlock HIGH", "@$team interlock high");
    reads_as("mode altitude   hold", "mode \"altitude hold\"");
    reads_as("mode \"a \\\"b\\\" \\\\\"", "mode \"a \\\"b\\\" \\\\\"");
    reads_as("goto lat 47.397742 lon -8.545594", "goto lat 47.397742 lon -8.545594");
    reads_as("takeoff 0.1km", "takeoff 0.1km");
    reads_as("help let", "help let");

    refused("takeoff 10q", 1, 11, "not a unit");
    refused("takeoff 10 m", 1, 12, "10m");
    refused("@1-4 arm", 1, 1, "brackets");
    refused("goto north 10 starboard 5", 1, 15, "not a mix");
    refused("goto north 10 south 5", 1, 15, "north and south");
    refused("goto alt 5 north 10", 1, 12, "last");
    refused("arm; fly", 1, 6, "not a command");
    refused("arm\nland\r\n takeoff", 3, 9, "length");
    refused("mode \"\xC3\xA9\xC3\xA9\" x", 1, 11, "Unexpected");   // counted in characters
    refused("param set A 5m", 1, 13, "without a unit");
    refused("@2 vars", 1, 4, "console");
    refused("goto 10", 1, 6, "somewhere");
    refused("arm\"x\"", 1, 4, "space");
    refused("takeoff " + std::string(400, '9'), 1, 9, "too large");
    refused("@99999999999 arm", 1, 2, "too large");

    check(swash::parse("fly\narm\ntakeoff").errors.size() == 2, "one error for each bad line");
    check(swash::parse("").ok() && swash::parse(" ;; # x\n\n").statements.empty(), "nothing is fine");
    check(swash::parse("mode guided; arm").statements.size() == 2, "two statements on a line");

    const auto critical = [](const char* s) {
        const swash::ParseResult r = swash::parse(s);
        return r.ok() && is_critical(std::get<swash::VehicleCommand>(r.statements.at(0).body).action);
    };
    check(critical("arm") && critical("@all disarm") && critical("interlock low"), "critical actions");
    check(!critical("land") && !critical("rtl") && !critical("takeoff 5"), "actions that are not");

    noise();
    std::cout << (s_failures ? "FAILED" : "ok") << "\n";
    return s_failures ? 1 : 0;
}
