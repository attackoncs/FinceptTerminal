// src/screens/economics/panels/BcbPanel.cpp
// Brazil Central Bank (Banco Central do Brasil) data panel.
// No API key required.
//
// Response shape: { success:true, series, series_id, name, unit, frequency,
//   data:[{date:"DD/MM/YYYY", <value_key>:float}], count, source }
// Normalise: rename value key to "value", parse date to ISO format.
#include "screens/economics/panels/BcbPanel.h"

#include "core/logging/Logger.h"
#include "services/economics/EconomicsService.h"

#include <QCoreApplication>
#include <QDate>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonObject>
#include <QLabel>

namespace fincept::screens {
namespace {

static constexpr const char* kBcbScript = "bcb_data.py";
static constexpr const char* kBcbSourceId = "bcb";
static constexpr const char* kBcbColor = "#16A34A"; // green (Brazil flag)
} // namespace

struct BcbSeries {
    const char* label;
    QString command;
    QString value_key; // field name in each data record
    const char* unit;
};

static const QList<BcbSeries> kBcbSeries = {
    {QT_TRANSLATE_NOOP("fincept::screens::BcbPanel", "Selic Target Rate"), "selic", "selic_target",
     QT_TRANSLATE_NOOP("fincept::screens::BcbPanel", "% p.a.")},
    {QT_TRANSLATE_NOOP("fincept::screens::BcbPanel", "IPCA Inflation"), "ipca", "ipca",
     QT_TRANSLATE_NOOP("fincept::screens::BcbPanel", "% monthly")},
    {QT_TRANSLATE_NOOP("fincept::screens::BcbPanel", "GDP Growth Rate"), "gdp", "gdp_growth",
     QT_TRANSLATE_NOOP("fincept::screens::BcbPanel", "% annual")},
    {QT_TRANSLATE_NOOP("fincept::screens::BcbPanel", "Unemployment Rate"), "unemployment", "unemployment",
     QT_TRANSLATE_NOOP("fincept::screens::BcbPanel", "%")},
    {QT_TRANSLATE_NOOP("fincept::screens::BcbPanel", "Total Credit (BRL M)"), "credit", "credit_total",
     QT_TRANSLATE_NOOP("fincept::screens::BcbPanel", "BRL M")},
    {QT_TRANSLATE_NOOP("fincept::screens::BcbPanel", "International Reserves"), "reserves", "reserves",
     QT_TRANSLATE_NOOP("fincept::screens::BcbPanel", "USD M")},
};

// Convert BCB date "DD/MM/YYYY" to ISO "YYYY-MM-DD"
static QString bcb_date_to_iso(const QString& d) {
    // d is "29/03/2021"
    if (d.length() == 10 && d[2] == '/' && d[5] == '/') {
        return d.mid(6, 4) + "-" + d.mid(3, 2) + "-" + d.mid(0, 2);
    }
    return d;
}

BcbPanel::BcbPanel(QWidget* parent) : EconPanelBase(kBcbSourceId, kBcbColor, parent) {
    build_base_ui(this);
    connect(&services::EconomicsService::instance(), &services::EconomicsService::result_ready, this,
            &BcbPanel::on_result);
}

void BcbPanel::activate() {
    // The results pane shows the remembered result or loads the selection on show.
}

void BcbPanel::build_controls(QHBoxLayout* thl) {
    series_lbl_ = new QLabel(tr("SERIES"));
    series_lbl_->setObjectName(QStringLiteral("econCtrlLabel"));

    series_combo_ = new QComboBox;
    for (const auto& s : kBcbSeries)
        series_combo_->addItem(QStringLiteral("%1 (%2)").arg(tr(s.label), tr(s.unit)), s.command);
    series_combo_->setMinimumHeight(26);
    series_combo_->setMinimumWidth(260);

    thl->addWidget(series_lbl_);
    thl->addWidget(series_combo_);
}

void BcbPanel::on_fetch() {
    const int idx = series_combo_->currentIndex();
    const auto& series = kBcbSeries[idx];

    show_loading(tr("Fetching BCB: %1…").arg(tr(series.label)));
    execute_query(kBcbSourceId, kBcbScript, series.command, {},
                  "bcb_" + series.command);
}

void BcbPanel::on_result(const QString& request_id, const services::EconomicsResult& result) {
    if (result.source_id != kBcbSourceId)
        return;
    if (!request_id.startsWith("bcb_"))
        return;
    if (!result.success) {
        show_error(result.error);
        return;
    }

    // Find series descriptor from command suffix
    const QString cmd = request_id.mid(4); // strip "bcb_"
    const BcbSeries* series_ptr = nullptr;
    for (const auto& s : kBcbSeries)
        if (s.command == cmd) {
            series_ptr = &s;
            break;
        }

    // Extract data array — may be under "data" key directly or wrapped by service
    QJsonArray raw = result.data["data"].toArray();

    if (raw.isEmpty()) {
        show_error(tr("No data returned for this series"));
        return;
    }

    // Normalise: rename value_key -> "value", convert date format
    QJsonArray rows;
    for (const auto& rv : raw) {
        const QJsonObject r = rv.toObject();
        QJsonObject row;
        row["date"] = bcb_date_to_iso(r["date"].toVariant().toString());
        // value may be under the specific key or already normalised
        if (series_ptr && r.contains(series_ptr->value_key)) {
            row["value"] = r[series_ptr->value_key];
        } else {
            // Pick first numeric field that isn't "date"
            for (auto it = r.constBegin(); it != r.constEnd(); ++it) {
                if (it.key() != "date" && it.value().isDouble()) {
                    row["value"] = it.value();
                    break;
                }
            }
        }
        rows.append(row);
    }

    // Unit / label from the series this result belongs to — the combo may have moved on since.
    const QString unit = result.data["unit"].toString(series_ptr ? tr(series_ptr->unit) : QString());
    const QString name = result.data["name"].toString(series_ptr ? tr(series_ptr->label) : cmd);
    const QString title = unit.isEmpty() ? tr("BCB: %1").arg(name) : tr("BCB: %1 (%2)").arg(name, unit);

    SeriesMeta meta;
    meta.units = unit;
    meta.frequency = result.data["frequency"].toString();
    meta.note = tr("SGS series %1").arg(result.data["series_id"].toVariant().toString());
    if (cmd == QLatin1String("selic")) {
        // SGS 432 is published forward to the next Copom meeting; the cards use today's target.
        meta.stats_cutoff = QDate::currentDate();
        meta.note += tr(" · dates after today carry the target in force until the next Copom meeting");
    }
    set_series_meta(meta);
    display(rows, title);
    LOG_DEBUG("BcbPanel", QString("Displayed %1 records: %2").arg(rows.size()).arg(title));
}

// ── i18n ──────────────────────────────────────────────────────────────────────

void BcbPanel::changeEvent(QEvent* event) {
    if (event->type() == QEvent::LanguageChange)
        retranslateUi();
    EconPanelBase::changeEvent(event);
}

void BcbPanel::retranslateUi() {
    if (series_lbl_)
        series_lbl_->setText(tr("SERIES"));
    if (series_combo_) {
        for (int i = 0; i < kBcbSeries.size() && i < series_combo_->count(); ++i)
            series_combo_->setItemText(i, QStringLiteral("%1 (%2)").arg(tr(kBcbSeries[i].label), tr(kBcbSeries[i].unit)));
    }
    EconPanelBase::retranslateUi();
}

} // namespace fincept::screens
