// 1992 high-score table (plan: name entry + persisted list; the table
// size is assumed 50 until confirmed from public docs). Persisted as
// highscores.json beside the config file (plan: separate file, same
// folder). Missing or corrupt file -> defaults (empty names, zero
// scores) with a warning, exactly like the config loader's policy.
#pragma once

#include <array>
#include <string>

namespace w3d::app {

struct HighScores {
    static constexpr int kEntries = 50;  // plan: assume 50
    struct Entry {
        std::string name;
        int score = 0;
    };
    std::array<Entry, kEntries> entries{};

    bool load(const std::string& path);
    bool save(const std::string& path) const;
    // Insert keeping the list descending by score; returns the 0-based
    // rank of the new entry, or -1 when it does not make the table.
    int insert(std::string name, int score);
    [[nodiscard]] bool qualifies(int score) const {
        return score > entries[static_cast<std::size_t>(kEntries) - 1].score;
    }
};

// <folder of the config file>/highscores.json
std::string default_highscores_path();

}  // namespace w3d::app