# Independent calendar

The calendar is a pure C++20 model. Its day mode takes the game's confirmed
one-based day. The defaults start in Summer, cycle through four 30-day
seasons, and reach each new temperature on day four of that season.
Season lengths run from one to 365 days. Zero skips the season, including
when it is selected as the start of the year. The previous season is the
last enabled season in calendar order.

Changeover blends the previous and current temperature shifts. The target
is reached on the configured day or on the last day of a shorter season.
A zero-day changeover applies it immediately. Fixed mode also applies its
selected season immediately and leaves the day of that season unavailable.
The default shifts from the existing behavior are −6°C in Spring, +4°C in
Summer, −8°C in Autumn and −24°C in Winter.

Day mode leaves the reading unavailable when the game day is unknown, zero,
or negative, or when the configured cycle is empty or invalid. Handling a
previously saved season at startup belongs to the future settings adapter.
The model has no dependency on a native clock address, a save format,
the inherited plugin or a game asset.

The behavior specification came from the project's recorded calendar
contract and the retained build 179 settings reference. The implementation
uses new source in this repository.

Run the fixture from a scratch output directory with an existing C++20 compiler.

```text
g++ -std=c++20 -Wall -Wextra -Werror /path/to/runtime/calendar.cpp /path/to/runtime/test_calendar.cpp -o test_calendar
./test_calendar
```

The fixture checks every day across four default years, and exercises short,
skipped and fixed seasons, absent day data, rollover and the maximum input day.
