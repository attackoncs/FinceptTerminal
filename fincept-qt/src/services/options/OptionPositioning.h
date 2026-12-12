#pragma once

#include <cmath>
#include <iterator>
#include <map>
#include <optional>

namespace fincept::services::options::positioning {

inline bool valid_count(double value) {
    return std::isfinite(value) && value >= 0;
}

struct FieldTotal {
    double total = 0;
    int contracts = 0;
    int reported = 0;

    void add(double value) {
        ++contracts;
        if (valid_count(value)) {
            total += value;
            ++reported;
        }
    }

    bool complete() const { return reported > 0 && reported == contracts; }
};

inline std::optional<double> put_call_ratio(const FieldTotal& calls, const FieldTotal& puts) {
    if (!calls.complete() || !puts.complete() || calls.total <= 0 || !valid_count(calls.total)
        || !valid_count(puts.total))
        return std::nullopt;
    const double ratio = puts.total / calls.total;
    return valid_count(ratio) ? std::optional<double>(ratio) : std::nullopt;
}

struct InterestWall {
    double strike;
    double interest;
    int tied_strikes;
};

enum class Coverage { Complete, Reported };

class SidePositioning {
  public:
    void add(double strike, double volume, double interest, double absolute_delta, double iv, double gamma) {
        volume_.add(volume);
        interest_.add(interest);
        if (absolute_delta > 0 && absolute_delta <= 1 && std::isfinite(iv) && iv > 0)
            iv_by_delta_[absolute_delta].add(iv);
        if (!valid_count(interest) || interest == 0)
            return;
        if (std::isfinite(strike) && strike > 0)
            interest_by_strike_[strike] += interest;
        else
            missing_strike_ = true;
        if (valid_count(gamma)) {
            weighted_gamma_ += gamma * interest;
            gamma_interest_ += interest;
        }
    }

    const FieldTotal& volume() const { return volume_; }
    const FieldTotal& open_interest() const { return interest_; }
    double gamma_covered_interest() const { return gamma_interest_; }

    std::optional<InterestWall> wall(Coverage coverage = Coverage::Complete) const {
        const bool incomplete = coverage == Coverage::Complete && (!interest_.complete() || missing_strike_);
        if (incomplete || !std::isfinite(interest_.total) || interest_by_strike_.empty())
            return std::nullopt;
        InterestWall largest{0, 0, 0};
        for (const auto& [strike, interest] : interest_by_strike_) {
            if (interest > largest.interest)
                largest = {strike, interest, 1};
            else if (interest == largest.interest)
                ++largest.tied_strikes;
        }
        return largest;
    }

    std::optional<double> iv_at_25_delta() const {
        constexpr double target = 0.25;
        const auto hi = iv_by_delta_.lower_bound(target);
        if (hi == iv_by_delta_.end())
            return std::nullopt;
        const auto average = [](const FieldTotal& iv) {
            return iv.total / iv.reported;
        };
        const double high_iv = average(hi->second);
        if (hi->first == target)
            return std::isfinite(high_iv) ? std::optional<double>(high_iv) : std::nullopt;
        if (hi == iv_by_delta_.begin())
            return std::nullopt;
        const auto lo = std::prev(hi);
        const double low_iv = average(lo->second);
        const double result = std::lerp(low_iv, high_iv, (target - lo->first) / (hi->first - lo->first));
        return std::isfinite(result) ? std::optional<double>(result) : std::nullopt;
    }

    std::optional<double> mean_gamma(Coverage coverage = Coverage::Complete) const {
        const bool incomplete = coverage == Coverage::Complete && (!interest_.complete() || gamma_interest_ != interest_.total);
        if (incomplete || !std::isfinite(gamma_interest_) || gamma_interest_ <= 0)
            return std::nullopt;
        const double gamma = weighted_gamma_ / gamma_interest_;
        return std::isfinite(gamma) ? std::optional<double>(gamma) : std::nullopt;
    }

  private:
    FieldTotal volume_;
    FieldTotal interest_;
    std::map<double, double> interest_by_strike_;
    std::map<double, FieldTotal> iv_by_delta_;
    double weighted_gamma_ = 0;
    double gamma_interest_ = 0;
    bool missing_strike_ = false;
};

} // namespace fincept::services::options::positioning
