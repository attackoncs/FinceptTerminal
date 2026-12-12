#include "ui/widgets/LocalMarketPulse.h"

#include <cmath>
#include <iostream>
#include <limits>

using fincept::ui::local_pulse::Breadth;
using fincept::ui::local_pulse::daily_change;

int main() {
    const double missing = std::numeric_limits<double>::quiet_NaN();
    const auto up = daily_change(102, 2, 2, missing);
    const auto down = daily_change(99, -1, -1, 100);
    const auto flat = daily_change(100, 0, 0, 100);
    const auto unreported = daily_change(100, 0, 0, missing);
    const auto derived = daily_change(105, 0, 0, 100);
    const auto invalid = daily_change(missing, 2, 2, 100);

    Breadth breadth;
    for (const auto value : {up, down, flat, unreported, derived, invalid})
        breadth.add(value);

    if (up != 2 || down != -1 || flat != 0 || unreported || invalid ||
        !derived || std::abs(*derived - 5) > 1e-12 ||
        breadth.up != 2 || breadth.down != 1 || breadth.flat != 1 || breadth.covered() != 4) {
        std::cerr << "Only valid changes contribute to breadth. A confirmed flat quote counts as covered.\n";
        return 1;
    }
    return 0;
}
