"""Baseline + offline replay of the per-subsystem z-score detector.

Usage: python3 analyse.py [recordings_dir]

1. Learns mean/std of each feature on nofaults.jsonl and prints them as C++
   constants for Detection.cpp.
2. Replays single_fault / three_faults through the same detector as the ESP32
   (z-scores, max per subsystem, hysteresis) and prints TP/FP/FN/TN for a grid
   of thresholds.
"""
import json, sys, math, pathlib

DIR = pathlib.Path(sys.argv[1] if len(sys.argv) > 1 else "recordings")

# feature name -> function of one summary message
FEATURES = {
    "tempErr":   lambda m: m["temperature_C"]["mean"] - m["setpoints"]["temperature_C"],
    "heaterPwm": lambda m: m["actuators_avg"]["heater_pwm"],
    "phErr":     lambda m: m["pH"]["mean"] - m["setpoints"]["pH"],
    "acidPwm":   lambda m: m["actuators_avg"]["acid_pwm"],
    "basePwm":   lambda m: m["actuators_avg"]["base_pwm"],
    "rpmErr":    lambda m: m["rpm"]["mean"] - m["setpoints"]["rpm"],
    "motorPwm":  lambda m: m["actuators_avg"]["motor_pwm"],
}
SUBSYSTEMS = {
    "temperature": ["tempErr", "heaterPwm"],
    "ph":          ["phErr", "acidPwm", "basePwm"],
    "stirring":    ["rpmErr", "motorPwm"],
}
# which subsystem each fault should show up in
FAULT_SUBSYSTEM = {"therm_voltage_bias": "temperature",
                   "heater_power_loss": "temperature",
                   "ph_offset_bias": "ph"}


def load(name):
    p = DIR / f"{name}.jsonl"
    return [json.loads(l) for l in open(p) if l.startswith("{")] if p.exists() else []


def baseline(msgs):
    base = {}
    for f, fn in FEATURES.items():
        xs = [fn(m) for m in msgs]
        mu = sum(xs) / len(xs)
        sd = math.sqrt(sum((x - mu) ** 2 for x in xs) / (len(xs) - 1))
        base[f] = (mu, sd)
    return base


def z(m, f, base):
    """Signed z-score: how many standard deviations above (+) / below (-) normal."""
    return (FEATURES[f](m) - base[f][0]) / base[f][1]


def scores(m, base):
    """Per-subsystem score, mirrors Detection.cpp.

    Temperature is one-sided: a fault makes the heater work harder than normal
    or the reading sit below setpoint. After a fault clears the reactor is
    overheated, so the reading is above setpoint and the heater backs off:
    that's recovery, not a new fault, so it must not count.
    """
    return {
        "temperature": max(z(m, "heaterPwm", base), -z(m, "tempErr", base)),
        "ph":          max(abs(z(m, f, base)) for f in SUBSYSTEMS["ph"]),
        "stirring":    max(abs(z(m, f, base)) for f in SUBSYSTEMS["stirring"]),
    }


# Per-subsystem (raise, clear) thresholds, mirrors Detection.cpp
THRESHOLDS = {"temperature": (100, 60), "ph": (10, 6), "stirring": (8, 5)}


def replay(msgs, base, thresholds=THRESHOLDS):
    """Returns per-second (any alarm, fault active) pairs, with hysteresis."""
    alarm = {s: False for s in SUBSYSTEMS}
    out = []
    for m in msgs:
        sc = scores(m, base)
        for s, (high, low) in thresholds.items():
            if sc[s] >= high: alarm[s] = True
            elif sc[s] <= low: alarm[s] = False
        out.append((any(alarm.values()), bool(m["faults"]["last_active"])))
    return out


def count(pairs):
    tp = sum(a and f for a, f in pairs); fp = sum(a and not f for a, f in pairs)
    fn = sum(f and not a for a, f in pairs); tn = sum(not a and not f for a, f in pairs)
    p = tp / (tp + fp) if tp + fp else float("nan")
    r = tp / (tp + fn) if tp + fn else float("nan")
    f1 = 2 * p * r / (p + r) if p + r else float("nan")
    return tp, fp, fn, tn, p, r, f1


if __name__ == "__main__":
    train = load("nofaults")
    print(f"nofaults: {len(train)} samples ({len(train)/60:.0f} min)\n")
    base = baseline(train)
    for f, (mu, sd) in base.items():
        print(f"  {f:10} mean {mu:+.5f}  std {sd:.5f}")

    print("\n// --- paste into Detection.cpp ---")
    for f, (mu, sd) in base.items():
        print(f"static const Stat {f[0].upper() + f[1:]} = {{{mu:.6g}, {sd:.6g}}};")

    print("\nLargest per-subsystem score on nofaults itself (false-alarm floor):")
    mx = {s: max(scores(m, base)[s] for m in train) for s in SUBSYSTEMS}
    print("  " + "  ".join(f"{s} {v:.1f}" for s, v in mx.items()))

    print("\nFull detector, per-second scoring:")
    print("  stream          TP    FP    FN    TN  precision recall  F1")
    for stream in ["nofaults", "single_fault", "three_faults"]:
        msgs = load(stream)
        tp, fp, fn, tn, p, r, f1 = count(replay(msgs, base))
        print(f"  {stream:13} {tp:5} {fp:5} {fn:5} {tn:5}    {p:.2f}    {r:.2f}  {f1:.2f}")
