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
        "arm", "goto", "north", "surge", "sway", "heave", "alt", "up", "lat", "lon", "takeoff", "mode",
        "let", "x", "x =", "=", ";", "(", ")", "{", "}", "+", "-", "*", "/", "@2 {", "\n", "\r\n", "10", "10m", "-5", "2.5ft", "$x", "@2", "@[1-4,6]",
        "@x", "@[x,2]", "5m/s", "m/s", "wait", "until", "wait until alt", "not", "armed", "for", "<", ">=", "5%", "2min", "@all", "@[", "\"", "\"a b\"", "#", "param", "set", "get", "report", "status", "vars", "while", "\\", "\xE2\x86\x92",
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

    reads_as("@2 goto SURGE 10 sway -5 alt 40", "@2 goto surge 10 sway -5 alt 40");
    reads_as("goto sway 5 surge -h heave (h/2)", "goto surge -h sway 5 heave (h / 2)");
    reads_as("goto east 10 north 20", "goto north 20 east 10");
    reads_as("@[ 1 - 4, 6-7 ] rtl", "@[1-4,6-7] rtl");
    reads_as("@[3] land", "@3 land");
    reads_as("team=@[1-4]", "team = @[1-4]");
    reads_as("@team interlock HIGH", "@team interlock high");
    reads_as("@[ team , 6 ] rtl", "@[6,team] rtl");
    reads_as("@2{arm;takeoff h}", "@2 { arm; takeoff h }");
    reads_as("@2 {\n  arm   # first\r\n\n  takeoff 5m;\n}", "@2 { arm; takeoff 5m }");
    reads_as("h = 1+2*3", "h = 1 + 2 * 3");
    reads_as("h = (1+2)*3", "h = (1 + 2) * 3");
    reads_as("h = 9-(4-1)-2", "h = 9 - (4 - 1) - 2");
    reads_as("h = ((a/(b*c)))", "h = a / (b * c)");
    reads_as("h = -(a+b)--5", "h = -(a + b) - -5");
    reads_as("h = 10m/s", "h = 10m/s");
    reads_as("h = 10m/span", "h = 10m / span");
    reads_as("h = 10m/2", "h = 10m / 2");
    reads_as("takeoff (h)", "takeoff h");
    reads_as("mode (m)", "mode (m)");
    reads_as("mode land", "mode \"land\"");
    reads_as("mode altitude   hold", "mode \"altitude hold\"");
    reads_as("mode \"a \\\"b\\\" \\\\\"", "mode \"a \\\"b\\\" \\\\\"");
    reads_as("goto lat 47.397742 lon -8.545594", "goto lat 47.397742 lon -8.545594");
    reads_as("takeoff 0.1km", "takeoff 0.1km");
    reads_as("@2 REPORT Alt", "@2 report alt");
    reads_as("report param A_b", "report param A_b");
    reads_as("Report Vars", "report vars");
    reads_as("report vehicles", "report vehicles");
    reads_as("@2{report armed;report position}", "@2 { report armed; report position }");
    reads_as("WAIT 8s", "wait 8s");
    reads_as("@2 wait until alt>9m", "@2 wait until alt > 9m");
    reads_as("wait until battery <= 25% for 2min", "wait until battery <= 25% for 2min");
    reads_as("wait until alt >= (h+1m) for t", "wait until alt >= (h + 1m) for t");
    reads_as("wait until not armed", "wait until not armed");
    reads_as("wait until not mode altitude hold for 5s", "wait until not mode \"altitude hold\" for 5s");
    reads_as("wait until mode (m)", "wait until mode (m)");
    reads_as("help wait", "help wait");
    reads_as("help variables", "help variables");

    refused("takeoff 10q", 1, 11, "not a unit");
    refused("takeoff 10 m", 1, 12, "10m");
    refused("@1-4 arm", 1, 1, "brackets");
    refused("goto north 10 sway 5", 1, 15, "not a mix");
    refused("goto north 10 south 5", 1, 15, "north and south");
    refused("goto alt 5 north 10", 1, 12, "last");
    refused("arm; fly", 1, 6, "not a command");
    refused("arm\nland\r\n takeoff", 3, 9, "length");
    refused("mode \"\xC3\xA9\xC3\xA9\" x", 1, 11, "Unexpected");   // counted in characters
    refused("param set A 5m", 1, 13, "without a unit");
    refused("@2 report vars", 1, 11, "console");
    refused("@2 { report vehicles }", 1, 13, "console");
    refused("@2 help", 1, 4, "console");
    refused("wait 8 s", 1, 8, "8s");
    refused("wait until alt < = 5m", 1, 18, "value to compare");
    refused("wait until not alt > 5", 1, 16, "turn the < or >");
    refused("wait until alt > 5 and armed", 1, 20, "one condition");
    refused("wait 5s for 5s", 1, 9, "goes with until");
    refused("wait = 5", 1, 1, "word of the language");
    refused("mode guided for", 1, 13, "Unexpected");
    refused("status", 1, 1, "Write report status");
    refused("@2 vars", 1, 4, "Write report vars");
    refused("param get A_B", 1, 7, "Write report param A_B");
    refused("report", 1, 7, "report takes status, alt");
    refused("report colour", 1, 8, "report takes status, alt");
    refused("report param", 1, 13, "name");
    refused("report alt 5", 1, 12, "Unexpected");
    refused("battery = 5", 1, 1, "word of the language");
    refused("let h = 5m", 1, 1, "Write h = 10m");
    refused("takeoff $h", 1, 9, "write h");
    refused("@$team arm", 1, 1, "write @team");
    refused("takeoff h + 5m", 1, 11, "brackets");
    refused("land = 5", 1, 1, "word of the language");
    refused("h = north", 1, 5, "word of the language");
    refused("goto north 10 heave 5", 1, 15, "up or down");
    refused("@2 { arm; fly }", 1, 11, "not a command");
    refused("land\n@2 { arm\nland", 2, 4, "closing }");
    refused("@2 { @3 arm }", 1, 6, "in front of the {");
    refused("@2 { h = 5 }", 1, 6, "before the {");
    refused("@2 { }", 1, 4, "no command");
    refused("arm }", 1, 5, "no {");
    refused("arm { land }", 1, 5, "after the vehicles");
    refused("h = " + std::string(100000, '('), 1, 205, "too long");
    refused("h = " + std::string(100000, '-') + "1", 1, 205, "too long");
    refused("goto 10", 1, 6, "somewhere");
    refused("arm\"x\"", 1, 4, "space");
    refused("takeoff " + std::string(400, '9'), 1, 9, "too large");
    refused("@99999999999 arm", 1, 2, "too large");

    check(swash::parse("fly\narm\ntakeoff").errors.size() == 2, "one error for each bad line");
    check(swash::parse("@2 {\nfly\narm\ntakeoff\n}\nland").errors.size() == 2, "and in a block");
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
