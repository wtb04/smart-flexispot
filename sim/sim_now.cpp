// SIM_NOW=2026-10-26T09:41: the wall clock starts there, in local time, and
// runs on from it, so the calendar, the journey and the radar's ages in a
// picture are the same whenever it is taken. This time() is the one every part
// built into the simulator reads; the libraries' own clocks, curl's for
// certificates among them, stay the real one.
#include <cstdio>
#include <cstdlib>
#include <ctime>

namespace {
double seconds_since_boot()
{
    timespec t{};
    clock_gettime(CLOCK_MONOTONIC, &t);
    return static_cast<double>(t.tv_sec) + static_cast<double>(t.tv_nsec) / 1e9;
}

struct Start {
    bool        set   = false;
    std::time_t at    = 0;
    double      since = 0;
};

const Start &start()
{
    static const Start s = [] {
        Start       out;
        const char *text = std::getenv("SIM_NOW");
        std::tm     tm{};
        if (text != nullptr && std::sscanf(text, "%d-%d-%dT%d:%d", &tm.tm_year, &tm.tm_mon, &tm.tm_mday,
                                           &tm.tm_hour, &tm.tm_min) == 5) {
            tm.tm_year -= 1900;
            tm.tm_mon -= 1;
            tm.tm_isdst = -1;
            out.at      = std::mktime(&tm);
            out.since   = seconds_since_boot();
            out.set     = out.at != static_cast<std::time_t>(-1);
        }
        return out;
    }();
    return s;
}
}  // namespace

// glibc declares time() noexcept, as C++ sees it; macOS does not.
#ifdef __GLIBC__
#define SIM_NOEXCEPT noexcept
#else
#define SIM_NOEXCEPT
#endif

extern "C" std::time_t time(std::time_t *out) SIM_NOEXCEPT
{
    const Start &s = start();
    std::time_t  now;
    if (s.set) {
        now = s.at + static_cast<std::time_t>(seconds_since_boot() - s.since);
    } else {
        timespec t{};
        clock_gettime(CLOCK_REALTIME, &t);
        now = t.tv_sec;
    }
    if (out != nullptr) {
        *out = now;
    }
    return now;
}
