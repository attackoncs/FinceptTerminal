#pragma once

#include "core/events/EventBus.h"
#include "storage/repositories/SettingsRepository.h"
#include "trading/ExchangeSessionManager.h"

namespace fincept::screens::CryptoChartSource {

inline const QString kChangedEvent = QStringLiteral("crypto.chart_source_changed");
inline const QString kSetting = QStringLiteral("crypto_chart_exchange");
inline const QString kTradingChangedEvent = QStringLiteral("crypto.trading_exchange_changed");
inline const QString kTradingSetting = QStringLiteral("crypto_trading_exchange");
inline const QString kDefaultTradingExchange = QStringLiteral("binance");

inline const QStringList& sources() {
    return trading::ExchangeSessionManager::supported_exchange_ids();
}

inline Result<QString> configured() {
    return SettingsRepository::instance().get(kSetting);
}

inline Result<QString> configured_trading_exchange() {
    return SettingsRepository::instance().get(kTradingSetting);
}

inline Result<void> set_trading_exchange(const QString& exchange) {
    if (!sources().contains(exchange))
        return Result<void>::err("Unsupported crypto trading exchange");
    auto saved = SettingsRepository::instance().set(kTradingSetting, exchange, QStringLiteral("data_sources"));
    if (saved.is_ok())
        EventBus::instance().publish(kTradingChangedEvent, {{QStringLiteral("exchange"), exchange}});
    return saved;
}

inline Result<void> set_source(const QString& exchange) {
    if (!exchange.isEmpty() && !sources().contains(exchange))
        return Result<void>::err("Unsupported crypto chart exchange");
    const auto current = configured();
    if (current.is_err())
        return Result<void>::err(current.error());
    if (current.value() == exchange)
        return Result<void>::ok();
    auto saved = SettingsRepository::instance().set(kSetting, exchange, QStringLiteral("data_sources"));
    if (saved.is_ok())
        EventBus::instance().publish(kChangedEvent, {{QStringLiteral("exchange"), exchange}});
    return saved;
}

} // namespace fincept::screens::CryptoChartSource
