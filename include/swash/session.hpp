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
#include <string>
#include <string_view>

#include "swash/host.hpp"

namespace swash {

// One console: its variables, and the line it is running. Never blocks: run()
// starts a line and poll() carries it on as answers arrive. One thread only.
class Session {
public:
    explicit Session(Host host);
    ~Session();
    Session(Session&&) noexcept;
    Session& operator=(Session&&) noexcept;

    // Runs a line, or a whole script as if it were one. All of it is parsed and
    // checked before any of it is sent, and mistakes go to Host::print. False if it
    // was refused, or if the last one is still running.
    bool run(std::string_view source);

    // Once per frame, or as often as answers should be noticed.
    void poll();

    // Ctrl-C: sends nothing more. What a vehicle has been sent is not undone.
    void cancel();

    bool busy() const;
    const std::map<std::string, Value>& variables() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace swash
