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
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "swash/host.hpp"
#include "swash/parser.hpp"

namespace swash {

// A command ready to send. Which vehicles it is for is settled here and not looked
// at again: the operator may select another, or one may connect, while a line waits
// to be confirmed, and neither may change whom it goes to.
struct Send {
    std::vector<uint32_t> vehicles;   // in order, each once
    Action                action;     // no variables; lengths in metres
};

// An expression to work out when its turn comes, for each of the vehicles. None if there
// is no reading in it.
struct Show {
    Operand               value;
    std::vector<uint32_t> vehicles;
};

// An `if`, to decide for each of the vehicles when its turn comes. The steps inside are for
// all of them until then.
struct Steps;
struct Branch {
    Operand                      condition;
    std::vector<uint32_t>        vehicles;
    std::shared_ptr<const Steps> then, otherwise;   // neither is null
};

// A `repeat`, or what is left of one: `pass` of them are behind it. As with a Branch, whom the
// steps inside are for is settled when their turn comes.
struct Loop {
    int                          count = 0, pass = 0;
    std::optional<Operand>       condition;
    std::vector<uint32_t>        vehicles;
    std::shared_ptr<const Steps> body;   // not null
};

using Step = std::variant<Assignment, Show, Help, Vars, Vehicles, ScriptList, Send, Branch, Loop>;
struct Steps { std::vector<Step> list; };

struct Plan {
    std::vector<Step>  steps;    // empty if there is an error
    std::vector<Error> errors;
    std::vector<Error> warnings;
};

// How long `wait until` waits when the line does not say.
constexpr double WAIT_LIMIT_S = 60.0;

// The most times that a `repeat` can.
constexpr int REPEAT_LIMIT = 100;

// Everything that can be known to be wrong before anything is sent. The first mistake, or with
// `all` the first of each statement, as far as those after one can be judged.
Plan check(std::string_view source, const std::vector<Statement>& statements,
           std::map<std::string, Value> variables, const Host& host, bool all = false);

} // namespace swash
