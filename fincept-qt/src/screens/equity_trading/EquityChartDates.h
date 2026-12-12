#pragma once

#include <QDateTime>
#include <QTimeZone>

#include <algorithm>

namespace fincept::screens::equity::chart_dates {

inline constexpr qint64 day_ms = 86'400'000;

// Compressed time positions represent trading slots. Keep the half-slot
// around the first and last candles, but never show a date in empty padding.
inline int nearest_slot(qint64 position, qint64 base, qint64 slot, int count) {
    if (slot <= 0 || count <= 0)
        return -1;
    const qint64 delta = position - base;
    if (delta < -slot / 2 || delta > (count - 1LL) * slot + slot / 2)
        return -1;
    return std::min(count - 1, static_cast<int>((delta + slot / 2) / slot));
}

inline QString label(qint64 real_ms, qint64 slot) {
    // Some feeds encode session dates as midnight UTC, independent of the viewer's zone.
    if (slot >= day_ms && real_ms % day_ms == 0)
        return QDateTime::fromMSecsSinceEpoch(real_ms, QTimeZone::UTC).date().toString(Qt::ISODate);
    const auto date_time = QDateTime::fromMSecsSinceEpoch(real_ms);
    return slot >= day_ms ? date_time.date().toString(Qt::ISODate)
                          : date_time.toString(QStringLiteral("yyyy-MM-dd HH:mm"));
}

} // namespace fincept::screens::equity::chart_dates
