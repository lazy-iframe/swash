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
#include <memory>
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

enum class Unit { None, Metre, Kilometre, Foot, MetrePerSecond, Second, Minute, Degree, Percent };

struct Number {
    double value = 0.0;
    Unit   unit  = Unit::None;
};

struct Boolean {
    bool value = false;
};

struct Variable {
    std::string name;
};

// Vehicles by the numbers the host shows. Kept as ranges, never expanded here:
// @[1-4000000000] is only as big as it looks.
struct VehicleRange {
    uint32_t first = 0, last = 0;   // `last` below `first` is for the checks to refuse
};
struct VehicleList {
    bool                      all = false;   // @all, and the others are empty
    std::vector<VehicleRange> ranges;
    std::vector<std::string>  groups;        // variables: @team, or in a list @[team,6]
};

struct Operand;

// Never changed once made, so copies share it.
struct Operation {
    enum class Op {
        Add, Subtract, Multiply, Divide, Negate,
        Equal, NotEqual, Less, LessEqual, Greater, GreaterEqual, Not, And, Or,
    };
    Op                             op = Op::Add;
    std::shared_ptr<const Operand> left, right;   // Negate and Not have only `left`
};

// Something a vehicle reports, as it is at the moment it is looked at.
struct Reading {
    // Arrived: at the end of the last goto on the line. Worked out here, not by the host.
    enum class What { Alt, Heading, Speed, Battery, Armed, Mode, Arrived };
    What                           what = What::Alt;
    std::shared_ptr<const Operand> mode;   // Mode: which one. True while the vehicle is in it
    std::shared_ptr<const Operand> of;     // @2 alt: a VehicleList. Null: of whom the statement is for
};

// Once worked out, only a Number, a Boolean, text or a VehicleList without groups is
// left. That is all a host or Session::variables() ever sees.
using Value = std::variant<Number, Boolean, std::string, Variable, VehicleList, Reading, Operation>;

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

enum class Direction { North, South, East, West };
struct Offset {
    Direction direction = Direction::North;
    Operand   length;
};

// Offsets from the vehicle. At least one is set.
struct Compass { std::optional<Offset> north_south, east_west; };
struct Body    { std::optional<Operand> surge, sway; };   // forward and to the right, or if
                                                         // negative back and to the left
struct Position { Operand lat, lon; };

struct Vertical {
    enum class Kind { Alt, Up, Down, Heave };   // above home; the rest from the current
                                                // height, heave being up or if negative down
    Kind    kind = Kind::Alt;
    Operand length;
};

struct Goto {
    std::variant<std::monostate, Compass, Body, Position> to;   // monostate: height only
    std::optional<Vertical> vertical;                           // absent: keep the height
};

struct Mission  { bool start = false; };   // false: pause
struct ParamSet { std::string name; Operand value; };

// Asks, and changes nothing.
struct Report {
    enum class What { Status, Alt, Heading, Speed, Battery, Mode, Position, Armed, Param };
    What        what = What::Status;
    std::string param;   // Param: which one
};

// Sends nothing. Holds up the line for `time` or, with `until`, for that at most.
struct Wait {
    std::optional<Operand> until;    // an expression with a Reading in it
    std::optional<Operand> time;     // the checker fills in the usual limit
};

// 4 + 2, or alt > 5m: shows what it comes to, for each vehicle if there is a Reading in it.
struct Evaluate { Operand value; };

// if alt > 5m { land } else { rtl }: decided for each vehicle, and each side is for those it
// fell to. Never handed to a host, which only gets what is inside.
struct Commands;
struct If {
    Operand                         condition;
    std::shared_ptr<const Commands> then, otherwise;   // `otherwise` may be null
};

// repeat 4 while battery > 30% { goto surge 20; wait until arrived }: `count` times at most.
// The condition, if there is one, is looked at before each pass, for each vehicle, and those for
// which it is false are done. Never handed to a host either.
struct Repeat {
    Operand                         count;
    std::optional<Operand>          condition;
    std::shared_ptr<const Commands> body;
};

using Action = std::variant<Arm, Disarm, Interlock, Takeoff, Land, ReturnToLaunch, SetMode,
                            Goto, Mission, ParamSet, Report, Wait, Evaluate, If, Repeat>;

struct Command {
    Action action;
    Span   at;
};
struct Commands { std::vector<Command> list; };

// ── Statements ────────────────────────────────────────────────────────────────

struct Assignment { std::string name; Operand value; };
struct Help { std::string topic; };   // empty: everything
struct Vars {};       // report vars
struct Vehicles {};   // report vehicles
struct ScriptList {};                      // script list
// script run survey: a line by itself.
struct ScriptUse { enum class What { Run, Check, Show }; What what; std::string name; };

struct VehicleCommand {
    std::optional<Operand> target;   // a VehicleList or a Variable; absent: the one on screen
    Action                 action;
};

// @2 { arm; takeoff 10m }: one after another, each to all of the vehicles.
struct Block {
    Operand              target;
    std::vector<Command> commands;
};

struct Statement {
    std::variant<Assignment, Help, Vars, Vehicles, ScriptList, ScriptUse, VehicleCommand, Block> body;
    Span at;
};

// Whether the operator is to be asked before it is sent. An `if` or `repeat`: whether anything in it is.
bool is_critical(const Action& action);

// The modes an expression asks about, once worked out: guided in "mode guided".
std::vector<std::string> modes_named(const Operand& expression);

// Back to Swash, in one standard spelling. Parsing the result gives the same thing.
std::string to_string(const Action& action);
std::string to_string(const Operand& expression);
std::string to_string(const Statement& statement);

} // namespace swash
