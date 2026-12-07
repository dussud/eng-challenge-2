"""Fit the thermistor to the reference thermometer, using files from log_thermistor.py.

Usage:
    python fit_thermistor.py calibration.csv [more.csv ...]
    python fit_thermistor.py *.csv --vsupply 3270     measured 3V3 pin, if VSUPPLY_MV was wrong

Needs numpy:  python -m pip install numpy

What it reports:
  1. Every reference reading (r 31.2) next to what the thermistor said at that moment,
     and how fast the temperature was changing then.
  2. A new BETA and R0 fitted to the steady reference points, ready to paste into
     controller/Heating.cpp, with the error before and after.
  3. Lag: how many seconds the thermistor reading trails the thermometer while the
     temperature is changing. A constant error (calibration) and a lag (thermal delay)
     need different fixes, and this separates them.
  4. Noise of temp_c for each heater setting, to show whether a filter is needed and
     whether the heater's switching is getting into the reading.
"""
import argparse
import csv
import math
import sys

try:
    import numpy as np
except ImportError:
    sys.exit("numpy is missing. Run:  python -m pip install numpy")

T0_C = 25.0
STEADY_C_PER_MIN = 0.2     # steady below this rate of change (warm water cooling slowly still counts)
WINDOW_S = 5.0             # average the thermistor over +-5 s around each reference reading
SLOPE_WINDOW_S = 30.0      # rate of change measured over +-30 s


def load(path):
    settings, rows, header = {}, [], None
    with open(path, newline="", encoding="utf-8", errors="replace") as f:
        for line in f:
            line = line.strip()
            if not line:
                continue
            if line.startswith("#"):
                if "settings:" in line:
                    for part in line.split("settings:")[1].split():
                        if "=" in part:
                            k, v = part.split("=", 1)
                            settings[k] = float(v)
                continue
            fields = next(csv.reader([line]))
            if header is None:
                header = fields
                continue
            if len(fields) != len(header):
                continue
            rows.append(dict(zip(header, fields)))
    return settings, rows


def num(value):
    try:
        return float(value)
    except (TypeError, ValueError):
        return math.nan


def resistance(mv, vsupply, r_fixed, ntc_on_top):
    if ntc_on_top:
        return r_fixed * (vsupply - mv) / mv
    return r_fixed * mv / (vsupply - mv)


def beta_temp(r, r0, beta):
    t0 = T0_C + 273.15
    return t0 * beta / (beta + t0 * math.log(r / r0)) - 273.15


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("files", nargs="+")
    ap.add_argument("--vsupply", type=float, help="3V3 pin in mV (default: VSUPPLY_MV from the file)")
    args = ap.parse_args()

    points, noise = [], {}
    r_fixed = r0_old = beta_old = None
    for path in args.files:
        settings, rows = load(path)
        if not rows:
            print(f"{path}: no data rows, skipped")
            continue
        vsupply = args.vsupply or settings.get("VSUPPLY_MV", 3300)
        r_fixed = settings.get("R_FIXED", 10000)
        r0_old = settings.get("R0", 10000)
        beta_old = settings.get("BETA", 4220)
        ntc_on_top = settings.get("NTC_ON_TOP", 1) == 1

        t = np.array([num(r["time_s"]) for r in rows])
        mv = np.array([num(r["mv"]) for r in rows])
        temp = np.array([num(r["temp_c"]) for r in rows])
        ok = ~np.isnan(t) & ~np.isnan(mv) & ~np.isnan(temp)

        # Noise per heater setting: sd of successive differences / sqrt(2) ignores slow drift
        for key in {(r["mode"], num(r["heater_pct"]) > 0, r["quiet"]) for r in rows}:
            sel = np.array([(r["mode"], num(r["heater_pct"]) > 0, r["quiet"]) == key for r in rows]) & ok
            if sel.sum() >= 10:
                d = np.diff(temp[sel])
                noise.setdefault(key, []).append((d.std() / math.sqrt(2), np.nanmean([num(r["mv_sd"]) for r, s in zip(rows, sel) if s]), int(sel.sum())))

        for i, r in enumerate(rows):
            if r.get("ref_new") != "1":
                continue
            ref = num(r["ref_c"])
            near = ok & (np.abs(t - t[i]) <= WINDOW_S)
            wide = ok & (np.abs(t - t[i]) <= SLOPE_WINDOW_S)
            if math.isnan(ref) or near.sum() == 0:
                continue
            mv_mean = mv[near].mean()
            slope = np.polyfit(t[wide], temp[wide], 1)[0] * 60 if wide.sum() >= 3 else math.nan  # C/min
            points.append({
                "file": path, "time": t[i], "ref": ref, "mv": mv_mean,
                "r": resistance(mv_mean, vsupply, r_fixed, ntc_on_top),
                "temp": temp[near].mean(), "slope": slope,
            })

    if not points:
        sys.exit("No reference readings found. Type  r <thermometer reading>  while logging.")

    print("\n1. REFERENCE POINTS")
    print(f"{'file':<28}{'time_s':>8}{'ref_C':>8}{'temp_C':>8}{'error':>7}{'C/min':>7}  steady")
    for p in points:
        steady = abs(p["slope"]) < STEADY_C_PER_MIN
        p["steady"] = steady
        print(f"{p['file'][-28:]:<28}{p['time']:8.0f}{p['ref']:8.2f}{p['temp']:8.2f}"
              f"{p['temp'] - p['ref']:7.2f}{p['slope']:7.2f}  {'yes' if steady else 'no'}")

    steady = [p for p in points if p["steady"] and p["r"] > 0]
    fitted = None
    print(f"\n2. CALIBRATION FIT ({len(steady)} steady points)")
    temps = sorted({round(p["ref"]) for p in steady})
    if len(steady) < 3 or max(temps) - min(temps) < 3:
        print("   Not enough: need steady points at 2 or more temperatures at least 3 C apart")
        print("   (e.g. room temperature, 30 C and 35 C).")
    else:
        # ln R = ln R0 + beta * (1/T - 1/T0), linear in 1/T
        x = np.array([1 / (p["ref"] + 273.15) - 1 / (T0_C + 273.15) for p in steady])
        y = np.array([math.log(p["r"]) for p in steady])
        beta, ln_r0 = np.polyfit(x, y, 1)
        r0 = math.exp(ln_r0)
        fitted = (r0, beta)
        err_old = np.array([beta_temp(p["r"], r0_old, beta_old) - p["ref"] for p in steady])
        err_new = np.array([beta_temp(p["r"], r0, beta) - p["ref"] for p in steady])
        print(f"   current  R0={r0_old:.0f} BETA={beta_old:.0f}: mean error {err_old.mean():+.2f} C, "
              f"worst {np.abs(err_old).max():.2f} C")
        print(f"   fitted   R0={r0:.0f} BETA={beta:.0f}: mean error {err_new.mean():+.2f} C, "
              f"worst {np.abs(err_new).max():.2f} C")
        if np.abs(err_new).max() > 0.5:
            print("   Worst error is still above 0.5 C: check the points marked above, the probe positions,")
            print("   and that VSUPPLY_MV is the measured 3V3 value.")
        print("\n   Paste into controller/Heating.cpp (and the logger, to check it):")
        print(f"     static const float R = {r_fixed:.0f}, Ro = {r0:.0f};")
        print(f"     static const float To = 25, beta = {beta:.0f};")

    print("\n3. LAG")
    moving = [p for p in points if not math.isnan(p["slope"])]
    slopes = np.array([p["slope"] for p in moving])
    if len(moving) < 6 or np.ptp(slopes) < 0.3:
        print("   Not enough: need reference points while heating and cooling (step-response run).")
    else:
        # error = offset - lag * slope  (a reading that trails reads low while heating).
        # Use the fitted calibration if there is one, so calibration error isn't counted as lag.
        if fitted:
            err = np.array([beta_temp(p["r"], *fitted) - p["ref"] for p in moving])
        else:
            err = np.array([p["temp"] - p["ref"] for p in moving])
        a = np.column_stack([np.ones_like(slopes), slopes / 60])
        (offset, k), *_ = np.linalg.lstsq(a, err, rcond=None)
        lag = -k
        print(f"   The thermistor trails the thermometer by about {lag:.0f} s "
              f"(negative = it leads), on top of a constant {offset:+.2f} C.")
        print(f"   At 0.5 C/min that lag alone reads {abs(lag) / 120:.2f} C off while heating.")

    print("\n4. NOISE (temp_C, sample to sample)")
    if not noise:
        print("   Not enough rows yet.")
    for (mode, heating, quiet), vals in sorted(noise.items()):
        sd = np.mean([v[0] for v in vals])
        mvsd = np.mean([v[1] for v in vals])
        n = sum(v[2] for v in vals)
        label = f"{mode}, heater {'on' if heating else 'off'}{', quiet' if quiet == '1' else ''}"
        print(f"   {label:<30} sd {sd:.3f} C   burst mv_sd {mvsd:5.1f} mV   ({n} rows)")
    print("   Under ~0.1 C is fine for a +-0.5 C band. If 'heater on' is much noisier than 'heater off'")
    print("   and 'quiet' brings it back down, the noise is electrical, not thermal.")


if __name__ == "__main__":
    main()
