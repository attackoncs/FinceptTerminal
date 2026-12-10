// src/services/ai_quant_lab/AIQuantLabTypes.h
#pragma once
#include <QColor>
#include <QCoreApplication>
#include <QJsonObject>
#include <QString>
#include <QVector>

namespace fincept::services::quant {

// ── Module definitions ──────────────────────────────────────────────────────

struct QuantModule {
    QString id;
    QString label;       // English msgid; translate via quant_tr() for display
    QString short_label; // English msgid; translate via quant_tr() for display
    QString category;    // CORE, AI_ML, ADVANCED, ANALYTICS (msgid for quant_tr)
    // Identity colour, written for the dark theme: draw it through
    // ui::colors::legible() (text, lines) or ui::colors::tint() (fills).
    QColor color;
    QString script; // Python script to call
    QString description; // English msgid; translate via quant_tr() for display
};

inline QString quant_tr(const char* source) {
    return QCoreApplication::translate("AIQuantLabTypes", source);
}

inline QString quant_tr(const QString& source) {
    return QCoreApplication::translate("AIQuantLabTypes", source.toUtf8().constData());
}

inline QVector<QuantModule> all_quant_modules() {
    return {
        // CORE
        {"factor_discovery",
         QT_TRANSLATE_NOOP("AIQuantLabTypes", "Factor Discovery"),
         QT_TRANSLATE_NOOP("AIQuantLabTypes", "FACTOR"),
         QT_TRANSLATE_NOOP("AIQuantLabTypes", "CORE"),
         QColor("#FF6B35"), "ai_quant_lab/qlib_service.py",
         QT_TRANSLATE_NOOP("AIQuantLabTypes", "Discover alpha factors using Qlib framework")},
        {"model_library",
         QT_TRANSLATE_NOOP("AIQuantLabTypes", "Model Library"),
         QT_TRANSLATE_NOOP("AIQuantLabTypes", "MODEL"),
         QT_TRANSLATE_NOOP("AIQuantLabTypes", "CORE"),
         QColor("#00E5FF"), "ai_quant_lab/qlib_service.py",
         QT_TRANSLATE_NOOP("AIQuantLabTypes", "30+ ML models: LightGBM, XGBoost, LSTM, Transformer")},
        {"backtesting",
         QT_TRANSLATE_NOOP("AIQuantLabTypes", "Backtesting"),
         QT_TRANSLATE_NOOP("AIQuantLabTypes", "BTEST"),
         QT_TRANSLATE_NOOP("AIQuantLabTypes", "CORE"),
         QColor("#00D66F"), "ai_quant_lab/qlib_advanced_backtest.py",
         QT_TRANSLATE_NOOP("AIQuantLabTypes", "Multi-strategy backtesting with portfolio optimization")},
        {"live_signals",
         QT_TRANSLATE_NOOP("AIQuantLabTypes", "Live Signals"),
         QT_TRANSLATE_NOOP("AIQuantLabTypes", "SIGNAL"),
         QT_TRANSLATE_NOOP("AIQuantLabTypes", "CORE"),
         QColor("#FFC400"), "ai_quant_lab/qlib_service.py",
         QT_TRANSLATE_NOOP("AIQuantLabTypes", "Real-time trading signal generation")},

        // AI/ML
        {"deep_agent",
         QT_TRANSLATE_NOOP("AIQuantLabTypes", "Deep Agent"),
         QT_TRANSLATE_NOOP("AIQuantLabTypes", "DAGENT"),
         QT_TRANSLATE_NOOP("AIQuantLabTypes", "AI_ML"),
         QColor("#9D4EDD"), "agents/rdagents/cli.py",
         QT_TRANSLATE_NOOP("AIQuantLabTypes", "Autonomous AI research agent (RD-Agent)")},
        {"rl_trading",
         QT_TRANSLATE_NOOP("AIQuantLabTypes", "RL Trading"),
         QT_TRANSLATE_NOOP("AIQuantLabTypes", "RL"),
         QT_TRANSLATE_NOOP("AIQuantLabTypes", "AI_ML"),
         QColor("#FF3B8E"), "ai_quant_lab/qlib_rl.py",
         QT_TRANSLATE_NOOP("AIQuantLabTypes", "Reinforcement learning: PPO, DQN, A2C, SAC, TD3")},
        {"online_learning",
         QT_TRANSLATE_NOOP("AIQuantLabTypes", "Online Learning"),
         QT_TRANSLATE_NOOP("AIQuantLabTypes", "ONLINE"),
         QT_TRANSLATE_NOOP("AIQuantLabTypes", "AI_ML"),
         QColor("#00BCD4"), "ai_quant_lab/qlib_online_learning.py",
         QT_TRANSLATE_NOOP("AIQuantLabTypes", "Incremental learning with concept drift detection")},
        {"meta_learning",
         QT_TRANSLATE_NOOP("AIQuantLabTypes", "Meta Learning"),
         QT_TRANSLATE_NOOP("AIQuantLabTypes", "META"),
         QT_TRANSLATE_NOOP("AIQuantLabTypes", "AI_ML"),
         QColor("#E040FB"), "ai_quant_lab/qlib_meta_learning.py",
         QT_TRANSLATE_NOOP("AIQuantLabTypes", "Few-shot learning, model selection, AutoML")},
        // REMOVED: {"pattern_intelligence", …, "Analytics/technical_indicators.py"}
        //
        // The module was registered — so it appeared in the AI Quant Lab sidebar
        // and could be opened and run — but it could not work, in two
        // independent ways:
        //
        //   1. No panel or result display is wired for it (see the note at the
        //      top of QuantModulePanel_AIMLDisplays.cpp), so it fell through to
        //      build_generic_panel().
        //   2. Its target, scripts/Analytics/technical_indicators.py, is a
        //      LIBRARY. Its main() accepts exactly one command — "test" — which
        //      fabricates prices with np.random.seed(42) and returns indicators
        //      computed over that synthetic series. Every other command returns
        //      {"error": "Unknown command: …"}.
        //
        // So the module either errored or, on the one command it accepts,
        // returned indicators derived from random numbers with no indication
        // they were synthetic. Removed rather than left shipping.
        //
        // To restore it properly: give technical_indicators.py a real command
        // surface over user-supplied OHLCV (the uniform
        // `python <script> <command> [args…] → JSON` ABI the other 21 modules
        // use), then add a panel + display and re-register here.

        // ADVANCED
        {"hft",
         QT_TRANSLATE_NOOP("AIQuantLabTypes", "High Frequency Trading"),
         QT_TRANSLATE_NOOP("AIQuantLabTypes", "HFT"),
         QT_TRANSLATE_NOOP("AIQuantLabTypes", "ADVANCED"),
         QColor("#F44336"), "ai_quant_lab/qlib_high_frequency.py",
         QT_TRANSLATE_NOOP("AIQuantLabTypes", "Order book dynamics, market making, latency optimization")},
        {"rolling_retraining",
         QT_TRANSLATE_NOOP("AIQuantLabTypes", "Rolling Retraining"),
         QT_TRANSLATE_NOOP("AIQuantLabTypes", "ROLL"),
         QT_TRANSLATE_NOOP("AIQuantLabTypes", "ADVANCED"),
         QColor("#8BC34A"), "ai_quant_lab/qlib_rolling_retraining.py",
         QT_TRANSLATE_NOOP("AIQuantLabTypes", "Automated model retraining with rolling windows")},
        {"advanced_models",
         QT_TRANSLATE_NOOP("AIQuantLabTypes", "Advanced Models"),
         QT_TRANSLATE_NOOP("AIQuantLabTypes", "ADV"),
         QT_TRANSLATE_NOOP("AIQuantLabTypes", "ADVANCED"),
         QColor("#03A9F4"), "ai_quant_lab/qlib_advanced_models.py",
         QT_TRANSLATE_NOOP("AIQuantLabTypes", "LSTM, GRU and Transformer sequence models (PyTorch)")},

        // QLIB SUITE
        {"feature_engineering",
         QT_TRANSLATE_NOOP("AIQuantLabTypes", "Feature Engineering"),
         QT_TRANSLATE_NOOP("AIQuantLabTypes", "FEAT"),
         QT_TRANSLATE_NOOP("AIQuantLabTypes", "ADVANCED"),
         QColor("#26C6DA"), "ai_quant_lab/qlib_feature_engineering.py",
         QT_TRANSLATE_NOOP("AIQuantLabTypes", "Technical indicators, factor selection, expression engine")},
        {"portfolio_opt",
         QT_TRANSLATE_NOOP("AIQuantLabTypes", "Portfolio Optimization"),
         QT_TRANSLATE_NOOP("AIQuantLabTypes", "PORTOPT"),
         QT_TRANSLATE_NOOP("AIQuantLabTypes", "ADVANCED"),
         QColor("#66BB6A"), "ai_quant_lab/qlib_portfolio_opt.py",
         QT_TRANSLATE_NOOP("AIQuantLabTypes", "Black-Litterman, HRP, Min-Variance, Max-Sharpe, EF")},
        {"factor_evaluation",
         QT_TRANSLATE_NOOP("AIQuantLabTypes", "Factor Evaluation"),
         QT_TRANSLATE_NOOP("AIQuantLabTypes", "EVAL"),
         QT_TRANSLATE_NOOP("AIQuantLabTypes", "ADVANCED"),
         QColor("#FFA726"), "ai_quant_lab/qlib_evaluation.py",
         QT_TRANSLATE_NOOP("AIQuantLabTypes", "IC metrics, factor returns, risk metrics, factor scoring")},
        {"strategy_builder",
         QT_TRANSLATE_NOOP("AIQuantLabTypes", "Strategy Builder"),
         QT_TRANSLATE_NOOP("AIQuantLabTypes", "STRAT"),
         QT_TRANSLATE_NOOP("AIQuantLabTypes", "ADVANCED"),
         QColor("#AB47BC"), "ai_quant_lab/qlib_strategy.py",
         QT_TRANSLATE_NOOP("AIQuantLabTypes", "TopK-Dropout, Enhanced Indexing, Risk Parity, Mean-Variance")},
        {"data_processors",
         QT_TRANSLATE_NOOP("AIQuantLabTypes", "Data Processors"),
         QT_TRANSLATE_NOOP("AIQuantLabTypes", "PROC"),
         QT_TRANSLATE_NOOP("AIQuantLabTypes", "ADVANCED"),
         QColor("#EF5350"), "ai_quant_lab/qlib_data_processors.py",
         QT_TRANSLATE_NOOP("AIQuantLabTypes", "10 normalizers: zscore, winsorize, cs_rank, tanh, fillna")},
        {"quant_reporting",
         QT_TRANSLATE_NOOP("AIQuantLabTypes", "Quant Reporting"),
         QT_TRANSLATE_NOOP("AIQuantLabTypes", "REPORT"),
         QT_TRANSLATE_NOOP("AIQuantLabTypes", "ANALYTICS"),
         QColor("#78909C"), "ai_quant_lab/qlib_reporting.py",
         QT_TRANSLATE_NOOP("AIQuantLabTypes", "IC reports, cumulative returns, risk analysis, model performance")},

        // ANALYTICS
        {"cfa_quant",
         QT_TRANSLATE_NOOP("AIQuantLabTypes", "CFA Quant"),
         QT_TRANSLATE_NOOP("AIQuantLabTypes", "CFA"),
         QT_TRANSLATE_NOOP("AIQuantLabTypes", "ANALYTICS"),
         QColor("#FF6B35"), "Analytics/quant_analytics_cli.py",
         QT_TRANSLATE_NOOP("AIQuantLabTypes", "Trend, ARIMA, ML prediction, PCA, bootstrap")},
        {"gs_quant",
         QT_TRANSLATE_NOOP("AIQuantLabTypes", "GS Quant"),
         QT_TRANSLATE_NOOP("AIQuantLabTypes", "GS"),
         QT_TRANSLATE_NOOP("AIQuantLabTypes", "ANALYTICS"),
         QColor("#9D4EDD"), "Analytics/gs_quant_wrapper/gs_quant_service.py",
         QT_TRANSLATE_NOOP("AIQuantLabTypes", "Risk metrics, portfolio analytics, options Greeks, VaR, component VaR")},
        {"statsmodels",
         QT_TRANSLATE_NOOP("AIQuantLabTypes", "Statsmodels"),
         QT_TRANSLATE_NOOP("AIQuantLabTypes", "STATS"),
         QT_TRANSLATE_NOOP("AIQuantLabTypes", "ANALYTICS"),
         QColor("#2196F3"), "Analytics/statsmodels_wrapper/statsmodels_service.py",
         QT_TRANSLATE_NOOP("AIQuantLabTypes",
                           "OLS, ARIMA, stationarity, ACF/PACF, Granger, cointegration, rolling beta, regimes, PCA, STL")},
        {"functime",
         QT_TRANSLATE_NOOP("AIQuantLabTypes", "Functime"),
         QT_TRANSLATE_NOOP("AIQuantLabTypes", "FUNC"),
         QT_TRANSLATE_NOOP("AIQuantLabTypes", "ANALYTICS"),
         QColor("#4CAF50"), "Analytics/functime_wrapper/functime_service.py",
         QT_TRANSLATE_NOOP("AIQuantLabTypes", "Forecasting, anomaly detection, seasonality, intervals, stationarity")},
        {"fortitudo",
         QT_TRANSLATE_NOOP("AIQuantLabTypes", "Fortitudo"),
         QT_TRANSLATE_NOOP("AIQuantLabTypes", "FORT"),
         QT_TRANSLATE_NOOP("AIQuantLabTypes", "ANALYTICS"),
         QColor("#FF5722"), "Analytics/fortitudo_tech_wrapper/fortitudo_service.py",
         QT_TRANSLATE_NOOP("AIQuantLabTypes",
                           "Portfolio metrics, MV/CVaR optimization, efficient frontier, exp-decay weights")},
        {"gluonts",
         QT_TRANSLATE_NOOP("AIQuantLabTypes", "GluonTS"),
         QT_TRANSLATE_NOOP("AIQuantLabTypes", "GLUON"),
         QT_TRANSLATE_NOOP("AIQuantLabTypes", "ANALYTICS"),
         QColor("#795548"), "Analytics/gluonts_wrapper/gluonts_service.py",
         QT_TRANSLATE_NOOP("AIQuantLabTypes",
                           "Probabilistic + quantile forecasts, distribution fits, forecast evaluation, baselines")},
    };
}

inline QStringList quant_categories() {
    return {QT_TRANSLATE_NOOP("AIQuantLabTypes", "CORE"), QT_TRANSLATE_NOOP("AIQuantLabTypes", "AI_ML"),
            QT_TRANSLATE_NOOP("AIQuantLabTypes", "ADVANCED"), QT_TRANSLATE_NOOP("AIQuantLabTypes", "ANALYTICS")};
}

} // namespace fincept::services::quant
