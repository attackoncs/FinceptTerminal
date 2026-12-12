#pragma once

#include "ui/charts/ChartStrategySelector.h"

#include <QGraphicsObject>

class QAbstractSeries;
class QChart;

namespace fincept::ui {

class ChartStrategyGraphics final : public QGraphicsObject {
  public:
    ChartStrategyGraphics(QChart* chart, QAbstractSeries* series);
    void set_tracks(const ChartStrategyOverlay& overlay);
    QRectF boundingRect() const override;
    void paint(QPainter* painter, const QStyleOptionGraphicsItem*, QWidget*) override;

  private:
    QChart* chart_;
    QAbstractSeries* series_;
    QRectF plot_;
    ChartStrategyOverlay overlay_;
};

} // namespace fincept::ui
