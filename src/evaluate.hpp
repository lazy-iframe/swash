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
#include <cstdint>
#include <functional>
#include <optional>
#include <string>

#include "swash/ast.hpp"

namespace swash {

struct Failure {
    Span        at;
    std::string message;
};

// What an expression comes to. With a reading in it that is not known, only what kind of
// value it will be: `value` then holds the right type and unit, and nothing else.
struct Result {
    Value value;
    bool  known    = true;
    bool  reported = false;   // there is a reading in it
};

using Readout = std::function<Result(const Reading&)>;

// Of an expression without variables or groups by name. Throws a Failure.
Result evaluate(const Operand& o, const Readout& read);

// For finding mistakes before anything is known: the kind of each reading.
Result unknown(const Reading& r);

void for_each_reading(const Operand& o, const std::function<void(const Reading&)>& f);
bool has_reading(const Operand& o);

// The vehicle that a reading, once checked, has in front of it: 2 in "@2 alt".
std::optional<uint32_t> vehicle_of(const Reading& r);

const char* kind_of(const Value& v);   // "a length"
bool        is_length(Unit u);
Number      standard(Number n);        // a length in metres, a time in seconds, others as they are

} // namespace swash
