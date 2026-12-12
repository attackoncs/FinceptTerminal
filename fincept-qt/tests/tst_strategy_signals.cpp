// Match Qt MOC builds where trading widgets declare this namespace first.
namespace fincept::ui::algo {}

#include "ui/charts/StrategySignals.h"

#include <QJsonObject>
#include <QTest>

#include <limits>

namespace strategy = fincept::ui::strategy_signals;
using fincept::algo::OhlcvCandle;
using fincept::services::algo::AlgoStrategy;

namespace {

QJsonObject close_rule(const QString& op, double level) {
    return {{"indicator", "CLOSE"}, {"operator", op}, {"value", level}};
}

QVector<OhlcvCandle> candles(std::initializer_list<double> closes) {
    QVector<OhlcvCandle> bars;
    for (double close : closes) {
        const auto timestamp = (bars.size() + 1) * 60'000;
        bars.append({timestamp, timestamp + 59'999, close, close + 1, close - 1, close, 10, true, 20261211});
    }
    return bars;
}

} // namespace

class TstStrategySignals : public QObject {
    Q_OBJECT

  private slots:
    void breakout_warnings_are_not_entries_and_require_closed_bars();
    void breakout_sets_prices_and_only_rearms_inside_the_channel();
    void breakout_ignores_invalid_windows_and_future_bars();
    void volatility_is_a_rolling_population_deviation_of_log_returns();
    void invalid_inputs_reset_volatility_and_disable_bad_parameters();
    void trend_covers_flat_positions_and_switches_without_restarting();
    void trend_does_not_bridge_invalid_data_or_look_ahead();
    void entry_and_exit_use_the_saved_side_and_suppress_repeats();
    void entries_only_use_their_own_closed_history();
    void bad_bars_break_indicator_windows_and_do_not_emit_fills();
    void work_cap_preserves_alignment_and_previous_indicator_input();
    void empty_rule_groups_cannot_trigger();
    void entry_prices_follow_saved_percentages_and_side();
};

void TstStrategySignals::breakout_warnings_are_not_entries_and_require_closed_bars() {
    auto bars = candles({100, 108, 104, 108, 110});
    bars[3].high = 109.5; // An intrabar spike above 109 cannot confirm a breakout.
    bars[4].is_closed = false;
    const auto result = strategy::breakout_series(bars, 3);
    QCOMPARE(result.size(), bars.size());
    QCOMPARE(result[2].resistance, 0.0);
    QCOMPARE(result[3].resistance, 109.0);
    QCOMPARE(result[3].support, 99.0);
    QCOMPARE(result[3].zone_width, 1.0);
    QCOMPARE(result[3].signal, 3);
    QCOMPARE(result[3].prices.entry, 0.0);
    QCOMPARE(result[4].signal, 0);
    const auto short_warning = strategy::breakout_series(candles({100, 108, 104, 99}), 3).last();
    QCOMPARE(short_warning.signal, -3);
    QCOMPARE(short_warning.prices.target, 0.0);
    const auto repeated = strategy::breakout_series(candles({100, 108, 100, 108, 108, 100, 108}), 3);
    QCOMPARE(repeated[3].signal, 3);
    QCOMPARE(repeated[4].signal, 0);
    QCOMPARE(repeated[6].signal, 3);
}

void TstStrategySignals::breakout_sets_prices_and_only_rearms_inside_the_channel() {
    const auto bars = candles({100, 108, 104, 110, 112, 106, 115});
    const auto result = strategy::breakout_series(bars, 3);
    QCOMPARE(result[3].signal, 1);
    QCOMPARE(result[3].prices.entry, 110.0);
    QCOMPARE(result[3].prices.stop, 108.0);
    QCOMPARE(result[3].prices.target, 113.0);
    QCOMPARE(result[4].signal, 0);
    QCOMPARE(result[4].prices.entry, 0.0);
    QCOMPARE(result[6].signal, 1);

    const auto falling = strategy::breakout_series(candles({100, 108, 104, 98, 96, 115}), 3, 2.0);
    QCOMPARE(falling[3].signal, -1);
    QCOMPARE(falling[3].prices.entry, 98.0);
    QCOMPARE(falling[3].prices.stop, 100.0);
    QCOMPARE(falling[3].prices.target, 94.0);
    QCOMPARE(falling[4].signal, 0);
    QCOMPARE(falling[5].signal, 1);
}

void TstStrategySignals::breakout_ignores_invalid_windows_and_future_bars() {
    auto bars = candles({100, 108, 104, 110, 105, 101, 103, 105, 112, 900});
    bars[4].low = 0;
    const auto result = strategy::breakout_series(bars, 3);
    for (int i = 4; i < 8; ++i)
        QCOMPARE(result[i].resistance, 0.0);
    QCOMPARE(result[8].signal, 1);
    const auto prefix = strategy::breakout_series(bars.mid(0, 9), 3);
    QCOMPARE(result[8].prices.stop, prefix.last().prices.stop);
    QCOMPARE(result[8].prices.target, prefix.last().prices.target);
    const auto extreme = strategy::breakout_series(candles({100, 100, 2}), 2).last();
    QCOMPARE(extreme.prices.target, 0.0);
}

void TstStrategySignals::volatility_is_a_rolling_population_deviation_of_log_returns() {
    const auto result = strategy::volatility_series(candles({100, 110, 121, 110, 110}), 2);
    QCOMPARE(result.size(), 5);
    QCOMPARE(result[1], -1.0);
    QVERIFY(result[2] < 1e-10 && result[2] >= 0);
    QCOMPARE(result[3], 100.0 * std::log(1.1));
    QCOMPARE(result[4], 50.0 * std::log(1.1));
}

void TstStrategySignals::invalid_inputs_reset_volatility_and_disable_bad_parameters() {
    auto bars = candles({100, 101, 102, 105, 103, 102, 107});
    bars[3].open_time = bars[2].open_time;
    const auto result = strategy::volatility_series(bars, 2);
    for (int i = 3; i < 6; ++i)
        QCOMPARE(result[i], -1.0);
    QVERIFY(result[6] > 0);
    QCOMPARE(strategy::volatility_series(bars, 0).last(), -1.0);
    QCOMPARE(strategy::breakout_series(bars, -1).last().signal, 0);
    QCOMPARE(strategy::breakout_series(bars, 2, std::numeric_limits<double>::infinity()).last().signal, 0);
}

void TstStrategySignals::entry_and_exit_use_the_saved_side_and_suppress_repeats() {
    AlgoStrategy strategy;
    strategy.entry_conditions = {close_rule(">", 100)};
    strategy.exit_conditions = {close_rule("<", 95)};
    const auto bars = candles({90, 105, 110, 94, 103});
    const auto long_result = strategy::evaluate(strategy, bars, true);
    QCOMPARE(long_result[0].position, strategy::Position::Flat);
    QCOMPARE(long_result[1].marker, strategy::Marker::LongEntry);
    QCOMPARE(long_result[2].position, strategy::Position::Long);
    QCOMPARE(long_result[2].marker, strategy::Marker::None);
    QCOMPARE(long_result[3].marker, strategy::Marker::LongExit);
    QCOMPARE(long_result[3].position, strategy::Position::Flat);
    QCOMPARE(long_result[4].marker, strategy::Marker::LongEntry);

    strategy.entry_side = "sell";
    const auto short_result = strategy::evaluate(strategy, bars, true);
    QCOMPARE(short_result[1].marker, strategy::Marker::ShortEntry);
    QCOMPARE(short_result[2].position, strategy::Position::Short);
    QCOMPARE(short_result[3].marker, strategy::Marker::ShortExit);
}

void TstStrategySignals::entries_only_use_their_own_closed_history() {
    AlgoStrategy strategy;
    strategy.entry_conditions = {close_rule("crosses_above", 100)};
    const auto extended = strategy::evaluate(strategy, candles({98, 99, 101, 150}), false);
    const auto prefix = strategy::evaluate(strategy, candles({98, 99, 101}), true);
    QCOMPARE(extended[0].marker, prefix[0].marker);
    QCOMPARE(extended[1].marker, prefix[1].marker);
    QCOMPARE(extended[2].marker, prefix[2].marker);
    QCOMPARE(extended[2].marker, strategy::Marker::LongEntry);
    QCOMPARE(extended[3].marker, strategy::Marker::None);
    QCOMPARE(extended[3].position, strategy::Position::Long);
    const auto forming = strategy::evaluate(strategy, candles({98, 99, 101}), false);
    QCOMPARE(forming[2].marker, strategy::Marker::None);
    QCOMPARE(forming[2].position, strategy::Position::Flat);
}

void TstStrategySignals::bad_bars_break_indicator_windows_and_do_not_emit_fills() {
    AlgoStrategy strategy;
    strategy.entry_conditions = {close_rule("crosses_above", 100)};
    strategy.exit_conditions = {close_rule("<", 95)};
    auto bars = candles({98, 99, 101, 80, 104, 90, 99, 80, 105, 99, 105});
    bars[3].close = std::numeric_limits<double>::infinity();
    bars[7].high = bars[7].low - 1;
    const auto result = strategy::evaluate(strategy, bars, true);
    QVERIFY(!result[3].available);
    QCOMPARE(result[3].marker, strategy::Marker::None);
    QCOMPARE(result[4].position, strategy::Position::Long);
    QCOMPARE(result[5].marker, strategy::Marker::LongExit);
    QCOMPARE(result[8].marker, strategy::Marker::None);
    QCOMPARE(result[10].marker, strategy::Marker::LongEntry);
}

void TstStrategySignals::work_cap_preserves_alignment_and_previous_indicator_input() {
    AlgoStrategy strategy;
    strategy.entry_conditions = {close_rule("crosses_above", 100)};
    const auto result = strategy::evaluate(strategy, candles({98, 99, 101, 102}), false, 1);
    QCOMPARE(result.size(), 4);
    QVERIFY(!result[0].available);
    QVERIFY(!result[1].available);
    QVERIFY(result[2].available);
    QCOMPARE(result[2].marker, strategy::Marker::LongEntry);
    QCOMPARE(result[3].position, strategy::Position::Long);
    QCOMPARE(result[3].marker, strategy::Marker::None);
}

void TstStrategySignals::empty_rule_groups_cannot_trigger() {
    AlgoStrategy strategy;
    const auto bars = candles({90, 105});
    QCOMPARE(strategy::evaluate(strategy, bars, true).last().marker, strategy::Marker::None);
    strategy.entry_conditions = {QJsonObject{{"children", QJsonArray{}}, {"negate", true}}};
    QCOMPARE(strategy::evaluate(strategy, bars, true).last().marker, strategy::Marker::None);
}

void TstStrategySignals::entry_prices_follow_saved_percentages_and_side() {
    const auto long_refs = strategy::reference_prices(strategy::Marker::LongEntry, 100, 2, 3);
    QCOMPARE(long_refs.entry, 100.0);
    QCOMPARE(long_refs.stop, 98.0);
    QCOMPARE(long_refs.target, 103.0);
    const auto short_refs = strategy::reference_prices(strategy::Marker::ShortEntry, 100, 2, 3);
    QCOMPARE(short_refs.stop, 102.0);
    QCOMPARE(short_refs.target, 97.0);
    QCOMPARE(strategy::reference_prices(strategy::Marker::LongExit, 100, 2, 3).entry, 0.0);
    QCOMPARE(strategy::reference_prices(strategy::Marker::LongEntry, 100, 0, 0).stop, 0.0);
    QCOMPARE(strategy::reference_prices(strategy::Marker::ShortEntry, 100, 1, 100).target, 0.0);
}

void TstStrategySignals::trend_covers_flat_positions_and_switches_without_restarting() {
    AlgoStrategy strategy;
    strategy.entry_conditions = {close_rule(">", 999)};
    const auto bars = candles({100, 101, 102, 90, 89});
    const auto signals_by_bar = strategy::evaluate(strategy, bars, true);
    const auto trend = strategy::trend_series(bars);
    QCOMPARE(trend.size(), bars.size());
    for (qsizetype i = 0; i < bars.size(); ++i) {
        QCOMPARE(signals_by_bar[i].position, strategy::Position::Flat);
        QCOMPARE(signals_by_bar[i].marker, strategy::Marker::None);
        QVERIFY(trend[i].upper > trend[i].lower);
    }
    QCOMPARE(trend[2].side, 1);
    QCOMPARE(trend[3].side, -1);
    QVERIFY((trend[3].upper + trend[3].lower) / 2 > 98);
}

void TstStrategySignals::trend_does_not_bridge_invalid_data_or_look_ahead() {
    auto bars = candles({100, 102, 101, 88, 87});
    bars[2].close = std::numeric_limits<double>::quiet_NaN();
    const auto trend = strategy::trend_series(bars);
    const auto prefix = strategy::trend_series(bars.mid(0, 2));
    QCOMPARE(prefix[1].upper, trend[1].upper);
    QCOMPARE(prefix[1].lower, trend[1].lower);
    QCOMPARE(trend[2].upper, 0.0);
    QCOMPARE(trend[3].side, 0);
    QCOMPARE(trend[4].side, -1);
    QCOMPARE((trend[3].upper + trend[3].lower) / 2, 88.0);
    const auto flat = strategy::trend_series(candles({100, 100, 100}));
    QCOMPARE(flat.last().side, 0);
}

QTEST_GUILESS_MAIN(TstStrategySignals)
#include "tst_strategy_signals.moc"
