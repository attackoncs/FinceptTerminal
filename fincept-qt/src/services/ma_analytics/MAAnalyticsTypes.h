// src/services/ma_analytics/MAAnalyticsTypes.h
#pragma once
#include <QColor>
#include <QCoreApplication>
#include <QJsonObject>
#include <QString>
#include <QVector>

namespace fincept::services::ma {

// ── Module definitions ──────────────────────────────────────────────────────

enum class ModuleId { Valuation, Merger, Deals, Startup, Fairness, Industry, Advanced, Comparison };

struct ModuleInfo {
    ModuleId id;
    QString key; // string key for switch/map
    QString label;       // English msgid; display via ma_tr()
    QString short_label; // English msgid; display via ma_tr()
    QString category;    // CORE, SPECIALIZED, ANALYTICS (msgid for ma_tr)
    // Identity colour, written for the dark theme: draw it through
    // ui::colors::legible() (text, lines) or ui::colors::tint() (fills).
    QColor color;
};

inline QString ma_tr(const char* source) {
    return QCoreApplication::translate("MAAnalyticsTypes", source);
}

inline QString ma_tr(const QString& source) {
    return QCoreApplication::translate("MAAnalyticsTypes", source.toUtf8().constData());
}

inline QVector<ModuleInfo> all_modules() {
    return {
        {ModuleId::Valuation, "valuation",
         QT_TRANSLATE_NOOP("MAAnalyticsTypes", "Valuation Toolkit"),
         QT_TRANSLATE_NOOP("MAAnalyticsTypes", "VAL"),
         QT_TRANSLATE_NOOP("MAAnalyticsTypes", "CORE"), QColor("#FF6B35")},
        {ModuleId::Merger, "merger",
         QT_TRANSLATE_NOOP("MAAnalyticsTypes", "Merger Analysis"),
         QT_TRANSLATE_NOOP("MAAnalyticsTypes", "MRG"),
         QT_TRANSLATE_NOOP("MAAnalyticsTypes", "CORE"), QColor("#00E5FF")},
        {ModuleId::Deals, "deals",
         QT_TRANSLATE_NOOP("MAAnalyticsTypes", "Deal Database"),
         QT_TRANSLATE_NOOP("MAAnalyticsTypes", "DDB"),
         QT_TRANSLATE_NOOP("MAAnalyticsTypes", "CORE"), QColor("#0088FF")},
        {ModuleId::Startup, "startup",
         QT_TRANSLATE_NOOP("MAAnalyticsTypes", "Startup Valuation"),
         QT_TRANSLATE_NOOP("MAAnalyticsTypes", "STV"),
         QT_TRANSLATE_NOOP("MAAnalyticsTypes", "SPECIALIZED"), QColor("#9D4EDD")},
        // Key "fairness" kept (saved state, cache keys); shown as a valuation range check, not a fairness opinion.
        {ModuleId::Fairness, "fairness",
         QT_TRANSLATE_NOOP("MAAnalyticsTypes", "Valuation Range Check"),
         QT_TRANSLATE_NOOP("MAAnalyticsTypes", "VRC"),
         QT_TRANSLATE_NOOP("MAAnalyticsTypes", "SPECIALIZED"), QColor("#00D66F")},
        {ModuleId::Industry, "industry",
         QT_TRANSLATE_NOOP("MAAnalyticsTypes", "Industry Metrics"),
         QT_TRANSLATE_NOOP("MAAnalyticsTypes", "IND"),
         QT_TRANSLATE_NOOP("MAAnalyticsTypes", "SPECIALIZED"), QColor("#FFC400")},
        {ModuleId::Advanced, "advanced",
         QT_TRANSLATE_NOOP("MAAnalyticsTypes", "Advanced Analytics"),
         QT_TRANSLATE_NOOP("MAAnalyticsTypes", "ADV"),
         QT_TRANSLATE_NOOP("MAAnalyticsTypes", "ANALYTICS"), QColor("#FF3B8E")},
        {ModuleId::Comparison, "comparison",
         QT_TRANSLATE_NOOP("MAAnalyticsTypes", "Deal Comparison"),
         QT_TRANSLATE_NOOP("MAAnalyticsTypes", "CMP"),
         QT_TRANSLATE_NOOP("MAAnalyticsTypes", "ANALYTICS"), QColor("#00BCD4")},
    };
}

inline QStringList module_capabilities(ModuleId id) {
    switch (id) {
        case ModuleId::Valuation:
            return {QT_TRANSLATE_NOOP("MAAnalyticsTypes",
                                      "Start from a ticker (market data + latest statements, sources shown)"),
                    QT_TRANSLATE_NOOP("MAAnalyticsTypes",
                                      "DCF with visible drivers + WACC x growth sensitivity grid"),
                    QT_TRANSLATE_NOOP("MAAnalyticsTypes",
                                      "LBO Modeling (Returns, Model, Debt Schedule, entry x exit IRR / MOIC grid)"),
                    QT_TRANSLATE_NOOP("MAAnalyticsTypes", "Trading Comparables (peer suggestion)"),
                    QT_TRANSLATE_NOOP("MAAnalyticsTypes", "Precedent Transactions (editable deal grid)"),
                    QT_TRANSLATE_NOOP("MAAnalyticsTypes", "Football field from your own runs")};
        case ModuleId::Merger:
            return {QT_TRANSLATE_NOOP("MAAnalyticsTypes",
                                      "Accretion / Dilution: EPS bridge, 3 years, breakeven synergies"),
                    QT_TRANSLATE_NOOP("MAAnalyticsTypes",
                                      "Premium x synergies and premium x cash-mix sensitivity grids"),
                    QT_TRANSLATE_NOOP("MAAnalyticsTypes", "Revenue & Cost Synergies"),
                    QT_TRANSLATE_NOOP("MAAnalyticsTypes",
                                      "Deal Structure (Payment, Earnout, Exchange, Collar, CVR)"),
                    QT_TRANSLATE_NOOP("MAAnalyticsTypes", "Pro Forma Financials")};
        case ModuleId::Deals:
            return {QT_TRANSLATE_NOOP("MAAnalyticsTypes", "Deal Database: add, edit, verify, CSV export"),
                    QT_TRANSLATE_NOOP("MAAnalyticsTypes", "SEC Filing Scanner (EDGAR, progress + cancel)"),
                    QT_TRANSLATE_NOOP("MAAnalyticsTypes",
                                      "Deal extraction from filings (marked UNVERIFIED until checked)"),
                    QT_TRANSLATE_NOOP("MAAnalyticsTypes", "Confidence Scoring")};
        case ModuleId::Startup:
            return {QT_TRANSLATE_NOOP("MAAnalyticsTypes", "Berkus Method"),
                    QT_TRANSLATE_NOOP("MAAnalyticsTypes", "Scorecard Method"),
                    QT_TRANSLATE_NOOP("MAAnalyticsTypes", "VC Method"),
                    QT_TRANSLATE_NOOP("MAAnalyticsTypes", "First Chicago Method"),
                    QT_TRANSLATE_NOOP("MAAnalyticsTypes", "Risk Factor Summation"),
                    QT_TRANSLATE_NOOP("MAAnalyticsTypes", "Comprehensive (All Methods)")};
        case ModuleId::Fairness:
            return {QT_TRANSLATE_NOOP("MAAnalyticsTypes",
                                      "Offer vs each method's valuation range (not a fairness opinion)"),
                    QT_TRANSLATE_NOOP("MAAnalyticsTypes",
                                      "Premium Analysis (reference prices from market data)"),
                    QT_TRANSLATE_NOOP("MAAnalyticsTypes", "Process Quality Assessment")};
        case ModuleId::Industry:
            return {QT_TRANSLATE_NOOP("MAAnalyticsTypes", "Technology (SaaS, Marketplace, Semi)"),
                    QT_TRANSLATE_NOOP("MAAnalyticsTypes", "Healthcare (Pharma, Biotech, Devices)"),
                    QT_TRANSLATE_NOOP("MAAnalyticsTypes", "Financial Services (Banking, Insurance, AM)")};
        case ModuleId::Advanced:
            return {QT_TRANSLATE_NOOP("MAAnalyticsTypes", "Monte Carlo Simulation (1K-100K runs)"),
                    QT_TRANSLATE_NOOP("MAAnalyticsTypes", "Regression Analysis (OLS, Multiple)")};
        case ModuleId::Comparison:
            return {QT_TRANSLATE_NOOP("MAAnalyticsTypes",
                                      "One editable deal grid (paste, CSV import, verified deals)"),
                    QT_TRANSLATE_NOOP("MAAnalyticsTypes", "Side-by-Side Deal Comparison"),
                    QT_TRANSLATE_NOOP("MAAnalyticsTypes", "Deal Rankings"),
                    QT_TRANSLATE_NOOP("MAAnalyticsTypes", "Premium Benchmarking"),
                    QT_TRANSLATE_NOOP("MAAnalyticsTypes", "Payment Structure Analysis"),
                    QT_TRANSLATE_NOOP("MAAnalyticsTypes", "Industry Analysis")};
    }
    return {};
}

} // namespace fincept::services::ma
