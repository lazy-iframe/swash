# *Swa*in *Sh*ell (*swash*)

A small command language for vehicles. It is a C++17 library that knows nothing of MAVLink or
of any ground station: the program using it, the **host**, supplies the functions that do the
work. The console of [Free Body Problem](https://github.com/lazy-iframe/freebodyproblem) is its
first host.

**Draft 8**: commands, reports, waits, variables, expressions, `if` and `repeat`.

- [grammar.ebnf](grammar.ebnf): the grammar
- [examples/valid.swash](examples/valid.swash): lines that must parse
- [examples/invalid.swash](examples/invalid.swash): lines that must be refused
- [include/swash/](include/swash): the library's interface. Start with `host.hpp`

To build and test it, with CMake 3.16 or newer and any C++17 compiler:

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
h = 50m
@2 goto north 20 east 10 alt h

team = @[1-4,6-7]
@team {
    mode guided
    goto surge 10 sway 5 alt (h + 5m)
}
```

## Using it from a program

Fill in a `Host` with the functions you have, give it to a `Session`, and call `poll()` once a
frame:

```cpp
swash::Host host;
host.vehicles = [&] { return std::vector<uint32_t>{ 1 }; };
host.selected = [&] { return std::optional<uint32_t>(1); };
host.print    = [&](std::string_view text, swash::Tone, swash::Span) { std::cout << text << "\n"; };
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
- `scripts` and `script` list and read the files for `script list`, `script run` and the others
- `run()` and `poll()` do not block. `cancel()` is Ctrl-C
- `accept()` and `refuse()` are for what the vehicle said, `fail()` for anything else that went wrong
- The host has to answer every `Pending`, with a time limit of its own for a vehicle that says
  nothing. Letting go of one unanswered counts as no answer
- It is all for one thread

What follows is what the grammar cannot say.

## Vehicles

| Prefix | Goes to |
|---|---|
| none | the vehicle on screen |
| `@2` | vehicle 2 |
| `@[1-4,6-7,9]` | 1, 2, 3, 4, 6, 7 and 9. A vehicle listed twice is sent the command once |
| `@all` | every connected vehicle |
| `@team` | the vehicles in the variable `team`, set with `team = @[1-4]` |
| `@[team,6]` | those and vehicle 6 |

The numbers are the ones the GCS shows, `(2)`, not MAVLink system IDs.

If a listed vehicle is not connected, the command is refused and **no** vehicle is sent it.

Whom a line goes to is settled when it is entered. Selecting another vehicle, or one connecting,
while the line waits to be confirmed does not change it.

A group holds what was written, not the vehicles of that moment: `team = @all` means
whoever is connected when `@team` is used.

A prefix is for one command: in `@2 land; report alt`, the height is that of the vehicle on screen. Braces
make it cover several, on one line or many: `@2 { mode guided; arm; takeoff 10m }`. Each command
goes to all of the vehicles, and waits for all of them to accept the one before. A step
inside the braces cannot start with a prefix of its own, nor set a variable.

## Reports

Whatever only asks starts with `report`, and changes nothing. Whatever does not start with it, other
than `help`, does something.

| Command | Answer |
|---|---|
| `report alt` | height above home, as `alt` is in a goto. Not the altitude above sea level |
| `report heading` | the way it points, clockwise from true north. Not the way it is moving |
| `report speed` | speed over the ground |
| `report battery` `report mode` `report armed` | |
| `report position` | `lat` and `lon`, as a goto takes them |
| `report param WP_SPD` | one parameter |
| `report status` | most of the above on one line |
| `report vehicles` `report vars` | what the console knows, so these take no vehicles |

Something the vehicle has not told the host is reported as not known, and the line goes on.

## Replies

| Reply | Meaning |
|---|---|
| `[vehicle 2] WILCO: takeoff 10m` | the vehicle has accepted it: will comply |
| `[vehicle 2] UNABLE: takeoff 10m: denied` | the vehicle has refused it |
| `[vehicle 2] takeoff 10m: no answer` | neither is known. It may still act |

`WILCO` and `UNABLE` are only ever what a vehicle has said. A mistake in the line, a vehicle that is
not connected, a command the vehicle never acknowledges and a report have neither. `roger` is not
used: on the radio it means only that a message was received, not that it will be acted on.

## Confirmation

`arm`, `disarm` and `interlock` are critical. A line holding any of them is confirmed once,
before anything on it is sent, by a question that names each critical action and its vehicles.
Turning it down drops the whole line. How it is asked is up to the host.

## Goto

A goto uses one frame. Mixing them is a syntax error.

| Frame | Words | Measured from |
|---|---|---|
| Compass | `north` `south` `east` `west` | the vehicle's position, along true north |
| Body | `surge` `sway` `heave` | the vehicle's position, along its heading. Forward, right and up, or if negative back, left and down |
| Position | `lat` `lon` | the globe, in degrees |

Both relative frames become metres north *N* and east *E*, then a latitude and longitude.

- **Compass**: *N* = north − south, *E* = east − west
- **Body**: with *f* = surge, *r* = sway, and *ψ* the heading clockwise
  from true north:
  - *N* = *f* cos *ψ* − *r* sin *ψ*
  - *E* = *f* sin *ψ* + *r* cos *ψ*

For `goto surge 10 sway 5`:

| Heading | North | East |
|---|---|---|
| 0° | 10 | 5 |
| 90° | −5 | 10 |
| 180° | −10 | −5 |

- Position and heading are read once, when the command is sent. Turning afterwards does not
  move the target. Without a position, or a heading for the body frame, it is refused.
  If one of several vehicles lacks them, none is sent the goto
- Only heading counts, not pitch or roll: `surge 10` is 10 m over the ground, level
- With several vehicles, each works from its own position and heading. A compass goto keeps
  a formation's shape; a body goto does not, unless they all point the same way
- Many vehicles turn to face where they are going, so a second `goto surge 10` may head in a
  new direction

**Height**: `alt` is above home. `up`, `down` and `heave` are from the current height;
`heave` goes with `surge` and `sway` or by itself. With none of them the vehicle keeps its height.

## Values

| Unit | Kind |
|---|---|
| `m` `km` `ft` | length |
| `m/s` | speed |
| `s` `min` | time |
| `deg` | angle |
| `%` | percentage, for the battery |

- The unit touches the number: `10m`
- A bare number is in metres where a length is expected
- The wrong kind of unit is refused, and so is a bare number for a time, speed, angle or percentage
- Compass distances, `up` and `down` cannot be negative: write `south 20`, not `north -20`.
  `surge`, `sway` and `heave` can be, and so can `alt`, for a place below home
- A parameter's value is a bare number, in that parameter's own unit

## Variables

- `h = 50m` sets one, `takeoff h` uses it, `report vars` lists them. Setting it again replaces it
- They belong to the console, not to a vehicle, and last until the app closes
- Text goes in quotes: `m = "guided"`. Without them it is the name of another variable
- `mode` and `param` take names as they are written, so `mode m` is the mode called m. For the
  variable, write `mode (m)`
- A variable is a value and nothing else. It is never read as a command, whatever is in it
- Using one that is not set is an error, found before anything is sent
- The language's own words, such as `land` or `north`, cannot be names

## Arithmetic

`+` `-` `*` `/` and brackets, with the usual precedence. After `=` it is written plainly,
`h2 = h * 2`. Among a command's words it goes in brackets, `takeoff (h + 5m)`.

- Lengths in different units mix: `10m + 10ft`. The result is in metres
- A length and a bare number do not add, since the number could be anything: `h + 5m`, not `h + 5`
- `speed * time` is a length, `length / time` a speed, `length / speed` a time, and
  `length / length` a bare number. Other mixes are refused

## Expressions

An expression by itself shows what it comes to, and sends nothing:

| Line | Shows |
|---|---|
| `4 + 2` | `6` |
| `d = 5; d` | `5` |
| `d == 5` | `true` |
| `d != 5` | `false` |
| `not d` or `!d` | `false` |

- `==` `!=` `<` `<=` `>` `>=` compare, and give `true` or `false`. That can be kept, `high = h > 20m`
- Lengths in different units compare: `1km == 1000m`. A length and a bare number do not
- Numbers are equal if they differ only by rounding: `0.1 + 0.2 == 0.3`
- Text and `true` or `false` are only compared with `==` and `!=`, each with its own kind. Text has
  to match in case too. Groups of vehicles are not compared
- `not` and `!` turn true and false round. Of numbers, 0 is false and any other true. Text is neither
- What binds tightest comes first: `-x` and `!x`, then `*` `/`, then `+` `-`, then comparisons, then `not`,
  then `and`, then `or`.
  So `not d == 5` is `not (d == 5)`, while `!d == 5` compares `!d` with 5
- Two values are compared at a time: `1 < x and x < 3`, not `1 < x < 3`
- `and` and `or` go between things that are true or false, and nothing else. Numbers are refused, or
  `heading == 90deg or 180deg` would always be true. Write `heading == 90deg or heading == 180deg`
- A name that is neither a command nor a variable is an error, found before anything is sent

What the vehicle on screen reports can be used too: `alt`, `speed`, `battery`, `heading`, `armed`,
`mode NAME`, which is true in that mode, and `arrived`, which is about a [goto](#arriving). A prefix asks another vehicle, or several. They mean what they do in a report.

| Line | Shows |
|---|---|
| `alt` | `[vehicle 1] 12.3m` |
| `alt > 5m` | `[vehicle 1] true` |
| `not mode guided` | `[vehicle 1] false` |
| `@[2,3] alt > 5m` | `[vehicle 2] true` and `[vehicle 3] false` |

- They are looked at when their turn on the line comes, and shown to two decimals
- If one is not known, neither is the result: that is said, and the line goes on. Only `and` and `or` can
  do without, where the other side settles it: `alt > 5m or armed` is true if it is armed
- By itself `mode guided` is the command. To ask, put it in brackets: `(mode guided)`, `@2 (mode guided)`
- `==` and `!=` go by the nearest 0.1 m, 0.1 m/s, 1° or 1%, about what a report shows. `heading == 0deg`
  is also so at 359.8°
- `<` and `>` have no such margin, so `@1 alt > @2 alt` can come from a centimetre of noise. Ask for the
  difference that matters: `@1 alt > @2 alt + 1m`
- Next to a height a bare number is in metres, `alt > 9`. Other readings need the unit
- They change, so a variable cannot keep one and a command cannot take one: not `takeoff (alt + 5m)`

### Which vehicle

A prefix in front is for the whole expression, up to the `;` or the line end. With several vehicles the
expression is worked out for each of them, at the same moment. Vehicles can also be compared, with a
prefix in front of each reading.

| Expression | |
|---|---|
| `@1 alt > 5m and armed` | both are of vehicle 1 |
| `@1 alt > @2 alt` | vehicle 1 above vehicle 2. Shown without a vehicle, being of both |
| `@[1,2] alt > @3 alt` | each of 1 and 2 against 3 |
| `@1 alt > @2 alt and armed` | refused: `armed` could be of either. Write `@1 armed` |
| `@[1,2] alt > alt` | the prefix is for both, so each vehicle is compared with itself, with a warning |
| `alt > @2 alt` | refused: the first `alt` needs a prefix too |
| `alt > @[2,3] alt` | refused: two heights cannot be compared with one |
| `wait until @1 alt > 5m and armed` | `@1` is the only prefix, so it is assumed for `armed`, with a warning |

To have it without the warning put the prefix in front: `@1 wait until alt > 5m and armed`.

## Names

Commands and their words can be in any case. Units and variable names are case-sensitive. Mode
and parameter names are passed to the host as typed, and matching them is its business.

## Running a line

1. The whole line is parsed and checked first. A mistake anywhere means none of it runs
2. If anything on it is critical, it is confirmed
3. Statements run left to right. Each waits for the vehicle to accept the one before
4. If a vehicle refuses or does not answer, or a wait runs out, the rest of the line is dropped

Accepted is not finished: after `takeoff 10m; goto north 20`, the goto is sent as soon as the
takeoff is accepted, not at 10 m. For that, wait:

```
@team { mode guided; arm; takeoff 10m; wait until alt > 9m; goto north 20 alt 10m }
```

A goto too is accepted long before it is done. `wait until arrived` waits for the end of it:

```
goto north 50 alt 20; wait until arrived for 2min; goto east 50; wait until arrived; land
```

### Arriving

A vehicle has `arrived` when all of these are so of the last goto it was sent on this line:

- it is within 2 m of the place, over the ground
- it is within 1 m of the height, if the goto gave one with `alt`, `up`, `down` or `heave`
- it is moving at 0.5 m/s or less, so flying through the place is not enough. Climbing and descending count
  too, if the goto gave a height

And:

- It needs a goto before it on the same line, for each of the vehicles. A `takeoff`, `land`, `rtl`, `mode`
  or `mission` after the goto ends it. Without one the line is refused before anything is sent
- After an `if`, it is only for vehicles that were on a goto whichever side they took
- With several vehicles each is compared with its own place, and `wait` goes on when all are there
- The limit is 60 seconds here too, which is short for a long way: 500 m at 5 m/s takes 100 s
- If it runs out, how far off the vehicle is gets shown, and the rest of the line is dropped. That is also
  how a goto that never reached the vehicle shows, where it does not acknowledge them
- A host can refuse it for a vehicle that cannot stop, such as a plane

## If

```
@[1-3] if battery < 30% { rtl } else { goto north 20 }
@team if alt > 10m {
    land
} else if armed {
    rtl
} else {
    report status
}
```

- It is decided for each vehicle, when its turn on the line comes, and for all of them before anything
  is sent. Then what is in `{ }` goes to those for which it is true, and what is in `else { }` to the
  others. The `else` starts when the first part is done, waits included
- If what it asks is not known of one of the vehicles, neither side is sent to any, and the rest of
  the line is dropped. Taking the `else` could be the dangerous side
- Both sides are checked when the line is entered, for all of the vehicles
- Something critical inside is confirmed when the line is entered, though it may not come to that
- It can ask about another vehicle: `@2 if @1 battery < 20% { takeoff 10m }`. But whom it is for has to be
  in front, so `if @1 alt > 5m { land }` is refused
- They can go inside braces and one another. Variables cannot be set inside

## Repeat

```
repeat 4 { goto north 20; wait until arrived; report battery }
n = 10
@[1-3] repeat n while battery > 30% {
    goto up 5; wait until arrived
    goto down 5; wait until arrived
}
```

- The number is a whole one, from 1 to 100, and may be a variable. It is settled when the line is entered, so
  every loop ends: there is no `while` without it
- `while` is looked at before each pass, the first included, for each vehicle by itself. Those for which it is
  false are done with the repeat, and the others go on. It is not looked at during a pass
- If it is not known of one of them, the rest of the line is dropped, as with an `if`
- All of the vehicles finish a pass before any starts the next
- Whatever ends a line ends the repeat with it: a refusal, no answer, a wait that runs out, a vehicle lost, Ctrl-C
- A pass starts as soon as the last command of the one before is accepted. A `goto` is accepted at once, so
  have it wait: without `wait until arrived`, `repeat 4 { goto north 20 }` comes to little more than one
- `arm`, `disarm` and `interlock` cannot be inside, since they would be confirmed once and sent many times
- An `if` can go inside a repeat and a repeat inside an `if`, but not a repeat inside another. Variables cannot be set inside

## Scripts

```
script list
script show survey
script check survey
script run survey
```

A script, `simple.swash`, run with `script run simple`:

```
# simple.swash
mode guided;
arm;
if (alt < 0.1m) {takeoff 10;
wait until alt == 10m;}
goto north 40m west 20m;
wait until arrived;
report status
```

It takes off only if the vehicle is on the ground, and reports once the `goto` is done.

- A script is a file of lines like those typed. The host decides where they are kept
- All of it is one line as far as [running](#running-a-line) goes: nothing is sent unless every line is right, what is
  critical is confirmed once, up front, and whatever ends a line early ends the script
- `script check` looks for mistakes and sends nothing. It says `script ok`, or lists the mistakes: those of
  grammar if there are any, and otherwise the first of each statement, up to a variable that could not be set
- It goes by the variables, vehicles and modes there are at that moment, as `script run` would. So a script for `@2` is
  not ok while vehicle 2 is not connected, and `script run` checks again
- `script show` prints it, with line numbers
- `script run`, `check` and `show` go on a line by themselves. A script cannot run another
- It shares the console's variables: `h = 20m` and then `script run survey` gives the script `h`, and
  what it sets is still set afterwards
- A name with spaces needs quotes: `script run "north field"`

## Waiting

| Command | Holds up the line |
|---|---|
| `wait 8s` | for that long |
| `wait until alt > 9m` | until it is so, or fails after 60 seconds |
| `wait until not armed for 2min` | the same, with a limit of its own |
| `wait until alt > 9m and speed < 1m/s` | until both are so at once |

- After `until` goes any expression that is true or false and has something the vehicle reports in it.
  See Expressions
- `==` can miss a vehicle passing through, between two readings. It suits a value that is held, such as
  a heading or a hover. For a climb use `>`
- With several vehicles, it waits until it is so for all of them at the same moment
- Ask for a little less than the target. A vehicle told to climb to 10 m may settle at 9.95 m, and
  `alt > 10m` would never come
- Give a goto its height after waiting for a climb. Without one it keeps the height of that moment,
  so `goto north 20` straight after `alt > 9m` would level off at 9 m
- What a vehicle has not reported is not known, and never counts as so
- When the time runs out or a vehicle is lost, the rest of the line is dropped. The vehicles go on
  with what they were last told
- No other line can be run meanwhile. `cancel()`, Ctrl-C, ends the wait
- A line is confirmed before it starts, so an `arm` after a wait is not asked about again

## Licence

[Apache License 2.0](LICENSE).
