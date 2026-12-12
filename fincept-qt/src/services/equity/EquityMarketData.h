#pragma once

#include <string_view>

namespace fincept::services::equity {

enum class MarketDataKind { Quote, Profile, History };
enum class MarketDataProvider {
    Yahoo, Massive, Finnhub, TwelveData, Eodhd, AlphaVantage, Marketstack, Tiingo, Intrinio, Finage, Longbridge, Futu,
    Frankfurter, Kraken, Coinbase, FredDaily
};

struct EquityMarketDataSource {
    MarketDataProvider provider;
    const char* id;
    const char* name;
    const char* credential;
    unsigned capabilities;
    bool intraday;
    bool poll_quote;
    bool cache_on_disk;

    constexpr bool supports(MarketDataKind kind) const {
        return capabilities & (1u << static_cast<unsigned>(kind));
    }
};

inline constexpr unsigned kEquityQuote = 1u << static_cast<unsigned>(MarketDataKind::Quote);
inline constexpr unsigned kEquityProfile = 1u << static_cast<unsigned>(MarketDataKind::Profile);
inline constexpr unsigned kEquityHistory = 1u << static_cast<unsigned>(MarketDataKind::History);
inline constexpr unsigned kEquityAll = kEquityQuote | kEquityProfile | kEquityHistory;
inline constexpr EquityMarketDataSource kFrankfurterMarketSource{
    MarketDataProvider::Frankfurter, "frankfurter", "Frankfurter", nullptr, kEquityQuote | kEquityHistory, false, false, true};
inline constexpr EquityMarketDataSource kKrakenMarketSource{
    MarketDataProvider::Kraken, "kraken", "Kraken", nullptr, kEquityQuote | kEquityHistory, true, true, false};
inline constexpr EquityMarketDataSource kCoinbaseMarketSource{
    MarketDataProvider::Coinbase, "coinbase", "Coinbase", nullptr, kEquityQuote | kEquityHistory, true, true, false};
inline constexpr EquityMarketDataSource kFredDailyMarketSource{
    MarketDataProvider::FredDaily, "fred-daily", "FRED (daily)", nullptr, kEquityQuote | kEquityHistory, false, false, true};

constexpr bool is_crypto_spot_source(MarketDataProvider provider) {
    return provider == MarketDataProvider::Kraken || provider == MarketDataProvider::Coinbase;
}

inline constexpr EquityMarketDataSource kEquityMarketDataSources[] = {
    {MarketDataProvider::Yahoo, "yahoo", "Yahoo Finance", nullptr, kEquityAll, true, true, true},
    {MarketDataProvider::Massive, "massive", "Massive (Polygon.io)", "POLYGON_API_KEY", kEquityAll, true, true, true},
    {MarketDataProvider::Finnhub, "finnhub", "Finnhub", "FINNHUB_API_KEY", kEquityQuote | kEquityProfile, false, true, true},
    {MarketDataProvider::TwelveData, "twelve-data", "Twelve Data", "TWELVE_DATA_API_KEY", kEquityQuote | kEquityHistory, true, true, true},
    {MarketDataProvider::Eodhd, "eod-historical", "EOD Historical Data", "EODHD_API_KEY", kEquityQuote | kEquityHistory, false, false, true},
    {MarketDataProvider::AlphaVantage, "alpha-vantage", "Alpha Vantage", "ALPHA_VANTAGE_API_KEY", kEquityQuote | kEquityHistory, false, false, true},
    {MarketDataProvider::Marketstack, "marketstack", "Marketstack", "MARKETSTACK_API_KEY", kEquityQuote | kEquityHistory, false, false, true},
    {MarketDataProvider::Tiingo, "tiingo", "Tiingo", "TIINGO_API_KEY", kEquityAll, false, false, false},
    {MarketDataProvider::Intrinio, "intrinio", "Intrinio", "INTRINIO_API_KEY", kEquityQuote | kEquityHistory, false, false, true},
    {MarketDataProvider::Finage, "finage", "Finage", "FINAGE_API_KEY", kEquityQuote | kEquityHistory, true, true, true},
    {MarketDataProvider::Longbridge, "longbridge", "Longbridge", "LONGBRIDGE_APP_KEY", kEquityAll, true, true, false},
    {MarketDataProvider::Futu, "futu", "Futu NiuNiu (OpenD)", nullptr, kEquityAll, true, true, false},
};

constexpr const EquityMarketDataSource* equity_market_data_source(MarketDataProvider provider) {
    if (provider == MarketDataProvider::Frankfurter)
        return &kFrankfurterMarketSource;
    if (provider == MarketDataProvider::Kraken)
        return &kKrakenMarketSource;
    if (provider == MarketDataProvider::Coinbase)
        return &kCoinbaseMarketSource;
    if (provider == MarketDataProvider::FredDaily)
        return &kFredDailyMarketSource;
    for (const auto& source : kEquityMarketDataSources)
        if (source.provider == provider)
            return &source;
    return nullptr;
}

constexpr MarketDataProvider equity_market_data_selection(std::string_view legacy, std::string_view selected,
                                                          MarketDataKind kind) {
    for (const auto& source : kEquityMarketDataSources)
        if (source.id == selected && source.supports(kind))
            return source.provider;
    return legacy == "massive" ? MarketDataProvider::Massive : MarketDataProvider::Yahoo;
}

} // namespace fincept::services::equity
