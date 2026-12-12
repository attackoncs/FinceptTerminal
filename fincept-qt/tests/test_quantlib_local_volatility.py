from pathlib import Path
import sys

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
from quantlib_local_volatility import VOLATILITY_CALCULATORS


MODEL = {"forward": 100, "strike": 105, "time_to_maturity": 1,
         "alpha": 2, "beta": 0.5, "rho": -0.25, "nu": 0.4}


def _volatility(**overrides):
    result = VOLATILITY_CALCULATORS["local/sabr-implied-vol"]({**MODEL, **overrides})
    return result["implied_volatility"]


def test_hagan_off_atm_matches_high_precision_reference():
    assert _volatility() == pytest.approx(0.1973889942655946673, rel=1e-13)


def test_hagan_atm_limit_is_continuous_and_matches_analytic_expression():
    instantaneous_sigma = 0.2
    correction = (
        (0.5 * instantaneous_sigma)**2 / 24
        + (-0.25 * 0.5 * 0.4 * instantaneous_sigma) / 4
        + (2 - 3 * (-0.25)**2) * 0.4**2 / 24
    )
    expected = instantaneous_sigma * (1 + correction)
    assert _volatility(strike=100) == pytest.approx(expected, rel=1e-13)
    assert _volatility(strike=100 - 1e-10) == pytest.approx(expected, rel=1e-11)
    assert _volatility(strike=100 + 1e-10) == pytest.approx(expected, rel=1e-11)


def test_zero_vol_of_vol_at_beta_one_matches_constant_lognormal_volatility():
    assert _volatility(alpha=0.23, beta=1, nu=0) == pytest.approx(0.23, rel=1e-14)
    assert _volatility(strike=100, time_to_maturity=0) == pytest.approx(0.2, rel=1e-14)


@pytest.mark.parametrize(
    "key,value",
    [("forward", 0), ("strike", -1), ("time_to_maturity", -1),
     ("alpha", 0), ("beta", 1.01), ("rho", 1), ("nu", -1), ("nu", float("inf")), ("alpha", True)],
)
def test_invalid_model_input_is_rejected(key, value):
    with pytest.raises(ValueError, match=key):
        _volatility(**{key: value})


def test_invalid_asymptotic_correction_is_reported():
    with pytest.raises(ValueError, match="nonpositive"):
        _volatility(strike=100, time_to_maturity=100, rho=-0.99, nu=2)


SMILE = {
    "forward": 100, "time_to_maturity": 1, "beta": 0.5,
    "strikes": [70, 85, 95, 105, 115, 130],
    "market_volatilities": [0.2493147736103254, 0.22125769665092976, 0.20749344197139122,
                            0.19738899426559467, 0.1906258773942348, 0.1856337143445962],
}


def test_fixed_beta_smile_fit_recovers_model_from_high_precision_reference():
    pytest.importorskip("scipy")
    result = VOLATILITY_CALCULATORS["local/sabr-smile-fit"](SMILE)
    assert result["alpha"] == pytest.approx(2, rel=1e-6)
    assert result["rho"] == pytest.approx(-0.25, abs=1e-6)
    assert result["nu"] == pytest.approx(0.4, abs=1e-6)
    assert result["volatility_rmse"] < 1e-8
    assert len(result["fit_rows"]) == len(SMILE["strikes"])


def test_fixed_beta_smile_fit_requires_both_sides_of_the_forward():
    values = {**SMILE, "strikes": [105, 110, 115, 120, 125, 130]}
    with pytest.raises(ValueError, match="both sides"):
        VOLATILITY_CALCULATORS["local/sabr-smile-fit"](values)


def test_fixed_beta_smile_fit_explains_missing_optional_scipy(monkeypatch):
    monkeypatch.setitem(sys.modules, "scipy", None)
    monkeypatch.setitem(sys.modules, "scipy.optimize", None)
    with pytest.raises(ValueError, match="SciPy"):
        VOLATILITY_CALCULATORS["local/sabr-smile-fit"](SMILE)
