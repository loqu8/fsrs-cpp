// fsrs-cpp — Pure C++20 FSRS-6 spaced repetition scheduler
// Clean-room port from published FSRS-6 formulas (Ye, 2024)
// Reference: https://github.com/open-spaced-repetition/fsrs-rs

#include "fsrs/fsrs.hpp"

#include <algorithm>
#include <cmath>

namespace fsrs {

using namespace std::chrono;

// ===== Constructor =====

FSRS::FSRS(const Parameters& params) : params_(params) {
    decay_ = params_.w[20];
    factor_ = std::pow(0.9, -1.0 / decay_) - 1.0;
}

// ===== Core FSRS-6 formulas =====

double FSRS::init_stability(Rating rating) const {
    // S_0(G) = w[G-1]   (G in {1,2,3,4} maps to w[0..3])
    return params_.w[static_cast<int>(rating) - 1];
}

double FSRS::init_difficulty(Rating rating) const {
    // D_0(G) = clamp(w[4] - exp(w[5] * (G - 1)) + 1, 1, 10)
    int g = static_cast<int>(rating);
    double d = params_.w[4] - std::exp(params_.w[5] * (g - 1)) + 1.0;
    return std::clamp(d, 1.0, 10.0);
}

double FSRS::next_difficulty(double d, Rating rating) const {
    // FSRS-6 difficulty update with mean reversion:
    // delta_D = -w[6] * (G - 3)
    // D' = D + delta_D * (10 - D) / 9
    // D_new = clamp(w[7] * D_0(4) + (1 - w[7]) * D', 1, 10)
    int g = static_cast<int>(rating);
    double delta_d = -params_.w[6] * (g - 3);
    double d_prime = d + delta_d * (10.0 - d) / 9.0;
    double d0_easy = init_difficulty(Rating::Easy);
    double d_new = params_.w[7] * d0_easy + (1.0 - params_.w[7]) * d_prime;
    return std::clamp(d_new, 1.0, 10.0);
}

double FSRS::next_recall_stability(double d, double s, double r, Rating rating) const {
    // S'_r(D, S, R, G) = S * (1 + exp(w[8]) * (11 - D) * S^(-w[9])
    //                     * (exp((1 - R) * w[10]) - 1)
    //                     * hard_penalty * easy_bonus)
    //
    // hard_penalty = w[15] if G == Hard (< 1, penalizes)
    // easy_bonus   = w[16] if G == Easy (FSRS-6: 0, so no bonus)
    double hard_penalty = (rating == Rating::Hard) ? params_.w[15] : 1.0;
    double easy_bonus   = (rating == Rating::Easy) ? params_.w[16] : 0.0;

    double new_s = s * (1.0 + std::exp(params_.w[8])
                        * (11.0 - d)
                        * std::pow(s, -params_.w[9])
                        * (std::exp((1.0 - r) * params_.w[10]) - 1.0)
                        * hard_penalty
                        * (1.0 + easy_bonus));
    return new_s;
}

double FSRS::next_forget_stability(double d, double s, double r) const {
    // S'_f(D, S, R) = min(w[11] * D^(-w[12]) * ((S+1)^w[13] - 1) * exp((1-R)*w[14]), S)
    double new_s = params_.w[11]
                   * std::pow(d, -params_.w[12])
                   * (std::pow(s + 1.0, params_.w[13]) - 1.0)
                   * std::exp((1.0 - r) * params_.w[14]);
    return std::min(new_s, s);
}

double FSRS::short_term_stability(double s, Rating rating) const {
    // S'_st(S, G) = S * exp(w[17] * (G - 3 + w[18])) * S^(-w[19])
    // Wait — this formula multiplies S twice. Correct form from FSRS-6:
    // S'_st(S, G) = S * exp(w[17] * (G - 3 + w[18]))
    // But when enable_short_term is true, new cards use this too with S = S_0(G).
    int g = static_cast<int>(rating);
    return s * std::exp(params_.w[17] * (g - 3 + params_.w[18]));
}

// ===== Retrievability =====

double FSRS::retrievability(const Card& card, TimePoint now) const {
    if (card.state == State::New) return 0.0;

    auto elapsed = duration_cast<duration<double, std::ratio<86400>>>(now - card.last_review);
    double t = std::max(elapsed.count(), 0.0);

    if (card.stability <= 0.0) return 0.0;

    // R(t, S) = (1 + factor * t / S)^(-decay)
    return std::pow(1.0 + factor_ * t / card.stability, -decay_);
}

// ===== Interval calculation =====

int FSRS::next_interval(double stability) const {
    // I(S, R) = clamp(round(S / factor * (R^(-1/decay) - 1)), 1, max_interval)
    // where R = desired_retention
    double interval = stability / factor_
                      * (std::pow(params_.desired_retention, -1.0 / decay_) - 1.0);
    int i = static_cast<int>(std::round(interval));
    return std::clamp(i, 1, params_.maximum_interval);
}

// ===== Main scheduling entry point =====

SchedulingResult FSRS::schedule(const Card& card, TimePoint now) const {
    SchedulingResult result;

    // Initialize all 4 outcomes with the current card state
    Card base = card;
    if (base.state == State::New) {
        base.elapsed_days = 0;
    } else {
        auto elapsed = duration_cast<duration<double, std::ratio<86400>>>(now - base.last_review);
        base.elapsed_days = std::max(static_cast<int>(elapsed.count()), 0);
    }

    // Set up base cards for all 4 outcomes
    result.again.card = base;
    result.hard.card  = base;
    result.good.card  = base;
    result.easy.card  = base;

    // Set up review logs for all 4 outcomes
    for (auto* info : {&result.again, &result.hard, &result.good, &result.easy}) {
        info->review_log.state = base.state;
        info->review_log.elapsed_days = base.elapsed_days;
        info->review_log.reviewed_date = now;
    }
    result.again.review_log.rating = Rating::Again;
    result.hard.review_log.rating  = Rating::Hard;
    result.good.review_log.rating  = Rating::Good;
    result.easy.review_log.rating  = Rating::Easy;

    // Compute retrievability for existing cards
    double r = (base.state == State::New) ? 0.0 : retrievability(base, now);

    // Dispatch to state-specific scheduler
    switch (base.state) {
        case State::New:
            schedule_new(result, now);
            break;
        case State::Learning:
            schedule_learning(result, r, now);
            break;
        case State::Review:
            schedule_review(result, r, now);
            break;
        case State::Relearning:
            schedule_relearning(result, r, now);
            break;
    }

    // Finalize all outcomes
    for (auto* info : {&result.again, &result.hard, &result.good, &result.easy}) {
        Card& c = info->card;
        c.last_review = now;
        c.reps += 1;
        info->review_log.scheduled_days = c.scheduled_days;
    }

    return result;
}

// ===== State-specific scheduling =====

void FSRS::schedule_new(SchedulingResult& result, TimePoint now) const {
    // New card: initialize S and D, transition to Learning or Review

    for (auto rating : {Rating::Again, Rating::Hard, Rating::Good, Rating::Easy}) {
        auto& info = const_cast<SchedulingInfo&>(result[rating]);
        Card& c = info.card;

        c.stability = init_stability(rating);
        c.difficulty = init_difficulty(rating);

        if (params_.enable_short_term) {
            // Short-term scheduling: stay in Learning with minute-scale intervals
            c.stability = short_term_stability(c.stability, rating);

            switch (rating) {
                case Rating::Again:
                    c.state = State::Learning;
                    c.scheduled_days = 0;
                    c.due = now + minutes(1);
                    break;
                case Rating::Hard:
                    c.state = State::Learning;
                    c.scheduled_days = 0;
                    c.due = now + minutes(5);
                    break;
                case Rating::Good:
                    c.state = State::Learning;
                    c.scheduled_days = 0;
                    c.due = now + minutes(10);
                    break;
                case Rating::Easy: {
                    int days = next_interval(c.stability);
                    c.state = State::Review;
                    c.scheduled_days = days;
                    c.due = now + hours(24 * days);
                    break;
                }
            }
        } else {
            // No short-term: jump straight to Review with day-scale intervals
            int days = next_interval(c.stability);
            c.state = State::Review;
            c.scheduled_days = days;
            c.due = now + hours(24 * days);
        }
    }
}

void FSRS::schedule_learning(SchedulingResult& result, double r, TimePoint now) const {
    // Learning → Learning (Again/Hard) or Review (Good/Easy)

    for (auto rating : {Rating::Again, Rating::Hard, Rating::Good, Rating::Easy}) {
        auto& info = const_cast<SchedulingInfo&>(result[rating]);
        Card& c = info.card;

        c.difficulty = next_difficulty(c.difficulty, rating);

        if (params_.enable_short_term) {
            c.stability = short_term_stability(c.stability, rating);
        } else {
            // Without short-term, use recall stability
            c.stability = next_recall_stability(c.difficulty, c.stability, r, rating);
        }

        switch (rating) {
            case Rating::Again:
                c.state = State::Learning;
                c.scheduled_days = 0;
                c.due = now + minutes(5);
                c.lapses += 1;
                break;
            case Rating::Hard:
                c.state = State::Learning;
                c.scheduled_days = 0;
                c.due = now + minutes(10);
                break;
            case Rating::Good: {
                int days = next_interval(c.stability);
                c.state = State::Review;
                c.scheduled_days = days;
                c.due = now + hours(24 * days);
                break;
            }
            case Rating::Easy: {
                int days = next_interval(c.stability);
                c.state = State::Review;
                c.scheduled_days = days;
                c.due = now + hours(24 * days);
                break;
            }
        }
    }
}

void FSRS::schedule_review(SchedulingResult& result, double r, TimePoint now) const {
    // Review → Relearning (Again) or Review (Hard/Good/Easy)

    for (auto rating : {Rating::Again, Rating::Hard, Rating::Good, Rating::Easy}) {
        auto& info = const_cast<SchedulingInfo&>(result[rating]);
        Card& c = info.card;

        c.difficulty = next_difficulty(c.difficulty, rating);

        if (rating == Rating::Again) {
            // Forgot: stability decreases, enters Relearning
            c.stability = next_forget_stability(c.difficulty, c.stability, r);
            c.state = State::Relearning;
            c.scheduled_days = 0;
            c.due = now + minutes(5);
            c.lapses += 1;
        } else {
            // Recalled: stability increases (or stays), stays in Review
            c.stability = next_recall_stability(c.difficulty, c.stability, r, rating);
            int days = next_interval(c.stability);
            c.state = State::Review;
            c.scheduled_days = days;
            c.due = now + hours(24 * days);
        }
    }
}

void FSRS::schedule_relearning(SchedulingResult& result, double r, TimePoint now) const {
    // Relearning → Relearning (Again) or Review (Hard/Good/Easy)
    // Same logic as Learning but lapses tracked differently

    for (auto rating : {Rating::Again, Rating::Hard, Rating::Good, Rating::Easy}) {
        auto& info = const_cast<SchedulingInfo&>(result[rating]);
        Card& c = info.card;

        c.difficulty = next_difficulty(c.difficulty, rating);

        if (params_.enable_short_term) {
            c.stability = short_term_stability(c.stability, rating);
        } else {
            c.stability = next_recall_stability(c.difficulty, c.stability, r, rating);
        }

        switch (rating) {
            case Rating::Again:
                c.state = State::Relearning;
                c.scheduled_days = 0;
                c.due = now + minutes(5);
                c.lapses += 1;
                break;
            case Rating::Hard:
                c.state = State::Relearning;
                c.scheduled_days = 0;
                c.due = now + minutes(10);
                break;
            case Rating::Good: {
                int days = next_interval(c.stability);
                c.state = State::Review;
                c.scheduled_days = days;
                c.due = now + hours(24 * days);
                break;
            }
            case Rating::Easy: {
                int days = next_interval(c.stability);
                c.state = State::Review;
                c.scheduled_days = days;
                c.due = now + hours(24 * days);
                break;
            }
        }
    }
}

} // namespace fsrs
