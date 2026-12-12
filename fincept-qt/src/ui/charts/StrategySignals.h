#pragma once

#include "algo_engine/ConditionEvaluator.h"

#include <algorithm>
#include <cmath>

namespace fincept::ui::strategy_signals {

enum class Position { Flat, Long, Short };
enum class Marker { None, LongEntry, ShortEntry, LongExit, ShortExit };

struct Bar {
    Position position = Position::Flat;
    Marker marker = Marker::None;
    bool available = false;
};

inline constexpr int kDefaultMaxEvaluatedBars = 500;

struct ReferencePrices {
    double entry = 0;
    double stop = 0;
    double target = 0;
};

inline ReferencePrices reference_prices(Marker marker, double close, double stop_pct, double target_pct) {
    if ((marker != Marker::LongEntry && marker != Marker::ShortEntry) || !std::isfinite(close) || close <= 0)
        return {};
    const double direction = marker == Marker::LongEntry ? 1.0 : -1.0;
    const auto level = [close](double pct, double sign) {
        const double price = close * (1.0 + sign * pct / 100.0);
        return pct > 0 && price > 0 && std::isfinite(price) ? price : 0.0;
    };
    return {close, level(stop_pct, -direction), level(target_pct, direction)};
}

namespace detail {

inline bool usable(const ::fincept::algo::OhlcvCandle& bar) {
    return std::isfinite(bar.open) && std::isfinite(bar.high) && std::isfinite(bar.low) &&
           std::isfinite(bar.close) && std::isfinite(bar.volume) && bar.volume >= 0 &&
           bar.low <= std::min(bar.open, bar.close) && bar.high >= std::max(bar.open, bar.close);
}

inline bool confirmed_price(const QVector<::fincept::algo::OhlcvCandle>& candles, qsizetype i) {
    const auto& bar = candles[i];
    return bar.is_closed && bar.low > 0 && usable(bar) && (i == 0 || bar.open_time > candles[i - 1].open_time);
}

// Validate structure once so even a negated child group needs actual rules.
inline bool complete_group(const QJsonArray& nodes) {
    if (nodes.isEmpty())
        return false;
    for (const auto& value : nodes) {
        const auto node = value.toObject();
        if (node.contains("children") || node.value("type").toString() == QLatin1String("group")) {
            if (!complete_group(node.value("children").toArray()))
                return false;
        } else if (node.value("indicator").toString().trimmed().isEmpty()) {
            return false;
        }
    }
    return true;
}

} // namespace detail

struct BreakoutPoint {
    int signal = 0; // ±1 confirmed breakout, ±3 proximity only.
    double resistance = 0;
    double support = 0;
    double zone_width = 0;
    ReferencePrices prices;
    int state = 0; // Persistent status for the summary, even after the first alert.
};

// Local channel approximation. Both zones use the outer 10% of the prior
// range. Excluding the current candle lets a close actually clear the zone.
inline QVector<BreakoutPoint> breakout_series(const QVector<::fincept::algo::OhlcvCandle>& candles, int lookback = 20,
                                              double reward = 1.5) {
    QVector<BreakoutPoint> result(candles.size());
    if (lookback < 1 || !std::isfinite(reward) || reward <= 0)
        return result;
    qsizetype start = 0;
    for (qsizetype i = 0; i < candles.size(); ++i) {
        if (!detail::confirmed_price(candles, i)) {
            start = i + 1;
            continue;
        }
        if (i - start < lookback)
            continue;
        double high = candles[i - lookback].high;
        double low = candles[i - lookback].low;
        for (qsizetype j = i - lookback + 1; j < i; ++j) {
            high = std::max(high, candles[j].high);
            low = std::min(low, candles[j].low);
        }
        const double width = (high - low) * 0.1;
        const double close = candles[i].close;
        const int side = close > high ? 1 : close < low ? -1 : 0;
        BreakoutPoint point{0, high, low, width, {}};
        const int previous = result[i - 1].state;
        point.state = side;
        if (side && side != previous) {
            const double stop = side > 0 ? high - width : low + width;
            const double target = close + reward * (close - stop);
            point.signal = side;
            point.prices = {close, stop, std::isfinite(target) && target > 0 ? target : 0.0};
        } else if (!side && width > 0) {
            if (close >= high - width)
                point.state = 3;
            else if (close <= low + width)
                point.state = -3;
            if (point.state != previous)
                point.signal = point.state;
        }
        result[i] = point;
    }
    return result;
}

// Per-bar percentage, without an annualisation factor. A window of N returns
// needs N+1 contiguous confirmed prices. A negative value marks missing data.
inline QVector<double> volatility_series(const QVector<::fincept::algo::OhlcvCandle>& candles, int lookback = 20) {
    QVector<double> result(candles.size(), -1.0);
    if (lookback < 2)
        return result;
    QVector<double> returns(candles.size());
    qsizetype start = 0;
    for (qsizetype i = 0; i < candles.size(); ++i) {
        if (!detail::confirmed_price(candles, i)) {
            start = i + 1;
            continue;
        }
        if (i == start)
            continue;
        returns[i] = std::log(candles[i].close) - std::log(candles[i - 1].close);
        if (i - start < lookback)
            continue;
        double mean = 0;
        double squared_deviations = 0;
        const qsizetype first = i - lookback + 1;
        for (qsizetype j = first; j <= i; ++j) {
            const double delta = returns[j] - mean;
            mean += delta / static_cast<double>(j - first + 1);
            squared_deviations += delta * (returns[j] - mean);
        }
        result[i] = 100 * std::sqrt(std::max(0.0, squared_deviations) / lookback);
    }
    return result;
}

struct TrendPoint {
    qint64 timestamp = 0;
    int side = 0;
    double upper = 0;
    double lower = 0;
};

// Price overlay only. The slope of EMA(21) colours the segment ending at
// each close. Its total thickness is 1.5 smoothed true ranges in price units.
inline QVector<TrendPoint> trend_series(const QVector<::fincept::algo::OhlcvCandle>& candles) {
    QVector<TrendPoint> result;
    result.reserve(candles.size());
    double center = 0;
    double range = 0;
    double previous_close = 0;
    int side = 0;
    for (const auto& bar : candles) {
        if (!detail::usable(bar) || bar.low <= 0 ||
            (!result.isEmpty() && bar.open_time <= result.last().timestamp)) {
            result.append(TrendPoint{bar.open_time});
            previous_close = 0;
            side = 0;
            continue;
        }
        const bool start = previous_close == 0;
        const double reference = start ? bar.close : previous_close;
        const double sample = std::max(bar.high, reference) - std::min(bar.low, reference);
        range = start ? sample : std::lerp(range, sample, 1.0 / 14);
        const double next = start ? bar.close : std::lerp(center, bar.close, 2.0 / 22);
        if (!start && next != center)
            side = next > center ? 1 : -1;
        center = next;
        previous_close = bar.close;
        const double width = std::max(range * 0.75, center * 0.001);
        result.append({bar.open_time, side, center + width, std::max(center * 0.001, center - width)});
    }
    return result;
}

/// Replays the saved condition groups on successive closed bars. The visible
/// evaluation range starts flat, and uses up to 500 input bars per evaluation
/// like the native backtest. The returned timestamps are implicit in the
/// one-to-one alignment with the supplied, oldest-first candles. Results mark
/// when the condition group triggers at the close; this does not simulate fills
/// or risk exits. An invalid bar breaks the indicator window and ribbon, while
/// the last known position carries forward without fabricating a signal.
inline QVector<Bar> evaluate(const services::algo::AlgoStrategy& strategy,
                             const QVector<::fincept::algo::OhlcvCandle>& candles, bool last_bar_confirmed,
                             int max_evaluated_bars = kDefaultMaxEvaluatedBars) {
    constexpr qsizetype kIndicatorWindow = 500;
    QVector<Bar> result(candles.size());
    if (candles.isEmpty() || max_evaluated_bars <= 0 || !detail::complete_group(strategy.entry_conditions))
        return result;

    const bool have_exit = detail::complete_group(strategy.exit_conditions);
    const bool short_entry = strategy.entry_side.compare(QLatin1String("SELL"), Qt::CaseInsensitive) == 0;
    const qsizetype closed_end = candles.size() - (last_bar_confirmed ? 0 : 1);
    const qsizetype evaluation_start = std::max<qsizetype>(0, closed_end - max_evaluated_bars);
    qsizetype segment_start = std::max<qsizetype>(0, evaluation_start - kIndicatorWindow + 1);
    Position position = Position::Flat;
    for (qsizetype i = segment_start; i < candles.size(); ++i) {
        const auto& candle = candles[i];
        if (!detail::usable(candle) || (i > 0 && candle.open_time <= candles[i - 1].open_time)) {
            segment_start = i + 1;
            continue;
        }
        if (i < evaluation_start)
            continue;

        Marker marker = Marker::None;
        if (i < closed_end && (position == Position::Flat || have_exit)) {
            const qsizetype first = std::max(segment_start, i - kIndicatorWindow + 1);
            const auto window = candles.mid(first, i - first + 1);
            if (position == Position::Flat) {
                if (::fincept::algo::ConditionEvaluator::evaluate_group(strategy.entry_conditions, strategy.entry_logic, window)
                        .triggered) {
                    position = short_entry ? Position::Short : Position::Long;
                    marker = short_entry ? Marker::ShortEntry : Marker::LongEntry;
                }
            } else if (::fincept::algo::ConditionEvaluator::evaluate_group(strategy.exit_conditions, strategy.exit_logic, window)
                           .triggered) {
                marker = position == Position::Long ? Marker::LongExit : Marker::ShortExit;
                position = Position::Flat;
            }
        }
        result[i] = {position, marker, true};
    }
    return result;
}

} // namespace fincept::ui::strategy_signals
