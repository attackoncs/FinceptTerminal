#pragma once

#include <cmath>
#include <optional>

namespace fincept::ui::local_pulse {

inline std::optional<double> daily_change(double price, double change, double change_pct, double previous_close) {
    if (!std::isfinite(price))
        return std::nullopt;
    if (std::isfinite(change_pct) && change_pct != 0)
        return change_pct;

    // QuoteData uses zero for both missing percentage changes and flat quotes.
    // Use the previous close (or a reported absolute move) to distinguish them.
    if (!std::isfinite(previous_close) && std::isfinite(change) && change != 0)
        previous_close = price - change;
    if (!std::isfinite(previous_close) || previous_close == 0)
        return std::nullopt;
    const double implied = (price - previous_close) / std::abs(previous_close) * 100;
    return std::isfinite(implied) ? std::optional<double>(implied) : std::nullopt;
}

struct Breadth {
    int up = 0;
    int down = 0;
    int flat = 0;

    void add(std::optional<double> change) {
        if (!change)
            return;
        if (*change > 0)
            ++up;
        else if (*change < 0)
            ++down;
        else
            ++flat;
    }

    int covered() const { return up + down + flat; }
};

} // namespace fincept::ui::local_pulse
