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
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "swash/ast.hpp"

// What a program supplies for Swash to act on anything.
namespace swash {

// An answer that may come later. The host keeps a copy, returns another, and
// settles its own when the vehicle has replied:
//
//     swash::Pending reply;
//     when_acknowledged([reply](bool ok) mutable { ok ? reply.accept() : reply.refuse("denied"); });
//     return reply;
//
// The first answer counts. If the host lets go of every copy without answering,
// that is a refusal, so a lost reply cannot hold the session up. Not thread-safe:
// settle it on the thread that calls Session::poll().
class Pending {
public:
    Pending() : state_(std::make_shared<State>()) {}

    static Pending accepted(std::string text = {}) { Pending p; p.accept(std::move(text)); return p; }
    static Pending refused(std::string reason)     { Pending p; p.refuse(std::move(reason)); return p; }

    // `text`, if any, is shown to the operator: a parameter's value, a status.
    void accept(std::string text = {})   { settle(Answer::Accepted, std::move(text)); }
    void refuse(std::string reason)      { settle(Answer::Refused, std::move(reason)); }

    bool settled() const               { return state_->answer != Answer::None || state_.use_count() == 1; }
    bool ok() const                    { return state_->answer == Answer::Accepted; }
    const std::string& text() const    { return state_->text; }

private:
    enum class Answer { None, Accepted, Refused };
    struct State {
        Answer      answer = Answer::None;
        std::string text;
    };
    void settle(Answer a, std::string text)
    {
        if (state_->answer != Answer::None) return;
        state_->answer = a;
        state_->text   = std::move(text);
    }
    std::shared_ptr<State> state_;
};

// What is known of where a vehicle is. Leave out what is not: a goto that needs it
// is refused, which a made-up zero would not be.
struct Pose {
    struct Point { double lat = 0.0, lon = 0.0; };   // degrees
    std::optional<Point>  position;
    std::optional<double> heading_deg;   // clockwise from true north
    std::optional<double> height_m;      // above home
};

struct GotoTarget {
    double lat = 0.0, lon = 0.0;   // degrees
    double height_m = 0.0;         // above home
};

// The critical actions of a line, for one question to the operator.
struct Confirmation {
    struct Item {
        std::string           action;     // "arm", "interlock high"
        std::vector<uint32_t> vehicles;
    };
    std::vector<Item> items;
};

enum class Tone { Normal, Error };

// Any function may be left empty. A command whose function is missing is refused
// before anything on its line is sent. None may throw.
//
// Vehicles go by the numbers the host shows its operator. A number has to go on
// meaning the same vehicle for as long as a line is running.
struct Host {
    using Vehicle = uint32_t;

    // ── What there is ─────────────────────────────────────────────────────────
    std::function<std::vector<Vehicle>()>    vehicles;    // connected now
    std::function<std::optional<Vehicle>()>  selected;    // for a command without a prefix
    std::function<Pose(Vehicle)>             pose;
    std::function<std::string(Vehicle)>      describe;    // a line for `vehicles`

    // Why this vehicle can never do this, or empty: no such mode, no interlock. Asked
    // before anything is sent, with variables filled in and lengths in metres. Not
    // the place for "wrong mode now", since an earlier command may change the mode.
    std::function<std::string(Vehicle, const Action&)> unsupported;

    // ── The operator ──────────────────────────────────────────────────────────
    std::function<void(std::string_view, Tone)>    print;
    std::function<Pending(const Confirmation&)>    confirm;   // accept is yes. Without it,
                                                              // nothing critical is sent
    // ── Commands ──────────────────────────────────────────────────────────────
    std::function<Pending(Vehicle)>                             arm;
    std::function<Pending(Vehicle)>                             disarm;
    std::function<Pending(Vehicle, bool high)>                  interlock;
    std::function<Pending(Vehicle, double height_m)>            takeoff;
    std::function<Pending(Vehicle)>                             land;
    std::function<Pending(Vehicle)>                             return_to_launch;
    std::function<Pending(Vehicle, const std::string& mode)>    set_mode;
    std::function<Pending(Vehicle, const GotoTarget&)>          go_to;
    std::function<Pending(Vehicle)>                             mission_start;
    std::function<Pending(Vehicle)>                             mission_pause;
    std::function<Pending(Vehicle, const std::string& name)>    param_get;
    std::function<Pending(Vehicle, const std::string& name, double value)> param_set;
    std::function<Pending(Vehicle)>                             status;
};

} // namespace swash
