#pragma once

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <limits>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

namespace psy {
struct ScoreEntry {
    std::uint64_t id;
    std::int64_t score;
    int level, lines;
    std::string name;
};

// Pistetilasto ei tunne SDL:ää. Levylle tallennetaan vain kymmenen parasta,
// ja pysyvä id erottaa toisistaan myös samansuuruiset pistetulokset.
class HighScores {
    std::filesystem::path path_;
    std::vector<ScoreEntry> entries_;
    std::uint64_t nextId_ = 1;
    void sort() {
        std::sort(entries_.begin(), entries_.end(), [](const auto& a, const auto& b) {
            return a.score != b.score ? a.score > b.score : a.id < b.id;
        });
        if (entries_.size() > 10) entries_.resize(10);
    }
public:
    explicit HighScores(std::filesystem::path path) : path_(std::move(path)) {}
    const std::vector<ScoreEntry>& entries() const { return entries_; }
    const std::filesystem::path& path() const { return path_; }
    static std::string cleanName(const std::string& input) {
        std::string name;
        for (unsigned char c : input) {
            if (name.size() == 12) break;
            if (c >= 'a' && c <= 'z') c = static_cast<unsigned char>(c - 'a' + 'A');
            if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_')
                name += static_cast<char>(c);
        }
        return name.empty() ? "PLAYER" : name;
    }
    bool load(std::string& error) {
        entries_.clear(); nextId_ = 1; error.clear();
        std::error_code code;
        if (!std::filesystem::exists(path_, code)) {
            if (code) { error = code.message(); return false; }
            return true; // Ensimmäinen peli: tiedostoa ei vielä ole.
        }
        std::ifstream file(path_);
        std::string header;
        if (!std::getline(file, header) || header != "PSYTRIS_HIGHSCORES_V1") {
            error = "Tuntematon tai lukukelvoton pistetiedosto"; return false;
        }
        std::string line;
        while (std::getline(file, line)) {
            std::istringstream row(line);
            ScoreEntry entry{};
            if (!(row >> entry.id >> entry.score >> entry.level >> entry.lines >> std::quoted(entry.name))) continue;
            row >> std::ws;
            if (!row.eof() || entry.id == 0 || entry.id == std::numeric_limits<std::uint64_t>::max()
                || entry.score <= 0 || entry.level < 1 || entry.lines < 0
                || entry.name != cleanName(entry.name)) continue;
            if (std::any_of(entries_.begin(),entries_.end(),[&](const auto& e){return e.id==entry.id;})) continue;
            nextId_ = std::max(nextId_,entry.id+1);
            entries_.push_back(std::move(entry)); sort();
        }
        if (file.bad()) { error = "Pistetiedoston lukeminen epäonnistui"; return false; }
        return true;
    }
    std::optional<std::uint64_t> add(std::int64_t score, int level, int lines) {
        if (score <= 0 || level < 1 || lines < 0 || (entries_.size()==10 && score<=entries_.back().score))
            return std::nullopt;
        if (nextId_ == std::numeric_limits<std::uint64_t>::max()) return std::nullopt;
        const auto id=nextId_++;
        entries_.push_back({id,score,level,lines,"PLAYER"}); sort();
        return id;
    }
    void rename(std::uint64_t id,const std::string& name) {
        for (auto& entry:entries_) if(entry.id==id) {entry.name=cleanName(name);return;}
    }
    bool save(std::string& error) const {
        error.clear();
        std::error_code code;
        if(!path_.parent_path().empty()) std::filesystem::create_directories(path_.parent_path(),code);
        if(code) {error=code.message();return false;}
        // Kirjoitetaan ensin viereiseen väliaikaistiedostoon. rename korvaa
        // vanhan listan vasta kokonaisen kirjoituksen jälkeen (Linuxissa atomisesti).
        auto temporary=path_;temporary += ".tmp";
        std::ofstream file(temporary,std::ios::trunc);
        if(!file) {error="Pistetiedostoa ei voi avata kirjoittamista varten";return false;}
        file<<"PSYTRIS_HIGHSCORES_V1\n";
        for(const auto& e:entries_) file<<e.id<<' '<<e.score<<' '<<e.level<<' '<<e.lines<<' '<<std::quoted(e.name)<<'\n';
        file.close();
        if(!file) {error="Pistetiedoston kirjoitus epäonnistui";return false;}
        std::filesystem::rename(temporary,path_,code);
        if(code) {error=code.message();return false;}
        return true;
    }
};
} // namespace psy
