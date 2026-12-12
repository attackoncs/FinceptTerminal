#include "screens/equity_trading/EquityChartDates.h"

#include <QTest>

using namespace fincept::screens::equity::chart_dates;

class TstEquityChartDates : public QObject {
    Q_OBJECT
  private slots:
    void compressed_weekend() {
        const qint64 friday = QDateTime(QDate(2026, 6, 26), QTime(0, 0), QTimeZone::UTC).toMSecsSinceEpoch();
        const QVector<qint64> real{friday, friday + 3 * day_ms};
        QCOMPARE(nearest_slot(friday + day_ms / 3, friday, day_ms, 2), 0);
        const int index = nearest_slot(friday + day_ms * 3 / 4, friday, day_ms, 2);
        QCOMPARE(index, 1);
        QCOMPARE(label(real[index], day_ms), QStringLiteral("2026-06-29"));
        QCOMPARE(label(real[index], day_ms * 7), QStringLiteral("2026-06-29"));
    }

    void padding_is_empty() {
        QCOMPARE(nearest_slot(0, 100, 10, 3), -1);
        QCOMPARE(nearest_slot(140, 100, 10, 3), -1);
        QCOMPARE(nearest_slot(125, 100, 10, 3), 2);
        QCOMPARE(nearest_slot(100, 100, 10, 0), -1);
        QCOMPARE(nearest_slot(100, 100, 0, 2), -1);
    }

    void intraday_time() {
        const auto time = QDateTime(QDate(2026, 12, 1), QTime(9, 35)).toMSecsSinceEpoch();
        QCOMPARE(label(time, 300000), QStringLiteral("2026-12-01 09:35"));
    }
};

QTEST_APPLESS_MAIN(TstEquityChartDates)
#include "tst_equity_chart_dates.moc"
