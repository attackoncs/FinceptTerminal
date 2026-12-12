"""General-approach IFRS 9 stage assessment from supplied credit evidence."""

from quantlib_local_analytics import _finite


def _boolean(params, field, *, nullable=False):
    value = params.get(field)
    if type(value) is bool or (nullable and value is None):
        return value
    raise ValueError(f"{field} must be true or false" + (" or null." if nullable else "."))


def _rebuttal(params, field):
    value = params.get(field, "")
    if not isinstance(value, str) or len(value) > 2000:
        raise ValueError(f"{field} must be text with at most 2,000 characters.")
    return value.strip()


def _pd_assessment(test):
    if test is None:
        return None
    if not isinstance(test, dict):
        raise ValueError("pd_test must be an object or null.")
    origin = _finite(test.get("origination_pd"), "pd_test.origination_pd")
    current = _finite(test.get("current_pd"), "pd_test.current_pd")
    threshold = _finite(test.get("relative_increase_threshold"), "pd_test.relative_increase_threshold")
    if not 0 < origin <= 1:
        raise ValueError("pd_test.origination_pd must be in (0, 1].")
    if not 0 <= current <= 1:
        raise ValueError("pd_test.current_pd must be in [0, 1].")
    if threshold <= 1:
        raise ValueError("pd_test.relative_increase_threshold must exceed 1.")

    relative_risk = _finite(current / origin, "relative default risk")
    return {"origination_pd": origin, "current_pd": current,
            "relative_increase_threshold": threshold, "relative_default_risk": relative_risk,
            "triggered": relative_risk >= threshold}


def _stage(credit_impaired, default, qualitative_sicr, pd_sicr, dpd_sicr):
    if credit_impaired is True:
        return 3, "confirmed_credit_impairment"
    if default:
        return None, "default_requires_credit_impairment_review"
    if credit_impaired is None:
        return None, "credit_impairment_not_assessed"
    if qualitative_sicr:
        return 2, "qualitative_sicr"
    if pd_sicr:
        return 2, "configured_pd_threshold"
    if dpd_sicr:
        return 2, "unrebutted_delinquency_sicr"
    return 1, "no_sicr_identified_from_supplied_evidence"


def stage_assessment(params):
    """Assess a financial asset under the general approach from documented facts."""
    days = _finite(params.get("days_past_due"), "days_past_due")
    if days < 0 or not days.is_integer():
        raise ValueError("days_past_due must be a nonnegative integer.")
    qualitative_sicr = _boolean(params, "qualitative_sicr")
    qualitative_default = _boolean(params, "qualitative_default")
    impaired = _boolean(params, "credit_impaired", nullable=True)
    sicr_evidence = _rebuttal(params, "sicr_rebuttal_reason")
    default_evidence = _rebuttal(params, "default_rebuttal_reason")
    pd_test = _pd_assessment(params.get("pd_test"))

    # IFRS 9 5.5.11 and B5.5.37 prescribe separate rebuttable presumptions.
    sicr_presumed = days > 30
    default_presumed = days >= 90
    sicr_rebutted = sicr_presumed and bool(sicr_evidence)
    default_rebutted = default_presumed and bool(default_evidence)
    dpd_sicr = sicr_presumed and not sicr_rebutted
    default_indicated = qualitative_default or (default_presumed and not default_rebutted)
    pd_sicr = pd_test is not None and pd_test["triggered"]
    stage, reason = _stage(impaired, default_indicated, qualitative_sicr, pd_sicr, dpd_sicr)
    horizons = {1: "12_months", 2: "lifetime", 3: "lifetime", None: "review_required"}

    return {"stage": stage, "ecl_horizon": horizons[stage], "reason": reason,
            "days_past_due": int(days), "credit_impaired": impaired,
            "significant_increase_indicated": qualitative_sicr or pd_sicr or dpd_sicr,
            "default_indicated": default_indicated,
            "qualitative_sicr": qualitative_sicr, "qualitative_default": qualitative_default,
            "sicr_presumption_applies": sicr_presumed, "default_presumption_applies": default_presumed,
            "sicr_presumption_rebutted": sicr_rebutted, "default_presumption_rebutted": default_rebutted,
            "sicr_rebuttal_reason": sicr_evidence, "default_rebuttal_reason": default_evidence,
            "pd_test": pd_test}


IFRS9_CALCULATORS = {"local/ifrs9-stage-assessment": stage_assessment}
