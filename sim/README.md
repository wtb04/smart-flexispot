# Simulator

The panel's screen in a window on the Mac, to work on the UI without flashing:
`components/ui` built as it is, drawn by the same LVGL into SDL, the mouse as
the touchscreen.

```sh
brew install cmake ninja pkg-config sdl2
sim/run.sh            # builds and opens it
sim/run.sh --watch    # and again whenever components/ui or sim changes
```

LVGL comes from `managed_components/`, so build the firmware once first; without
it, the same release is fetched from GitHub.

## What is real

The feeds the panel reads from the internet are fetched for real and read by
the panel's own parsers: the calendar and the way there with the secrets in
`components/ical` and `components/travel`, and the radar round `SIM_HOME`,
where the panel has Home Assistant's `zone.home`. The home page's layout comes
from `components/room`.

They go through the panel's own `net` core, which decides what goes when, with
curl in place of the ESP client (`live/net_desktop.cpp`). Its list of the hosts
the simulator may read is the one place that decides what leaves the Mac: any
other host, and anything but a read, is refused and logged.

Everything else is played, and nothing but those read-only feeds leaves the Mac:

- the desk, in `hardware.cpp`, moving as the box moves it and holding its
  presets, with the notices the panel gives for them;
- the focus timer, on `focus_plan.h`, with its notices as each part runs out;
- Home Assistant, in `home_assistant.cpp`: not answering at first, then with
  readings, lights and a thermostat that the page's taps change;
- what plays, in `media_stub.cpp`: the speaker with music, and a Jellyfin
  episode with its intro, the episodes either side, subtitles and cinema mode,
  with none, one or two laptops sharing through Desk Link;
- notices from Home Assistant, in `notices.cpp`, read by the panel's own parser;
- firmware updates, in `updates.cpp`, arriving and waiting to be installed;
- Claude Code on the laptops, in `claude_stub.cpp`: sessions working, one waiting on you, all done, none, through the panel's own table;
- the battery, the phone and Wi-Fi.

**H** lists the keys that put it in each of those states. Any notice Home
Assistant could send goes to a running simulator with

```sh
sim/send.sh notify '{"title":"Hello","message":"Kept until tapped","level":"warning","timeout_s":0}'
```

and any event a laptop's `tools/claude-hook` could, with

```sh
sim/send.sh claude '{"session":"s1","machine":"MbP","project":"smart-flexispot","event":"PermissionRequest","tool":"Bash","target":"idf.py"}'
```

## Settings

`SIM_OFFLINE=1` leaves the live feeds off, as CI does for its screenshots.
`SIM_NO_PHOTOS=1` leaves out the aircraft photos, `SIM_NO_WORK=1` the work
calendar, and `SIM_ROUTE="AMS,Amsterdam,JFK,New York"` makes up that route
for an aircraft whose own is not on file.

The weather is never asked for, as the panel shares Open-Meteo's daily limit
from the same address. `SIM_WEATHER_FILES=folder` reads answers recorded there
instead: Open-Meteo's `forecast.json`, Buienradar's `rain.txt` and MeteoAlarm's
`warnings.xml`, the last for `SIM_HOME`. Without it Home's weather stays empty.

`SIM_CALENDAR_FILES=folder` reads each feed from `folder/<name>.ics`, Lectures,
Practicals, Exams, Other and Work, in place of the timetable; a feed without a
file stays empty. `SIM_NOW=2026-10-25T17:15` starts the simulator's clock there,
in local time, and runs it on from it, so a calendar or a forecast from that day
looks as it did then. `SIM_RECORD=folder` keeps every answer from the feeds in
the folder, and keeps giving the first one again, so everything after it sees
the same sky; `SIM_REPLAY=folder` answers from what was kept there and reaches
nothing at all. A file there is named by a hash of its address, never the
address itself, which can carry a key.

`sim/sim.env`, gitignored, is read by `run.sh`:

```sh
SIM_HOME=lat,lon   # the radar's centre, in place of zone.home
SIM_ZOOM=0.75      # the window's scale, for a smaller screen
SIM_LOOK=light     # the light look, as Setup can choose it
SIM_CLOCK=9:41     # the top bar shows that rather than the time
SIM_SPLASH=1       # the start-up screen stays, as a slow start, until it gives up at 15 s
```

`--page N` opens a page (0 Home to 3 Setup), `--press KEYS` presses keys as
it starts, `am` for Home Assistant answering and music, `--tap X,Y` taps the
screen there, as often as given, `--hold X,Y,MS` presses there that long, `--wait MS` waits that long where it stands
among the taps, `--swipe X1,Y1,X2,Y2` swipes after the taps, `--shot S` saves a
screenshot after S seconds and quits, and `--lab` opens the design kit's lab
in place of the panel. `--pick-above FT` chooses the nearest airliner
flying at least that high, on the radar page and on Home's Overhead alike, and `--out2 FILE` saves a second screenshot a few
seconds after the first, after the `--tap2 X,Y` taps, so both show the same
moment. `--draw-page P N` draws page P whole N times and prints how long a
frame took, to run under a profiler such as `sample`. Together they take a picture of a state without
anyone at the keyboard:

```sh
sim/run.sh --press amm --page 0 --shot 3   # the home page with a Jellyfin episode on
```

`sim/shots.sh` takes every picture in the README again, into
`docs/screenshots`, the same each time: the timetable from
`sim/fixtures/calendar`, the weather from `sim/fixtures/weather`, the
simulator's clock on Sunday 25 October 2026 at 17:15 when those were recorded,
and 9:41 in the top bar. The sky over Schiphol, the routes and the photos come
from `sim/fixtures/recorded`, which is kept out of git, as the photos are their
photographers'. `sim/shots.sh --record` takes the pictures from the live sky
and keeps what it was sent there, so it needs something in the sky; run it once
on a new machine, or for a new sky, and put what it kept in the private
`wtb04/smart-flexispot-fixtures` repository, where CI takes it from: its README
pictures job takes them again on every pull request and on main, and commits
them to the branch when they came out different.
