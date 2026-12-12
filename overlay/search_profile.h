#pragma once
#include <array>
#include <chrono>
#include <limits>

// Private to the calling plan thread. No locks, file writes or clock reads on
// unprofiled searches. Each pass records deltas since the preceding pass.
namespace search_profile {
using Clock = std::chrono::steady_clock;
struct Stage {
    const char *name;
    int width;
    double offset, seconds;
    long long transitions;
};
struct Trace {
    Clock::time_point start;
    std::array<Stage, 12> stages; // cycle, MCTS, four portfolio widths, shorten
    size_t count = 0;
    bool overflow = false;
    double firstWin = -1, lastGain = -1;
    double best = -std::numeric_limits<double>::infinity();
    double elapsed() const { return std::chrono::duration<double>(Clock::now() - start).count(); }
    void win(double value) {
        if (value <= best) return;
        best = value;
        lastGain = elapsed();
        if (firstWin < 0) firstWin = lastGain;
    }
};
inline thread_local Trace *active = nullptr;

struct Scope {
    Stage *stage = nullptr;
    const long long *counter;
    explicit Scope(const char *name, int width = 0, const long long *counter = nullptr) : counter(counter) {
        if (!active) return;
        if (active->count == active->stages.size()) {
            active->overflow = true;
            return;
        }
        stage = &active->stages[active->count++];
        *stage = {name, width, active->elapsed(), 0., counter ? *counter : 0};
    }
    ~Scope() {
        if (!stage) return;
        stage->seconds = active->elapsed() - stage->offset;
        if (counter) stage->transitions = *counter - stage->transitions;
    }
};
} // namespace search_profile
