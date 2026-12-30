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
        "let", "x", "x =", "=", ";", "(", ")", "{", "}", "+", "-", "*", "/", "@2 {", "if", "else", "repeat", "repeat 2 {", "repeat x while alt > 1 {", "if alt > 1", "if armed {", "} else {", "@2 alt", "alt", "armed", "arrived", "\n", "\r\n", "10", "10m", "-5", "2.5ft", "$x", "@2", "@[1-4,6]",
        "@x", "@[x,2]", "5m/s", "m/s", "wait", "until", "wait until alt", "not", "armed", "for", "<", ">=", "==", "!=", "!", "true", "and", "or", "x and", "x ==", "5%", "2min", "@all", "@[", "\"", "\"a b\"", "#", "param", "set", "get", "report", "status", "vars", "while", "\\", "\xE2\x86\x92",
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
    reads_as("wait until alt >= (h+1m) for t", "wait until alt >= h + 1m for t");
    reads_as("wait until alt==9m", "wait until alt == 9m");
    reads_as("wait until heading == -h for t", "wait until heading == -h for t");
    reads_as("wait until !alt>9m", "wait until (not alt) > 9m");
    reads_as("wait until not alt > 9m", "wait until not alt > 9m");
    reads_as("wait until alt != 9m for 5s", "wait until alt != 9m for 5s");
    reads_as("wait until (mode altitude hold) == armed", "wait until mode \"altitude hold\" == armed");
    reads_as("ALT", "alt");
    reads_as("wait until alt > 9m AND speed < 1m/s for 5s", "wait until alt > 9m and speed < 1m/s for 5s");
    reads_as("wait until mode altitude hold and armed or not mode auto for 5s",
             "wait until mode \"altitude hold\" and armed or not mode \"auto\" for 5s");
    reads_as("a or b and c", "a or b and c");
    reads_as("(a or b) and c", "(a or b) and c");
    reads_as("(a and b) or c", "a and b or c");
    reads_as("a and (b and c)", "a and (b and c)");
    reads_as("not a and b", "not a and b");
    reads_as("not (a and b)", "not (a and b)");
    reads_as("(a and b) == c", "(a and b) == c");
    reads_as("ok = a and 1 < 2", "ok = a and 1 < 2");
    reads_as("alt / 2 < h", "alt / 2 < h");
    reads_as("(mode guided)", "(mode \"guided\")");
    reads_as("@1 alt", "@1 alt");
    reads_as("IF alt>5m{land}", "if alt > 5m { land }");
    reads_as("@[1-3] if armed { rtl; } Else { land; report alt }", "@[1-3] if armed { rtl } else { land; report alt }");
    reads_as("if a { land }\n\n# so\nelse if b {\n rtl\n}\nelse { arm }", "if a { land } else if b { rtl } else { arm }");
    reads_as("if a { land } else { if b { rtl } }", "if a { land } else if b { rtl }");
    reads_as("if a { if b { land } else { rtl } }", "if a { if b { land } else { rtl } }");
    reads_as("@2 { arm; if mode auto { land }; rtl }", "@2 { arm; if mode \"auto\" { land }; rtl }");
    reads_as("if a { h; (mode x) }", "if a { h; (mode \"x\") }");
    reads_as("REPEAT 4{land}", "repeat 4 { land }");
    reads_as("@[1-3] repeat (n+1) While (alt>5m) and armed {\n land\n report alt; }",
             "@[1-3] repeat (n + 1) while alt > 5m and armed { land; report alt }");
    reads_as("repeat n while mode altitude hold { if a { land } else { rtl } }",
             "repeat n while mode \"altitude hold\" { if a { land } else { rtl } }");
    reads_as("if a { repeat 2 { land } }", "if a { repeat 2 { land } }");
    reads_as("help while", "help repeat");
    reads_as("Script LIST", "script list");
    reads_as("script check 2-legs", "script check \"2-legs\"");
    reads_as("script show run", "script show \"run\"");
    refused("script check", 1, 13, "script check survey");
    refused("script show", 1, 12, "script show survey");
    for (const char* n : { "survey", "survey.swash", "2-legs", "2legs", "land", "if", "1.5m", "north_field", "\xC3\xA9t\xC3\xA9", "-a", "." })
        reads_as(std::string("script run ") + n + " # so", std::string("script run \"") + n + "\"");
    reads_as("script run \"north field\"", "script run \"north field\"");
    refused("script", 1, 7, "needs list");
    refused("script survey", 1, 8, "needs list");
    refused("script run", 1, 11, "needs a name");
    refused("script run ; land", 1, 12, "needs a name");
    refused("script run 5m/s", 1, 12, "quotes");
    refused("script run ../a", 1, 14, "");
    refused("script run a b", 1, 14, "Unexpected");
    refused("script = 5", 1, 1, "cannot be a name");
    refused("@2 script list", 1, 4, "no vehicles");
    refused("@2 { script run a }", 1, 6, "no vehicles");
    refused("repeat", 1, 7, "needs a number");
    refused("repeat 4m { land }", 1, 8, "without a unit");
    refused("repeat 4", 1, 9, "goes in { }");
    refused("repeat 4 times { land }", 1, 10, "goes in { }");
    refused("repeat 4 while { land }", 1, 16, "needs a condition");
    refused("repeat 4 while a = 5 { land }", 1, 18, "write ==");
    refused("repeat while a { land }", 1, 8, "needs a limit");
    refused("while a { land }", 1, 1, "goes with repeat");
    refused("repeat 4 { land", 1, 10, "closing } is missing");
    refused("repeat 4 { land } else { rtl }", 1, 19, "after the } of an if");
    refused("if", 1, 3, "needs a condition");
    refused("if a", 1, 5, "goes in { }");
    refused("if a = 5 { land }", 1, 6, "write ==");
    refused("if a { land", 1, 6, "closing } is missing");
    refused("land; else { rtl }", 1, 7, "after the } of an if");
    refused("if a { land }; else { rtl }", 1, 16, "after the } of an if");
    refused("land else { rtl }", 1, 6, "after the } of an if");
    refused("@2 if a { h }", 1, 11, "not a command");
    refused("if a { land } rtl", 1, 15, "Unexpected");
    {   // One mistake is one error, whatever is around it.
        const auto errors = [](const std::string& s) { return swash::parse(s).errors.size(); };
        check(errors("if alt > { land } else { rtl }\nland") == 1, "a condition");
        check(errors("if alt > {\n land\n}\nelse {\n rtl\n}\nland") == 1, "on several lines");
        check(errors("@2 {\n if alt > {\n land\n }\n else { rtl }\n land\n}\nland") == 1, "in a block");
        check(errors("if a {\n fly 1\n land\n} else {\n takeoff\n}\nfly 2") == 3, "one on each side and one after");
        std::string deep;
        for (int i = 0; i < 100000; ++i) deep += "if a { ";
        check(errors(deep) >= 1, "very deep");
        deep = "if a { land }";
        for (int i = 0; i < 100000; ++i) deep += " else if a { land }";
        check(errors(deep) == 1, "very long");
    }
    reads_as("@[1-3] ALT>5m and armed", "@[1-3] alt > 5m and armed");
    reads_as("@1 not armed", "@1 not armed");
    reads_as("@1 (mode guided)", "@1 (mode \"guided\")");
    reads_as("@1 mode guided", "@1 mode \"guided\"");
    reads_as("@1 alt > @2 alt + 5m", "@1 alt > @2 alt + 5m");
    reads_as("(@1 alt) > @team alt", "(@1 alt > @team alt)");
    reads_as("(@2) == @2", "(@2 == @2)");
    reads_as("not @1 mode guided", "not @1 mode \"guided\"");
    reads_as("wait until @1 mode auto and @[2,3] armed", "wait until @1 mode \"auto\" and @[2,3] armed");
    reads_as("@2 { alt; armed and h < alt }", "@2 { alt; armed and h < alt }");
    reads_as("@2 h < alt", "@2 h < alt");
    reads_as("wait until not armed", "wait until not armed");
    reads_as("wait until ARRIVED and @2 arrived for 5s", "wait until arrived and @2 arrived for 5s");
    reads_as("wait until not mode altitude hold for 5s", "wait until not mode \"altitude hold\" for 5s");
    reads_as("wait until mode (m)", "wait until mode (m)");
    reads_as("help wait", "help wait");
    reads_as("help variables", "help variables");

    reads_as("4+2", "4 + 2");
    reads_as("(4*2)", "4 * 2");
    reads_as("not 4", "not 4");
    reads_as("!4", "not 4");
    reads_as("d", "d");
    reads_as("d==5", "d == 5");
    reads_as("d!=5", "d != 5");
    reads_as("d -5", "d - 5");
    reads_as("TRUE", "true");
    reads_as("not d == 5", "not d == 5");
    reads_as("!d == 5", "(not d) == 5");
    reads_as("!(d == 5)", "not d == 5");
    reads_as("!!d", "not not d");
    reads_as("-!d", "-(not d)");
    reads_as("1 + 2 < 2 * 3", "1 + 2 < 2 * 3");
    reads_as("(a < b) == (c >= d)", "(a < b) == (c >= d)");
    reads_as("(a == b) + 1", "(a == b) + 1");
    reads_as("ok = not (h > 5m)", "ok = not h > 5m");
    reads_as("takeoff (h == 5m)", "takeoff (h == 5m)");

    refused("takeoff 10q", 1, 11, "not a unit");
    refused("takeoff 10 m", 1, 12, "10m");
    refused("@1-4 arm", 1, 1, "brackets");
    refused("goto north 10 sway 5", 1, 15, "not a mix");
    refused("goto north 10 south 5", 1, 15, "north and south");
    refused("goto alt 5 north 10", 1, 12, "last");
    refused("arm; fly 5", 1, 6, "not a command");
    refused("arm\nland\r\n takeoff", 3, 9, "length");
    refused("mode \"\xC3\xA9\xC3\xA9\" x", 1, 11, "Unexpected");   // counted in characters
    refused("param set A 5m", 1, 13, "without a unit");
    refused("@2 report vars", 1, 11, "console");
    refused("@2 { report vehicles }", 1, 13, "console");
    refused("@2 help", 1, 4, "console");
    refused("wait 8 s", 1, 8, "8s");
    refused("wait until alt < = 5m", 1, 18, "A value is needed");
    refused("wait until alt = 5m", 1, 16, "write ==");
    refused("wait until alt = = 5m", 1, 16, "write ==");
    refused("wait until alt === 5m", 1, 18, "A value is needed");
    refused("wait until alt 5m", 1, 16, "comparison is needed after alt");
    refused("wait until mode == guided", 1, 17, "nothing between");
    refused("(h) = 5m", 1, 5, "write ==");
    refused("wait until", 1, 11, "something to wait for");
    refused("alt 5m", 1, 1, "not a command");
    refused("@2 alt 5m", 1, 4, "not a command");
    refused("@2 h", 1, 4, "not a command");
    refused("@2 { @3 alt }", 1, 6, "in front of the {");
    refused("armed and @2 not armed", 1, 14, "not @2 armed");
    refused("armed and @2 (alt > 5m)", 1, 14, "straight in front");
    refused("@1 @2 alt", 1, 4, "command is needed");
    refused("takeoff alt", 1, 9, "needs a length");
    {
        std::string deep;
        for (int i = 0; i < 100000; ++i) deep += "mode (";
        refused(deep, 1, 390, "too long");
    }
    refused("1 < 2 < 3", 1, 7, "two values");
    refused("true == not false", 1, 9, "brackets");
    refused("d == ", 1, 6, "A value is needed");
    refused("d 5", 1, 1, "not a command");
    refused("4 5", 1, 3, "Unexpected");
    refused(std::string(100000, '!') + "1", 1, 65, "too long");
    refused("wait until alt > 5 and", 1, 23, "A value is needed");
    refused("wait 5s and armed", 1, 9, "between conditions");
    refused("arm and takeoff 5", 1, 5, "write ;");
    refused("a && b", 1, 3, "Write and");
    refused("a || b", 1, 3, "Write or");
    refused("d & 1", 1, 3, "not allowed");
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
    refused("h = " + std::string(100000, '('), 1, 69, "too long");
    refused("h = " + std::string(100000, '-') + "1", 1, 69, "too long");
    refused("goto 10", 1, 6, "somewhere");
    refused("arm\"x\"", 1, 4, "space");
    refused("takeoff " + std::string(400, '9'), 1, 9, "too large");
    refused("@99999999999 arm", 1, 2, "too large");

    check(swash::parse("fly 5\narm\ntakeoff").errors.size() == 2, "one error for each bad line");
    check(swash::parse("@2 {\nfly\narm\ntakeoff\n}\nland").errors.size() == 2, "and in a block");
    check(swash::parse("").ok() && swash::parse(" ;; # x\n\n").statements.empty(), "nothing is fine");
    check(swash::parse("mode guided; arm").statements.size() == 2, "two statements on a line");

    const auto critical = [](const char* s) {
        const swash::ParseResult r = swash::parse(s);
        return r.ok() && is_critical(std::get<swash::VehicleCommand>(r.statements.at(0).body).action);
    };
    check(critical("arm") && critical("@all disarm") && critical("interlock low"), "critical actions");
    check(critical("repeat 2 { arm }") && !critical("repeat 2 { land }"), "critical inside a repeat");
    check(critical("if a { land } else if b { arm }") && !critical("if a { land }"), "critical inside an if");
    check(!critical("land") && !critical("rtl") && !critical("takeoff 5"), "actions that are not");

    noise();
    std::cout << (s_failures ? "FAILED" : "ok") << "\n";
    return s_failures ? 1 : 0;
}
