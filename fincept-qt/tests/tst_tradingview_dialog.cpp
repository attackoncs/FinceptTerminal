#include "screens/settings/TradingViewDialog.h"
#include <QComboBox>
#include <QLineEdit>
#include <QPushButton>
#include <QTableWidget>
#include <QtTest>

using fincept::screens::TradingViewDialog;

class TradingViewTest : public QObject {
    Q_OBJECT
  private slots:
    void workflow() {
        QString action;
        QJsonObject args;
        TradingViewDialog::Reply reply;
        TradingViewDialog dialog(nullptr, false, [&](QString name, QJsonObject params, auto callback) {
            action = name;
            args = params;
            reply = callback;
        });
        const auto button = [&](const char* name) { return dialog.findChild<QPushButton*>(name); };
        auto* table = dialog.findChild<QTableWidget*>();
        QVERIFY(!button("get_ohlcv")->isEnabled());
        button("login")->click();
        QCOMPARE(action, "login");
        QVERIFY(!button("login")->isEnabled());
        reply({}, {});
        button("get_ohlcv")->click();
        QCOMPARE(args.value("interval").toString(), "1h");
        QCOMPARE(args.value("symbol").toString(), "CRYPTO:BTCUSD");
        reply(QJsonObject{{"bars", QJsonArray{QJsonObject{{"t", 3600}, {"c", 123.45}, {"v", 0}}}},
                          {"has_more", true}, {"next_date_to", "2025-01-01"}}, {});
        QCOMPARE(table->rowCount(), 1);
        QCOMPARE(table->item(0, 4)->text(), "123.45");
        button("older")->click();
        QCOMPARE(args.value("date_to").toString(), "2025-01-01");
        reply({}, "permission denied");
        QVERIFY(button("older")->isEnabled());
        button("search_symbols")->click();
        reply(QJsonArray{QJsonObject{{"symbol","NASDAQ:NDX"}}}, {});
        QVERIFY(!button("older")->isEnabled());
        button("search_pine_scripts")->click();
        reply(QJsonObject{{"scripts", QJsonArray{QJsonObject{{"script_id","PUB;abc"}, {"version","3"},
                                                             {"title","Example"}, {"user_have_access",true}}}}}, {});
        button("get_pine_script_info")->click();
        QCOMPARE(args.value("script_id").toString(), "PUB;abc");
        reply(QJsonObject{{"title","Example"}}, {});
        button("run_pine_indicator")->click();
        QCOMPARE(action, "run_pine_indicator");
        QCOMPARE(args.value("version").toString(), "3");
        QCOMPARE(args.value("timeframe").toString(), "1h");
        reply(QJsonDocument::fromJson(R"({"metainfo":{"plots":[{"id":"p1","title":"Plot"},{"id":"p2","title":"Plot"}]},
          "values":[{"t":3600,"plots":{"p1":10,"p2":null}},{"t":7200,"plots":{"p1":0,"p2":9}}]})").object(), {});
        QCOMPARE(table->rowCount(), 2);
        QCOMPARE(table->columnCount(), 3);
        QVERIFY(table->horizontalHeaderItem(1)->text() != table->horizontalHeaderItem(2)->text());
        QCOMPARE(table->item(1, 1)->text(), "0");
        QCOMPARE(table->item(0, 2)->text(), "—");
        button("search_pine_scripts")->click();
        reply(QJsonObject{{"scripts", QJsonArray{QJsonObject{{"script_id","PUB;locked"}, {"user_have_access",false}}}}}, {});
        QVERIFY(!button("run_pine_indicator")->isEnabled());
        button("logout")->click();
        reply({}, {});
        QVERIFY(!button("get_ohlcv")->isEnabled());
        QCOMPARE(table->rowCount(), 0);
    }
};
QTEST_MAIN(TradingViewTest)
#include "tst_tradingview_dialog.moc"
