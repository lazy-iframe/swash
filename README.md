# Swain Shell (swash)

A small command language for vehicles. It is a C++17 library that knows nothing of MAVLink or
of any ground station: the program using it, the **host**, supplies the functions that do the
work. The console of [Free Body Problem](https://github.com/lazy-iframe/freebodyproblem) is its
first host.

**Draft 2**: commands and variables. `wait`, conditions and loops are reserved for later.

- [grammar.ebnf](grammar.ebnf): the grammar
- [examples/valid.swash](examples/valid.swash): lines that must parse
- [examples/invalid.swash](examples/invalid.swash): lines that must be refused
- [include/swash/](include/swash): the library's interface. Start with `host.hpp`

To build and test it, with CMake 3.20 or newer and any C++17 compiler:

```
cmake -S . -B build && cmake --build build && ctest --test-dir build
```

To use it in a CMake project, add it as a submodule, then:

```cmake
add_subdirectory(swash)
target_link_libraries(your_program PRIVATE swash)
```

It looks like this:

```
mode guided; arm; takeoff 10m
let h = 50m
@2 goto north 20 east 10 alt $h
@[1-4,6-7] rtl
```

## Using it from a program

Fill in a `Host` with the functions you have, give it to a `Session`, and call `poll()` once a
frame:

```cpp
swash::Host host;
host.vehicles = [&] { return std::vector<uint32_t>{ 1 }; };
host.selected = [&] { return std::optional<uint32_t>(1); };
host.print    = [&](std::string_view text, swash::Tone) { std::cout << text << "\n"; };
host.land     = [&](uint32_t vehicle) {
    swash::Pending reply;
    send_land(vehicle, [reply](bool ok) mutable { ok ? reply.accept() : reply.refuse("denied"); });
    return reply;   // answered later, when the vehicle has
};

swash::Session session(host);
session.run("land");
while (session.busy()) session.poll();
```

- A command whose function is missing is refused before anything on its line is sent
- `arm`, `disarm` and `interlock` also need `confirm`. Without it they are never sent
- `run()` and `poll()` do not block. `cancel()` is Ctrl-C
- The host has to answer every `Pending`, with a time limit of its own for a vehicle that says
  nothing. Letting go of one unanswered counts as a refusal
- It is all for one thread

What follows is what the grammar cannot say.

## Vehicles

| Prefix | Goes to |
|---|---|
| none | the vehicle on screen |
| `@2` | vehicle 2 |
| `@[1-4,6-7,9]` | 1, 2, 3, 4, 6, 7 and 9. A vehicle listed twice is sent the command once |
| `@all` | every connected vehicle |
| `@$team` | the vehicles in the variable `team`, set with `let team = @[1-4]` |

The numbers are the ones the GCS shows, `(2)`, not MAVLink system IDs.

If a listed vehicle is not connected, the command is refused and **no** vehicle is sent it.

Whom a line goes to is settled when it is entered. Selecting another vehicle, or one connecting,
while the line waits to be confirmed does not change it.

A group holds what was written, not the vehicles of that moment: `let team = @all` means
whoever is connected when `@$team` is used.

## Confirmation

`arm`, `disarm` and `interlock` are critical. A line holding any of them is confirmed once,
before anything on it is sent, by a question that names each critical action and its vehicles.
Turning it down drops the whole line. How it is asked is up to the host.

## Goto

A goto uses one frame. Mixing them is a syntax error.

| Frame | Words | Measured from |
|---|---|---|
| Compass | `north` `south` `east` `west` | the vehicle's position, along true north |
| Body | `nose` `tail` `port` `starboard` | the vehicle's position, along its heading |
| Position | `lat` `lon` | the globe, in degrees |

Both relative frames become metres north *N* and east *E*, then a latitude and longitude.

- **Compass**: *N* = north − south, *E* = east − west
- **Body**: with *f* = nose − tail, *r* = starboard − port, and *ψ* the heading clockwise
  from true north:
  - *N* = *f* cos *ψ* − *r* sin *ψ*
  - *E* = *f* sin *ψ* + *r* cos *ψ*

For `goto nose 10 starboard 5`:

| Heading | North | East |
|---|---|---|
| 0° | 10 | 5 |
| 90° | −5 | 10 |
| 180° | −10 | −5 |

- Position and heading are read once, when the command is sent. Turning afterwards does not
  move the target. Without a position, or a heading for the body frame, it is refused.
  If one of several vehicles lacks them, none is sent the goto
- Only heading counts, not pitch or roll: `nose 10` is 10 m over the ground, level
- With several vehicles, each works from its own position and heading. A compass goto keeps
  a formation's shape; a body goto does not, unless they all point the same way
- Many vehicles turn to face where they are going, so a second `goto nose 10` may head in a
  new direction

**Height**: `alt` is above home. `up` and `down` are from the current height. With none of
them the vehicle keeps its height.

## Values

| Unit | Kind |
|---|---|
| `m` `km` `ft` | length |
| `m/s` | speed |
| `s` | time |
| `deg` | angle |

- The unit touches the number: `10m`
- A bare number is in metres where a length is expected
- The wrong kind of unit is refused. No command takes a speed, time or angle yet
- Distances cannot be negative: write `south 20`, not `north -20`. `alt` can be, for a place
  below home
- A parameter's value is a bare number, in that parameter's own unit

## Variables

- `let h = 50m` sets one, `$h` uses it, `vars` lists them. Setting it again replaces it
- They belong to the console, not to a vehicle, and last until the app closes
- `$h` is a value and nothing else. It is never read as a command, whatever is in it
- Using one that is not set is an error

## Names

Commands and their words can be in any case. Units and variable names are case-sensitive. Mode
and parameter names are passed to the host as typed, and matching them is its business.

## Running a line

1. The whole line is parsed and checked first. A mistake anywhere means none of it runs
2. If anything on it is critical, it is confirmed
3. Statements run left to right. Each waits for the vehicle to accept the one before
4. If a vehicle refuses or does not answer, the rest of the line is dropped

Accepted is not finished: after `takeoff 10m; goto north 20`, the goto is sent as soon as the
takeoff is accepted, not at 10 m. Waiting for a height or a place needs `wait`, which is
reserved for a later version.

## Licence

[Apache License 2.0](LICENSE).
