#include "ui/widgets/ProAnalytics.h"

#include "auth/AuthTypes.h"
#include "core/market/MarketProfile.h"
#include "datahub/DataHub.h"
#include "datahub/DataHubMetaTypes.h"
#include "python/PythonRunner.h"
#include "services/markets/MarketDataService.h"
#include "services/markets/MarketPerformance.h"
#include "ui/theme/Theme.h"
#include "ui/widgets/LocalMarketPulse.h"
#include "ui/widgets/ThemeHelpers.h"

#include <QDateTime>
#include <QFrame>
#include <QGridLayout>
#include <QHash>
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QPointer>
#include <QScrollArea>
#include <QSet>
#include <QStackedWidget>
#include <QTableWidget>
#include <QTimeZone>
#include <QTimer>
#include <QVBoxLayout>

#include <cmath>
#include <memory>
#include <utility>

namespace fincept::ui {

namespace {
constexpr int kProAnalyticsStatColumns = 4;

/// "positive" / "negative" / "neutral" from the server, anything else neutral.
QString pro_analytics_tone(const QJsonValue& v) {
    const QString t = v.toString();
    return (t == QLatin1String("positive") || t == QLatin1String("negative")) ? t : QStringLiteral("neutral");
}

struct LocalHistory {
    QJsonObject closes;
    QJsonObject weights;
    QStringList pending;
};

struct PulseBasket {
    QString name;
    QStringList symbols;
};

struct PulseSnapshot {
    QVector<PulseBasket> baskets;
    QStringList overview;
    QStringList history_symbols;
    QSet<QString> pending;
    QHash<QString, services::QuoteData> quotes;
    QHash<QString, services::PerformanceStats> performance;
    QString error;
};

std::optional<double> pulse_change(const services::QuoteData& quote) {
    return local_pulse::daily_change(quote.price, quote.change, quote.change_pct, quote.previous_close);
}

QJsonObject pulse_performance_table(const PulseSnapshot& snapshot, const QString& missing) {
    const auto percent = [&missing](double value) {
        return std::isfinite(value) ? QString::number(value, 'f', 2) + '%' : missing;
    };
    QJsonArray rows;
    for (const auto& symbol : snapshot.history_symbols) {
        const auto performance = snapshot.performance.constFind(symbol);
        if (performance == snapshot.performance.cend()) {
            rows.append(QJsonArray{symbol, missing, missing, missing, missing, missing});
            continue;
        }
        rows.append(QJsonArray{symbol, percent(performance->change_1w_pct), percent(performance->change_1m_pct),
                               percent(performance->change_ytd_pct), percent(performance->change_1y_pct),
                               performance->as_of.toString(Qt::ISODate)});
    }
    return {{"title", ProAnalyticsPanel::tr("Historical changes")},
            {"columns", QJsonArray{ProAnalyticsPanel::tr("Symbol"), ProAnalyticsPanel::tr("1W"),
                                   ProAnalyticsPanel::tr("1M"), ProAnalyticsPanel::tr("YTD"),
                                   ProAnalyticsPanel::tr("1Y"), ProAnalyticsPanel::tr("History through")}},
            {"rows", rows}};
}

QJsonObject pulse_report(const PulseSnapshot& snapshot) {
    const QString missing = QStringLiteral("—");
    QJsonArray breadth_rows;
    for (const auto& basket : snapshot.baskets) {
        local_pulse::Breadth breadth;
        for (const auto& symbol : basket.symbols) {
            const auto quote = snapshot.quotes.constFind(symbol);
            if (quote != snapshot.quotes.cend())
                breadth.add(pulse_change(*quote));
        }
        const auto count = [&breadth, &missing](int n) {
            return breadth.covered() ? QString::number(n) : missing;
        };
        breadth_rows.append(QJsonArray{basket.name, count(breadth.up), count(breadth.down), count(breadth.flat),
                                       QStringLiteral("%1/%2").arg(breadth.covered()).arg(basket.symbols.size())});
    }

    QJsonArray snapshot_rows;
    for (const auto& symbol : snapshot.overview) {
        const auto quote = snapshot.quotes.constFind(symbol);
        if (quote == snapshot.quotes.cend()) {
            snapshot_rows.append(QJsonArray{symbol, missing, missing, missing});
            continue;
        }
        const auto move = pulse_change(*quote);
        QString date = quote->market_date;
        if (date.isEmpty() && quote->market_time > 0)
            date = QDateTime::fromSecsSinceEpoch(quote->market_time, QTimeZone::utc()).toString(Qt::ISODate);
        snapshot_rows.append(QJsonArray{symbol, QString::number(quote->price, 'g', 8),
                                       move ? QString::number(*move, 'f', 2) + '%' : missing,
                                       date.isEmpty() ? missing : date});
    }

    const QJsonObject breadth_table{
        {"title", ProAnalyticsPanel::tr("Daily basket breadth")},
        {"columns", QJsonArray{ProAnalyticsPanel::tr("Basket"), ProAnalyticsPanel::tr("Up"),
                               ProAnalyticsPanel::tr("Down"), ProAnalyticsPanel::tr("Flat"),
                               ProAnalyticsPanel::tr("Changes available")}},
        {"rows", breadth_rows}};
    const QJsonObject snapshot_table{
        {"title", ProAnalyticsPanel::tr("Cross-asset quotes")},
        {"columns", QJsonArray{ProAnalyticsPanel::tr("Symbol"), ProAnalyticsPanel::tr("Last price"),
                               ProAnalyticsPanel::tr("Daily change"), ProAnalyticsPanel::tr("Quote date or UTC time")}},
        {"rows", snapshot_rows}};
    QJsonArray tables{breadth_table, snapshot_table};
    QJsonArray notes{
        ProAnalyticsPanel::tr("Breadth describes these baskets using the latest sessions reported by your "
                              "shared quote sources. The sessions can differ by market."),
        ProAnalyticsPanel::tr("A dash indicates missing data or a change that could not be confirmed.")};
    if (!snapshot.history_symbols.isEmpty()) {
        tables.append(pulse_performance_table(snapshot, missing));
        notes.append(ProAnalyticsPanel::tr("Historical changes use the configured daily history sources through "
                                            "each row’s date. For year-to-date and 1-year calculations, the first "
                                            "available close may be used if it is within four days after the start."));
    }
    return {{"headline", ProAnalyticsPanel::tr("Market pulse · local calculation")},
            {"tables", tables}, {"notes", notes}};
}
} // namespace

void ProAnalyticsPanel::stop_history_collection() {
    if (auto* history = std::exchange(history_owner_, nullptr)) {
        datahub::DataHub::instance().unsubscribe(history);
        history->deleteLater();
    }
}

void ProAnalyticsPanel::run_local_market_pulse(quint64 generation) {
    using services::MarketDataService;
    const auto& profile = core::market::MarketProfileStore::instance().current();
    const auto region = core::market::market_profile_name(profile);
    QStringList indices;
    for (const auto& index : core::market::global_index_universe())
        indices.append(index.symbol);

    auto state = std::make_shared<PulseSnapshot>();
    const auto sectors = core::market::profile_symbols(profile.sectors);
    state->baskets = {{tr("%1 large caps").arg(region), profile.movers},
                      {core::market::profile_text(profile.sector_set_name), sectors},
                      {tr("Global indices"), indices}};
    state->overview = MarketDataService::global_snapshot_symbols();
    QStringList symbols = state->overview;
    for (auto& basket : state->baskets) {
        basket.symbols.removeDuplicates();
        symbols.append(basket.symbols);
    }
    symbols.removeDuplicates();

    if (request_.include_market_history) {
        state->history_symbols = state->overview;
        if (!profile.benchmark.isEmpty())
            state->history_symbols.append(profile.benchmark);
        state->history_symbols.append(sectors);
        state->history_symbols.removeDuplicates();
    }
    struct Subscription {
        QString topic;
        QString symbol;
        bool history;
    };
    QVector<Subscription> subscriptions;
    for (const auto& symbol : symbols)
        subscriptions.append({MarketDataService::quote_topic(symbol), symbol, false});
    for (const auto& symbol : state->history_symbols)
        subscriptions.append({MarketDataService::performance_history_topic(symbol), symbol, true});
    for (const auto& sub : subscriptions)
        state->pending.insert(sub.topic);

    auto* owner = new QObject(this);
    history_owner_ = owner;
    const auto finish = [this, state, owner, generation]() {
        if (history_owner_ != owner || generation_ != generation)
            return;
        stop_history_collection();
        if (state->quotes.isEmpty() && state->performance.isEmpty()) {
            const auto message = state->history_symbols.isEmpty()
                ? tr("No quotes were available for this market pulse report.")
                : tr("No quotes or daily history were available for this market pulse report.");
            show_error(state->error.isEmpty() ? message : message + QLatin1Char('\n') + state->error, false);
            return;
        }
        show_report({{"report", pulse_report(*state)}}, {});
    };
    MarketDataService::instance().ensure_registered_with_hub();
    auto& hub = datahub::DataHub::instance();
    QStringList unresolved;
    for (const auto& sub : subscriptions) {
        if (!hub.peek(sub.topic).isValid())
            unresolved.append(sub.topic);
        hub.subscribe(owner, sub.topic, [this, state, finish, owner, sub](const QVariant& value) {
            if (owner != history_owner_ || !state->pending.remove(sub.topic))
                return;
            if (sub.history) {
                constexpr int kMaxAnchorGapDays = 4;
                const auto daily = value.value<QVector<services::HistoryPoint>>();
                const auto performance = services::compute_performance(daily, services::kMarketDataAbsent,
                                                                       252, kMaxAnchorGapDays);
                if (performance.as_of.isValid())
                    state->performance.insert(sub.symbol, performance);
            } else {
                const auto quote = value.value<services::QuoteData>();
                if (value.canConvert<services::QuoteData>() && std::isfinite(quote.price))
                    state->quotes.insert(sub.symbol, quote);
            }
            if (state->pending.isEmpty())
                finish();
        });
        hub.subscribe_errors(owner, sub.topic, [this, state, finish, owner, sub](const QString& error) {
            if (owner != history_owner_ || !state->pending.remove(sub.topic))
                return;
            if (state->error.isEmpty())
                state->error = error;
            if (state->pending.isEmpty())
                finish();
        });
    }
    if (!unresolved.isEmpty())
        hub.request(unresolved, true);
    QTimer::singleShot(65'000, owner, finish);
}

void ProAnalyticsPanel::run_local_report(quint64 generation) {
    auto state = std::make_shared<LocalHistory>();
    if (request_.kind == pro::Kind::TechnicalRating) {
        state->pending.append(request_.symbol.trimmed().toUpper());
    } else {
        for (qsizetype i = 0; i < request_.symbols.size(); ++i) {
            const auto symbol = request_.symbols.at(i).trimmed().toUpper();
            const double weight = request_.weights.isEmpty() ? 1.0 : request_.weights.at(i);
            if (weight > 0) {
                state->pending.append(symbol);
                state->weights.insert(symbol, weight);
            }
        }
    }
    auto* owner = new QObject(this);
    history_owner_ = owner;
    auto& hub = datahub::DataHub::instance();
    QStringList unresolved_topics;
    for (const auto& symbol : QStringList(state->pending)) {
        if (history_owner_ != owner)
            return;
        const auto topic = services::MarketDataService::performance_history_topic(symbol);
        if (hub.peek(topic).value<QVector<services::HistoryPoint>>().isEmpty())
            unresolved_topics.append(topic);
        hub.subscribe<QVector<services::HistoryPoint>>(owner, topic, [this, state, generation, owner, symbol](const auto& rows) {
            if (history_owner_ != owner || !state->pending.contains(symbol))
                return;
            QJsonObject prices;
            for (const auto& row : rows) {
                if (row.timestamp > 0 && std::isfinite(row.close) && row.close > 0) {
                    const auto day = QDateTime::fromSecsSinceEpoch(row.timestamp, QTimeZone::utc()).date();
                    prices.insert(day.toString(Qt::ISODate), row.close);
                }
            }
            if (prices.isEmpty())
                return;
            state->closes.insert(symbol, prices);
            state->pending.removeAll(symbol);
            if (state->pending.isEmpty()) {
                stop_history_collection();
                calculate_local_report(generation, {{"closes", state->closes}, {"weights", state->weights}});
            }
        });
        if (history_owner_ != owner)
            return;
        hub.subscribe_errors(owner, topic, [this, state, owner, symbol](const QString& why) {
            if (history_owner_ == owner && state->pending.contains(symbol)) {
                stop_history_collection();
                show_error(tr("Daily prices could not be loaded for %1. %2").arg(symbol, why), false);
            }
        });
    }
    // Explicit runs and retries may bypass negative cache for unresolved symbols.
    // Mark them in flight before the hub delivers its queued initial errors.
    if (!unresolved_topics.isEmpty())
        hub.request(unresolved_topics, true);
    QTimer::singleShot(65'000, owner, [this, owner, state]() {
        if (history_owner_ == owner) {
            stop_history_collection();
            show_error(tr("Timed out waiting for daily prices for %1.").arg(state->pending.join(", ")), false);
        }
    });
}

void ProAnalyticsPanel::calculate_local_report(quint64 generation, const QJsonObject& payload) {
    const bool technical = request_.kind == pro::Kind::TechnicalRating;
    loading_label_->setText(technical ? tr("Computing technical indicators locally…")
                                     : tr("Computing portfolio risk locally…"));
    python::PythonRunner::RunOptions options;
    options.stdin_data = QJsonDocument(payload).toJson(QJsonDocument::Compact);
    options.credential_allowlist = QStringList{};
    options.timeout_ms = 15'000;
    options.max_output_bytes = 64 * 1024;
    QPointer<ProAnalyticsPanel> self = this;
    python::PythonRunner::instance().run_with_options(
        technical ? QStringLiteral("local_technical_rating.py") : QStringLiteral("local_portfolio_risk.py"), {}, options,
        [self, generation, technical](const python::PythonResult& result) {
            if (!self || self->generation_ != generation)
                return;
            const auto output = QJsonDocument::fromJson(python::extract_json(result.output).toUtf8()).object();
            if (!result.success || !output.contains("observations")) {
                const auto error = output.value("error").toString(result.error);
                self->show_error(error.isEmpty() ? tr("The local calculation returned no result.") : error, false);
                return;
            }
            if (technical)
                self->render_local_technical_indicators(output);
            else
                self->render_local_portfolio_risk(output);
        });
}

void ProAnalyticsPanel::render_local_portfolio_risk(const QJsonObject& result) {
    const auto percent = [](const QJsonValue& value) {
        return value.isDouble() ? QString::number(value.toDouble() * 100, 'f', 2) + '%' : QStringLiteral("—");
    };
    const auto stat = [](const QString& label, const QString& value) {
        return QJsonObject{{"label", label}, {"value", value}};
    };
    const auto correlation = result.value("correlation").toObject();
    QJsonArray columns{tr("Holding")};
    for (const auto& symbol : correlation.keys())
        columns.append(symbol);
    QJsonArray rows;
    for (const auto& symbol : correlation.keys()) {
        QJsonArray row{symbol};
        const auto correlations = correlation.value(symbol).toObject();
        for (const auto& other : correlation.keys()) {
            const auto value = correlations.value(other);
            row.append(value.isDouble() ? QString::number(value.toDouble(), 'f', 3) : QStringLiteral("—"));
        }
        rows.append(row);
    }
    QJsonObject report{
        {"headline", tr("Portfolio risk · local calculation")},
        {"stats", QJsonArray{
            stat(tr("Annualized volatility"), percent(result.value("volatility"))),
            stat(tr("Maximum drawdown"), percent(result.value("drawdown"))),
            stat(tr("Historical VaR (95%)"), percent(result.value("var_95"))),
            stat(tr("Expected shortfall (95%)"), percent(result.value("expected_shortfall_95")))}},
        {"tables", QJsonArray{QJsonObject{{"title", tr("Price-return correlations")}, {"columns", columns}, {"rows", rows}}}},
        {"notes", QJsonArray{
            tr("%1 common return observations from %2 to %3. Volatility uses 252 observations per year.")
                .arg(result.value("observations").toInt())
                .arg(result.value("start").toString(), result.value("end").toString()),
            tr("Current weights are held constant. Returns use each instrument’s closing prices without FX conversion.")}},
    };
    show_report({{"report", report}}, {});
}

void ProAnalyticsPanel::render_local_technical_indicators(const QJsonObject& result) {
    const auto stat = [&result](const QString& label, const char* key) {
        const auto value = result.value(QLatin1String(key));
        return QJsonObject{{"label", label},
                           {"value", value.isDouble() ? QString::number(value.toDouble(), 'g', 8) : QStringLiteral("—")}};
    };
    const QJsonObject report{
        {"headline", tr("Technical indicators for %1 · local calculation").arg(result.value("symbol").toString())},
        {"stats", QJsonArray{
            stat(tr("Last close"), "close"),
            stat(QStringLiteral("SMA 20"), "sma_20"),
            stat(QStringLiteral("SMA 50"), "sma_50"),
            stat(QStringLiteral("SMA 200"), "sma_200"),
            stat(QStringLiteral("Wilder RSI 14"), "rsi_14")}},
        {"notes", QJsonArray{
            tr("%1 daily closes through %2. A dash indicates insufficient history for that indicator.")
                .arg(result.value("observations").toInt())
                .arg(result.value("end").toString())}},
    };
    show_report({{"report", report}}, {});
}

void ProAnalyticsPanel::show_report(const QJsonObject& data, const QJsonObject& meta) {
    const QJsonObject report = data.value(QStringLiteral("report")).toObject();
    auto* host = new QWidget(result_scroll_);
    host->setObjectName(QStringLiteral("paResult"));
    auto* vl = new QVBoxLayout(host);
    vl->setContentsMargins(20, 16, 20, 20);
    vl->setSpacing(10);

    auto* headline = new QLabel(report.value(QStringLiteral("headline")).toString(), host);
    headline->setObjectName(QStringLiteral("paHeadline"));
    headline->setProperty("tone", pro_analytics_tone(report.value(QStringLiteral("tone"))));
    headline->setWordWrap(true);
    headline->setTextInteractionFlags(Qt::TextSelectableByMouse);
    vl->addWidget(headline);

    // "as of" from the response meta: when the underlying data was fetched.
    QStringList meta_bits;
    const QString as_of = meta.value(QStringLiteral("as_of")).toString();
    if (!as_of.isEmpty())
        meta_bits << tr("Data as of %1").arg(auth::format_local_stamp(as_of, true));
    if (meta.value(QStringLiteral("delayed_minutes")).toInt() > 0)
        meta_bits << tr("%1-minute delayed").arg(meta.value(QStringLiteral("delayed_minutes")).toInt());
    if (meta.value(QStringLiteral("stale")).toBool())
        meta_bits << tr("source unavailable — showing the last good data");
    if (!meta_bits.isEmpty()) {
        auto* meta_label = new QLabel(meta_bits.join(QStringLiteral("  ·  ")), host);
        meta_label->setObjectName(QStringLiteral("paMeta"));
        vl->addWidget(meta_label);
    }

    // Stat tiles.
    const QJsonArray stats = report.value(QStringLiteral("stats")).toArray();
    if (!stats.isEmpty()) {
        auto* grid = new QGridLayout;
        grid->setContentsMargins(0, 4, 0, 4);
        grid->setSpacing(8);
        int i = 0;
        for (const auto& v : stats) {
            const QJsonObject s = v.toObject();
            auto* tile = new QFrame(host);
            tile->setObjectName(QStringLiteral("paTile"));
            auto* tl = new QVBoxLayout(tile);
            tl->setContentsMargins(10, 8, 10, 8);
            tl->setSpacing(2);
            auto* label = new QLabel(s.value(QStringLiteral("label")).toString().toUpper(), tile);
            label->setObjectName(QStringLiteral("paTileLabel"));
            label->setWordWrap(true);
            tl->addWidget(label);
            auto* value = new QLabel(s.value(QStringLiteral("value")).toString(), tile);
            value->setObjectName(QStringLiteral("paTileValue"));
            value->setProperty("tone", pro_analytics_tone(s.value(QStringLiteral("tone"))));
            value->setTextInteractionFlags(Qt::TextSelectableByMouse);
            tl->addWidget(value);
            const QString hint_text = s.value(QStringLiteral("hint")).toString();
            if (!hint_text.isEmpty()) {
                auto* hint = new QLabel(hint_text, tile);
                hint->setObjectName(QStringLiteral("paTileHint"));
                hint->setWordWrap(true);
                tl->addWidget(hint);
            }
            tl->addStretch();
            grid->addWidget(tile, i / kProAnalyticsStatColumns, i % kProAnalyticsStatColumns);
            ++i;
        }
        for (int c = 0; c < kProAnalyticsStatColumns; ++c)
            grid->setColumnStretch(c, 1);
        vl->addLayout(grid);
    }

    // Tables.
    const int row_height = metrics::row_height(-1, 22);
    for (const auto& v : report.value(QStringLiteral("tables")).toArray()) {
        const QJsonObject t = v.toObject();
        const QJsonArray columns = t.value(QStringLiteral("columns")).toArray();
        const QJsonArray rows = t.value(QStringLiteral("rows")).toArray();
        if (columns.isEmpty() || rows.isEmpty())
            continue;
        auto* section = new QLabel(t.value(QStringLiteral("title")).toString().toUpper(), host);
        section->setObjectName(QStringLiteral("paSection"));
        vl->addSpacing(4);
        vl->addWidget(section);
        auto* table = new QTableWidget(static_cast<int>(rows.size()), static_cast<int>(columns.size()), host);
        table->setObjectName(QStringLiteral("paTable"));
        table->setEditTriggers(QAbstractItemView::NoEditTriggers);
        table->setSelectionMode(QAbstractItemView::NoSelection);
        table->setFocusPolicy(Qt::NoFocus);
        table->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        table->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        table->verticalHeader()->setVisible(false);
        table->verticalHeader()->setDefaultSectionSize(row_height);
        table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
        table->horizontalHeader()->setHighlightSections(false);
        QStringList heads;
        for (const auto& c : columns)
            heads << c.toString();
        table->setHorizontalHeaderLabels(heads);
        for (int r = 0; r < rows.size(); ++r) {
            const QJsonArray cells = rows.at(r).toArray();
            for (int c = 0; c < columns.size() && c < cells.size(); ++c) {
                auto* item = new QTableWidgetItem(cells.at(c).toString());
                item->setTextAlignment((c == 0 ? Qt::AlignLeft : Qt::AlignRight) | Qt::AlignVCenter);
                table->setItem(r, c, item);
            }
        }
        // The whole table is shown (the page scrolls, not the table).
        table->setFixedHeight(table->horizontalHeader()->sizeHint().height() + row_height * static_cast<int>(rows.size()) +
                              2 * table->frameWidth() + 2);
        vl->addWidget(table);
    }

    for (const auto& v : report.value(QStringLiteral("notes")).toArray()) {
        auto* note = new QLabel(v.toString(), host);
        note->setObjectName(QStringLiteral("paNote"));
        note->setWordWrap(true);
        vl->addWidget(note);
    }
    vl->addStretch();

    result_scroll_->setWidget(host); // deletes the previous report
    pages_->setCurrentIndex(Result);
}

} // namespace fincept::ui
