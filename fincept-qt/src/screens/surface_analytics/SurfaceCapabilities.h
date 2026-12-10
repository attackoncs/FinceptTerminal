#pragma once
// Surface Analytics — capability matrix.
// Source of truth mapping every ChartType to: Databento support tier,
// dataset/schema/symbology lineage, and the set of input controls the surface needs.
//
// The control panel reads this to decide which sections to render. The data
// inspector reads it to display lineage. The screen reads it to dispatch the
// right DatabentoService method. No hardcoded knowledge anywhere else.

#include "SurfaceTypes.h"

#include <QCoreApplication>

#include <array>

namespace fincept::surface {

enum class SurfaceTier {
    LIVE,     // Direct Databento fetch
    COMPUTED, // Python-derived from a Databento input
    EQUITIES, // Equities OHLCV-driven
    DEMO,     // No Databento source — synthetic data
};

inline const char* tier_name(SurfaceTier t) {
    switch (t) {
        case SurfaceTier::LIVE:
            return QT_TRANSLATE_NOOP("fincept::surface::SurfaceControlPanel", "LIVE");
        case SurfaceTier::COMPUTED:
            return QT_TRANSLATE_NOOP("fincept::surface::SurfaceControlPanel", "COMPUTED");
        case SurfaceTier::EQUITIES:
            return QT_TRANSLATE_NOOP("fincept::surface::SurfaceControlPanel", "EQUITIES");
        case SurfaceTier::DEMO:
            return QT_TRANSLATE_NOOP("fincept::surface::SurfaceControlPanel", "DEMO");
    }
    return QT_TRANSLATE_NOOP("fincept::surface::SurfaceControlPanel", "UNKNOWN");
}

// View modes a surface can be rendered in. The capability declares which apply.
enum class ViewMode { Surface3D, Table, Line };

struct SurfaceCapability {
    ChartType type;
    SurfaceTier tier;
    const char* dataset;     // e.g. "OPRA.PILLAR" — empty for DEMO
    const char* schema;      // e.g. "cbbo-1s" — empty for DEMO
    const char* symbology;   // e.g. "parent" — what stype_in resolves to
    const char* description; // human-readable lineage line
    bool needs_underlying;
    bool needs_date_range;
    bool needs_strike_window;
    bool needs_expiry_filter;
    bool needs_correlation_basket;
    bool supports_3d;
    bool supports_table;
    bool supports_line;
};

// 35 entries — must remain in 1:1 correspondence with ChartType.
inline constexpr std::array<SurfaceCapability, 35> SURFACE_CAPABILITIES = {{
    // ── Equity Derivatives ─────────────────────────────────────────────────
    {ChartType::Volatility, SurfaceTier::COMPUTED, "OPRA.PILLAR", "definition+cbbo-1s", "parent",
     QT_TRANSLATE_NOOP("fincept::surface::SurfaceControlPanel",
                       "OPRA options definitions joined to CBBO snapshot, BS-implied vol"),
     true, true, true, true, false, true, true, false},
    {ChartType::DeltaSurface, SurfaceTier::COMPUTED, "OPRA.PILLAR", "definition+cbbo-1s", "parent",
     QT_TRANSLATE_NOOP("fincept::surface::SurfaceControlPanel", "Black-Scholes delta from CBBO mid"), true, true, true,
     true, false, true, true, false},
    {ChartType::GammaSurface, SurfaceTier::COMPUTED, "OPRA.PILLAR", "definition+cbbo-1s", "parent",
     QT_TRANSLATE_NOOP("fincept::surface::SurfaceControlPanel", "Black-Scholes gamma from CBBO mid"), true, true, true,
     true, false, true, true, false},
    {ChartType::VegaSurface, SurfaceTier::COMPUTED, "OPRA.PILLAR", "definition+cbbo-1s", "parent",
     QT_TRANSLATE_NOOP("fincept::surface::SurfaceControlPanel", "Black-Scholes vega from CBBO mid"), true, true, true,
     true, false, true, true, false},
    {ChartType::ThetaSurface, SurfaceTier::COMPUTED, "OPRA.PILLAR", "definition+cbbo-1s", "parent",
     QT_TRANSLATE_NOOP("fincept::surface::SurfaceControlPanel", "Black-Scholes theta from CBBO mid"), true, true, true,
     true, false, true, true, false},
    {ChartType::SkewSurface, SurfaceTier::COMPUTED, "OPRA.PILLAR", "definition+cbbo-1s", "parent",
     QT_TRANSLATE_NOOP("fincept::surface::SurfaceControlPanel", "IV skew across delta buckets and tenors"), true, true,
     true, true, false, true, true, false},
    {ChartType::LocalVolSurface, SurfaceTier::COMPUTED, "OPRA.PILLAR", "definition+cbbo-1s", "parent",
     QT_TRANSLATE_NOOP("fincept::surface::SurfaceControlPanel", "Dupire local vol from BS implied vol surface"), true,
     true, true, true, false, true, true, false},
    // ── Fixed Income ────────────────────────────────────────────────────────
    // YieldCurve / ForwardRate / FXForwardPoints / MonetaryPolicyPath are derived in
    // DatabentoService from CME continuous-futures daily settlements (fetched only on FETCH with a
    // Databento key; until then they show the DEMO sample like every other unfetched surface).
    {ChartType::YieldCurve, SurfaceTier::COMPUTED, "GLBX.MDP3", "ohlcv-1d", "continuous",
     QT_TRANSLATE_NOOP("fincept::surface::SurfaceControlPanel",
                       "Approx. yields of CBOT Treasury futures (ZT/ZF/ZN/TN/ZB/UB): 6% notional bond at each "
                       "settlement, CTD-like maturity - not a cash curve (typically within ~5-20 bp)"),
     false, false, false, false, false, true, true, true},
    {ChartType::SwaptionVol, SurfaceTier::DEMO, "", "", "",
     QT_TRANSLATE_NOOP("fincept::surface::SurfaceControlPanel", "No Databento source — synthetic data"), false, false,
     false, false, false, true, true, false},
    {ChartType::CapFloorVol, SurfaceTier::DEMO, "", "", "",
     QT_TRANSLATE_NOOP("fincept::surface::SurfaceControlPanel", "No Databento source — synthetic data"), false, false,
     false, false, false, true, true, false},
    {ChartType::BondSpread, SurfaceTier::DEMO, "", "", "",
     QT_TRANSLATE_NOOP("fincept::surface::SurfaceControlPanel", "No Databento source — synthetic data"), false, false,
     false, false, false, true, true, false},
    {ChartType::OISBasis, SurfaceTier::DEMO, "", "", "",
     QT_TRANSLATE_NOOP("fincept::surface::SurfaceControlPanel", "No Databento source — synthetic data"), false, false,
     false, false, false, true, true, false},
    {ChartType::RealYield, SurfaceTier::DEMO, "", "", "",
     QT_TRANSLATE_NOOP("fincept::surface::SurfaceControlPanel", "No Databento source — synthetic data"), false, false,
     false, false, false, true, true, false},
    {ChartType::ForwardRate, SurfaceTier::COMPUTED, "GLBX.MDP3", "ohlcv-1d", "continuous",
     QT_TRANSLATE_NOOP("fincept::surface::SurfaceControlPanel",
                       "Average fed funds rate implied by CME 30-day fed funds futures (ZQ, 100 - price) over each "
                       "forward window"),
     false, false, false, false, false, true, true, false},
    // ── FX ──────────────────────────────────────────────────────────────────
    {ChartType::FXVol, SurfaceTier::DEMO, "", "", "",
     QT_TRANSLATE_NOOP("fincept::surface::SurfaceControlPanel", "No Databento source — synthetic data"), false, false,
     false, false, false, true, true, false},
    {ChartType::FXForwardPoints, SurfaceTier::COMPUTED, "GLBX.MDP3", "ohlcv-1d", "continuous",
     QT_TRANSLATE_NOOP("fincept::surface::SurfaceControlPanel",
                       "CME FX futures (6E/6B/6J/6A/6C/6S): deferred minus front contract settlement, in quote points "
                       "(contracts counted in expiry order, not months)"),
     false, false, false, false, false, true, true, true},
    {ChartType::CrossCurrencyBasis, SurfaceTier::DEMO, "", "", "",
     QT_TRANSLATE_NOOP("fincept::surface::SurfaceControlPanel", "No Databento source — synthetic data"), false, false,
     false, false, false, true, true, false},
    // ── Credit (DEMO) ───────────────────────────────────────────────────────
    {ChartType::CDSSpread, SurfaceTier::DEMO, "", "", "",
     QT_TRANSLATE_NOOP("fincept::surface::SurfaceControlPanel", "No Databento source — synthetic data"), false, false,
     false, false, false, true, true, false},
    {ChartType::CreditTransition, SurfaceTier::DEMO, "", "", "",
     QT_TRANSLATE_NOOP("fincept::surface::SurfaceControlPanel", "No Databento source — synthetic data"), false, false,
     false, false, false, true, true, false},
    {ChartType::RecoveryRate, SurfaceTier::DEMO, "", "", "",
     QT_TRANSLATE_NOOP("fincept::surface::SurfaceControlPanel", "No Databento source — synthetic data"), false, false,
     false, false, false, true, true, false},
    // ── Commodities ─────────────────────────────────────────────────────────
    {ChartType::CommodityForward, SurfaceTier::LIVE, "GLBX.MDP3", "definition+ohlcv-1d", "parent",
     QT_TRANSLATE_NOOP("fincept::surface::SurfaceControlPanel", "CME futures definitions and daily settlements"), true,
     true, false, false, false, true, true, true},
    {ChartType::CommodityVol, SurfaceTier::COMPUTED, "GLBX.MDP3", "definition+ohlcv-1d", "parent",
     QT_TRANSLATE_NOOP("fincept::surface::SurfaceControlPanel", "Daily realised vol from futures settlements"), true,
     true, false, false, false, true, true, false},
    {ChartType::CrackSpread, SurfaceTier::COMPUTED, "GLBX.MDP3", "ohlcv-1d", "parent",
     QT_TRANSLATE_NOOP("fincept::surface::SurfaceControlPanel", "Crack/crush spreads computed from related futures"),
     true, true, false, false, false, true, true, true},
    {ChartType::ContangoBackwardation, SurfaceTier::LIVE, "GLBX.MDP3", "definition+ohlcv-1d", "parent",
     QT_TRANSLATE_NOOP("fincept::surface::SurfaceControlPanel", "Term-structure shape from daily settlement curve"),
     true, true, false, false, false, true, true, true},
    // ── Risk & Portfolio ────────────────────────────────────────────────────
    {ChartType::Correlation, SurfaceTier::EQUITIES, "EQUS.MINI", "ohlcv-1d", "raw_symbol",
     QT_TRANSLATE_NOOP("fincept::surface::SurfaceControlPanel", "Pairwise correlation from equities daily returns"),
     false, true, false, false, true, true, true, false},
    {ChartType::PCA, SurfaceTier::EQUITIES, "EQUS.MINI", "ohlcv-1d", "raw_symbol",
     QT_TRANSLATE_NOOP("fincept::surface::SurfaceControlPanel", "Principal components of basket returns"), false, true,
     false, false, true, true, true, false},
    {ChartType::VaR, SurfaceTier::EQUITIES, "EQUS.MINI", "ohlcv-1d", "raw_symbol",
     QT_TRANSLATE_NOOP("fincept::surface::SurfaceControlPanel", "Value-at-Risk by confidence and horizon"), false, true,
     false, false, true, true, true, false},
    {ChartType::StressTestPnL, SurfaceTier::EQUITIES, "EQUS.MINI", "ohlcv-1d", "raw_symbol",
     QT_TRANSLATE_NOOP("fincept::surface::SurfaceControlPanel", "Scenario PnL from user-defined shock vectors"),
     false, true, false, false, true, true, true, false},
    {ChartType::FactorExposure, SurfaceTier::EQUITIES, "EQUS.MINI", "ohlcv-1d", "raw_symbol",
     QT_TRANSLATE_NOOP("fincept::surface::SurfaceControlPanel", "Factor loadings via OLS on basket returns"), false,
     true, false, false, true, true, true, false},
    {ChartType::LiquidityHeatmap, SurfaceTier::COMPUTED, "OPRA.PILLAR", "cbbo-1s+statistics", "parent",
     QT_TRANSLATE_NOOP("fincept::surface::SurfaceControlPanel", "Open interest / volume across strike×expiry"), true,
     true, true, true, false, true, true, false},
    {ChartType::Drawdown, SurfaceTier::EQUITIES, "EQUS.MINI", "ohlcv-1d", "raw_symbol",
     QT_TRANSLATE_NOOP("fincept::surface::SurfaceControlPanel", "Rolling drawdown across windows"), false, true, false,
     false, true, true, true, false},
    {ChartType::BetaSurface, SurfaceTier::EQUITIES, "EQUS.MINI", "ohlcv-1d", "raw_symbol",
     QT_TRANSLATE_NOOP("fincept::surface::SurfaceControlPanel", "Rolling beta vs SPY across horizons"), false, true,
     false, false, true, true, true, false},
    {ChartType::ImpliedDividend, SurfaceTier::COMPUTED, "OPRA.PILLAR", "definition+cbbo-1s", "parent",
     QT_TRANSLATE_NOOP("fincept::surface::SurfaceControlPanel", "Implied dividend yield from put-call parity"), true,
     true, true, true, false, true, true, false},
    // ── Macro ───────────────────────────────────────────────────────────────
    {ChartType::InflationExpectations, SurfaceTier::DEMO, "", "", "",
     QT_TRANSLATE_NOOP("fincept::surface::SurfaceControlPanel", "No Databento source — synthetic data"), false,
     false, false, false, false, true, true, true},
    {ChartType::MonetaryPolicyPath, SurfaceTier::COMPUTED, "GLBX.MDP3", "ohlcv-1d", "continuous",
     QT_TRANSLATE_NOOP("fincept::surface::SurfaceControlPanel",
                       "US policy-rate path by contract month implied by CME fed funds (ZQ) and 1M SOFR (SR1) "
                       "futures - US only (no GLBX source for other central banks)"),
     false, false, false, false, false, true, true, true},
}};

inline const SurfaceCapability& capability_for(ChartType t) {
    for (const auto& cap : SURFACE_CAPABILITIES) {
        if (cap.type == t)
            return cap;
    }
    // Cannot happen — every ChartType is in the table. Fall back to first entry.
    return SURFACE_CAPABILITIES[0];
}

inline bool is_live(ChartType t) {
    auto tier = capability_for(t).tier;
    return tier != SurfaceTier::DEMO;
}

} // namespace fincept::surface
