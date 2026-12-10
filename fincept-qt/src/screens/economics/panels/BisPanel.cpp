// src/screens/economics/panels/BisPanel.cpp
// BIS SDMX API — statistical domains (dataflows), no API key required.
// Command: fetch_series <dataflow> <country> [start_year] [end_year]
//          (WS_CBPOL, WS_EER, WS_XRU, WS_TC, WS_DSR, WS_CREDIT_GAP, WS_SPP, WS_LONG_CPI)
// Response: { "success": true, "data": [...], "metadata": {...} }
// data[] rows: { "date": "YYYY-MM", "value": 1.23, "series": "" } — `series` is empty when the
// dataflow holds a single series, otherwise the series key (several series are never averaged).
// The older get_* commands return raw SDMX-JSON (no flat rows) and some target dataflows BIS has
// retired (WS_LTINT / WS_STINT / WS_CRD / WS_HP), so they are not used here.
#include "screens/economics/panels/BisPanel.h"

#include "core/logging/Logger.h"
#include "services/economics/EconomicsService.h"

#include <QCoreApplication>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonObject>
#include <QLabel>
#include <QSet>
#include <QVBoxLayout>

namespace fincept::screens {
namespace {

static constexpr const char* kBisScript = "bis_data.py";
static constexpr const char* kBisSourceId = "bis";
static constexpr const char* kBisColor = "#9D4EDD"; // purple
} // namespace

// Dataset combo entries: { display label, BIS dataflow, placeholder country hint, default country }
struct BisDataset {
    const char* label;
    QString flow;
    const char* country_hint;
    QString default_country;
};

static const QList<BisDataset> kBisDatasets = {
    {QT_TRANSLATE_NOOP("fincept::screens::BisPanel", "Central Bank Policy Rates"), "WS_CBPOL",
     QT_TRANSLATE_NOOP("fincept::screens::BisPanel", "e.g. US, GB, JP, DE"), "US"},
    {QT_TRANSLATE_NOOP("fincept::screens::BisPanel", "Effective Exchange Rates (nominal, broad)"), "WS_EER",
     QT_TRANSLATE_NOOP("fincept::screens::BisPanel", "e.g. US, GB, JP"), "US"},
    {QT_TRANSLATE_NOOP("fincept::screens::BisPanel", "Exchange Rates vs USD"), "WS_XRU",
     QT_TRANSLATE_NOOP("fincept::screens::BisPanel", "e.g. GB, JP, DE, AU"), "GB"},
    {QT_TRANSLATE_NOOP("fincept::screens::BisPanel", "Total Credit to Non-Financial Sector"), "WS_TC",
     QT_TRANSLATE_NOOP("fincept::screens::BisPanel", "e.g. US, CN, JP"), "US"},
    {QT_TRANSLATE_NOOP("fincept::screens::BisPanel", "Debt Service Ratios"), "WS_DSR",
     QT_TRANSLATE_NOOP("fincept::screens::BisPanel", "e.g. US, GB, DE"), "US"},
    {QT_TRANSLATE_NOOP("fincept::screens::BisPanel", "Credit-to-GDP Gaps"), "WS_CREDIT_GAP",
     QT_TRANSLATE_NOOP("fincept::screens::BisPanel", "e.g. US, CN, JP"), "US"},
    {QT_TRANSLATE_NOOP("fincept::screens::BisPanel", "Selected Property Prices"), "WS_SPP",
     QT_TRANSLATE_NOOP("fincept::screens::BisPanel", "e.g. US, GB, DE, AU"), "US"},
    {QT_TRANSLATE_NOOP("fincept::screens::BisPanel", "Long Consumer Price Series"), "WS_LONG_CPI",
     QT_TRANSLATE_NOOP("fincept::screens::BisPanel", "e.g. US, GB, DE"), "US"},
};

// ── Constructor ───────────────────────────────────────────────────────────────

BisPanel::BisPanel(QWidget* parent) : EconPanelBase(kBisSourceId, kBisColor, parent) {
    build_base_ui(this);
    connect(&services::EconomicsService::instance(), &services::EconomicsService::result_ready, this,
            &BisPanel::on_result);
}

void BisPanel::activate() {
    // The results pane shows the remembered result or loads the selection on show.
}

// ── Controls ──────────────────────────────────────────────────────────────────

void BisPanel::build_controls(QHBoxLayout* thl) {
    auto make_lbl = [](const QString& text) {
        auto* l = new QLabel(text);
        l->setObjectName(QStringLiteral("econCtrlLabel"));
        return l;
    };

    dataset_combo_ = new QComboBox;
    for (const auto& d : kBisDatasets)
        dataset_combo_->addItem(tr(d.label));
    dataset_combo_->setMinimumHeight(26);
    dataset_combo_->setMinimumWidth(230);
    connect(dataset_combo_, &QComboBox::currentIndexChanged, this, &BisPanel::on_dataset_changed);

    country_input_ = new QLineEdit;
    country_input_->setPlaceholderText(tr("Country code"));
    country_input_->setText("US");
    country_input_->setMinimumHeight(26);
    set_text_width(country_input_, 70);

    start_input_ = new QLineEdit;
    start_input_->setPlaceholderText(tr("Start year"));
    start_input_->setMinimumHeight(26);
    set_text_width(start_input_, 70);

    end_input_ = new QLineEdit;
    end_input_->setPlaceholderText(tr("End year"));
    end_input_->setMinimumHeight(26);
    set_text_width(end_input_, 70);

    thl->addWidget(dataset_lbl_ = make_lbl(tr("DATASET")));
    thl->addWidget(dataset_combo_);
    thl->addWidget(country_lbl_ = make_lbl(tr("COUNTRY")));
    thl->addWidget(country_input_);
    thl->addWidget(from_lbl_ = make_lbl(tr("FROM")));
    thl->addWidget(start_input_);
    thl->addWidget(to_lbl_ = make_lbl(tr("TO")));
    thl->addWidget(end_input_);
}

void BisPanel::on_dataset_changed(int index) {
    if (index < 0 || index >= kBisDatasets.size())
        return;
    const auto& ds = kBisDatasets[index];
    country_input_->setPlaceholderText(tr(ds.country_hint));
    // If user hasn't typed anything custom, fill in default
    if (country_input_->text().isEmpty() ||
        country_input_->text() == kBisDatasets[qMax(0, index - 1)].default_country) {
        country_input_->setText(ds.default_country);
    }
}

// ── Fetch ─────────────────────────────────────────────────────────────────────

void BisPanel::on_fetch() {
    const int idx = dataset_combo_->currentIndex();
    if (idx < 0 || idx >= kBisDatasets.size())
        return;
    const auto& ds = kBisDatasets[idx];

    const QString country = country_input_->text().trimmed().toUpper();
    const QString start = start_input_->text().trimmed();
    const QString end = end_input_->text().trimmed();

    if (country.isEmpty()) {
        show_empty(tr("Enter a country code (e.g. US, GB, JP)"));
        return;
    }

    // CLI: fetch_series <dataflow> <country> [start_year] [end_year] — positional, so END cannot be
    // sent without START (it used to be dropped silently).
    if (start.isEmpty() && !end.isEmpty()) {
        show_empty(tr("Enter a START period to use END"));
        return;
    }
    QStringList args{ds.flow, country};
    if (!start.isEmpty())
        args << start;
    if (!start.isEmpty() && !end.isEmpty())
        args << end;

    show_loading(tr("Fetching BIS %1…").arg(tr(ds.label)));
    execute_query(kBisSourceId, kBisScript, "fetch_series", args,
                  "bis_" + ds.flow + "_" + country);
}

// ── Result ────────────────────────────────────────────────────────────────────

void BisPanel::on_result(const QString& request_id, const services::EconomicsResult& result) {
    if (result.source_id != kBisSourceId)
        return;

    if (!result.success) {
        show_error(result.error);
        return;
    }

    // BIS response: { "success": true, "data": [...], "metadata": {...} }
    // data[] rows: { "date": "YYYY-MM", "value": 1.23, "series": "" }
    const QJsonArray raw = result.data["data"].toArray();

    // `series` is empty for single-series dataflows — drop the blank column. When a
    // dataflow carries several series (different units/sectors), LATEST/CHANGE/MIN/MAX/AVG
    // would mix unrelated series, so the stat cards are hidden in that case.
    QJsonArray rows;
    QSet<QString> distinct_series;
    for (const auto& rv : raw) {
        QJsonObject row = rv.toObject();
        const QString series = row.value("series").toString();
        if (series.isEmpty())
            row.remove("series");
        else
            distinct_series.insert(series);
        rows.append(row);
    }

    if (rows.isEmpty()) {
        show_empty(tr("No data returned — try a different country or date range"));
        return;
    }

    // Build title from metadata
    const QString title = tr("BIS: %1 — %2").arg(dataset_combo_->currentText(), country_input_->text().trimmed().toUpper());

    set_stats_visible(distinct_series.size() <= 1);
    display(rows, title);
    LOG_DEBUG("BisPanel", QString("Displayed %1 rows for %2").arg(rows.size()).arg(request_id));
}

// ── i18n ──────────────────────────────────────────────────────────────────────

void BisPanel::changeEvent(QEvent* event) {
    if (event->type() == QEvent::LanguageChange)
        retranslateUi();
    EconPanelBase::changeEvent(event);
}

void BisPanel::retranslateUi() {
    if (dataset_lbl_)
        dataset_lbl_->setText(tr("DATASET"));
    if (country_lbl_)
        country_lbl_->setText(tr("COUNTRY"));
    if (from_lbl_)
        from_lbl_->setText(tr("FROM"));
    if (to_lbl_)
        to_lbl_->setText(tr("TO"));
    if (dataset_combo_) {
        for (int i = 0; i < kBisDatasets.size() && i < dataset_combo_->count(); ++i)
            dataset_combo_->setItemText(i, tr(kBisDatasets[i].label));
    }
    if (country_input_ && dataset_combo_) {
        const int idx = dataset_combo_->currentIndex();
        if (idx >= 0 && idx < kBisDatasets.size())
            country_input_->setPlaceholderText(tr(kBisDatasets[idx].country_hint));
    }
    if (start_input_)
        start_input_->setPlaceholderText(tr("Start year"));
    if (end_input_)
        end_input_->setPlaceholderText(tr("End year"));
    EconPanelBase::retranslateUi();
}

} // namespace fincept::screens
