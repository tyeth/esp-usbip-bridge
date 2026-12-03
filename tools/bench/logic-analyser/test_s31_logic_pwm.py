"""HIL check: the S31 bridge's virtual logic analyser measures a PWM.

The test does not know the signal. It states what the probe must be able
to follow (the fastest PWM this suite is meant for, and how finely it must
time an edge), skips when the probe can't, then reports what it measured.
"""
import json
import os

import pytest

from hil_power_bridge.pulse import make_probe, require

BRIDGE = os.environ.get("S31_BRIDGE", "http://192.168.1.134")
DUT_PIN = os.environ.get("DUT_PIN", "A0")          # Feather TFT ESP32-S2 A0
CHANNEL = os.environ.get("PROBE_CHANNEL", "D3")    # S31 GPIO48
# What this suite is designed to measure: PWM up to 100 kHz, duty to 0.5%.
MAX_SIGNAL_HZ = float(os.environ.get("MAX_SIGNAL_HZ", 100_000))
DUTY_TOLERANCE = float(os.environ.get("DUTY_TOLERANCE", 0.005))


@pytest.fixture(scope="module")
def probe():
    cfg = {"type": "esp_usbip_bridge", "url": BRIDGE, "pin_map": {DUT_PIN: CHANNEL}}
    # USB/IP CDC moves ~10-25 KiB/s (FS bulk, Wi-Fi), so a full-depth
    # capture (56 KB) needs several seconds on top of the capture itself.
    cfg["timeout_s"] = float(os.environ.get("PROBE_TIMEOUT_S", 20))
    if os.environ.get("PROBE_DEPTH"):
        cfg["depth"] = int(os.environ["PROBE_DEPTH"])   # samples per capture
    p = make_probe(cfg)
    yield p
    p.close()


def test_probe_capable(probe):
    caps = probe.capabilities
    print("capabilities:", caps)
    require(probe, MAX_SIGNAL_HZ, oversample=4, duty_tolerance=DUTY_TOLERANCE)


def test_measure_pwm(probe):
    require(probe, MAX_SIGNAL_HZ, oversample=4, duty_tolerance=DUTY_TOLERANCE)
    results = []
    for _ in range(3):
        duty, period_us = probe.measure(DUT_PIN, periods=200, timeout=2)
        results.append({"freq_hz": 1e6 / period_us, "duty": duty,
                        "period_us": period_us})
    print("MEASURED", json.dumps(results))
    for r in results:
        assert 0 < r["duty"] < 1
        assert r["freq_hz"] > 0
    f = [r["freq_hz"] for r in results]
    assert max(f) - min(f) < 0.01 * max(f), f"unstable frequency {f}"
