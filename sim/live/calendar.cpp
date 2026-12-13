// The panel's five feeds, fetched as ical.cpp fetches them and read by the same
// parser. A feed that fails keeps what it had, as on the panel.
#include "feeds.h"
#include "http.h"
#include "ical.h"

#if __has_include("ical_secrets.h")
#include "ical_secrets.h"
#endif
#ifndef ICAL_TIMETABLE_HOST
#define ICAL_TIMETABLE_HOST ""
#endif
#ifndef ICAL_WORK_URL
#define ICAL_WORK_URL ""
#endif
#ifndef ICAL_WORK_KEEP
#define ICAL_WORK_KEEP ""
#endif

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <ctime>
#include <cstdlib>
#include <mutex>
#include <vector>

namespace ical {
namespace {
constexpr char HOST[] = ICAL_TIMETABLE_HOST;

struct Feed {
    const char *name;
    const char *url;   // null: HOST/name
    const char *keep;  // when set, only events whose summary starts with it
};
constexpr Feed FEEDS[kFeedCount] = {
    {"Lectures", nullptr, nullptr},
    {"Practicals", nullptr, nullptr},
    {"Exams", nullptr, nullptr},
    {"Other", nullptr, nullptr},
    {"Work", ICAL_WORK_URL, ICAL_WORK_KEEP},
};

std::mutex         s_lock;
std::vector<Event> s_events;

bool starts_with(const char *text, const char *prefix)
{
    for (; *prefix != '\0'; ++text, ++prefix) {
        if (std::tolower(static_cast<unsigned char>(*text)) != *prefix) {
            return false;
        }
    }
    return true;
}

// SIM_CALENDAR_FILES=DIR: each feed from DIR/<name>.ics in place of the
// timetable, as the README's pictures take it; a feed without a file is empty.
live::Answer from_file(const char *dir, const char *name)
{
    live::Answer got;
    if (std::FILE *f = std::fopen((std::string(dir) + "/" + name + ".ics").c_str(), "rb")) {
        char buffer[4096];
        for (std::size_t n; (n = std::fread(buffer, 1, sizeof(buffer), f)) > 0;) {
            got.body.append(buffer, n);
        }
        std::fclose(f);
        got.status = 200;
    } else {
        got.status = 404;
    }
    return got;
}

int fetch_feed(int index, std::vector<Event> &into)
{
    const Feed &feed  = FEEDS[index];
    const char *files = std::getenv("SIM_CALENDAR_FILES");
    // SIM_NO_WORK: the timetable alone, for screenshots.
    const bool skipped = feed.url != nullptr && std::getenv("SIM_NO_WORK") != nullptr;
    if (files == nullptr &&
        (skipped || (feed.url != nullptr && feed.url[0] == '\0') || (feed.url == nullptr && HOST[0] == '\0'))) {
        return -1;
    }
    const std::string url = feed.url != nullptr ? std::string(feed.url) : std::string(HOST) + "/" + feed.name;
    live::Answer      got = files != nullptr ? from_file(files, feed.name) : live::get(url);
    if (files != nullptr && got.status == 404) {
        return 0;
    }
    if (got.status != 200) {
        std::printf("W (ical) %s: %d\n", feed.name, got.status);
        return -1;
    }
    static Event scratch[kMaxEvents];
    int          count = parse(got.body.data(), got.body.size(), static_cast<std::uint8_t>(index), scratch, kMaxEvents);
    int          kept  = 0;
    for (int i = 0; i < count; ++i) {
        if (feed.keep == nullptr || starts_with(scratch[i].summary, feed.keep)) {
            into.push_back(scratch[i]);
            ++kept;
        }
    }
    std::printf("I (ical) %s: %d events\n", feed.name, kept);
    return kept;
}

}  // namespace

int upcoming(Event *out, int capacity)
{
    const auto                  now = static_cast<std::int64_t>(std::time(nullptr));
    std::lock_guard<std::mutex> hold(s_lock);
    int                         count = 0;
    for (const Event &e : s_events) {
        if (e.end > now && count < capacity) {
            out[count++] = e;
        }
    }
    return count;
}

int between(std::int64_t from, std::int64_t to, Event *out, int capacity)
{
    std::lock_guard<std::mutex> hold(s_lock);
    int                         count = 0;
    for (const Event &e : s_events) {
        if (e.start < to && e.end > from && count < capacity) {
            out[count++] = e;
        }
    }
    return count;
}
}  // namespace ical

namespace live {
bool fetch_calendar()
{
    std::vector<ical::Event> all;
    bool                     every = true;
    for (int i = 0; i < ical::kFeedCount; ++i) {
        if (ical::fetch_feed(i, all) < 0) {
            every = false;
            std::lock_guard<std::mutex> hold(ical::s_lock);
            for (const ical::Event &e : ical::s_events) {
                if (e.feed == i) {
                    all.push_back(e);
                }
            }
        }
    }
    std::sort(all.begin(), all.end(), [](const ical::Event &a, const ical::Event &b) { return a.start < b.start; });
    std::lock_guard<std::mutex> hold(ical::s_lock);
    ical::s_events.swap(all);
    return every;
}
}  // namespace live
