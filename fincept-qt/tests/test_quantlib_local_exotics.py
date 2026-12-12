import math
from pathlib import Path
from statistics import NormalDist
import sys

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
from quantlib_local_exotics import CALCULATORS


TERMS = {"spot": 100, "strike": 100, "time_to_maturity": 1,
         "risk_free_rate": 0.05, "dividend_yield": 0.02, "volatility": 0.2,
         "option_type": "call"}


def test_digital_prices_match_closed_form_and_put_call_partitions():
    calculate = CALCULATORS["local/digital-option"]
    cdf = NormalDist().cdf
    for payout, probability, amount in [
        ("cash", cdf(0.05), 10 * math.exp(-0.05)),
        ("asset", cdf(0.25), 100 * math.exp(-0.02)),
    ]:
        terms = {**TERMS, "payoff_type": payout, "cash_payoff": 10}
        call = calculate(terms)
        put = calculate({**terms, "option_type": "put"})
        assert call["price"] == pytest.approx(amount * probability)
        assert put["price"] + call["price"] == pytest.approx(amount)
        assert call["in_the_money_probability"] == pytest.approx(cdf(0.05))


def test_digital_discounting_and_strict_strike_at_expiry():
    calculate = CALCULATORS["local/digital-option"]
    terms = {**TERMS, "volatility": 0, "payoff_type": "cash", "cash_payoff": 10}
    assert calculate(terms)["price"] == pytest.approx(10 * math.exp(-0.05))
    assert calculate({**terms, "dividend_yield": 0.05})["price"] == 0
    assert calculate({**terms, "time_to_maturity": 0})["price"] == 0
    assert calculate({**terms, "time_to_maturity": 0, "spot": math.nextafter(100, math.inf)})["price"] == 10
    assert calculate({**terms, "time_to_maturity": 0, "spot": 101, "payoff_type": "asset"})["price"] == 101
    with pytest.raises(ValueError, match="cash_payoff"):
        calculate({**terms, "cash_payoff": -1})
    with pytest.raises(ValueError, match="payoff_type"):
        calculate({**terms, "payoff_type": "binary"})


def test_asian_single_terminal_fixing_matches_european_option():
    calculate = CALCULATORS["local/geometric-asian-option"]
    result = calculate({**TERMS, "fixing_times": [1]})
    vanilla = 100 * math.exp(-0.02) * NormalDist().cdf(0.25) - 100 * math.exp(-0.05) * NormalDist().cdf(0.05)
    assert result["price"] == pytest.approx(vanilla)
    assert result["log_average_stddev"] == pytest.approx(0.2)


def test_asian_accepts_realized_fixings_and_uses_brownian_covariance():
    calculate = CALCULATORS["local/geometric-asian-option"]
    terms = {**TERMS, "fixing_times": [0.25, 0.75], "past_fixings": [81]}
    mean = (math.log(81) + 2 * math.log(100) + 0.01) / 3
    variance = 0.2**2 * (0.25 + 0.75 + 2 * 0.25) / 9
    expected_average = math.exp(mean + variance / 2)
    result = calculate(terms)
    put = calculate({**terms, "option_type": "put"})
    assert result["geometric_average_forward"] == pytest.approx(expected_average)
    assert result["log_average_stddev"] == pytest.approx(math.sqrt(variance))
    assert result["price"] - put["price"] == pytest.approx(math.exp(-0.05) * (expected_average - 100))
    assert calculate({**terms, "fixing_times": [], "past_fixings": [121, 100]})["price"] == pytest.approx(
        10 * math.exp(-0.05))


@pytest.mark.parametrize("overrides,message", [
    ({"fixing_times": [0.7, 0.5]}, "strictly increasing"),
    ({"fixing_times": [0.7, 0.7]}, "strictly increasing"),
    ({"fixing_times": [1.01]}, "time_to_maturity"),
    ({"fixing_times": [], "past_fixings": []}, "At least one fixing"),
    ({"past_fixings": [0]}, "positive"),
    ({"past_fixings": [True]}, "number"),
])
def test_asian_rejects_invalid_schedule(overrides, message):
    with pytest.raises(ValueError, match=message):
        CALCULATORS["local/geometric-asian-option"]({**TERMS, "fixing_times": [1], **overrides})
