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

struct Token {
    enum class Kind {
        Word, Number, Quantity, String, Target,
        Symbol,   // one of = ; ( ) { } + - * / < > <= >= ! == !=
        Newline,
        Bad,      // not a token; `text` says why
        End,
    };
    Kind        kind = Kind::End;
    Span        at;
    std::string text;    // a word or symbol as written, or a Bad token's message
    Value       value;   // the kinds that carry one
};

// Always ends in an End token.
std::vector<Token> lex(std::string_view source);

// ASCII only, whatever the locale: the language's own words are.
std::string lower(std::string_view s);
bool        is_reserved(std::string_view word);   // kept back for later versions
bool        is_keyword(std::string_view word);    // a command or a direction

} // namespace swash
