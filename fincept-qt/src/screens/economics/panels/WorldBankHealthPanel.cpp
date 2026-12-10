// src/screens/economics/panels/WorldBankHealthPanel.cpp
// World Bank health & development indicators panel.
//
// Response shape:
//   { indicator, country, total, records: [
//       { date:"2023", value:78.3, indicator:{id,value}, country:{id,value},
//         countryiso3code, unit, obs_status, decimal }
//   ]}
// Flatten: filter null values, extract date+value, sort oldest→newest.
#include "screens/economics/panels/WorldBankHealthPanel.h"

#include "core/logging/Logger.h"
#include "services/economics/EconomicsService.h"

#include <QCoreApplication>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonObject>
#include <QLabel>

namespace fincept::screens {
namespace {

static constexpr const char* kWorldBankHealthScript = "worldbank_health_data.py";
static constexpr const char* kWorldBankHealthSourceId = "wb_health";
static constexpr const char* kWorldBankHealthColor = "#16A34A"; // green
} // namespace

struct WbHealthIndicator {
    const char* label;
    QString command;
    const char* unit;
};

static const QList<WbHealthIndicator> kWbHealthIndicators = {
    {QT_TRANSLATE_NOOP("fincept::screens::WorldBankHealthPanel", "Life Expectancy"), "life_expectancy",
     QT_TRANSLATE_NOOP("fincept::screens::WorldBankHealthPanel", "years")},
    {QT_TRANSLATE_NOOP("fincept::screens::WorldBankHealthPanel", "Infant Mortality Rate"), "infant_mortality",
     QT_TRANSLATE_NOOP("fincept::screens::WorldBankHealthPanel", "per 1,000")},
    {QT_TRANSLATE_NOOP("fincept::screens::WorldBankHealthPanel", "Literacy Rate (Adult)"), "literacy",
     QT_TRANSLATE_NOOP("fincept::screens::WorldBankHealthPanel", "%")},
    {QT_TRANSLATE_NOOP("fincept::screens::WorldBankHealthPanel", "Gini Index (Inequality)"), "gini",
     QT_TRANSLATE_NOOP("fincept::screens::WorldBankHealthPanel", "index")},
    // WAS: {"Human Development Index", "hdi", "index"} — that was wrong in a way
    // that produced a confident, plausible, and completely different number.
    //
    // HDI is published by UNDP, not the World Bank, and the World Bank has no
    // HDI series. worldbank_health_data.py is honest about this internally: the
    // "hdi" command calls get_hdi_proxy(), which fetches NY.GNP.PCAP.PP.KD —
    // GNI per capita, PPP, in constant international dollars. The panel then
    // presented that five-figure dollar amount as "Human Development Index"
    // with unit "index". Real HDI is a 0–1 composite of life expectancy,
    // education and income, so a user comparing this against a published HDI
    // table would find no relationship whatsoever.
    //
    // Relabelled to what the data actually is. Real HDI is available from
    // scripts/undp_data.py (commands: hdi, gii, mpi) but is NOT wired here: it
    // requires UNDP_API_KEY and returns the UNDP HDR API's own shape, which
    // flatten_wb() — which expects World Bank's `records` array — cannot parse.
    // Wiring it needs a second flattener and a key, and is tracked separately.
    {QT_TRANSLATE_NOOP("fincept::screens::WorldBankHealthPanel", "GNI per Capita (PPP, HDI proxy)"), "hdi",
     QT_TRANSLATE_NOOP("fincept::screens::WorldBankHealthPanel", "int'l $")},
    // SI.POV.DDAY was redefined to the $3.00/day (2021 PPP) line; the title follows the World
    // Bank's own indicator name (see on_result), so a future redefinition shows up there too.
    {QT_TRANSLATE_NOOP("fincept::screens::WorldBankHealthPanel", "Poverty Rate ($3.00/day, 2021 PPP)"), "poverty",
     QT_TRANSLATE_NOOP("fincept::screens::WorldBankHealthPanel", "%")},
};

static const QList<QPair<const char*, QString>> kWbHealthCountries = {
    {QT_TRANSLATE_NOOP("fincept::screens::WorldBankHealthPanel", "United States"), "US"},
    {QT_TRANSLATE_NOOP("fincept::screens::WorldBankHealthPanel", "China"), "CN"},
    {QT_TRANSLATE_NOOP("fincept::screens::WorldBankHealthPanel", "Germany"), "DE"},
    {QT_TRANSLATE_NOOP("fincept::screens::WorldBankHealthPanel", "Japan"), "JP"},
    {QT_TRANSLATE_NOOP("fincept::screens::WorldBankHealthPanel", "United Kingdom"), "GB"},
    {QT_TRANSLATE_NOOP("fincept::screens::WorldBankHealthPanel", "France"), "FR"},
    {QT_TRANSLATE_NOOP("fincept::screens::WorldBankHealthPanel", "India"), "IN"},
    {QT_TRANSLATE_NOOP("fincept::screens::WorldBankHealthPanel", "Brazil"), "BR"},
    {QT_TRANSLATE_NOOP("fincept::screens::WorldBankHealthPanel", "Canada"), "CA"},
    {QT_TRANSLATE_NOOP("fincept::screens::WorldBankHealthPanel", "South Korea"), "KR"},
    {QT_TRANSLATE_NOOP("fincept::screens::WorldBankHealthPanel", "Australia"), "AU"},
    {QT_TRANSLATE_NOOP("fincept::screens::WorldBankHealthPanel", "Russia"), "RU"},
    {QT_TRANSLATE_NOOP("fincept::screens::WorldBankHealthPanel", "Mexico"), "MX"},
    {QT_TRANSLATE_NOOP("fincept::screens::WorldBankHealthPanel", "Indonesia"), "ID"},
    {QT_TRANSLATE_NOOP("fincept::screens::WorldBankHealthPanel", "Spain"), "ES"},
    {QT_TRANSLATE_NOOP("fincept::screens::WorldBankHealthPanel", "Italy"), "IT"},
    {QT_TRANSLATE_NOOP("fincept::screens::WorldBankHealthPanel", "Netherlands"), "NL"},
    {QT_TRANSLATE_NOOP("fincept::screens::WorldBankHealthPanel", "Turkey"), "TR"},
    {QT_TRANSLATE_NOOP("fincept::screens::WorldBankHealthPanel", "Saudi Arabia"), "SA"},
    {QT_TRANSLATE_NOOP("fincept::screens::WorldBankHealthPanel", "South Africa"), "ZA"},
    {QT_TRANSLATE_NOOP("fincept::screens::WorldBankHealthPanel", "Nigeria"), "NG"},
    {QT_TRANSLATE_NOOP("fincept::screens::WorldBankHealthPanel", "World"), "WLD"},
};

QJsonArray WorldBankHealthPanel::flatten_wb(const QJsonObject& response) {
    const QJsonArray records = response["records"].toArray();
    if (records.isEmpty())
        return {};

    QJsonArray rows;
    for (const auto& rv : records) {
        const QJsonObject r = rv.toObject();
        if (r["value"].isNull() || r["value"].isUndefined())
            continue;
        const double val = r["value"].toDouble();
        QJsonObject row;
        row["date"] = r["date"].toVariant().toString();
        row["value"] = val;
        rows.append(row);
    }

    // Sort oldest→newest — copy to QList to avoid QJsonValueRef swap issue on MSVC
    QList<QJsonValue> sorted(rows.begin(), rows.end());
    std::sort(sorted.begin(), sorted.end(), [](const QJsonValue& a, const QJsonValue& b) {
        return a.toObject()["date"].toVariant().toString() < b.toObject()["date"].toVariant().toString();
    });
    rows = QJsonArray();
    for (const auto& v : sorted)
        rows.append(v);

    return rows;
}

WorldBankHealthPanel::WorldBankHealthPanel(QWidget* parent)
    : EconPanelBase(kWorldBankHealthSourceId, kWorldBankHealthColor, parent) {
    build_base_ui(this);
    connect(&services::EconomicsService::instance(), &services::EconomicsService::result_ready, this,
            &WorldBankHealthPanel::on_result);
}

void WorldBankHealthPanel::activate() {
    // The results pane shows the remembered result or loads the selection on show.
}

void WorldBankHealthPanel::build_controls(QHBoxLayout* thl) {
    auto lbl = [](const QString& t) {
        auto* l = new QLabel(t);
        l->setObjectName(QStringLiteral("econCtrlLabel"));
        return l;
    };

    indicator_combo_ = new QComboBox;
    for (const auto& ind : kWbHealthIndicators)
        indicator_combo_->addItem(tr(ind.label), ind.command);
    indicator_combo_->setMinimumHeight(26);
    indicator_combo_->setMinimumWidth(200);

    country_combo_ = new QComboBox;
    for (const auto& c : kWbHealthCountries)
        country_combo_->addItem(tr(c.first), c.second);
    country_combo_->setMinimumHeight(26);
    country_combo_->setMinimumWidth(130);

    thl->addWidget(indicator_lbl_ = lbl(tr("INDICATOR")));
    thl->addWidget(indicator_combo_);
    thl->addWidget(country_lbl_ = lbl(tr("COUNTRY")));
    thl->addWidget(country_combo_);
}

void WorldBankHealthPanel::on_fetch() {
    const QString command = indicator_combo_->currentData().toString();
    const QString country = country_combo_->currentData().toString();

    show_loading(
        tr("Fetching WB Health: %1 — %2…").arg(indicator_combo_->currentText(), country_combo_->currentText()));

    execute_query(kWorldBankHealthSourceId, kWorldBankHealthScript, command, {country},
                  "wbhealth_" + command + "_" + country);
}

void WorldBankHealthPanel::on_result(const QString& request_id, const services::EconomicsResult& result) {
    if (result.source_id != kWorldBankHealthSourceId)
        return;
    if (!request_id.startsWith("wbhealth_"))
        return;
    if (!result.success) {
        show_error(result.error);
        return;
    }

    QJsonArray rows = flatten_wb(result.data);

    if (rows.isEmpty())
        rows = result.data["data"].toArray();

    if (rows.isEmpty()) {
        show_error(tr("No data available for this selection"));
        return;
    }

    const int idx = indicator_combo_->currentIndex();
    const QString unit =
        (idx >= 0 && idx < kWbHealthIndicators.size()) ? " (" + tr(kWbHealthIndicators[idx].unit) + ")" : QString();
    // The World Bank's own name for the indicator (it carries the current definition, e.g. the
    // poverty line in force); the combo label is the fallback.
    const QJsonArray records = result.data["records"].toArray();
    const QString wb_name =
        records.isEmpty() ? QString() : records.first().toObject()["indicator"].toObject()["value"].toString();
    const QString title = tr("WB Health: %1 — %2")
                              .arg(wb_name.isEmpty() ? indicator_combo_->currentText() + unit : wb_name,
                                   country_combo_->currentText());

    display(rows, title);
    LOG_DEBUG("WorldBankHealthPanel", QString("Displayed %1 records: %2").arg(rows.size()).arg(title));
}

// ── i18n ──────────────────────────────────────────────────────────────────────

void WorldBankHealthPanel::changeEvent(QEvent* event) {
    if (event->type() == QEvent::LanguageChange)
        retranslateUi();
    EconPanelBase::changeEvent(event);
}

void WorldBankHealthPanel::retranslateUi() {
    if (indicator_lbl_)
        indicator_lbl_->setText(tr("INDICATOR"));
    if (country_lbl_)
        country_lbl_->setText(tr("COUNTRY"));
    if (indicator_combo_) {
        for (int i = 0; i < kWbHealthIndicators.size() && i < indicator_combo_->count(); ++i)
            indicator_combo_->setItemText(i, tr(kWbHealthIndicators[i].label));
    }
    if (country_combo_) {
        for (int i = 0; i < kWbHealthCountries.size() && i < country_combo_->count(); ++i)
            country_combo_->setItemText(i, tr(kWbHealthCountries[i].first));
    }
    EconPanelBase::retranslateUi();
}

} // namespace fincept::screens
