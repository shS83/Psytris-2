#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <deque>
#include <random>
#include <string>
#include <utility>
#include <vector>

namespace psy {
constexpr int Width = 960, Height = 900, Cols = 10, Rows = 22, Hidden = 2;
constexpr int Cell = 36, BoardWidth = Cols * Cell, BoardHeight = (Rows - Hidden) * Cell;
constexpr int BoardX = (Width - BoardWidth) / 2, BoardY = (Height - BoardHeight) / 2;
constexpr double LockDelay = 0.450, ClearDelay = 0.520;
constexpr double DasDelay = 0.145, ArrDelay = 0.042, SoftDelay = 0.035;

// Pythonin None korvautuu tässä tyhjällä merkillä '\0'. Muut arvot ovat
// palikan kirjaimia. std::array omistaa alkiot: rivejä ei vahingossa jaeta
// kuten Pythonin rakenteessa [[None] * 10] * 22.
using Board = std::array<std::array<char, Cols>, Rows>;
using BoardColours = std::array<std::array<double, Cols>, Rows>;
using Shape = std::array<const char*, 4>;
inline constexpr std::array<std::array<Shape, 4>, 7> Shapes{{
    {{{"....", "IIII", "....", "...."}, {"..I.", "..I.", "..I.", "..I."},
      {"....", "....", "IIII", "...."}, {".I..", ".I..", ".I..", ".I.."}}},
    {{{".OO.", ".OO.", "....", "...."}, {".OO.", ".OO.", "....", "...."},
      {".OO.", ".OO.", "....", "...."}, {".OO.", ".OO.", "....", "...."}}},
    {{{".T..", "TTT.", "....", "...."}, {".T..", ".TT.", ".T..", "...."},
      {"....", "TTT.", ".T..", "...."}, {".T..", "TT..", ".T..", "...."}}},
    {{{".SS.", "SS..", "....", "...."}, {".S..", ".SS.", "..S.", "...."},
      {"....", ".SS.", "SS..", "...."}, {"S...", "SS..", ".S..", "...."}}},
    {{{"ZZ..", ".ZZ.", "....", "...."}, {"..Z.", ".ZZ.", ".Z..", "...."},
      {"....", "ZZ..", ".ZZ.", "...."}, {".Z..", "ZZ..", "Z...", "...."}}},
    {{{"J...", "JJJ.", "....", "...."}, {".JJ.", ".J..", ".J..", "...."},
      {"....", "JJJ.", "..J.", "...."}, {".J..", ".J..", "JJ..", "...."}}},
    {{{"..L.", "LLL.", "....", "...."}, {".L..", ".L..", ".LL.", "...."},
      {"....", "LLL.", "L...", "...."}, {"LL..", ".L..", ".L..", "...."}}}
}};
inline constexpr std::array<char, 7> Kinds{'I', 'O', 'T', 'S', 'Z', 'J', 'L'};
inline constexpr std::array<double, 7> Hues{0.50, 0.15, 0.79, 0.34, 0.98, 0.62, 0.08};
inline int kindIndex(char kind) {
    const auto found = std::find(Kinds.begin(), Kinds.end(), kind);
    return found == Kinds.end() ? 0 : static_cast<int>(found - Kinds.begin());
}
inline double hue(char kind) { return Hues[kindIndex(kind)]; }

struct Piece {
    char kind = 'I';
    int x = Cols / 2 - 2, y = 0, rotation = 0;
    double colourHue = -1;
    double colourBrightness = 1;
    std::array<std::pair<int, int>, 4> cells(int orientation = -1) const {
        const auto& shape = Shapes[kindIndex(kind)][orientation < 0 ? rotation : orientation % 4];
        std::array<std::pair<int, int>, 4> result{};
        int index = 0;
        for (int row = 0; row < 4; ++row)
            for (int col = 0; col < 4; ++col)
                if (shape[row][col] != '.') result[index++] = {col, row};
        return result;
    }
};

class SevenBag {
    std::mt19937 random_;
    std::mt19937 colourRandom_;
    std::array<double,7> previousHues_{};
    std::deque<Piece> queue_;
    void fill() {
        auto bag = Kinds; // Arvokopio: sekoittaminen ei muuta alkuperäistä Kinds-taulukkoa.
        std::shuffle(bag.begin(), bag.end(), random_);
        for(char kind:bag) {
            double colour=0;
            do {
                colour=std::uniform_real_distribution<double>(0,1)(colourRandom_);
            } while(previousHues_[kindIndex(kind)]>=0 &&
                std::min(std::abs(colour-previousHues_[kindIndex(kind)]),
                         1-std::abs(colour-previousHues_[kindIndex(kind)]))<0.16);
            previousHues_[kindIndex(kind)]=colour;
            queue_.push_back(Piece{kind,Cols/2-2,0,0,colour,
                std::uniform_real_distribution<double>(0.45,1)(colourRandom_)});
        }
    }
public:
    explicit SevenBag(std::uint32_t seed = std::random_device{}()) : random_(seed),colourRandom_(seed^0x9e3779b9u) {
        previousHues_.fill(-1);fill();
    }
    Piece popPiece() {
        if (queue_.size() < 7) fill();
        const Piece piece = queue_.front();
        queue_.pop_front();
        return piece;
    }
    char pop() {return popPiece().kind;}
    std::vector<Piece> previewPieces(int count=5) {
        while(static_cast<int>(queue_.size())<count) fill();
        return {queue_.begin(),queue_.begin()+count};
    }
    std::vector<char> preview(int count = 5) {
        while (static_cast<int>(queue_.size()) < count) fill();
        std::vector<char> result;
        for(int i=0;i<count;++i) result.push_back(queue_[i].kind);
        return result;
    }
};

// Pelilogiikka lähettää tapahtumia, mutta ei tunne SDL:ää. Piirtäjä reagoi
// niihin äänillä ja tehosteilla. Sama logiikka voidaan siksi testata ilman näyttöä.
enum class EventType { Reset, Drop, Clear, LevelUp, GameOver };
struct Event {
    EventType type;
    int amount = 0, points = 0, combo = 0;
    std::vector<int> rows;
};

class Game {
public:
    Board board{};
    BoardColours boardColours{};
    BoardColours boardBrightness{};
    SevenBag bag;
    Piece current;
    char held = '\0';
    double heldHue = -1;
    double heldBrightness = 1;
    bool canHold = true, paused = false, gameOver = false, backToBack = false;
    std::int64_t score = 0;
    int level = 1, lines = 0, combo = 0;
    double dropElapsed = 0, lockElapsed = 0, clearElapsed = 0;
    std::vector<int> clearing;
    std::vector<Event> events;

    explicit Game(std::uint32_t seed = std::random_device{}()) : bag(seed) { reset(false); }
    void reset(bool newBag = true) {
        board = {};
        boardColours = {};
        boardBrightness = {};
        if (newBag) bag = SevenBag{};
        current = bag.popPiece();
        heldHue = -1;
        heldBrightness = 1;
        held = '\0'; canHold = true; paused = false; gameOver = false; backToBack = false;
        score = 0; level = 1; lines = 0; combo = 0;
        dropElapsed = lockElapsed = clearElapsed = 0;
        clearing.clear(); events.clear();
        events.push_back({EventType::Reset, 0, 0, 0, {}});
    }
    double fallInterval() const { return std::max(0.075, 0.80 * std::pow(0.86, level - 1)); }
    bool valid(const Piece& piece, int dx = 0, int dy = 0, int rotation = -1) const {
        // const Piece& lainaa palikan lukemista varten. Kopiota ei synny,
        // eikä valid saa muuttaa palikkaa tämän viittauksen kautta.
        for (auto [cx, cy] : piece.cells(rotation)) {
            const int x = piece.x + cx + dx, y = piece.y + cy + dy;
            if (x < 0 || x >= Cols || y >= Rows) return false;
            if (y >= 0 && board[y][x] != '\0') return false;
        }
        return true;
    }
    bool move(int dx, int dy) {
        if (!clearing.empty() || gameOver || paused) return false;
        if (!valid(current, dx, dy)) return false;
        current.x += dx; current.y += dy;
        if (dx) lockElapsed = 0;
        return true;
    }
    void rotate(int direction) {
        if (!clearing.empty() || gameOver || paused) return;
        // C++:n negatiivinen jakojäännös eroaa Pythonista: +4 estää indeksin -1.
        const int rotation = (current.rotation + direction + 4) % 4;
        constexpr std::array<std::pair<int,int>,8> kicks{{
            {0,0},{-1,0},{1,0},{-2,0},{2,0},{0,-1},{-1,-1},{1,-1}}};
        for (auto [dx, dy] : kicks) {
            if (valid(current, dx, dy, rotation)) {
                current.rotation = rotation; current.x += dx; current.y += dy;
                lockElapsed = 0; return;
            }
        }
    }
    void triggerGameOver() {
        if (gameOver) return;
        gameOver = true;
        events.push_back({EventType::GameOver, 0, 0, 0, {}});
    }
    void spawn() {
        current = bag.popPiece(); canHold = true;
        dropElapsed = lockElapsed = 0;
        if (!valid(current)) triggerGameOver();
    }
    void hold() {
        if (!canHold || !clearing.empty() || gameOver || paused) return;
        const char old = current.kind;
        const double oldHue=current.colourHue;
        const double oldBrightness=current.colourBrightness;
        current = held ? Piece{held,Cols/2-2,0,0,heldHue,heldBrightness} : bag.popPiece();
        held = old;heldHue=oldHue;heldBrightness=oldBrightness;
        canHold = false; dropElapsed = lockElapsed = 0;
        if (!valid(current)) triggerGameOver();
    }
    int ghostY() const {
        int y = current.y;
        while (valid(current, 0, y - current.y + 1)) ++y;
        return y;
    }
    void beginClear(std::vector<int> rows) {
        clearing = std::move(rows); clearElapsed = 0; ++combo;
        const int count = static_cast<int>(clearing.size());
        constexpr std::array<int,5> table{0,100,300,500,800};
        const int base = table.at(count) * level;
        const int bonus = count == 4 && backToBack ? base / 2 : 0;
        backToBack = count == 4;
        const int points = base + std::max(0, combo - 1) * 50 * level + bonus;
        score += points; lines += count;
        const int oldLevel = level;
        level = 1 + lines / 10;
        events.push_back({EventType::Clear, count, points, combo, clearing});
        if (level > oldLevel) events.push_back({EventType::LevelUp, level, 0, 0, {}});
    }
    void lockPiece() {
        // Tarkista kaikki solut ennen kirjoitusta, jotta epäkelpo palikka ei
        // jätä lautaan puolikasta palikkaa tai indeksoi taulukkoa ulkopuolelta.
        for (auto [cx, cy] : current.cells()) {
            const int x = current.x + cx, y = current.y + cy;
            if (y < 0 || y >= Rows || x < 0 || x >= Cols) { triggerGameOver(); return; }
        }
        for (auto [cx, cy] : current.cells()) {
            board[current.y + cy][current.x + cx] = current.kind;
            boardColours[current.y + cy][current.x + cx] = current.colourHue;
            boardBrightness[current.y + cy][current.x + cx] = current.colourBrightness;
        }
        std::vector<int> rows;
        for (int y = 0; y < Rows; ++y)
            if (std::all_of(board[y].begin(), board[y].end(), [](char c) { return c != '\0'; })) rows.push_back(y);
        if (!rows.empty()) beginClear(std::move(rows));
        else { combo = 0; spawn(); }
    }
    void hardDrop() {
        if (!clearing.empty() || gameOver || paused) return;
        const int distance = ghostY() - current.y;
        current.y += distance; score += distance * 2;
        if (distance > 0) events.push_back({EventType::Drop, distance, 0, 0, {}});
        lockPiece();
    }
    void finishClear() {
        Board result{};
        BoardColours colours{};
        BoardColours brightness{};
        int destination = Rows - 1;
        for (int y = Rows - 1; y >= 0; --y)
            if (std::find(clearing.begin(), clearing.end(), y) == clearing.end()) {
                result[destination] = board[y];brightness[destination]=boardBrightness[y];colours[destination--]=boardColours[y];
            }
        board = result;boardColours=colours;boardBrightness=brightness; clearing.clear(); clearElapsed = 0; spawn();
    }
    void update(double dt) {
        if (paused || gameOver) return;
        if (!clearing.empty()) {
            clearElapsed += dt;
            if (clearElapsed >= ClearDelay) finishClear();
            return;
        }
        dropElapsed += dt;
        while (dropElapsed >= fallInterval()) {
            dropElapsed -= fallInterval();
            if (!move(0, 1)) break;
        }
        if (valid(current, 0, 1)) lockElapsed = 0;
        else {
            lockElapsed += dt;
            if (lockElapsed >= LockDelay) {
                events.push_back({EventType::Drop, 0, 0, 0, {}});
                lockPiece();
            }
        }
    }
};
} // namespace psy
