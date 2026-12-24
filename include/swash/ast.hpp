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

#pragma once
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <variant>
#include <vector>

// What a line of Swash says, once parsed. See grammar.ebnf for the language.
//
// Nothing here has been checked against the world: a variable may not be set, a
// length may be in seconds, a vehicle may not exist.
namespace swash {

// Where something was written: bytes [begin, end) of the source.
struct Span {
    size_t begin = 0, end = 0;
};

// ── Values ────────────────────────────────────────────────────────────────────

enum class Unit { None, Metre, Kilometre, Foot, MetrePerSecond, Second, Degree };

struct Number {
    double value = 0.0;
    Unit   unit  = Unit::None;
};

struct Variable {
    std::string name;   // without the "$"
};

// Vehicles by the numbers the host shows. Kept as ranges, never expanded here:
// @[1-4000000000] is only as big as it looks.
struct VehicleRange {
    uint32_t first = 0, last = 0;   // `last` below `first` is for the checks to refuse
};
struct VehicleList {
    bool                      all = false;   // @all, and `ranges` is empty
    std::vector<VehicleRange> ranges;
};

// The string is a "quoted one" or a bare word.
using Value = std::variant<Number, std::string, Variable, VehicleList>;

struct Operand {
    Value value;
    Span  at;
};

// ── Vehicle commands ──────────────────────────────────────────────────────────

struct Arm {};
struct Disarm {};
struct Interlock { bool high = false; };
struct Takeoff { Operand height; };
struct Land {};
struct ReturnToLaunch {};
struct SetMode { Operand name; };

enum class Direction { North, South, East, West, Nose, Tail, Port, Starboard };
struct Offset {
    Direction direction = Direction::North;
    Operand   length;
};

// Offsets from the vehicle. At least one is set.
struct Compass { std::optional<Offset> north_south, east_west; };
struct Body    { std::optional<Offset> nose_tail, port_starboard; };
struct Position { Operand lat, lon; };

struct Vertical {
    enum class Kind { Alt, Up, Down };   // above home; from the current height
    Kind    kind = Kind::Alt;
    Operand length;
};

struct Goto {
    std::variant<std::monostate, Compass, Body, Position> to;   // monostate: height only
    std::optional<Vertical> vertical;                           // absent: keep the height
};

struct Mission  { bool start = false; };   // false: pause
struct ParamGet { std::string name; };
struct ParamSet { std::string name; Operand value; };
struct Status {};

using Action = std::variant<Arm, Disarm, Interlock, Takeoff, Land, ReturnToLaunch, SetMode,
                            Goto, Mission, ParamGet, ParamSet, Status>;

// ── Statements ────────────────────────────────────────────────────────────────

struct Let  { std::string name; Operand value; };
struct Help { std::string topic; };   // empty: everything
struct Vars {};
struct Vehicles {};

struct VehicleCommand {
    std::optional<Operand> target;   // a VehicleList or a Variable; absent: the one on screen
    Action                 action;
};

struct Statement {
    std::variant<Let, Help, Vars, Vehicles, VehicleCommand> body;
    Span at;
};

// Whether the operator is to be asked before it is sent.
bool is_critical(const Action& action);

// Back to Swash, in one standard spelling. Parsing the result gives the same thing.
std::string to_string(const Action& action);
std::string to_string(const Statement& statement);

} // namespace swash
