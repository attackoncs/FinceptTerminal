#include "services/options/OptionPositioning.h"

#include <iostream>
#include <limits>

using fincept::services::options::positioning::Coverage;
using fincept::services::options::positioning::FieldTotal;
using fincept::services::options::positioning::SidePositioning;
using fincept::services::options::positioning::put_call_ratio;

bool close_to(std::optional<double> actual, double expected) {
    return actual && std::abs(*actual - expected) < 1e-12;
}

int main() {
    int failures = 0;
    const auto check = [&failures](bool passed, const char* expectation) {
        if (!passed) {
            std::cerr << expectation << '\n';
            ++failures;
        }
    };

    FieldTotal calls, puts;
    check(!put_call_ratio(calls, puts), "An empty chain has no ratio.");
    calls.add(20);
    check(!put_call_ratio(calls, puts), "An unreported side has no ratio.");
    puts.add(0);
    check(put_call_ratio(calls, puts) == 0.0, "A reported zero put total produces a zero ratio.");
    puts.add(5);
    check(put_call_ratio(calls, puts) == 0.25, "The ratio uses the reported put and call totals.");

    FieldTotal zero_calls;
    zero_calls.add(0);
    check(!put_call_ratio(zero_calls, puts), "A zero call total has no ratio.");

    calls.add(std::numeric_limits<double>::quiet_NaN());
    check(!put_call_ratio(calls, puts), "Partial reporting suppresses the ratio.");
    check(calls.reported == 1 && calls.contracts == 2 && calls.total == 20,
          "Partial reporting preserves the available call total and coverage.");

    puts.add(-1);
    puts.add(std::numeric_limits<double>::infinity());
    check(puts.reported == 2 && puts.contracts == 4 && puts.total == 5,
          "Invalid put counts are missing and zero counts as reported.");

    const double missing = std::numeric_limits<double>::quiet_NaN();
    SidePositioning call_side;
    SidePositioning put_side;
    call_side.add(105, 12, 30, 0.20, 0.24, 0.03);
    call_side.add(105, 8, 20, 0.30, 0.28, 0.01);
    call_side.add(110, 1, 50, 0.10, 0.32, 0.02);
    call_side.add(115, 0, 0, 0.05, 0.35, missing);
    put_side.add(90, 1, 30, 0.22, 0.32, 0.02);
    put_side.add(95, 2, 30, 0.28, 0.36, 0.04);
    const auto call_wall = call_side.wall();
    check(call_wall && call_wall->strike == 105 && call_wall->interest == 50 && call_wall->tied_strikes == 2,
          "The wall sums contracts by strike and reports ties, showing the lower tied strike.");
    check(close_to(call_side.iv_at_25_delta(), 0.26) && close_to(put_side.iv_at_25_delta(), 0.34),
          "The IV at absolute 25-delta uses bracketing quotes on each side.");
    check(close_to(call_side.mean_gamma(), 0.021) && close_to(put_side.mean_gamma(), 0.03),
          "Weighted gamma uses positive open interest and does not require gamma at zero open interest.");

    SidePositioning absent;
    absent.add(100, 0, missing, 0.30, 0.25, 0.04);
    absent.add(105, 0, 10, 0.25, 0.26, missing);
    absent.add(110, 0, 0, 0.20, missing, 0);
    check(!absent.wall() && !absent.mean_gamma(), "Missing interest or gamma suppresses an incomplete result.");
    const auto reported_wall = absent.wall(Coverage::Reported);
    check(reported_wall && reported_wall->strike == 105 && absent.gamma_covered_interest() == 0,
          "The reported subset identifies the known OI wall and excludes contracts without gamma from coverage.");
    check(close_to(absent.iv_at_25_delta(), 0.26), "An exact 25-delta quote works without a lower valid quote.");

    SidePositioning outside;
    outside.add(100, 0, 20, 0.24, 0.2, 0.03);
    outside.add(90, 0, 0, -0.3, 0.3, missing);
    outside.add(80, 0, 0, 1.1, 0.3, missing);
    outside.add(70, 0, 0, 0.26, 0, missing);
    check(!outside.iv_at_25_delta(), "No extrapolation and no invalid deltas or volatilities.");

    SidePositioning rounded;
    rounded.add(100, 0, 20, 0.25, 0.2, 0.03);
    rounded.add(105, 0, 20, 0.25, 0.3, 0.02);
    check(close_to(rounded.iv_at_25_delta(), 0.25), "Quotes with the same rounded delta are averaged.");

    SidePositioning zero_interest;
    zero_interest.add(100, 0, 0, 0.20, 0.25, 0.03);
    check(!zero_interest.wall() && !zero_interest.mean_gamma(), "Zero open interest gives neither a wall nor a weight.");
    put_side.add(97, 0, 60, 0.3, 0.33, missing);
    check(!put_side.mean_gamma() && close_to(put_side.mean_gamma(Coverage::Reported), 0.03) &&
              put_side.gamma_covered_interest() == 60 && put_side.open_interest().total == 120,
          "The reported-only gamma has a denominator of covered open interest and exposes that coverage.");
    return failures == 0 ? 0 : 1;
}
