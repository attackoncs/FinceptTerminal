#pragma once

#include "services/algo_trading/AlgoTradingTypes.h"
#include "ui/charts/CandleData.h"
#include "ui/charts/StrategySignals.h"

#include <QColor>
#include <QPointF>
#include <QStringList>
#include <QWidget>
#include <optional>

class QPushButton;

namespace fincept::ui {

struct ChartStrategyMark {
    qint64 timestamp = 0;
    double high = 0;
    double low = 0;
    int signal = 0;   // ±1 = entry, ±2 = exit, ±3 = proximity alert. Positive is long.
    double entry = 0;
    double stop = 0;
    double target = 0;
};

inline constexpr char kStrategyLongColor[] = "#388BFD";
inline constexpr char kStrategyShortColor[] = "#F05260";

struct ChartStrategyTrack {
    QString name;
    QVector<ChartStrategyMark> bars;
    strategy_signals::Position position = strategy_signals::Position::Flat;
};

struct StrategySummaryRow {
    QString label;
    QString value;
    int side = 0;
};

struct StrategyGuide {
    qint64 start = 0;
    qint64 end = 0;
    double price = 0;
    double lower = 0;
    QString label;
    QColor color;
};

struct ChartStrategyOverlay {
    QVector<strategy_signals::TrendPoint> ribbon;
    QVector<ChartStrategyTrack> tracks;
    QVector<StrategySummaryRow> summary;
    QVector<StrategyGuide> guides;
    QVector<QPointF> volatility;
    QString volatility_label;
};

struct ChartStudies {
    std::optional<bool> trend; // Follow saved strategies until the user explicitly toggles it.
    bool breakout = false;
    bool volatility = false;
    int breakout_period = 20;
    int volatility_period = 20;
    double reward = 1.5;
};

/// Optional chart overlays for the user's saved rule strategies. Evaluation is
/// detached from order execution and runs against the chart's completed bars.
class ChartStrategySelector : public QWidget {
    Q_OBJECT
  public:
    explicit ChartStrategySelector(QWidget* parent = nullptr);

    void set_candles(const QVector<CandleData>& candles);
    void append_candles(const QVector<CandleData>& candles);
    void clear_candles();
    void set_market(const QString& symbol, const QString& exchange_hint = {});

  signals:
    void overlays_changed(const ChartStrategyOverlay& overlay);

  protected:
    void changeEvent(QEvent* event) override;

  private:
    void build_menu();
    void edit_studies();
    void request_evaluation();
    void start_evaluation();
    void update_caption();
    void update_selection();

    QPushButton* button_ = nullptr;
    QStringList selected_;
    QVector<services::algo::AlgoStrategy> strategies_;
    QVector<CandleData> candles_;
    QVector<CandleData> confirmed_;
    QString symbol_;
    QString exchange_;
    quint64 revision_ = 0;
    bool running_ = false;
    bool show_summary_ = true;
    ChartStudies studies_;
};

} // namespace fincept::ui
