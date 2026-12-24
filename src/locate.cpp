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

#include "locate.hpp"

#include <utility>

namespace swash {

Error locate(std::string_view source, Span at, std::string message)
{
    Error e;
    e.at      = at;
    e.message = std::move(message);
    for (size_t i = 0; i < at.begin && i < source.size(); ++i) {
        if (source[i] == '\n') {
            ++e.line;
            e.column = 1;
        } else if ((source[i] & 0xC0) != 0x80) {   // the start of a character
            ++e.column;
        }
    }
    return e;
}

} // namespace swash
