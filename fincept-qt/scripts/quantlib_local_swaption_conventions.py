"""Single-factor Hull–White swaptions with deterministic projection basis."""

import math


def price_with_conventions(discount, projection, contract, values, integrate):
    expiry = contract.expiry / 365
    speed, volatility = values
    expiry_df = discount.discount(expiry)
    deviation = volatility * math.sqrt(-math.expm1(-2 * speed * expiry) / (2 * speed))
    days = sorted({contract.start, contract.settlement_day, *contract.fixed_days, *contract.floating_days})
    factors = {}
    for day in days:
        time = day / 365
        loading = -math.expm1(-speed * (time - expiry)) / speed * deviation
        if loading > 3:
            raise ValueError("Short-rate uncertainty is too large for the supported integration range.")
        factors[day] = (math.log(discount.discount(time) / expiry_df) - loading**2 / 2, loading)

    def accruals(day_list, basis):
        return [(right - left) / basis for left, right in zip((contract.start, *day_list), day_list)]

    fixed_accruals = accruals(contract.fixed_days, contract.fixed_basis)
    float_accruals = accruals(contract.floating_days, contract.float_basis)
    float_starts = (contract.start, *contract.floating_days[:-1])
    basis = [(projection.discount(left / 365) / discount.discount(left / 365))
             / (projection.discount(right / 365) / discount.discount(right / 365))
             for left, right in zip(float_starts, contract.floating_days)]
    normalizer = 1 / math.sqrt(2 * math.pi)

    def integrand(z):
        dfs = {day: math.exp(intercept - loading * z) for day, (intercept, loading) in factors.items()}
        annuity = math.fsum(dt * dfs[day] for dt, day in zip(fixed_accruals, contract.fixed_days))
        floating = math.fsum(dfs[start] * ratio - dfs[end] + contract.float_spread * dt * dfs[end]
                             for start, end, ratio, dt in zip(float_starts, contract.floating_days, basis, float_accruals))
        differential = contract.direction * (floating - contract.strike * annuity)
        if differential <= 0:
            return 0.0
        if contract.settlement == "cash_par_yield":
            frequency = contract.cash_frequency
            par_yield = floating / annuity
            if par_yield <= -frequency:
                raise ValueError("Par yield is outside the domain of the cash-annuity compounding convention.")
            log_discount = -frequency * math.log1p(par_yield / frequency)
            cash_annuity = math.fsum(dt * math.exp(log_discount * (day - contract.start) / contract.fixed_basis)
                                     for dt, day in zip(fixed_accruals, contract.fixed_days))
            differential *= cash_annuity / annuity
        if contract.settlement != "physical":
            differential *= dfs[contract.settlement_day]
        return differential * normalizer * math.exp(-z*z/2)

    result, error = integrate(integrand, -10, 10, points=[-6, -3, 0, 3, 6], epsabs=1e-12, epsrel=1e-9, limit=160)
    if not math.isfinite(result) or error > max(1e-10, result * 1e-7):
        raise ValueError("Swaption pricing did not reach numerical precision.")
    return expiry_df * result
