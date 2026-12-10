#include "core/i18n/TabBarCatalog.h"

#include <QCoreApplication>

namespace fincept::i18n {

namespace {

constexpr const char* kContext = "fincept::ui::TabBar";

const QVector<TabBarEntry>& built_in_entries() {
    static const QVector<TabBarEntry> kEntries = {
        {QStringLiteral("dashboard"), QStringLiteral("DASHBOARD")},
        {QStringLiteral("markets"), QStringLiteral("MARKETS")},
        {QStringLiteral("crypto_trading"), QStringLiteral("CRYPTO")},
        {QStringLiteral("equity_trading"), QStringLiteral("EQUITY")},
        {QStringLiteral("portfolio"), QStringLiteral("PORTFOLIO")},
        {QStringLiteral("news"), QStringLiteral("NEWS")},
        {QStringLiteral("ai_chat"), QStringLiteral("AI CHAT")},
        {QStringLiteral("backtesting"), QStringLiteral("BACKTEST")},
        {QStringLiteral("algo_trading"), QStringLiteral("ALGO")},
        {QStringLiteral("node_editor"), QStringLiteral("NODES")},
        {QStringLiteral("code_editor"), QStringLiteral("CODE")},
        {QStringLiteral("ai_quant_lab"), QStringLiteral("QUANT LAB")},
        {QStringLiteral("quantlib"), QStringLiteral("QUANTLIB")},
        {QStringLiteral("settings"), QStringLiteral("SETTINGS")},
        {QStringLiteral("profile"), QStringLiteral("PROFILE")},
    };
    return kEntries;
}

} // namespace

QString TabBarCatalog::context() {
    return QString::fromLatin1(kContext);
}

const QVector<TabBarEntry>& TabBarCatalog::entries() {
    return built_in_entries();
}

QString TabBarCatalog::label(const QString& msgid) {
    return QCoreApplication::translate(kContext, msgid.toUtf8().constData());
}

} // namespace fincept::i18n
