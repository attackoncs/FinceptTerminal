#pragma once

#include "ui/charts/TimeAxisNavigator.h"
#include <algorithm>

namespace fincept::screens::equity {

// The initial viewport is independent of the navigable history.
inline void fit_history(fincept::ui::TimeAxisNavigator& nav, long long first, long long last, long long slot) {
    const auto right = last + slot / 2;
    const auto left = std::min(first - slot / 2, right - 40 * slot);
    nav.set_extent(left, right, slot);
    nav.seed(std::max(left, right - 120 * slot), right);
}

} // namespace fincept::screens::equity
