#include "highscores.hpp"

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <vector>

#include "config.hpp"

namespace w3d::app {

namespace {

// Tolerant scan of {"entries":[{"name":"...","score":N}, ...]}: a missing
// or malformed file simply yields the defaults (the config loader's
// policy), so the scan never fails hard.
std::vector<HighScores::Entry> scan_entries(const std::string& text) {
    std::vector<HighScores::Entry> out;
    std::size_t pos = 0;
    while (true) {
        const std::size_t npos = text.find("\"name\"", pos);
        if (npos == std::string::npos)
            break;
        HighScores::Entry e;
        const std::size_t q1 = text.find('"', npos + 6);
        if (q1 == std::string::npos)
            break;
        const std::size_t q2 = text.find('"', q1 + 1);
        if (q2 == std::string::npos)
            break;
        e.name = text.substr(q1 + 1, q2 - q1 - 1);
        const std::size_t spos = text.find("\"score\"", q2);
        if (spos == std::string::npos)
            break;
        e.score = 0;
        std::istringstream is(text.substr(spos + 7));
        char c = 0;
        while (is) {  // skip to the first digit or '-'
            if (!is.get(c))
                break;
            if ((c >= '0' && c <= '9') || c == '-') {
                is.unget();
                break;
            }
        }
        is >> e.score;
        if (is.fail())
            e.score = 0;
        out.push_back(e);
        pos = q2 + 1;
    }
    return out;
}

}  // namespace

bool HighScores::load(const std::string& path) {
    std::ifstream f(path);
    if (!f) {
        std::fprintf(stderr, "w3d: highscores: no %s, using defaults\n",
                     path.c_str());
        return false;
    }
    std::ostringstream ss;
    ss << f.rdbuf();
    auto scanned = scan_entries(ss.str());
    std::sort(scanned.begin(), scanned.end(),
              [](const Entry& a, const Entry& b) {
                  return a.score > b.score;
              });
    entries.fill(Entry{});
    const std::size_t n = std::min(scanned.size(), static_cast<std::size_t>(kEntries));
    for (std::size_t i = 0; i < n; ++i)
        entries[i] = scanned[i];
    return true;
}

bool HighScores::save(const std::string& path) const {
    std::ofstream f(path, std::ios::trunc);
    if (!f)
        return false;
    f << "{\"entries\":[";
    for (int i = 0; i < kEntries; ++i) {
        if (i)
            f << ",";
        f << "{\"name\":\"" << entries[i].name << "\",\"score\":"
          << entries[i].score << "}";
    }
    f << "]}\n";
    return static_cast<bool>(f);
}

int HighScores::insert(std::string name, int score) {
    auto all = std::vector<Entry>(entries.begin(), entries.end());
    all.push_back(Entry{std::move(name), score});
    std::sort(all.begin(), all.end(),
              [](const Entry& a, const Entry& b) {
                  return a.score > b.score;
              });
    const std::size_t n = std::min(all.size(), static_cast<std::size_t>(kEntries));
    entries.fill(Entry{});
    int rank = -1;
    for (std::size_t i = 0; i < n; ++i) {
        entries[i] = all[i];
        if (rank < 0 && all[i].score == score && all[i].name == entries[i].name)
            rank = static_cast<int>(i);
    }
    return rank;
}

std::string default_highscores_path() {
    const std::filesystem::path cfg = default_config_path();
    return (cfg.parent_path() / "highscores.json").string();
}

}  // namespace w3d::app