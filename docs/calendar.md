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

## Settings profile

Create a file named `PywelClimate.calendar` in an offline profile directory.
The first non-comment line is the version header. Omitted keys use the
calendar defaults. Values use lowercase season names and unsigned decimal
day counts. Blank lines and full-line `#` comments are allowed. Unknown or
repeated keys, invalid values and profiles over 4096 bytes are rejected.

```ini
[pywel-calendar-v1]
season=winter
year_start=summer
transition_days=4
spring_days=30
summer_days=30
autumn_days=30
winter_days=30
```

**Snow buildup & melt** on the Calendar page sets how quickly local snow
accumulates, settles in dry weather, and melts. Save the calendar profile
to apply it to subsequent weather intervals. The optional `snow_pace`
key accepts `slow`, `normal`, or `fast`. Existing profiles default to `normal`.

The Almanac’s **Wind** page edits optional wind percentages in the calendar
profile. Choose a region, enter a percentage, and save the calendar profile.
**Use inherited** clears that region’s override. Use 0–400, where 100 is the
authored speed. An omitted value inherits
the previous rule. Precedence runs from `wind_everywhere` to the local
province, then `wind_mountains`, `wind_desert`, and `wind_settlements`.
The province keys are `wind_hernand`, `wind_pailune`, `wind_demeniss`,
`wind_delesyia`, and `wind_crimson_desert`.
These rules scale the authored wind component used by the renderer and
heavy snowfall. The game’s separate wind contribution still applies.

Set `season=calendar` to follow the supplied game day. The profile checker
accepts an explicit positive day for an offline comparison. With no day,
calendar mode reports that it is waiting and fixed mode reports the
selected season and its temperature shift immediately.

```text
g++ -std=c++20 -Wall -Wextra -Werror /path/to/runtime/calendar.cpp /path/to/runtime/calendar_profile.cpp /path/to/runtime/calendar_check.cpp -o pywel-calendar
./pywel-calendar /path/to/profile-directory
./pywel-calendar /path/to/profile-directory 91
```

For MSVC, use `cl /std:c++20 /EHsc` with the same three files. The checker
opens only its own profile filename in the supplied directory. The profile
format is independent of `Seasons.ini`. A future in-game adapter will use the
same model after the current native day source is qualified.

## Save a profile in the Almanac

Use **Save calendar profile** or **Save water profile** to keep the current
draft. The Almanac writes `PywelClimate.calendar` and `PywelClimate.water`
beside the loaded module. The menu validates the draft before queuing the
save. A background worker flushes the new contents before replacing the
previous file. The menu shows whether the save is pending, saved or failed. Live water
changes still require a qualified connection to the game's water system.

## Generate a seasonal texture

The profile checker’s `--shift` mode returns one numeric temperature shift.
The DDS generator calls that mode so it uses the same fixed-season and
calendar rules. The checker path is explicit. Calendar mode requires a
supplied positive game day to generate a texture.

```powershell
python -B pywel_climate.py 'H:\SteamLibrary\steamapps\common\Crimson Desert' '.\seasonal.dds' --world-xz -10141 -4437 --calendar-profile '.\profile' --calendar-tool '.\pywel-calendar.exe'
```

Use a new output outside the game. The signed shift changes only the
temperature byte in the selected rectangle, with rounding to the nearest
byte and saturation at the native range. The raw DDS and optional
single-asset ZIP are local test products. A fixed Winter profile uses −24°C.
At the recorded Nas River bank this leaves a sampled daytime-high input of
about 1.36°C, above the default snow-cover threshold. The stronger cold
probe remains a separate diagnostic input.
