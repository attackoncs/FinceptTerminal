#include "screens/equity_trading/EquityHistoryWindow.h"
#include <QtTest>

using namespace fincept::screens::equity;
class EquityHistoryWindowTest : public QObject {
    Q_OBJECT
  private slots:
    void full_extent() {
        fincept::ui::TimeAxisNavigator nav;
        fit_history(nav, 1000, 10990, 10);
        QCOMPARE(nav.max() - nav.min(), 1200LL);
        QVERIFY(nav.pan(-8800));
        QCOMPARE(nav.min(), 995LL);
        fit_history(nav, 100, 11000, 10);
        QCOMPARE(nav.min(), 995LL);
        QVERIFY(nav.pan(-900));
        QCOMPARE(nav.min(), 95LL);
        fit_history(nav, -900, 11000, 10);
        QCOMPARE(nav.min(), 95LL);
        QVERIFY(nav.pan(-1000));
        QCOMPARE(nav.min(), -905LL);
        QVERIFY(nav.zoom(20, nav.min()));
        QVERIFY(nav.min() <= 100 && nav.max() >= 11000);
        nav.reset();
        fit_history(nav, 100, 11000, 10);
        QCOMPARE(nav.max(), 11005LL);
    }
    void brief_history() {
        fincept::ui::TimeAxisNavigator nav;
        fit_history(nav, 1000, 1000, 10);
        QCOMPARE(nav.max() - nav.min(), 400LL);
    }
};
QTEST_APPLESS_MAIN(EquityHistoryWindowTest)
#include "tst_equity_history_window.moc"
