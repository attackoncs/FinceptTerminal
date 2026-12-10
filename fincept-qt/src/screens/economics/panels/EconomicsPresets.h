// src/screens/economics/panels/EconomicsPresets.h
// Shared FRED preset list — single source of truth for FredPanel and the
// MarketDataNodes "FRED Economic Data" workflow node.
#pragma once

#include <QCoreApplication>
#include <QPair>
#include <QString>
#include <QStringList>
#include <QVector>

namespace fincept::screens {

struct FredPreset {
    QString label;     // human-readable, e.g. "Real GDP (GDPC1)"
    QString series_id; // FRED series id, e.g. "GDPC1"
};

inline const QVector<FredPreset>& fred_presets() {
    static const QVector<FredPreset> kPresets = {
        {QCoreApplication::translate("EconomicsPresets", "-- Custom series ID --"), ""},
        {QCoreApplication::translate("EconomicsPresets", "Real GDP (GDPC1)"), "GDPC1"},
        {QCoreApplication::translate("EconomicsPresets", "Nominal GDP (GDP)"), "GDP"},
        {QCoreApplication::translate("EconomicsPresets", "CPI All Items (CPIAUCSL)"), "CPIAUCSL"},
        {QCoreApplication::translate("EconomicsPresets", "Core CPI (CPILFESL)"), "CPILFESL"},
        {QCoreApplication::translate("EconomicsPresets", "Unemployment Rate (UNRATE)"), "UNRATE"},
        {QCoreApplication::translate("EconomicsPresets", "Federal Funds Rate (FEDFUNDS)"), "FEDFUNDS"},
        {QCoreApplication::translate("EconomicsPresets", "10-Year Treasury Yield (DGS10)"), "DGS10"},
        {QCoreApplication::translate("EconomicsPresets", "2-Year Treasury Yield (DGS2)"), "DGS2"},
        {QCoreApplication::translate("EconomicsPresets", "30-Year Mortgage Rate (MORTGAGE30US)"), "MORTGAGE30US"},
        {QCoreApplication::translate("EconomicsPresets", "M2 Money Supply (M2SL)"), "M2SL"},
        {QCoreApplication::translate("EconomicsPresets", "Personal Savings Rate (PSAVERT)"), "PSAVERT"},
        {QCoreApplication::translate("EconomicsPresets", "Industrial Production (INDPRO)"), "INDPRO"},
        {QCoreApplication::translate("EconomicsPresets", "Retail Sales (RSXFS)"), "RSXFS"},
        {QCoreApplication::translate("EconomicsPresets", "Housing Starts (HOUST)"), "HOUST"},
        {QCoreApplication::translate("EconomicsPresets", "Trade Balance (BOPGSTB)"), "BOPGSTB"},
        {QCoreApplication::translate("EconomicsPresets", "VIX Volatility Index (VIXCLS)"), "VIXCLS"},
        {QCoreApplication::translate("EconomicsPresets", "S&P 500 (SP500)"), "SP500"},
    };
    return kPresets;
}

// Series IDs only — for use as a workflow-node dropdown where users pick a code.
inline QStringList fred_preset_series_ids() {
    QStringList ids;
    for (const auto& p : fred_presets()) {
        if (!p.series_id.isEmpty())
            ids.append(p.series_id);
    }
    return ids;
}

} // namespace fincept::screens
