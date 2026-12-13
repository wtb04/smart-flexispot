// The sky round home, fetched from the feeds radar.cpp polls and read by the
// same parser; the trails kept by the same code; a tapped plane looked up where
// the panel looks it up. Home is SIM_HOME, "lat,lon", where the panel has
// Home Assistant's zone.home; without it nothing is fetched.
#include "feeds.h"
#include "http.h"
#include "radar.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include <ctime>

// The photos are decoded by stb_image on every system, and scaled here, so a
// picture of the panel comes out the same on macOS as in CI on Linux.
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_JPEG
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Weverything"
#elif defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wall"
#pragma GCC diagnostic ignored "-Wextra"
#endif
#include "stb_image.h"
#if defined(__clang__)
#pragma clang diagnostic pop
#elif defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

namespace radar {
namespace {
// As radar.cpp: two feeds of the same data, taken in turn, the other asked at
// once when one will not answer.
constexpr const char  *FEEDS[]        = {"https://api.adsb.lol/v2/point/%.4f/%.4f/%d",
                                         "https://opendata.adsb.fi/api/v2/lat/%.4f/lon/%.4f/dist/%d"};
constexpr char         LOOKUP_HOST[]  = "https://api.adsbdb.com";
constexpr char         PHOTO_HOST[]   = "https://api.planespotters.net";
constexpr char         PHOTO_AGENT[]  = "smart-flexispot-sim (+https://github.com/wtb04/smart-flexispot)";  // they ask for a contact
constexpr char         TRACE_HOST[]   = "https://adsb.lol";
constexpr int          RANGE_KM       = 250;  // as components/radar asks
constexpr float        NM_PER_KM      = 0.539957f;
constexpr float        TRAIL_STEP_KM  = 2.0f;
constexpr int          PHOTO_MAX_W    = 320;
constexpr int          PHOTO_MAX_H    = 240;
constexpr std::int64_t TRAIL_FORGET_S = 15 * 60; // unheard of this long, its trail goes
constexpr std::int64_t TRAIL_GAP_S    = 3 * 60;  // unseen this long, it starts again

std::mutex                             s_lock;
Snapshot                               s_snapshot{};
std::int64_t                           s_fetched_at = 0; // unix seconds of the last good reading
std::unordered_map<std::string, Trail> s_trails;
std::unordered_set<std::string>        s_without_photo;  // planespotters said so

bool home(float &lat, float &lon)
{
    const char *text = std::getenv("SIM_HOME");
    return text != nullptr && std::sscanf(text, "%f,%f", &lat, &lon) == 2;
}
} // namespace

void snapshot(Snapshot &out)
{
    std::lock_guard<std::mutex> hold(s_lock);
    out       = s_snapshot;
    out.age_s = s_fetched_at > 0 ? static_cast<int>(std::time(nullptr) - s_fetched_at) : -1;
}

int trail(const char *hex, TrailPoint *out, int max)
{
    std::lock_guard<std::mutex> hold(s_lock);
    const auto                  found = s_trails.find(hex);
    return found != s_trails.end() ? oldest_first(found->second, out, max) : 0;
}

bool known_without_photo(const char *hex)
{
    std::lock_guard<std::mutex> hold(s_lock);
    return s_without_photo.count(hex) != 0;
}
} // namespace radar

namespace live {
bool fetch_sky(bool &busy)
{
    busy      = false;
    float lat = 0.0f, lon = 0.0f;
    if (!radar::home(lat, lon)) {
        return false;
    }
    static int next    = 0;
    Answer     got;
    int        refused = 0;
    for (int tried = 0; tried < 2 && got.status != 200; ++tried) {
        char url[128];
        std::snprintf(url, sizeof(url), radar::FEEDS[next], lat, lon,
                      static_cast<int>(std::lround(radar::RANGE_KM * radar::NM_PER_KM)));
        next = 1 - next;
        got  = get(url);
        refused += got.status == 429 ? 1 : 0;
    }
    busy = refused == 2;

    static radar::Aircraft list[radar::kMaxAircraft];
    const int count = got.status == 200 ? radar::parse(got.body.data(), got.body.size(), list,
                                                       radar::kMaxAircraft)
                                        : 0;

    std::lock_guard<std::mutex> hold(radar::s_lock);
    radar::Snapshot            &s = radar::s_snapshot;
    s.home_lat                    = lat;
    s.home_lon                    = lon;
    s.range_km                    = radar::RANGE_KM;
    s.ok                          = got.status == 200;
    if (!s.ok) {
        std::printf("W (radar) feed: %d\n", got.status);
        return false;
    }
    std::memcpy(s.list, list, sizeof(radar::Aircraft) * static_cast<std::size_t>(count));
    s.count             = count;
    radar::s_fetched_at = std::time(nullptr);
    for (int i = 0; i < count; ++i) {
        if (!list[i].on_ground && list[i].hex[0] != '\0') {
            radar::Trail &trail = radar::s_trails[list[i].hex];
            std::snprintf(trail.hex, sizeof(trail.hex), "%s", list[i].hex);
            radar::seen(trail, radar::s_fetched_at, radar::TRAIL_GAP_S); // seconds here
            radar::note(trail, list[i].lat, list[i].lon, radar::TRAIL_STEP_KM);
        }
    }
    std::erase_if(radar::s_trails, [](const auto &entry) {
        return radar::s_fetched_at - entry.second.seen_us > radar::TRAIL_FORGET_S;
    });
    return true;
}

// SIM_ROUTE="AMS,Amsterdam,JFK,New York": that route, made up, for an
// aircraft whose own is not on file, for screenshots.
void fake_route(radar::Details &out)
{
    const char *text = std::getenv("SIM_ROUTE");
    if (text == nullptr || out.has_route) {
        return;
    }
    char from[8], from_city[32], to[8], to_city[32];
    if (std::sscanf(text, "%7[^,],%31[^,],%7[^,],%31[^,]", from, from_city, to, to_city) != 4) {
        return;
    }
    std::snprintf(out.origin_code, sizeof(out.origin_code), "%s", from);
    std::snprintf(out.origin_city, sizeof(out.origin_city), "%s", from_city);
    std::snprintf(out.dest_code, sizeof(out.dest_code), "%s", to);
    std::snprintf(out.dest_city, sizeof(out.dest_city), "%s", to_city);
    out.has_origin_at = false;
    out.has_dest_at   = false;
    out.has_route     = true;
}

// The route as where the aircraft is says it is, as on the panel.
void judge(const char *hex, radar::Details &out)
{
    std::lock_guard<std::mutex> hold(radar::s_lock);
    const radar::Snapshot &s = radar::s_snapshot;
    for (int i = 0; i < s.count; ++i) {
        if (std::strcmp(s.list[i].hex, hex) == 0) {
            radar::judge_route(out, s.list[i].lat, s.list[i].lon, s.list[i].track_deg);
            return;
        }
    }
}

// As radar.cpp's fetch_details: one request for both halves, and each again on
// its own when the other was unknown.
bool fetch_details(const char *hex, const char *callsign, radar::Details &out)
{
    bool want_aircraft = true;
    bool want_route    = callsign[0] != '\0';
    char url[192];
    if (want_route) {
        std::snprintf(url, sizeof(url), "%s/v0/aircraft/%s?callsign=%s", radar::LOOKUP_HOST, hex,
                      callsign);
        const Answer got = get(url, {}, net::Priority::Tap);
        if (got.status == 200) {
            radar::parse_aircraft(got.body.data(), got.body.size(), out);
            radar::parse_route(got.body.data(), got.body.size(), out);
            judge(hex, out);
            fake_route(out);
            return true;
        }
        if (got.status != 404) {
            return false;
        }
        want_route    = got.body.find("unknown callsign") == std::string::npos;
        want_aircraft = got.body.find("unknown aircraft") == std::string::npos;
    }
    if (want_aircraft) {
        std::snprintf(url, sizeof(url), "%s/v0/aircraft/%s", radar::LOOKUP_HOST, hex);
        if (const Answer got = get(url, {}, net::Priority::Tap); got.status == 200) {
            radar::parse_aircraft(got.body.data(), got.body.size(), out);
        }
    }
    if (want_route) {
        std::snprintf(url, sizeof(url), "%s/v0/callsign/%s", radar::LOOKUP_HOST, callsign);
        if (const Answer got = get(url, {}, net::Priority::Tap); got.status == 200) {
            radar::parse_route(got.body.data(), got.body.size(), out);
        }
    }
    judge(hex, out);
    fake_route(out);
    return out.has_aircraft || out.has_route;
}

// As radar.cpp's fetch_trace: where the plane has been this last quarter hour.
bool fetch_trace(const char *hex)
{
    const std::size_t len = std::strlen(hex);
    if (len < 2 || hex[0] == '~') {
        return false;
    }
    char url[128];
    std::snprintf(url, sizeof(url), "%s/data/traces/%s/trace_recent_%s.json", radar::TRACE_HOST, hex + len - 2,
                  hex);
    const Answer got = get(url, {}, net::Priority::Tap);
    radar::Trail trace{};
    if (got.status != 200 || radar::parse_trace(got.body.c_str(), got.body.size(), trace, radar::TRAIL_STEP_KM) <= 0) {
        return false;
    }
    std::lock_guard<std::mutex> hold(radar::s_lock);
    std::snprintf(trace.hex, sizeof(trace.hex), "%s", hex);
    trace.seen_us         = std::time(nullptr);
    radar::s_trails[hex] = trace;
    return true;
}

/** The photo as RGB565, fitted inside the size the panel decodes to; empty for none. */
std::vector<std::uint16_t> fetch_photo(const char *hex, int &width, int &height, std::string &credit)
{
    std::vector<std::uint16_t> pixels;
    // SIM_NO_PHOTOS: none, for screenshots that are to be kept: the photos
    // are their photographers' own.
    if (std::getenv("SIM_NO_PHOTOS") != nullptr) {
        return pixels;
    }
    char url[128];
    std::snprintf(url, sizeof(url), "%s/pub/photos/hex/%s", radar::PHOTO_HOST, hex);
    const Answer lookup = get(url, {}, net::Priority::Tap, radar::PHOTO_AGENT);
    char         found[radar::kPhotoUrlLen];
    char         by[radar::kPhotographerLen] = "";
    if (lookup.status != 200 ||
        !radar::parse_photo(lookup.body.data(), lookup.body.size(), found, sizeof(found), by, sizeof(by))) {
        if (lookup.status == 200 || lookup.status == 404) {
            std::lock_guard<std::mutex> hold(radar::s_lock);
            radar::s_without_photo.insert(hex);
        }
        return pixels;
    }
    credit = by;
    const Answer image = get(found, {}, net::Priority::Tap, radar::PHOTO_AGENT);
    if (image.status != 200) {
        return pixels;
    }
    int            w = 0, h = 0, channels = 0;
    unsigned char *rgb = stbi_load_from_memory(reinterpret_cast<const unsigned char *>(image.body.data()),
                                               static_cast<int>(image.body.size()), &w, &h, &channels, 3);
    if (rgb == nullptr) {
        return pixels;
    }
    // Fitted inside the panel's size, never enlarged, each pixel the average
    // of the ones it covers.
    const double scale = std::min({static_cast<double>(radar::PHOTO_MAX_W) / w,
                                   static_cast<double>(radar::PHOTO_MAX_H) / h, 1.0});
    width  = std::max(1, static_cast<int>(w * scale));
    height = std::max(1, static_cast<int>(h * scale));
    pixels.resize(static_cast<std::size_t>(width) * height);
    for (int y = 0; y < height; ++y) {
        const int y0 = static_cast<int>(static_cast<long long>(y) * h / height);
        const int y1 = std::max(y0 + 1, static_cast<int>(static_cast<long long>(y + 1) * h / height));
        for (int x = 0; x < width; ++x) {
            const int     x0 = static_cast<int>(static_cast<long long>(x) * w / width);
            const int     x1 = std::max(x0 + 1, static_cast<int>(static_cast<long long>(x + 1) * w / width));
            unsigned long sum[3] = {0, 0, 0};
            for (int sy = y0; sy < y1; ++sy) {
                const unsigned char *row = rgb + (static_cast<std::size_t>(sy) * w + x0) * 3;
                for (int sx = x0; sx < x1; ++sx, row += 3) {
                    sum[0] += row[0], sum[1] += row[1], sum[2] += row[2];
                }
            }
            const unsigned long n = static_cast<unsigned long>(y1 - y0) * (x1 - x0);
            const unsigned      r = sum[0] / n, g = sum[1] / n, b = sum[2] / n;
            pixels[static_cast<std::size_t>(y) * width + x] =
                static_cast<std::uint16_t>((r >> 3) << 11 | (g >> 2) << 5 | (b >> 3));
        }
    }
    stbi_image_free(rgb);
    return pixels;
}
} // namespace live
