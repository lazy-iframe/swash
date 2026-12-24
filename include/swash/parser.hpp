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
#include <string>
#include <string_view>
#include <vector>

#include "swash/ast.hpp"

namespace swash {

struct Error {
    Span        at;
    size_t      line   = 1;   // from 1
    size_t      column = 1;   // from 1, in characters
    std::string message;
};

struct ParseResult {
    std::vector<Statement> statements;   // empty if there are errors: nothing half-read runs
    std::vector<Error>     errors;       // at most one for each line, in order

    bool ok() const { return errors.empty(); }
};

// One line or a whole script. Never throws on what `source` holds.
ParseResult parse(std::string_view source);

} // namespace swash
