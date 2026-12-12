"""Local approximations for option implied volatility."""

from dataclasses import dataclass
import math

from quantlib_local_analytics import _finite, _series


def _sabr_multiplier(z, rho):
    if abs(z) < 1e-5:
        # Taylor expansion of z/x(z), including its affine ATM limit.
        return 1 - rho * z / 2 + (2 - 3 * rho * rho) * z * z / 12

    # Equivalent to the Hagan logarithm, without subtracting a large
    # negative z from a comparably large square root.
    orthogonal = math.sqrt((1 - rho) * (1 + rho))
    x = math.asinh((z - rho) / orthogonal) + math.atanh(rho)
    return z / x


@dataclass(frozen=True)
class _SabrExpiry:
    forward: float
    time: float
    beta: float

    @classmethod
    def from_params(cls, params):
        forward = _finite(params.get("forward"), "forward")
        time = _finite(params.get("time_to_maturity"), "time_to_maturity")
        beta = _finite(params.get("beta"), "beta")
        if forward <= 0:
            raise ValueError("forward must be positive.")
        if time < 0:
            raise ValueError("time_to_maturity must be nonnegative.")
        if not 0 <= beta <= 1:
            raise ValueError("beta must be between 0 and 1.")
        return cls(forward, time, beta)

    def volatility(self, strike, alpha, rho, nu):
        # Hagan et al., Managing Smile Risk (2002), equations 2.17a–c.
        one_minus_beta = 1 - self.beta
        difference = self.forward - strike
        if abs(difference) < strike / 2:
            log_moneyness = math.log1p(difference / strike)
        else:
            log_moneyness = math.log(self.forward) - math.log(strike)
        log_geometric_mean = (math.log(self.forward) + math.log(strike)) / 2
        sigma = math.exp(math.log(alpha) - one_minus_beta * log_geometric_mean)
        if sigma == 0:
            raise ValueError("The SABR result is outside the supported numeric range.")

        z = 0 if log_moneyness == 0 or nu == 0 else nu * log_moneyness / sigma
        moneyness_square = (one_minus_beta * log_moneyness)**2
        denominator = 1 + moneyness_square / 24 + moneyness_square**2 / 1920
        correction = 1.0
        if self.time > 0:
            correction += self.time * (
                (one_minus_beta * sigma)**2 / 24
                + rho * self.beta * nu * sigma / 4
                + (2 - 3 * rho * rho) * nu**2 / 24
            )
        if correction <= 0:
            raise ValueError("The SABR approximation gives a nonpositive correction for these inputs.")
        volatility = sigma / denominator * _sabr_multiplier(z, rho) * correction
        if not math.isfinite(volatility) or volatility <= 0:
            raise ValueError("The SABR result is outside the supported numeric range.")
        return volatility


def sabr_implied_vol(params):
    expiry = _SabrExpiry.from_params(params)
    strike = _finite(params.get("strike"), "strike")
    alpha = _finite(params.get("alpha"), "alpha")
    rho = _finite(params.get("rho"), "rho")
    nu = _finite(params.get("nu"), "nu")
    if strike <= 0:
        raise ValueError("strike must be positive.")
    if alpha <= 0:
        raise ValueError("alpha must be positive.")
    if not -1 < rho < 1:
        raise ValueError("rho must be strictly between -1 and 1.")
    if nu < 0:
        raise ValueError("nu must be nonnegative.")
    return {"implied_volatility": expiry.volatility(strike, alpha, rho, nu)}


def _fit_expiry_smile(expiry, strikes, market_volatilities):
    try:
        from numpy.linalg import matrix_rank
        from scipy.optimize import least_squares
    except ImportError as error:
        raise ValueError("SABR smile fitting requires SciPy in the local analytics environment.") from error

    near_forward = min(range(len(strikes)), key=lambda index: abs(strikes[index] - expiry.forward))
    volatility_scale = market_volatilities[near_forward]
    alpha_scale = math.exp(math.log(volatility_scale) + (1 - expiry.beta) * math.log(expiry.forward))
    if alpha_scale <= 0 or not math.isfinite(10 * alpha_scale):
        raise ValueError("The market smile is outside the supported numeric range.")
    nu_limit = 6 / max(1, math.sqrt(expiry.time))

    def residuals(parameters):
        scale, rho, nu = map(float, parameters)
        try:
            result = [(expiry.volatility(strike, scale * alpha_scale, rho, nu) - quote) / volatility_scale
                      for strike, quote in zip(strikes, market_volatilities)]
        except (ArithmeticError, ValueError):
            return [1000.0] * len(strikes)
        return result if all(map(math.isfinite, result)) else [1000.0] * len(strikes)

    nu_seed = min(0.4, nu_limit / 4)
    bounds = ((0.01, -0.999, 0.0), (10.0, 0.999, nu_limit))
    seeds = [(1.0, -0.5, nu_seed), (1.0, 0.5, nu_seed), (1.0, 0.0, min(1.5, nu_limit / 2))]
    fits = [least_squares(residuals, seed, bounds=bounds, max_nfev=250) for seed in seeds]
    converged = [fit for fit in fits if fit.success and matrix_rank(fit.jac) == 3]
    if not converged:
        raise ValueError("The bounded SABR smile fit did not converge to three identifiable parameters.")
    best = min(converged, key=lambda fit: fit.cost)
    scale, rho, nu = map(float, best.x)
    return scale * alpha_scale, rho, nu, any(best.active_mask)


def sabr_smile_fit(params):
    expiry = _SabrExpiry.from_params(params)
    strikes = _series(params, "strikes", 4, 64)
    market_volatilities = _series(params, "market_volatilities", 4, 64)
    if expiry.time <= 0:
        raise ValueError("time_to_maturity must be positive for smile fitting.")
    if len(strikes) != len(market_volatilities) or min(strikes) <= 0 or min(market_volatilities) <= 0:
        raise ValueError("Pair positive strikes with positive decimal market volatilities.")
    if len(set(strikes)) != len(strikes):
        raise ValueError("Each smile strike must be distinct.")
    if not min(strikes) < expiry.forward < max(strikes):
        raise ValueError("Include strikes on both sides of the forward.")

    alpha, rho, nu, bounds_reached = _fit_expiry_smile(expiry, strikes, market_volatilities)
    rows = []
    for strike, quote in sorted(zip(strikes, market_volatilities)):
        fitted = expiry.volatility(strike, alpha, rho, nu)
        rows.append({"strike": strike, "market_volatility": quote, "fitted_volatility": fitted,
                     "volatility_error": fitted - quote})
    rmse = math.sqrt(math.fsum(row["volatility_error"]**2 for row in rows) / len(rows))
    return {"alpha": alpha, "beta": expiry.beta, "rho": rho, "nu": nu,
            "volatility_rmse": rmse, "bounds_reached": bounds_reached, "fit_rows": rows}


VOLATILITY_CALCULATORS = {"local/sabr-implied-vol": sabr_implied_vol, "local/sabr-smile-fit": sabr_smile_fit}
