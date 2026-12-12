from pathlib import Path
import sys

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))


def assess(**changes):
    from quantlib_local_ifrs9 import IFRS9_CALCULATORS

    params = {"days_past_due": 0, "qualitative_sicr": False,
              "qualitative_default": False, "credit_impaired": False}
    params.update(changes)
    return IFRS9_CALCULATORS["local/ifrs9-stage-assessment"](params)


@pytest.mark.parametrize(("days", "stage", "horizon"), [
    (0, 1, "12_months"),
    (30, 1, "12_months"),
    (31, 2, "lifetime"),
    (89, 2, "lifetime"),
    (90, None, "review_required"),
])
def test_due_day_boundaries(days, stage, horizon):
    report = assess(days_past_due=days)
    assert report["stage"] == stage
    assert report["ecl_horizon"] == horizon
    assert report["default_indicated"] is (days >= 90)


def test_confirmed_impairment_overrides_other_signals():
    report = assess(credit_impaired=True)
    assert report["stage"] == 3
    assert report["ecl_horizon"] == "lifetime"
    assert report["reason"] == "confirmed_credit_impairment"


def test_default_and_credit_impairment_need_separate_evidence():
    assert assess(qualitative_default=True)["reason"] == "default_requires_credit_impairment_review"
    assert assess(credit_impaired=None, qualitative_sicr=True)["reason"] == "credit_impairment_not_assessed"
    assert assess(days_past_due=90, credit_impaired=True)["stage"] == 3


def test_each_presumption_can_be_rebutted_separately():
    default_only = assess(days_past_due=95, default_rebuttal_reason="Late settlement at correspondent bank")
    assert default_only["stage"] == 2
    assert not default_only["default_indicated"]
    assert default_only["default_presumption_rebutted"]
    assert not default_only["sicr_presumption_rebutted"]

    sicr_only = assess(days_past_due=95, sicr_rebuttal_reason="Supported administrative exception")
    assert sicr_only["stage"] is None
    assert sicr_only["default_indicated"]
    assert sicr_only["sicr_presumption_rebutted"]
    assert not sicr_only["default_presumption_rebutted"]

    both = assess(days_past_due=95, sicr_rebuttal_reason="Supported administrative exception",
                  default_rebuttal_reason="Late settlement at correspondent bank")
    assert both["stage"] == 1
    assert both["sicr_rebuttal_reason"] == "Supported administrative exception"


def test_rebuttals_do_not_override_independent_qualitative_signals():
    sicr = assess(days_past_due=37, qualitative_sicr=True, sicr_rebuttal_reason="Administrative delay")
    assert sicr["stage"] == 2
    assert sicr["reason"] == "qualitative_sicr"
    default = assess(days_past_due=95, qualitative_default=True, default_rebuttal_reason="Administrative delay")
    assert default["default_indicated"]


def test_pd_trigger_is_entirely_configured_and_does_not_rebut_delinquency():
    pd_test = {"origination_pd": 0.01, "current_pd": 0.03, "relative_increase_threshold": 3}
    report = assess(pd_test=pd_test)
    assert report["stage"] == 2
    assert report["reason"] == "configured_pd_threshold"
    assert report["pd_test"]["relative_default_risk"] == pytest.approx(3)
    below = {**pd_test, "relative_increase_threshold": 4}
    assert assess(pd_test=below)["stage"] == 1
    assert assess(days_past_due=36, pd_test=below)["stage"] == 2
    assert assess(pd_test=None)["pd_test"] is None


@pytest.mark.parametrize(("invalid", "message"), [
    ({"days_past_due": 89.5}, "nonnegative integer"),
    ({"days_past_due": -1}, "nonnegative integer"),
    ({"qualitative_sicr": "false"}, "qualitative_sicr"),
    ({"credit_impaired": 0}, "credit_impaired"),
    ({"sicr_rebuttal_reason": False}, "sicr_rebuttal_reason"),
    ({"pd_test": []}, "pd_test"),
    ({"pd_test": {"origination_pd": 0, "current_pd": 0.03, "relative_increase_threshold": 2}}, "origination_pd"),
    ({"pd_test": {"origination_pd": 0.02, "current_pd": 1.01, "relative_increase_threshold": 2}}, "current_pd"),
    ({"pd_test": {"origination_pd": 0.02, "current_pd": 0.03, "relative_increase_threshold": 1}}, "threshold"),
])
def test_invalid_inputs_report_actionable_errors(invalid, message):
    with pytest.raises(ValueError, match=message):
        assess(**invalid)
