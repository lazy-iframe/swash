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
      "Go somewhere. north south east west follow the compass, nose tail port starboard\n"
      "follow the vehicle's heading, lat and lon are a position. End with alt for a height\n"
      "above home, or up or down from the current one" },
    { "mission",   "mission start|pause",         "Start or pause the mission" },
    { "param",     "param get NAME, param set NAME 5", "Read or change a parameter" },
    { "status",    "status",                      "How the vehicle is" },
    { "let",       "let h = 10m",                 "Set a variable, used as $h. A group of vehicles\n"
                                                  "is let team = @[1-4], used as @$team" },
    { "vars",      "vars",                        "List the variables" },
    { "vehicles",  "vehicles",                    "List the connected vehicles" },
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
    return out + "Start a line with @2, @[1-4,6] or @all to choose vehicles. ; separates commands";
}

} // namespace swash
