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

#include "geo.hpp"

#include <cmath>
#include <limits>

namespace swash {
namespace {

constexpr double DEG = 3.14159265358979323846 / 180.0;

// Metres along `positive`, less those the other way.
double along(const std::optional<Offset>& o, Direction positive)
{
    if (!o) return 0.0;
    const double m = std::get<Number>(o->length.value).value;
    return o->direction == positive ? m : -m;
}

} // namespace

NorthEast offset_of(const Compass& c)
{
    return { along(c.north_south, Direction::North), along(c.east_west, Direction::East) };
}

NorthEast offset_of(const Body& b, double heading_deg)
{
    const double f = b.surge ? std::get<Number>(b.surge->value).value : 0.0;
    const double r = b.sway  ? std::get<Number>(b.sway->value).value  : 0.0;
    const double c = std::cos(heading_deg * DEG), s = std::sin(heading_deg * DEG);
    return { f * c - r * s, f * s + r * c };
}

Pose::Point moved(Pose::Point from, NorthEast by)
{
    constexpr double A = 6378137.0, F = 1.0 / 298.257223563, E2 = F * (2.0 - F);
    const double s = std::sin(from.lat * DEG), w = 1.0 - E2 * s * s;
    const double prime    = A / std::sqrt(w);              // radius of curvature, east-west
    const double meridian = A * (1.0 - E2) / (w * std::sqrt(w));   // and north-south

    Pose::Point p;
    p.lat = from.lat + by.north_m / meridian / DEG;
    const double parallel = std::cos(from.lat * DEG);
    if (parallel < 0.001) {
        p.lon = std::numeric_limits<double>::quiet_NaN();
        return p;
    }
    p.lon = std::remainder(from.lon + by.east_m / (prime * parallel) / DEG, 360.0);   // across the date line
    return p;
}

} // namespace swash
