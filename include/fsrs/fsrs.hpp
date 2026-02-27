#pragma once

#include <array>
#include <chrono>
#include <cstdint>

namespace fsrs {

// ===== Core enums =====

enum class State : uint8_t {
    New        = 0,
    Learning   = 1,
    Review     = 2,
    Relearning = 3
};

enum class Rating : uint8_t {
    Again = 1,
    Hard  = 2,
    Good  = 3,
    Easy  = 4
};

// ===== Card =====

using TimePoint = std::chrono::system_clock::time_point;

struct Card {
    State state         = State::New;
    double stability    = 0.0;      // S: days until R drops to 90%
    double difficulty   = 0.0;      // D: in [1, 10]
    int elapsed_days    = 0;        // Days since last review
    int scheduled_days  = 0;        // Days until due
    int reps            = 0;        // Total review count
    int lapses          = 0;        // Times forgotten (Again on Review/Relearning)
    TimePoint due       = {};       // When this card is next due
    TimePoint last_review = {};     // When this card was last reviewed
};

// ===== Review log =====

struct ReviewLog {
    Rating rating       = Rating::Again;
    int elapsed_days    = 0;
    int scheduled_days  = 0;
    State state         = State::New;   // State BEFORE the review
    TimePoint reviewed_date = {};
};

// ===== Scheduling output =====

struct SchedulingInfo {
    Card card;
    ReviewLog review_log;
};

struct SchedulingResult {
    SchedulingInfo again;
    SchedulingInfo hard;
    SchedulingInfo good;
    SchedulingInfo easy;

    // Convenience: access by rating enum
    const SchedulingInfo& operator[](Rating r) const {
        switch (r) {
            case Rating::Again: return again;
            case Rating::Hard:  return hard;
            case Rating::Good:  return good;
            case Rating::Easy:  return easy;
        }
        return again; // unreachable
    }
};

// ===== Parameters =====

// FSRS-6 default parameters (21 weights)
// Source: open-spaced-repetition/fsrs-rs v1.0.0 defaults
inline constexpr std::array<double, 21> kDefaultWeights = {
    0.2172,  // w[0]:  initial stability for Again
    1.1771,  // w[1]:  initial stability for Hard
    3.2602,  // w[2]:  initial stability for Good
    16.1507, // w[3]:  initial stability for Easy
    7.0114,  // w[4]:  initial difficulty base
    0.57,    // w[5]:  initial difficulty scaling
    2.0966,  // w[6]:  difficulty delta (unused in FSRS-6, kept for index compat)
    0.0069,  // w[7]:  mean reversion weight
    1.5261,  // w[8]:  recall stability multiplier (exp)
    0.112,   // w[9]:  recall stability S exponent
    1.0178,  // w[10]: recall stability R exponent
    1.849,   // w[11]: forget stability base
    0.1133,  // w[12]: forget stability D exponent
    0.3127,  // w[13]: forget stability S exponent
    2.2459,  // w[14]: forget stability R exponent
    0.2,     // w[15]: hard penalty
    0.0,     // w[16]: easy bonus (FSRS-6: removed, kept 0)
    2.8237,  // w[17]: short-term stability multiplier
    0.369,   // w[18]: short-term stability rating offset
    0.2803,  // w[19]: short-term stability S exponent
    0.1,     // w[20]: decay (power law exponent)
};

struct Parameters {
    std::array<double, 21> w = kDefaultWeights;
    double desired_retention  = 0.9;
    int maximum_interval      = 36500;  // 100 years
    bool enable_short_term    = true;
    bool enable_fuzz          = false;
};

// ===== FSRS scheduler =====

class FSRS {
public:
    explicit FSRS(const Parameters& params = {});

    // Schedule a card: returns all 4 possible outcomes (Again/Hard/Good/Easy)
    SchedulingResult schedule(const Card& card,
                              TimePoint now) const;

    // Retrievability: probability of recall at time `now`
    double retrievability(const Card& card,
                          TimePoint now) const;

    // Next interval in days for a given stability
    int next_interval(double stability) const;

    // Access parameters
    const Parameters& params() const { return params_; }

private:
    Parameters params_;
    double decay_;      // w[20]
    double factor_;     // 0.9^(-1/decay) - 1

    // Core FSRS-6 formulas
    double init_stability(Rating rating) const;
    double init_difficulty(Rating rating) const;
    double next_difficulty(double d, Rating rating) const;
    double next_recall_stability(double d, double s, double r, Rating rating) const;
    double next_forget_stability(double d, double s, double r) const;
    double short_term_stability(double s, Rating rating) const;

    // State machine: schedule a card in a specific state
    void schedule_new(SchedulingResult& result, TimePoint now) const;
    void schedule_learning(SchedulingResult& result, double r, TimePoint now) const;
    void schedule_review(SchedulingResult& result, double r, TimePoint now) const;
    void schedule_relearning(SchedulingResult& result, double r, TimePoint now) const;
};

} // namespace fsrs
