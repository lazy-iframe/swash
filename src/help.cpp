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

#include "help.hpp"

#include "lexer.hpp"

namespace swash {
namespace {

struct Entry { const char *name, *usage, *what; };

constexpr Entry ENTRIES[] = {
    { "arm",       "arm",                         "Arm. Asks first" },
    { "disarm",    "disarm",                      "Disarm. Asks first" },
    { "interlock", "interlock high|low",          "Set the motor interlock. Asks first" },
    { "takeoff",   "takeoff 10m",                 "Take off to a height above home" },
    { "land",      "land",                        "Land here" },
    { "rtl",       "rtl",                         "Return to launch" },
    { "mode",      "mode guided",                 "Change flight mode" },
    { "goto",      "goto north 20 east 10 alt 50",
      "Go somewhere. north south east west follow the compass, lat and lon are a position.\n"
      "surge 10 sway 5 heave 2 is 10 m forward, 5 m to the right and 2 m up as the vehicle\n"
      "points, and negative the other way. End with alt for a height above home, or up or\n"
      "down from the current one. The line goes on at once: wait until arrived holds it up" },
    { "mission",   "mission start|pause",         "Start or pause the mission" },
    { "param",     "param set NAME 5",            "Change a parameter. report param NAME reads it" },
    { "report",    "report alt",
      "Ask the vehicle for something. report takes status, alt, heading, speed, battery,\n"
      "mode, position, armed or param NAME, and vehicles or vars, which are about the console" },
    { "status",    "report status",               "How the vehicle is" },
    { "wait",      "wait until alt > 9m",
      "Hold up the rest of the line, until every vehicle named is there at once. Takes any\n"
      "expression with alt, speed, battery, heading, armed, arrived or mode NAME in it. arrived is\n"
      "at the end of the last goto on the line, and still. It gives up after 60 s, or as long as you say: wait until not armed for 2min. wait 8s just waits" },
    { "if",        "if alt > 5m { land }",
      "Do something only if it is so. Decided for each vehicle: @[1-3] if battery < 30% { rtl }\n"
      "sends rtl to those that are low. else { } is for the others, and else if asks again" },
    { "repeat",    "repeat 4 { goto surge 20; wait until arrived }",
      "Do it again, up to 100 times. repeat 10 while battery > 30% { } looks before each time, and is\n"
      "over for each vehicle once it is false. Whatever is refused or runs out of time ends it all" },
    { "variables", "h = 10m",                     "Set a variable, used as takeoff h. Arithmetic goes in\n"
                                                  "brackets: takeoff (h + 5m). Text goes in quotes:\n"
                                                  "m = \"guided\", used as mode (m)" },
    { "expressions", "4 + 2",                     "Show what something comes to. Takes + - * / and brackets,\n"
                                                  "== != < <= > >= to compare, and, or and not for\n"
                                                  "conditions. The result can be kept: ok = h > 5m. alt, speed,\n"
                                                  "battery, heading, armed, arrived and (mode NAME) are what the vehicle reports" },
    { "groups",    "@[1-4] { arm; takeoff 10m }", "Several commands to the same vehicles. A group can\n"
                                                  "have a name: team = @[1-4], used as @team" },
    { "vars",      "report vars",                 "List the variables" },
    { "vehicles",  "report vehicles",             "List the connected vehicles" },
    { "script",    "script run survey",
      "Run a script, all of it checked first, on a line by itself. script list lists them,\n"
      "script check survey only looks for mistakes, and script show survey prints it" },
    { "help",      "help goto",                   "This list, or more about one command" },
};

} // namespace

std::string help_text(const std::string& topic)
{
    const std::string want = lower(topic);
    std::string       out;
    for (const Entry& e : ENTRIES) {
        if (!want.empty() && want != e.name) continue;
        const std::string what = e.what;
        if (!want.empty()) return std::string(e.usage) + "\n" + what;
        std::string line = e.usage;
        line.resize(line.size() < 34 ? 34 : line.size() + 2, ' ');
        out += line + what.substr(0, what.find_first_of(".\n")) + "\n";
    }
    if (!want.empty()) return {};
    return out + "A vehicle answers WILCO if it will do something, UNABLE if it will not\n"
                 "Start a line with @2, @[1-4,6] or @all to choose vehicles. ; separates commands";
}

} // namespace swash
