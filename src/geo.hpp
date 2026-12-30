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
#include "swash/ast.hpp"
#include "swash/host.hpp"

namespace swash {

struct NorthEast { double north_m = 0.0, east_m = 0.0; };

// Both take lengths already resolved to metres.
NorthEast offset_of(const Compass& c);
NorthEast offset_of(const Body& b, double heading_deg);

// The point that far from `from`, on WGS84 and flat about `from`: "east" follows the
// parallel. Not a number within some 6 km of a pole, where it leads nowhere useful.
// The caller checks for that, and for a latitude past 90.
Pose::Point moved(Pose::Point from, NorthEast by);

// How far `to` is from `from` over the ground, in metres. For short distances, as moved() is.
double distance_between(Pose::Point from, Pose::Point to);

} // namespace swash
