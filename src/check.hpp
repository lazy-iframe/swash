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

using Step = std::variant<Assignment, Help, Vars, Vehicles, Send>;

struct Plan {
    std::vector<Step>    steps;   // empty if there is an error
    std::optional<Error> error;   // the first
};

// How long `wait until` waits when the line does not say.
constexpr double WAIT_LIMIT_S = 60.0;

// Everything that can be known to be wrong before anything is sent.
Plan check(std::string_view source, const std::vector<Statement>& statements,
           std::map<std::string, Value> variables, const Host& host);

} // namespace swash
