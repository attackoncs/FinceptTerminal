#include "ui/charts/ChartStrategySelector.h"

#include "algo_engine/AlgoMarket.h"
#include "services/algo_trading/AlgoTradingService.h"
#include "ui/charts/StrategySignals.h"
#include "ui/widgets/ThemeHelpers.h"

#include <QCoreApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QEvent>
#include <QFormLayout>
#include <QFutureWatcher>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QPushButton>
#include <QSpinBox>
#include <QtConcurrent/QtConcurrentRun>

#include <algorithm>
#include <cmath>
#include <utility>

namespace fincept::ui {
namespace {

using services::algo::AlgoStrategy;
using services::algo::AlgoTradingService;
using strategy_signals::Marker;
using strategy_signals::Position;

int chart_signal(Marker marker) {
    switch (marker) {
        case Marker::LongEntry: return 1;
        case Marker::ShortEntry: return -1;
        case Marker::LongExit: return 2;
        case Marker::ShortExit: return -2;
        default: return 0;
    }
}

bool usable(const AlgoStrategy& value) {
    return value.kind() == services::algo::StrategyKind::Dsl && value.legs.isEmpty() &&
           value.instrument_type != QLatin1String("option") && !value.entry_conditions.isEmpty();
}

QString chart_text(const char* source) {
    return QCoreApplication::translate("ChartStrategySignals", source);
}

QString price_text(double price) {
    return price > 0 ? QString::number(price, 'g', 9) : QStringLiteral("—");
}

// The most recently selected strategy owns the corner summary. Other
// strategies keep their own named signal tags but share the price ribbon.
QVector<StrategySummaryRow> summary_rows(const ChartStrategyOverlay& overlay, const AlgoStrategy& strategy,
                                         const QVector<fincept::algo::OhlcvCandle>& input) {
    const auto& track = overlay.tracks.last();
    const auto& latest = overlay.ribbon.last();
    const auto side = latest.side;
    const auto trend = side > 0 ? "Bullish" : side < 0 ? "Bearish" : "Neutral";
    QVector<StrategySummaryRow> rows{{track.name, chart_text("Confirmed close")},
                                     {QStringLiteral("EMA 21"), chart_text(trend), side}};
    if (input.size() >= 20) {
        const auto first = input.cend() - 20;
        double high = 0, low = first->low;
        for (auto it = first; it != input.cend(); ++it) {
            high = std::max(high, it->high);
            low = std::min(low, it->low);
        }
        const auto valid = [](const auto& point) { return point.upper > 0; };
        if (std::all_of(overlay.ribbon.cend() - 20, overlay.ribbon.cend(), valid)) {
            rows.append({chart_text("20-bar high"), price_text(high), 1});
            rows.append({chart_text("20-bar low"), price_text(low), -1});
        }
    }
    const int position = track.position == Position::Long ? 1 : track.position == Position::Short ? -1 : 0;
    const auto status = position == 0 ? "Flat" : position > 0 ? "Long" : "Short";
    rows.append({chart_text("Rule preview"), chart_text(status), position});
    if (position && !track.bars.isEmpty() && track.bars.last().signal == position) {
        const auto& entry = track.bars.last();
        rows.append({chart_text("Entry reference"), price_text(entry.entry)});
        rows.append({chart_text("Take-profit reference"), price_text(entry.target)});
        rows.append({chart_text("Stop-loss reference"), price_text(entry.stop)});
    }
    if (strategy.stop_loss > 0 && strategy.take_profit > 0) {
        const double ratio = strategy.take_profit / strategy.stop_loss;
        if (std::isfinite(ratio))
            rows.append({chart_text("Risk / reward"), QStringLiteral("1 : %1").arg(ratio, 0, 'g', 4)});
    }
    return rows;
}

void add_breakout_plan(ChartStrategyOverlay& overlay, const ChartStrategyMark& signal, qint64 end) {
    const auto add_line = [&](double price, const char* label, const QColor& color) {
        if (price > 0)
            overlay.guides.append({signal.timestamp, end, price, 0, chart_text(label), color});
    };
    add_line(signal.entry, "Entry", QColor(kStrategyLongColor));
    add_line(signal.target, "Target", QColor("#1BBB80"));
    add_line(signal.stop, "Stop", QColor(kStrategyShortColor));
}

void add_breakout(ChartStrategyOverlay& overlay, const QVector<fincept::algo::OhlcvCandle>& input,
                  const QVector<CandleData>& bars, const ChartStudies& studies, qint64 display_end) {
    const auto points = strategy_signals::breakout_series(input, studies.breakout_period, studies.reward);
    ChartStrategyTrack track{chart_text("Channel breakout"), {}};
    qsizetype last_entry = -1;
    for (qsizetype i = 0; i < points.size(); ++i) {
        const auto& point = points[i];
        if (last_entry >= 0) {
            const auto& plan = track.bars[last_entry];
            const bool stopped = plan.signal > 0 ? bars[i].low <= plan.stop : bars[i].high >= plan.stop;
            const bool reached = plan.signal > 0 ? bars[i].high >= plan.target : bars[i].low <= plan.target;
            if (point.resistance <= 0 || stopped || (plan.target > 0 && reached) || point.state * plan.signal < 0)
                last_entry = -1;
        }
        if (!point.signal)
            continue;
        const auto& bar = bars[i];
        const auto& prices = point.prices;
        track.bars.append({bar.timestamp, bar.high, bar.low, point.signal, prices.entry, prices.stop, prices.target});
        if (std::abs(point.signal) == 1)
            last_entry = track.bars.size() - 1;
    }
    overlay.tracks.append(std::move(track));
    const auto& breakout = overlay.tracks.last();
    QVector<StrategySummaryRow> rows{{breakout.name, chart_text("Confirmed close")}};
    const auto& level = points.last();
    if (level.resistance <= 0) {
        rows.append({chart_text("Required bars"), QString::number(studies.breakout_period + 1)});
        overlay.summary = rows + overlay.summary;
        return;
    }
    const auto start = bars[bars.size() - 1 - studies.breakout_period].timestamp;
    const auto end = bars.last().timestamp;
    overlay.guides.append({start, end, level.resistance, level.resistance - level.zone_width,
                           chart_text("Resistance"), QColor(kStrategyShortColor)});
    overlay.guides.append({start, end, level.support, level.support + level.zone_width,
                           chart_text("Support"), QColor("#1BBB80")});
    const auto long_state = level.state == 1 ? "Enter long" : level.state == 3 ? "Near long" : "Wait for breakout";
    const auto short_state = level.state == -1 ? "Enter short" : level.state == -3 ? "Near short" : "Wait for breakdown";
    rows.append({chart_text("Enter long"), chart_text(long_state), level.state > 0 ? 1 : 0});
    rows.append({chart_text("Long trigger"), price_text(level.resistance), 1});
    rows.append({chart_text("Enter short"), chart_text(short_state), level.state < 0 ? -1 : 0});
    rows.append({chart_text("Short trigger"), price_text(level.support), -1});
    rows.append({chart_text("Risk / reward"), QStringLiteral("1 : %1").arg(studies.reward)});
    overlay.summary = rows + overlay.summary;
    if (last_entry >= 0)
        add_breakout_plan(overlay, breakout.bars[last_entry], std::max<qint64>(end, display_end));
}

void add_volatility(ChartStrategyOverlay& overlay, const QVector<fincept::algo::OhlcvCandle>& input,
                    const QVector<CandleData>& bars, int period) {
    const auto values = strategy_signals::volatility_series(input, period);
    overlay.volatility_label = chart_text("Volatility (%1)").arg(period);
    overlay.volatility.reserve(values.size());
    for (qsizetype i = 0; i < values.size(); ++i)
        overlay.volatility.append(QPointF(double(bars[i].timestamp), values[i]));
}

ChartStrategyOverlay evaluate_tracks(const QVector<AlgoStrategy>& strategies, const QVector<CandleData>& bars,
                                     const QString& symbol, const QString& exchange, const ChartStudies& studies,
                                     qint64 display_end) {
    QVector<fincept::algo::OhlcvCandle> input;
    input.reserve(bars.size());
    for (const auto& bar : bars) {
        const qint64 time = bar.source_timestamp > 0 ? bar.source_timestamp : bar.timestamp;
        input.append({time, time, bar.open, bar.high, bar.low, bar.close, bar.volume, true});
    }
    fincept::algo::stamp_session_dates(input, symbol.isEmpty() ? nullptr : fincept::algo::algo_venue(symbol, exchange));

    ChartStrategyOverlay result;
    if (bars.isEmpty())
        return result;
    const bool show_trend = studies.trend.value_or(!strategies.isEmpty());
    if (show_trend || !strategies.isEmpty())
        result.ribbon = strategy_signals::trend_series(input);
    // Native equities compress closed sessions on the display axis.
    for (qsizetype i = 0; i < result.ribbon.size(); ++i)
        result.ribbon[i].timestamp = bars[i].timestamp;
    for (const auto& strategy : strategies) {
        const auto computed = strategy_signals::evaluate(strategy, input, true, static_cast<int>(input.size()));
        if (computed.isEmpty())
            continue;
        ChartStrategyTrack track{strategy.name, {}, computed.last().position};
        for (qsizetype i = 0; i < computed.size(); ++i) {
            const auto marker = computed[i].marker;
            if (marker == Marker::None)
                continue;
            const auto& bar = bars[i];
            const auto refs = strategy_signals::reference_prices(marker, bar.close, strategy.stop_loss,
                                                                  strategy.take_profit);
            track.bars.append({bar.timestamp, bar.high, bar.low, chart_signal(marker),
                               refs.entry, refs.stop, refs.target});
        }
        result.tracks.append(std::move(track));
    }
    if (!result.tracks.isEmpty() && !result.ribbon.isEmpty() && result.ribbon.last().upper > 0)
        result.summary = summary_rows(result, strategies.last(), input);
    if (!show_trend)
        result.ribbon.clear();
    if (studies.breakout)
        add_breakout(result, input, bars, studies, display_end);
    if (studies.volatility)
        add_volatility(result, input, bars, studies.volatility_period);
    return result;
}

} // namespace

ChartStrategySelector::ChartStrategySelector(QWidget* parent) : QWidget(parent) {
    auto* layout = new QHBoxLayout(this);
    layout->setContentsMargins(8, 0, 8, 0);
    button_ = new QPushButton(this);
    button_->setObjectName(QStringLiteral("chartStrategies"));
    button_->setCursor(Qt::PointingHandCursor);
    metrics::follow_fixed_height(button_, 22);
    layout->addWidget(button_);
    layout->addStretch();
    connect(button_, &QPushButton::clicked, this, &ChartStrategySelector::build_menu);
    auto& service = AlgoTradingService::instance();
    connect(&service, &AlgoTradingService::strategy_saved, this, [this](const QString& id) {
        if (selected_.contains(id))
            update_selection();
    });
    connect(&service, &AlgoTradingService::strategy_deleted, this, [this](const QString& id) {
        if (selected_.contains(id))
            update_selection();
    });
    update_caption();
}

void ChartStrategySelector::changeEvent(QEvent* event) {
    if (event->type() == QEvent::LanguageChange) {
        update_caption();
        request_evaluation();
    }
    QWidget::changeEvent(event);
}

void ChartStrategySelector::update_caption() {
    const auto count = selected_.size() + studies_.trend.value_or(!selected_.isEmpty()) +
                       studies_.breakout + studies_.volatility;
    button_->setText(count == 0 ? tr("Strategies") : tr("Strategies (%1)").arg(count));
    button_->setToolTip(tr("Preview saved entry and exit rules on all loaded confirmed bars at the chart's timeframe. "
                           "Each preview starts flat; the newest bar waits for the next bar."));
}

void ChartStrategySelector::edit_studies() {
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Local indicator settings"));
    auto* layout = new QFormLayout(&dialog);
    const auto period_field = [&](const QString& title, int value) {
        auto* field = new QSpinBox(&dialog);
        field->setRange(2, 500);
        field->setValue(value);
        layout->addRow(title, field);
        return field;
    };
    auto* breakout = period_field(tr("Breakout lookback"), studies_.breakout_period);
    auto* reward = new QDoubleSpinBox(&dialog);
    reward->setRange(0.01, 100);
    reward->setSingleStep(0.1);
    reward->setValue(studies_.reward);
    layout->addRow(tr("Take-profit multiple (R)"), reward);
    auto* volatility = period_field(tr("Volatility lookback"), studies_.volatility_period);
    layout->addRow(new QLabel(tr("Zones use the outer 10% of the prior range. The stop is the inner edge.\n"
                                 "Volatility uses the standard deviation of per-bar log returns."), &dialog));
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addRow(buttons);
    if (dialog.exec() == QDialog::Accepted) {
        studies_.breakout_period = breakout->value();
        studies_.reward = reward->value();
        studies_.volatility_period = volatility->value();
        request_evaluation();
    }
}

void ChartStrategySelector::build_menu() {
    auto* menu = new QMenu(this);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    const auto toggle = [this, menu](const QString& name, bool checked, auto member) {
        auto* action = menu->addAction(name);
        action->setCheckable(true);
        action->setChecked(checked);
        connect(action, &QAction::triggered, this, [this, member](bool enabled) {
            studies_.*member = enabled;
            update_caption();
            emit overlays_changed({});
            request_evaluation();
        });
    };
    toggle(tr("Trend ribbon (EMA 21)"), studies_.trend.value_or(!selected_.isEmpty()), &ChartStudies::trend);
    toggle(tr("Channel breakout"), studies_.breakout, &ChartStudies::breakout);
    toggle(tr("Volatility monitor"), studies_.volatility, &ChartStudies::volatility);
    menu->addAction(tr("Local indicator settings"), this, &ChartStrategySelector::edit_studies);
    menu->addSeparator();
    const auto strategies = AlgoTradingService::instance().saved_strategies();
    for (const auto& strategy : strategies) {
        if (!usable(strategy))
            continue;
        auto* action = menu->addAction(QString(strategy.name).replace(QLatin1Char('&'), QStringLiteral("&&")));
        action->setCheckable(true);
        action->setChecked(selected_.contains(strategy.id));
        connect(action, &QAction::triggered, this, [this, id = strategy.id](bool checked) {
            if (checked)
                selected_.append(id);
            else
                selected_.removeAll(id);
            update_selection();
        });
    }
    if (std::none_of(strategies.cbegin(), strategies.cend(), usable))
        menu->addAction(tr("Create and save a strategy in the Strategy Builder"))->setEnabled(false);
    menu->addSeparator();
    auto* summary = menu->addAction(tr("Show strategy summary"));
    summary->setCheckable(true);
    summary->setChecked(show_summary_);
    connect(summary, &QAction::toggled, this, [this](bool enabled) {
        show_summary_ = enabled;
        request_evaluation();
    });
    menu->popup(button_->mapToGlobal(QPoint(0, button_->height())));
}

void ChartStrategySelector::update_selection() {
    strategies_.clear();
    const auto saved = AlgoTradingService::instance().saved_strategies();
    for (const auto& id : QStringList(selected_)) {
        const auto it = std::find_if(saved.cbegin(), saved.cend(), [&id](const auto& candidate) {
            return candidate.id == id && usable(candidate);
        });
        if (it != saved.cend())
            strategies_.append(*it);
        else
            selected_.removeAll(id);
    }
    update_caption();
    emit overlays_changed({});
    request_evaluation();
}

void ChartStrategySelector::set_candles(const QVector<CandleData>& candles) {
    candles_ = candles;
    std::stable_sort(candles_.begin(), candles_.end(), [](const auto& left, const auto& right) {
        return left.timestamp < right.timestamp;
    });
    // Keep the last update for any duplicate timestamp.
    QVector<CandleData> distinct;
    distinct.reserve(candles_.size());
    for (const auto& bar : std::as_const(candles_)) {
        if (!distinct.isEmpty() && distinct.last().timestamp == bar.timestamp)
            distinct.last() = bar;
        else
            distinct.append(bar);
    }
    // Keep loaded history for the linear-time ribbon. Replay saved signals over the same history.
    candles_ = std::move(distinct);
    QVector<CandleData> now = candles_;
    if (!now.isEmpty())
        now.removeLast();
    if (confirmed_ == now)
        return;
    confirmed_ = std::move(now);
    emit overlays_changed({});
    request_evaluation();
}

void ChartStrategySelector::append_candles(const QVector<CandleData>& candles) {
    if (candles.size() == 1 && !candles_.isEmpty() && candles.first().timestamp == candles_.last().timestamp) {
        candles_.last() = candles.first();
        return;
    }
    auto updated = candles_;
    for (const auto& bar : candles) {
        if (!updated.isEmpty() && bar.timestamp < updated.last().timestamp)
            continue;
        if (!updated.isEmpty() && bar.timestamp == updated.last().timestamp)
            updated.last() = bar;
        else
            updated.append(bar);
    }
    // Bound growth from live ticks while retaining the originally loaded window.
    const auto limit = std::max<qsizetype>(1000, candles_.size());
    if (updated.size() > limit)
        updated.remove(0, updated.size() - limit);
    set_candles(updated);
}

void ChartStrategySelector::clear_candles() {
    set_candles({});
}

void ChartStrategySelector::set_market(const QString& symbol, const QString& exchange_hint) {
    if (symbol_ == symbol && exchange_ == exchange_hint)
        return;
    symbol_ = symbol;
    exchange_ = exchange_hint;
    clear_candles();
}

void ChartStrategySelector::request_evaluation() {
    ++revision_;
    if (!running_)
        start_evaluation();
}

void ChartStrategySelector::start_evaluation() {
    const bool local = studies_.trend.value_or(false) || studies_.breakout || studies_.volatility;
    if (running_ || (!local && strategies_.isEmpty()) || confirmed_.isEmpty())
        return;
    running_ = true;
    auto* watcher = new QFutureWatcher<ChartStrategyOverlay>(this);
    const auto revision = revision_;
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, revision]() {
        running_ = false;
        if (revision == revision_) {
            auto overlay = watcher->result();
            if (!show_summary_)
                overlay.summary.clear();
            emit overlays_changed(overlay);
        }
        watcher->deleteLater();
        if (revision != revision_)
            start_evaluation();
    });
    // Only the x coordinate of the forming bar extends the latest plan lines.
    watcher->setFuture(QtConcurrent::run([strategies = strategies_, bars = confirmed_, symbol = symbol_,
                                          exchange = exchange_, studies = studies_, end = candles_.last().timestamp]() {
        return evaluate_tracks(strategies, bars, symbol, exchange, studies, end);
    }));
}

} // namespace fincept::ui
