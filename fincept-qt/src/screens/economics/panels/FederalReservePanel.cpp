// src/screens/economics/panels/FederalReservePanel.cpp
// US Federal Reserve data — Fed Funds Rate, SOFR, Treasury Rates, Yield Curve, Money Supply.
// Script: federal_reserve_data.py  |  No API key required.
//
// Response shape: { success, endpoint, data:[{date, rate|...}] }
#include "screens/economics/panels/FederalReservePanel.h"

#include "core/logging/Logger.h"
#include "services/economics/EconomicsService.h"

#include <QCoreApplication>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonObject>
#include <QLabel>

#include <cmath>

namespace fincept::screens {
namespace {

static constexpr const char* kFederalReserveScript = "federal_reserve_data.py";
static constexpr const char* kFederalReserveSourceId = "federal_reserve";
static constexpr const char* kFederalReserveColor = "#DC2626"; // Fed red
} // namespace

struct FedSeries {
    const char* label;
    QString command;
    QStringList args;
    bool decimal_rates; // the script returns rates as fractions (0.0388) — shown as percent (3.88)
    const char* units;
    const char* frequency;
    const char* source;
};

static const QList<FedSeries> kFedReserveSeries = {
    {QT_TRANSLATE_NOOP("fincept::screens::FederalReservePanel", "Effective Federal Funds Rate (EFFR)"),
     "federal_funds_rate", {}, true,
     QT_TRANSLATE_NOOP("fincept::screens::FederalReservePanel", "Percent (volume: USD billions)"),
     QT_TRANSLATE_NOOP("fincept::screens::FederalReservePanel", "Daily"),
     QT_TRANSLATE_NOOP("fincept::screens::FederalReservePanel", "Federal Reserve Bank of New York")},
    {QT_TRANSLATE_NOOP("fincept::screens::FederalReservePanel", "SOFR Overnight Rate"), "sofr_rate", {}, true,
     QT_TRANSLATE_NOOP("fincept::screens::FederalReservePanel", "Percent (volume: USD billions)"),
     QT_TRANSLATE_NOOP("fincept::screens::FederalReservePanel", "Daily"),
     QT_TRANSLATE_NOOP("fincept::screens::FederalReservePanel", "Federal Reserve Bank of New York")},
    {QT_TRANSLATE_NOOP("fincept::screens::FederalReservePanel", "Treasury Constant-Maturity Yields"), "treasury_rates",
     {}, true, QT_TRANSLATE_NOOP("fincept::screens::FederalReservePanel", "Percent"),
     QT_TRANSLATE_NOOP("fincept::screens::FederalReservePanel", "Daily"),
     QT_TRANSLATE_NOOP("fincept::screens::FederalReservePanel", "Federal Reserve H.15 Selected Interest Rates")},
    {QT_TRANSLATE_NOOP("fincept::screens::FederalReservePanel", "Yield Curve (latest date)"), "yield_curve", {}, true,
     QT_TRANSLATE_NOOP("fincept::screens::FederalReservePanel", "Percent"),
     QT_TRANSLATE_NOOP("fincept::screens::FederalReservePanel", "Daily"),
     QT_TRANSLATE_NOOP("fincept::screens::FederalReservePanel", "Federal Reserve H.15 Selected Interest Rates")},
    {QT_TRANSLATE_NOOP("fincept::screens::FederalReservePanel", "Money Stock M1 / M2 (H.6)"), "money_measures", {}, false,
     QT_TRANSLATE_NOOP("fincept::screens::FederalReservePanel", "Billions of dollars"),
     QT_TRANSLATE_NOOP("fincept::screens::FederalReservePanel", "Monthly"),
     QT_TRANSLATE_NOOP("fincept::screens::FederalReservePanel", "Federal Reserve H.6 Money Stock Measures")},
    {QT_TRANSLATE_NOOP("fincept::screens::FederalReservePanel", "Fed Balance Sheet: SOMA Holdings"),
     "central_bank_holdings", {}, false,
     QT_TRANSLATE_NOOP("fincept::screens::FederalReservePanel", "Billions of dollars"),
     QT_TRANSLATE_NOOP("fincept::screens::FederalReservePanel", "Weekly"),
     QT_TRANSLATE_NOOP("fincept::screens::FederalReservePanel", "Federal Reserve Bank of New York — SOMA")},
};

// Fields of the rate payloads that are NOT rates (left as they are).
static bool fed_is_non_rate_field(const QString& key) {
    return key == QLatin1String("date") || key == QLatin1String("maturity") || key == QLatin1String("volume") ||
           key == QLatin1String("revision_indicator");
}

FederalReservePanel::FederalReservePanel(QWidget* parent)
    : EconPanelBase(kFederalReserveSourceId, kFederalReserveColor, parent) {
    build_base_ui(this);
    connect(&services::EconomicsService::instance(), &services::EconomicsService::result_ready, this,
            &FederalReservePanel::on_result);
}

void FederalReservePanel::activate() {
    // The results pane shows the remembered result or loads the selection on show.
}

void FederalReservePanel::build_controls(QHBoxLayout* thl) {
    series_lbl_ = new QLabel(tr("SERIES"));
    series_lbl_->setObjectName(QStringLiteral("econCtrlLabel"));

    series_combo_ = new QComboBox;
    for (const auto& s : kFedReserveSeries)
        series_combo_->addItem(tr(s.label), s.command);
    series_combo_->setMinimumHeight(26);
    series_combo_->setMinimumWidth(240);

    thl->addWidget(series_lbl_);
    thl->addWidget(series_combo_);
}

void FederalReservePanel::on_fetch() {
    const int idx = series_combo_->currentIndex();
    const auto& series = kFedReserveSeries[idx];

    show_loading(tr("Fetching Federal Reserve: %1…").arg(tr(series.label)));
    execute_query(kFederalReserveSourceId, kFederalReserveScript, series.command,
                  series.args, "fed_" + series.command);
}

void FederalReservePanel::on_result(const QString& request_id, const services::EconomicsResult& result) {
    if (result.source_id != kFederalReserveSourceId)
        return;
    if (!request_id.startsWith("fed_"))
        return;
    if (!result.success) {
        show_error(result.error);
        return;
    }

    const QString inline_err = result.data["error"].toString();
    if (!inline_err.isEmpty()) {
        show_error(inline_err);
        return;
    }

    // Response: { success, endpoint, data:[{date, <value cols>}] }
    QJsonArray rows = result.data["data"].toArray();

    // Some endpoints nest differently — handle yield_curve which may use "rates" key
    if (rows.isEmpty())
        rows = result.data["rates"].toArray();

    // Filter: keep rows that have at least one non-empty numeric-ish value beyond "date"
    QJsonArray clean;
    for (const auto& rv : rows) {
        const QJsonObject r = rv.toObject();
        bool has_val = false;
        for (auto it = r.begin(); it != r.end(); ++it) {
            if (it.key() == "date")
                continue;
            if (it.value().isDouble() || !it.value().toString().isEmpty()) {
                has_val = true;
                break;
            }
        }
        if (has_val)
            clean.append(r);
    }

    if (clean.isEmpty()) {
        show_error(tr("No data returned"));
        return;
    }

    // The series this result belongs to (request id "fed_<command>"), not the combo's current pick.
    const FedSeries* series = nullptr;
    for (const auto& fs : kFedReserveSeries)
        if (request_id == "fed_" + fs.command)
            series = &fs;
    const QString title = tr("Federal Reserve: %1").arg(series ? tr(series->label) : request_id.mid(4));

    SeriesMeta meta;
    if (series) {
        meta.units = tr(series->units);
        meta.frequency = tr(series->frequency);
        meta.source = tr(series->source);
        if (series->decimal_rates) {
            // NY Fed / H.15 payloads carry rates as decimal fractions: 0.0388 is 3.88 %. Shown raw,
            // the table and the LATEST card read like a 0.04 % funds rate.
            meta.percent = 1;
            meta.value_column = QStringLiteral("rate");
            QJsonArray scaled;
            for (const auto& rv : std::as_const(clean)) {
                QJsonObject r = rv.toObject();
                for (auto it = r.begin(); it != r.end(); ++it)
                    if (!fed_is_non_rate_field(it.key()) && it.value().isDouble())
                        it.value() = std::round(it.value().toDouble() * 100.0 * 1e6) / 1e6; // to %, no float dust
                scaled.append(r);
            }
            clean = scaled;
        }
        if (series->command == QLatin1String("money_measures")) {
            meta.value_column = QStringLiteral("M2");
            meta.seasonal_adj = tr("Not seasonally adjusted");
        }
        if (series->command == QLatin1String("central_bank_holdings"))
            meta.value_column = QStringLiteral("total");
        if (series->command == QLatin1String("treasury_rates"))
            meta.value_column = QStringLiteral("year_10"); // cards follow the 10-year tenor
    }
    set_series_meta(meta);
    display(clean, title);
    LOG_DEBUG("FederalReservePanel", QString("Displayed %1 rows: %2").arg(clean.size()).arg(title));
}

// ── i18n ──────────────────────────────────────────────────────────────────────

void FederalReservePanel::changeEvent(QEvent* event) {
    if (event->type() == QEvent::LanguageChange)
        retranslateUi();
    EconPanelBase::changeEvent(event);
}

void FederalReservePanel::retranslateUi() {
    if (series_lbl_)
        series_lbl_->setText(tr("SERIES"));
    if (series_combo_) {
        for (int i = 0; i < kFedReserveSeries.size() && i < series_combo_->count(); ++i)
            series_combo_->setItemText(i, tr(kFedReserveSeries[i].label));
    }
    EconPanelBase::retranslateUi();
}

} // namespace fincept::screens
