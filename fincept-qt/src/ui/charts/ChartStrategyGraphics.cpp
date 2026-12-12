#include "ui/charts/ChartStrategyGraphics.h"

#include "ui/charts/ChartKit.h"
#include "ui/theme/Theme.h"

#include <QChart>
#include <QCoreApplication>
#include <QDateTimeAxis>
#include <QPainter>
#include <QPainterPath>
#include <QPolygonF>
#include <QValueAxis>

#include <algorithm>
#include <cmath>
#include <iterator>

namespace fincept::ui {
namespace {

QString signal_label(int signal) {
    const char* source = signal == 1    ? "Enter long"
                         : signal == -1 ? "Enter short"
                         : signal == 2  ? "Exit long"
                         : signal == -2 ? "Exit short"
                         : signal == 3  ? "Near long"
                                        : "Near short";
    return QCoreApplication::translate("ChartStrategySignals", source);
}

void draw_guides(QPainter& p, QChart& chart, QAbstractSeries* series, const QVector<StrategyGuide>& guides,
                 const QRectF& plot, double left, double right) {
    const auto font = p.fontMetrics();
    for (const auto& guide : guides) {
        if (guide.start > right || guide.end < left || guide.start > guide.end || !(guide.price > 0))
            continue;
        const auto start = chart.mapToPosition({std::max(left, double(guide.start)), guide.price}, series);
        const auto end = chart.mapToPosition({std::min(right, double(guide.end)), guide.price}, series);
        const bool zone = guide.lower > 0 && guide.lower != guide.price;
        if (zone) {
            const auto corner = chart.mapToPosition({double(guide.end), guide.lower}, series);
            auto fill = guide.color;
            fill.setAlpha(40);
            p.fillRect(QRectF(start, QPointF(end.x(), corner.y())).normalized().intersected(plot), fill);
        }
        if (start.y() < plot.top() || start.y() > plot.bottom())
            continue;
        p.setPen(QPen(guide.color, 1.5, zone ? Qt::DashLine : Qt::SolidLine));
        p.drawLine(start, end);
        if (guide.label.isEmpty())
            continue;
        const qreal height = font.height() + 4;
        const qreal width = qMin(plot.width(), qreal(font.horizontalAdvance(guide.label) + 10));
        const qreal x = qBound(plot.left(), end.x() - width, plot.right() - width);
        const bool support = guide.lower > guide.price;
        const qreal y = qBound(plot.top(), support ? end.y() : end.y() - height, qMax(plot.top(), plot.bottom() - height));
        const QRectF label(x, y, width, height);
        p.fillRect(label, QColor(colors::BG_SURFACE()));
        p.drawText(label, Qt::AlignCenter, font.elidedText(guide.label, Qt::ElideRight, qMax(0, int(width) - 8)));
    }
}

// A separate value scale shares the visible time interval with the price pane.
QRectF draw_volatility(QPainter& p, const QRectF& plot, const ChartStrategyOverlay& overlay, double left, double right) {
    const auto& points = overlay.volatility;
    if (points.isEmpty() || plot.height() < 160)
        return {};
    const auto first = std::lower_bound(points.cbegin(), points.cend(), left,
                                        [](const QPointF& point, double x) { return point.x() < x; });
    const auto end = std::upper_bound(first, points.cend(), right,
                                      [](double x, const QPointF& point) { return x < point.x(); });
    double peak = 0, latest = -1;
    for (auto it = first; it != end; ++it) {
        if (it->y() >= 0 && std::isfinite(it->y())) {
            peak = std::max(peak, it->y());
            latest = it->y();
        }
    }
    const auto font = p.fontMetrics();
    const qreal height = qBound(qreal(font.height() + 24), plot.height() * 0.16, qreal(font.height() + 70));
    const QRectF pane(plot.left(), plot.bottom() - height, plot.width(), height);
    QColor background(colors::BG_SURFACE());
    background.setAlpha(200);
    p.fillRect(pane, background);
    p.setPen(QColor(colors::BORDER_DIM()));
    p.drawLine(pane.topLeft(), pane.topRight());
    p.setPen(QColor(colors::CYAN()));
    const auto value = latest < 0 ? QStringLiteral("—") : QString::number(latest, 'g', 4) + QLatin1Char('%');
    const auto title = overlay.volatility_label + QStringLiteral("  ") + value;
    p.drawText(pane.adjusted(6, 2, -6, 0), Qt::AlignTop | Qt::AlignLeft,
               font.elidedText(title, Qt::ElideRight, int(pane.width()) - 12));
    const auto graph = pane.adjusted(0, font.height() + 6, 0, -4);
    QPainterPath path;
    bool drawing = false;
    for (auto it = first; it != end; ++it) {
        if (it->y() < 0 || !std::isfinite(it->y())) {
            drawing = false;
            continue;
        }
        const qreal x = graph.left() + (it->x() - left) / (right - left) * graph.width();
        const qreal y = graph.bottom() - (peak > 0 ? it->y() / peak : 0.0) * graph.height();
        if (drawing)
            path.lineTo(x, y);
        else
            path.moveTo(x, y);
        drawing = true;
    }
    p.strokePath(path, QPen(QColor(colors::CYAN()), 1.5));
    return pane;
}

QColor side_color(int side) {
    if (!side)
        return QColor(colors::TEXT_SECONDARY());
    return QColor(side > 0 ? kStrategyLongColor : kStrategyShortColor);
}

// One filled polygon per colour run avoids seams between translucent segments.
// Adjacent runs share the complete upper/lower edge of the turning candle.
void draw_ribbon(QPainter& painter, QChart& chart, QAbstractSeries* series,
                 const QVector<strategy_signals::TrendPoint>& points, double left, double right) {
    auto first = std::lower_bound(points.cbegin(), points.cend(), left,
                                  [](const auto& bar, double time) { return bar.timestamp < time; });
    if (first != points.cbegin())
        --first;
    painter.setPen(Qt::NoPen);
    while (first != points.cend() && first->timestamp < right) {
        auto last = std::next(first);
        if (last == points.cend())
            break;
        if (first->upper <= 0 || last->upper <= 0) {
            first = last;
            continue;
        }
        const int side = last->side;
        while (last->timestamp < right && std::next(last) != points.cend() &&
               std::next(last)->upper > 0 && std::next(last)->side == side)
            ++last;
        QPolygonF band;
        band.reserve(2 * (last - first + 1));
        for (auto it = first; it != std::next(last); ++it)
            band.append(chart.mapToPosition({double(it->timestamp), it->upper}, series));
        for (auto it = std::next(last); it != first;) {
            --it;
            band.append(chart.mapToPosition({double(it->timestamp), it->lower}, series));
        }
        auto fill = side_color(side);
        fill.setAlpha(104);
        painter.setBrush(fill);
        painter.drawPolygon(band);
        first = last;
    }
}

QRectF draw_summary(QPainter& painter, const QRectF& plot, const QVector<StrategySummaryRow>& rows) {
    if (rows.isEmpty() || plot.width() < 420 || plot.height() < 160)
        return {};
    const auto font = painter.fontMetrics();
    const qreal row_height = font.height() + 6;
    const qreal width = qMin(plot.width() * 0.36, qreal(font.horizontalAdvance("0") * 34 + 24));
    const int count = qMin(int(rows.size()), int(plot.height() * 0.55 / row_height));
    const QRectF panel(plot.right() - width - 8, plot.top() + 8, width, count * row_height);
    for (int i = 0; i < count; ++i) {
        const QRectF row(panel.left(), panel.top() + i * row_height, width, row_height);
        painter.fillRect(row, QColor(i == 0 ? colors::BG_RAISED() : colors::BG_SURFACE()));
        painter.setPen(QColor(colors::BORDER_DIM()));
        painter.drawLine(row.bottomLeft(), row.bottomRight());
        const int right = qMin(int(width * 0.52), font.horizontalAdvance(rows[i].value) + 8);
        const int left = int(width) - right - 16;
        painter.setPen(QColor(i == 0 ? colors::TEXT_PRIMARY() : colors::TEXT_SECONDARY()));
        painter.drawText(row.adjusted(8, 0, -right - 8, 0), Qt::AlignVCenter | Qt::AlignLeft,
                         font.elidedText(rows[i].label, Qt::ElideRight, left));
        painter.setPen(rows[i].side ? side_color(rows[i].side) : QColor(colors::TEXT_PRIMARY()));
        painter.drawText(row.adjusted(left + 8, 0, -8, 0), Qt::AlignVCenter | Qt::AlignRight,
                         font.elidedText(rows[i].value, Qt::ElideRight, right));
    }
    return panel;
}

struct SignalTag {
    const ChartStrategyMark* mark;
    const ChartStrategyTrack* track;
    QPointF anchor;
    QColor color;
    bool below;
};

QVector<SignalTag> visible_signals(QPainter& p, QChart& chart, QAbstractSeries* series,
                                  const QVector<ChartStrategyTrack>& tracks, const QRectF& plot, double left,
                                  double right) {
    QVector<SignalTag> tags;
    for (qsizetype lane = 0; lane < tracks.size(); ++lane) {
        const auto& track = tracks[lane];
        auto it = std::lower_bound(track.bars.cbegin(), track.bars.cend(), left,
                                   [](const auto& bar, double x) { return bar.timestamp < x; });
        for (; it != track.bars.cend() && it->timestamp <= right; ++it) {
            if (it->signal == 0)
                continue;
            const bool proximity = std::abs(it->signal) == 3;
            const bool below = it->signal == 1 || it->signal == -2 || it->signal == 3;
            auto anchor = chart.mapToPosition({double(it->timestamp), below ? it->low : it->high}, series);
            if (!plot.contains(anchor))
                continue;
            const qreal distance = 4 + (lane % 4) * 7;
            anchor.setY(qBound(plot.top() + 5, anchor.y() + (below ? distance : -distance), plot.bottom() - 5));
            const QColor color = proximity ? QColor(colors::ORANGE()) : side_color(it->signal);
            if (proximity) {
                p.setPen(Qt::NoPen);
                p.setBrush(color);
                p.drawEllipse(anchor, 3.5, 3.5);
            } else {
                const auto kind = std::abs(it->signal) != 1 ? ChartMarkerKind::Custom
                                  : below                   ? ChartMarkerKind::Buy
                                                            : ChartMarkerKind::Sell;
                chartkit::draw_marker(p, anchor, kind, color, 7);
            }
            tags.append({&*it, &track, anchor, color, below});
        }
    }
    // Keep all markers. Allocate label space to the latest entry plans first,
    // then exits and finally proximity alerts.
    std::stable_sort(tags.begin(), tags.end(), [](const SignalTag& a, const SignalTag& b) {
        const auto first = std::abs(a.mark->signal);
        const auto second = std::abs(b.mark->signal);
        return first != second ? first < second : a.mark->timestamp > b.mark->timestamp;
    });
    return tags;
}

QStringList signal_lines(const SignalTag& tag, bool include_name) {
    const auto& mark = *tag.mark;
    const auto title = signal_label(mark.signal);
    if (std::abs(mark.signal) == 3)
        return {title};
    QStringList lines{include_name ? title + QStringLiteral(" · ") + tag.track->name : title};
    if (std::abs(mark.signal) == 1 && mark.entry > 0) {
        const auto label = [](const char* text, double price) {
            const auto value = price > 0 ? QString::number(price, 'g', 9) : QStringLiteral("—");
            return QCoreApplication::translate("ChartStrategySignals", text).arg(value);
        };
        lines.append(label("Entry reference %1", mark.entry));
        lines.append(label("Take-profit reference %1", mark.target));
        lines.append(label("Stop-loss reference %1", mark.stop));
    }
    return lines;
}

void draw_tags(QPainter& p, const QVector<SignalTag>& tags, const QRectF& plot, const QRectF& panel, bool include_name) {
    const auto font = p.fontMetrics();
    const qreal row_height = font.height() + 3;
    QVector<QRectF> occupied;
    for (const auto& tag : tags) {
        auto lines = signal_lines(tag, include_name);
        if (lines.size() * row_height + 4 > plot.height())
            lines = {lines.first()};
        int text_width = 0;
        for (const auto& line : lines)
            text_width = qMax(text_width, font.horizontalAdvance(line));
        const qreal width = qMin(qreal(text_width + 12), plot.width());
        const qreal height = lines.size() * row_height + 4;
        const qreal right_limit = panel.isEmpty() ? plot.right() : panel.left() - 4;
        const auto anchor = tag.anchor;
        const bool place_left = anchor.x() + width + 8 > right_limit && anchor.x() - width - 8 >= plot.left();
        const qreal preferred_x = place_left ? anchor.x() - width - 8 : anchor.x() + 8;
        const qreal x = qBound(plot.left(), preferred_x, plot.right() - width);
        const qreal preferred_y = tag.below ? anchor.y() + 10 : anchor.y() - height - 10;
        const auto top = !panel.isEmpty() && x + width > panel.left() ? panel.bottom() + 4 : plot.top();
        const qreal y = qBound(top, preferred_y, qMax(top, plot.bottom() - height));
        const QRectF card(x, y, width, height);
        if (std::any_of(occupied.cbegin(), occupied.cend(), [&](const QRectF& rect) { return card.intersects(rect); }))
            continue;
        occupied.append(card.adjusted(-4, -2, 4, 2));
        p.setPen(QPen(tag.color, 1));
        p.setBrush(QColor(colors::BG_SURFACE()));
        p.drawLine(anchor, QPointF(qBound(x, anchor.x(), x + width), qBound(y, anchor.y(), y + height)));
        p.drawRoundedRect(card, 3, 3);
        QColor tint = tag.color;
        tint.setAlpha(60);
        p.fillRect(card.adjusted(1, 1, -1, -1), tint);
        for (qsizetype line = 0; line < lines.size(); ++line) {
            p.setPen(line == 0 ? tag.color : QColor(colors::TEXT_PRIMARY()));
            p.drawText(QRectF(x + 6, y + 2 + line * row_height, width - 12, row_height),
                       Qt::AlignLeft | Qt::AlignVCenter,
                       font.elidedText(lines[line], Qt::ElideRight, qMax(0, int(width) - 12)));
        }
    }
}

} // namespace

ChartStrategyGraphics::ChartStrategyGraphics(QChart* chart, QAbstractSeries* series)
    : QGraphicsObject(chart), chart_(chart), series_(series), plot_(chart->plotArea()) {
    setAcceptedMouseButtons(Qt::NoButton);
    setZValue(8);
    connect(chart_, &QChart::plotAreaChanged, this, [this](const QRectF& area) {
        prepareGeometryChange();
        plot_ = area;
        update();
    });
    for (auto* axis : chart_->axes()) {
        if (auto* dates = qobject_cast<QDateTimeAxis*>(axis))
            connect(dates, &QDateTimeAxis::rangeChanged, this, [this]() { update(); });
        if (auto* values = qobject_cast<QValueAxis*>(axis))
            connect(values, &QValueAxis::rangeChanged, this, [this]() { update(); });
    }
}

void ChartStrategyGraphics::set_tracks(const ChartStrategyOverlay& overlay) {
    overlay_ = overlay;
    update();
}

QRectF ChartStrategyGraphics::boundingRect() const {
    return plot_;
}

void ChartStrategyGraphics::paint(QPainter* p, const QStyleOptionGraphicsItem*, QWidget*) {
    if (plot_.height() < 12 || plot_.width() < 12 ||
        (overlay_.tracks.isEmpty() && overlay_.ribbon.isEmpty() && overlay_.guides.isEmpty() &&
         overlay_.volatility.isEmpty() && overlay_.summary.isEmpty()))
        return;
    const double left = chart_->mapToValue(plot_.topLeft(), series_).x();
    const double right = chart_->mapToValue(plot_.topRight(), series_).x();
    if (!std::isfinite(left) || !std::isfinite(right) || left >= right)
        return;
    p->save();
    p->setClipRect(plot_);
    p->setRenderHint(QPainter::Antialiasing);
    p->setFont(fonts::font(-3, QFont::DemiBold));
    draw_ribbon(*p, *chart_, series_, overlay_.ribbon, left, right);
    draw_guides(*p, *chart_, series_, overlay_.guides, plot_, left, right);
    const auto volatility = draw_volatility(*p, plot_, overlay_, left, right);
    const auto area = plot_.adjusted(0, 0, 0, -volatility.height());
    const auto panel = draw_summary(*p, area, overlay_.summary);
    const auto tags = visible_signals(*p, *chart_, series_, overlay_.tracks, plot_, left, right);
    draw_tags(*p, tags, area, panel, overlay_.tracks.size() > 1);
    p->restore();
}

} // namespace fincept::ui
