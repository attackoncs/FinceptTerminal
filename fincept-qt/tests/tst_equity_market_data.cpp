#include "services/equity/EquityMarketData.h"
#include "services/markets/SharedMarketCoverage.h"

#include <QtTest>

using namespace fincept::services::equity;

class TestEquityMarketData : public QObject {
    Q_OBJECT
  private slots:
    void loads_legacy_defaults_and_rejects_incompatible_settings() {
        QCOMPARE(equity_market_data_selection("massive", "", MarketDataKind::Quote), MarketDataProvider::Massive);
        QCOMPARE(equity_market_data_selection("massive", "finnhub", MarketDataKind::History), MarketDataProvider::Massive);
        QCOMPARE(equity_market_data_selection("unknown", "twelve-data", MarketDataKind::History),
                 MarketDataProvider::TwelveData);
        QCOMPARE(equity_market_data_selection("finnhub", "missing", MarketDataKind::Profile), MarketDataProvider::Yahoo);
    }

    void exposes_capability_and_unique_id_for_each_source() {
        for (const auto& source : kEquityMarketDataSources) {
            QCOMPARE(equity_market_data_source(source.provider), &source);
            for (const auto& other : kEquityMarketDataSources)
                QVERIFY(&source == &other || std::string_view(source.id) != other.id);
        }
        QVERIFY(equity_market_data_source(MarketDataProvider::Finnhub)->supports(MarketDataKind::Profile));
        QVERIFY(!equity_market_data_source(MarketDataProvider::Finnhub)->supports(MarketDataKind::History));
        QVERIFY(equity_market_data_source(MarketDataProvider::TwelveData)->intraday);
        QVERIFY(!equity_market_data_source(MarketDataProvider::Marketstack)->poll_quote);
        QVERIFY(!equity_market_data_source(MarketDataProvider::Tiingo)->cache_on_disk);
    }

    void matches_shared_provider_to_exact_instruments_and_intervals() {
        using fincept::services::shared_market_feed_covers;
        QVERIFY(shared_market_feed_covers(MarketDataProvider::TwelveData, "EURUSD=X", "1h"));
        QVERIFY(shared_market_feed_covers(MarketDataProvider::TwelveData, "BTC-USD"));
        QVERIFY(shared_market_feed_covers(MarketDataProvider::Massive, "^GSPC", "1d"));
        QVERIFY(shared_market_feed_covers(MarketDataProvider::Massive, "BRK-B"));
        QVERIFY(!shared_market_feed_covers(MarketDataProvider::Massive, "^TNX"));
        QVERIFY(!shared_market_feed_covers(MarketDataProvider::TwelveData, "^GSPC"));
        QVERIFY(!shared_market_feed_covers(MarketDataProvider::TwelveData, "SHOP.TO"));
        QVERIFY(!shared_market_feed_covers(MarketDataProvider::Eodhd, "AAPL", "1h"));
        QVERIFY(!shared_market_feed_covers(MarketDataProvider::TwelveData, "AAPL", "2m"));
        QVERIFY(shared_market_feed_covers(MarketDataProvider::Longbridge, "0700.HK", "2m"));
        QVERIFY(shared_market_feed_covers(MarketDataProvider::Longbridge, "^GSPC"));
        QVERIFY(!shared_market_feed_covers(MarketDataProvider::Longbridge, "SHOP.TO"));
        QVERIFY(shared_market_feed_covers(MarketDataProvider::Futu, "HK.00700", "1d"));
        QVERIFY(shared_market_feed_covers(MarketDataProvider::Futu, "^HSI"));
        QVERIFY(!shared_market_feed_covers(MarketDataProvider::Futu, "^GSPC"));
        QVERIFY(shared_market_feed_covers(MarketDataProvider::Eodhd, "GC=F", "1d"));
        QVERIFY(shared_market_feed_covers(MarketDataProvider::Eodhd, "AUDJPY=X", "1d"));
        QVERIFY(shared_market_feed_covers(MarketDataProvider::Eodhd, "^VIX", "1d"));
        QVERIFY(!shared_market_feed_covers(MarketDataProvider::Eodhd, "GC=F", "1h"));
        QVERIFY(shared_market_feed_covers(MarketDataProvider::Frankfurter, "EURUSD=X", "1d"));
        QVERIFY(!shared_market_feed_covers(MarketDataProvider::Frankfurter, "DX-Y.NYB"));
    }

    void supplements_unsupported_periods_and_macro_symbols_without_enabling_yahoo() {
        using fincept::services::shared_market_compatible_source;
        using P = MarketDataProvider;
        using K = MarketDataKind;
        QCOMPARE(shared_market_compatible_source(P::Eodhd, P::Longbridge, K::History, "AAPL", "15m", false),
                 P::Longbridge);
        QCOMPARE(shared_market_compatible_source(P::Eodhd, P::Longbridge, K::History, "AAPL", "1d", false), P::Eodhd);
        QCOMPARE(shared_market_compatible_source(P::Longbridge, P::Eodhd, K::Quote, "GC=F", {}, false), P::Eodhd);
        QCOMPARE(shared_market_compatible_source(P::Longbridge, P::Eodhd, K::Quote, "^TNX", {}, false), P::Eodhd);
        QCOMPARE(shared_market_compatible_source(P::Longbridge, P::Eodhd, K::Quote, "DX-Y.NYB", {}, false),
                 P::Longbridge);
        QCOMPARE(shared_market_compatible_source(P::Longbridge, P::Eodhd, K::Quote, "DX-Y.NYB", {}, true), P::Yahoo);
    }
    void longbridge_history_does_not_share_the_quote_budget() {
        using fincept::services::shared_market_request_budget;
        using P = MarketDataProvider;
        QCOMPARE(shared_market_request_budget(P::Longbridge, QStringLiteral("batch_quotes")),
                 shared_market_request_budget(P::Longbridge, QStringLiteral("quote")));
        QVERIFY(shared_market_request_budget(P::Longbridge, QStringLiteral("historical_period")) !=
                shared_market_request_budget(P::Longbridge, QStringLiteral("batch_quotes")));
        QCOMPARE(shared_market_request_budget(P::Eodhd, QStringLiteral("historical_period")),
                 shared_market_request_budget(P::Eodhd, QStringLiteral("quote")));
    }

    void crypto_spot_sources_are_specific_to_market_spot_pairs() {
        using namespace fincept::services;
        QCOMPARE(shared_market_asset("UNI7083-USD"), SharedMarketAsset::Crypto);
        QCOMPARE(shared_market_asset("BRK-B"), SharedMarketAsset::Other);
        QVERIFY(shared_market_feed_covers(MarketDataProvider::Kraken, "BTC-USD", "1h"));
        QVERIFY(shared_market_feed_covers(MarketDataProvider::Coinbase, "BTC-USD", "1d"));
        QVERIFY(!shared_market_feed_covers(MarketDataProvider::Coinbase, "BTC-USD", "1wk"));
        QVERIFY(!shared_market_feed_covers(MarketDataProvider::Kraken, "AAPL"));
        QCOMPARE(equity_market_data_selection({}, "kraken", MarketDataKind::Quote), MarketDataProvider::Yahoo);
    }
};

QTEST_APPLESS_MAIN(TestEquityMarketData)
#include "tst_equity_market_data.moc"
