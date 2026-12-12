#pragma once

#include "services/equity/EquityMarketData.h"

#include <QRegularExpression>
#include <QSet>
#include <QString>

namespace fincept::services {

enum class SharedMarketAsset { Other, Forex, Commodity, Index, Crypto };

inline QString shared_market_request_budget(equity::MarketDataProvider provider, const QString& operation) {
    // Broker history and quote endpoints have independent request budgets.
    if (provider == equity::MarketDataProvider::Futu && operation == QLatin1String("historical_period"))
        return QStringLiteral("futu:history");
    if (provider == equity::MarketDataProvider::Longbridge && operation == QLatin1String("historical_period"))
        return QStringLiteral("longbridge:history");
    if (equity::is_crypto_spot_source(provider) && operation == QLatin1String("historical_period"))
        return QString::fromLatin1(equity::equity_market_data_source(provider)->id) + QStringLiteral(":history");
    return QString::fromLatin1(equity::equity_market_data_source(provider)->id);
}

inline SharedMarketAsset shared_market_asset(const QString& symbol) {
    if (symbol.endsWith(QLatin1String("=F")))
        return SharedMarketAsset::Commodity;
    static const QRegularExpression forex(QStringLiteral("^[A-Z]{3}(?:[A-Z]{3})?=X$"));
    if (symbol == QLatin1String("DX-Y.NYB") || forex.match(symbol).hasMatch())
        return SharedMarketAsset::Forex;
    if (symbol.startsWith(QLatin1Char('^')))
        return SharedMarketAsset::Index;
    // Dashboard spot instruments use Yahoo-style BASE-QUOTE tickers. Keep
    // stock class suffixes such as BRK-B out of the crypto route.
    static const QRegularExpression crypto(QStringLiteral("^[A-Z0-9]{2,12}-(?:USD|EUR|GBP|JPY|USDT|USDC)$"));
    if (crypto.match(symbol).hasMatch())
        return SharedMarketAsset::Crypto;
    return SharedMarketAsset::Other;
}

inline bool shared_market_feed_covers(equity::MarketDataProvider provider, const QString& symbol,
                                      const QString& interval = {}) {
    using equity::MarketDataProvider;
    if (provider == MarketDataProvider::Yahoo)
        return true;
    const auto* source = equity::equity_market_data_source(provider);
    if (!source)
        return false;
    if (equity::is_crypto_spot_source(provider)) {
        if (shared_market_asset(symbol) != SharedMarketAsset::Crypto)
            return false;
        static const QSet<QString> common{"1m", "5m", "15m", "30m", "1h", "60m", "1d"};
        return interval.isEmpty() || common.contains(interval) ||
               (provider == MarketDataProvider::Kraken &&
                (interval == QLatin1String("4h") || interval == QLatin1String("1wk"))) ||
               (provider == MarketDataProvider::Coinbase &&
                (interval == QLatin1String("2h") || interval == QLatin1String("6h")));
    }
    if (!interval.isEmpty() && interval != QLatin1String("1d")) {
        static const QSet<QString> other_intervals{"1m", "5m", "15m", "30m", "1h", "60m", "1wk", "1mo"};
        static const QSet<QString> longbridge_intervals{"2m", "2h", "4h"};
        if (!source->intraday || (!other_intervals.contains(interval) &&
            !(provider == MarketDataProvider::Longbridge && longbridge_intervals.contains(interval))))
            return false;
    }
    static const QRegularExpression us_stock(QStringLiteral("^[A-Z][A-Z0-9]{0,14}$"));
    static const QRegularExpression massive_stock(QStringLiteral("^[A-Z][A-Z0-9]{0,14}(?:[.-][AB])?$"));
    static const QRegularExpression pairs(
        QStringLiteral("^(?:[A-Z]{3}(?:[A-Z]{3})?=X|[A-Z0-9]{2,12}-(?:USD|EUR|GBP|JPY|USDT|USDC))$"));
    if (provider == MarketDataProvider::Frankfurter)
        return shared_market_asset(symbol) == SharedMarketAsset::Forex && symbol != QLatin1String("DX-Y.NYB");
    if (provider == MarketDataProvider::FredDaily) {
        static const QSet<QString> daily_benchmarks{"^GSPC", "^DJI", "^NDX", "^IXIC", "^VIX", "^TNX"};
        return daily_benchmarks.contains(symbol);
    }
    if (provider == MarketDataProvider::Eodhd) {
        static const QSet<QString> indices{"^GSPC", "^VIX", "^IXIC", "^DJI", "^STOXX50E", "^N225", "^TNX"};
        static const QSet<QString> futures{"GC=F", "SI=F", "HG=F", "CL=F", "BZ=F", "NG=F", "RB=F", "ZC=F"};
        if (indices.contains(symbol) || futures.contains(symbol) ||
            (shared_market_asset(symbol) == SharedMarketAsset::Forex && symbol != QLatin1String("DX-Y.NYB")))
            return true;
    }
    // These are exact index IDs in polygon_io_data.py, never ETF proxies.
    static const QSet<QString> massive_indices{"^GSPC", "^IXIC", "^DJI", "^NDX", "^VIX"};
    if (provider == MarketDataProvider::Longbridge) {
        static const QRegularExpression listings(
            QStringLiteral("^(?:[A-Z][A-Z0-9]{0,14}(?:[.-][AB])?(?:\\.US)?|[0-9]{1,5}\\.HK|[0-9]{6}\\.(?:SH|SS|SZ))$"));
        static const QSet<QString> indices{"^GSPC", "^IXIC", "^NDX", "^VIX", "^DJI", "^HSI", "^HSCE", "^HSTECH",
                                           ".SPX.US", ".IXIC.US", ".NDX.US", ".VIX.US", ".DJI.US",
                                           "HSI.HK", "HSCEI.HK", "HSTECH.HK"};
        return indices.contains(symbol) || listings.match(symbol).hasMatch();
    }
    if (provider == MarketDataProvider::Futu) {
        static const QRegularExpression listings(QStringLiteral(
            "^(?:(?:US\\.)?[A-Z][A-Z0-9]{0,14}|[0-9]{1,5}\\.HK|HK\\.[0-9]{1,6}|"
            "[0-9]{6}\\.(?:SS|SZ)|(?:SH|SZ)\\.[0-9]{6})$"));
        return symbol == QLatin1String("^HSI") || listings.match(symbol).hasMatch();
    }
    if (provider == MarketDataProvider::Massive && massive_indices.contains(symbol))
        return true;
    if (provider == MarketDataProvider::TwelveData && pairs.match(symbol).hasMatch())
        return true;
    return (provider == MarketDataProvider::Massive ? massive_stock : us_stock).match(symbol).hasMatch();
}

inline equity::MarketDataProvider shared_market_compatible_source(equity::MarketDataProvider preferred,
    equity::MarketDataProvider supplement, equity::MarketDataKind kind, const QString& symbol,
    const QString& interval, bool allow_yahoo) {
    using equity::MarketDataKind;
    using equity::MarketDataProvider;
    if (shared_market_feed_covers(preferred, symbol, interval))
        return preferred;
    const auto* other = equity::equity_market_data_source(supplement);
    const bool can_supplement = kind == MarketDataKind::History ||
                                (kind == MarketDataKind::Quote && shared_market_asset(symbol) != SharedMarketAsset::Other);
    if (can_supplement && supplement != MarketDataProvider::Yahoo && other && other->supports(kind) &&
        shared_market_feed_covers(supplement, symbol, interval))
        return supplement;
    return allow_yahoo ? MarketDataProvider::Yahoo : preferred;
}

} // namespace fincept::services
