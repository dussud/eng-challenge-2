"""Combine the dashboard recordings in data/*.jsonl into one cleaned JSON file.

Usage: python tools/clean_data.py [data_dir] [output_file]
Default: data/  ->  data/bioreactor_dataset.json

Each sample keeps the recorder's nested layout (temperature_C.mean, pH.mean, rpm.mean,
setpoints.*, actuators_avg.*, faults.last_active), so anomaly-detection/tools/analyse.py's
feature functions work on it unchanged. Added per sample: recording, t_s, label, issues,
transient, temperature_C.corrected, firmware.

What "cleaning" does:
  - drops rows where the gateway sent nothing for the controller readings (all null)
  - moves free-text notes typed in the dashboard's label box out of faults.last_active
    (it was used for notes, not injected faults)
  - marks real problems seen in the data in `issues` (and faults.last_active), by rule:
      ph_probe_disconnected    pH missing
      ph_reading_implausible   pH < 3.5: the only reagents are pH 4 and pH 10 solutions
      stirring_stall           setpoint > 0, rpm < 20% of it for 3+ rows, motor >= 60%
      acid_pump_unwired        firmware sent the acid pump to D6, but the pump is on D4
      ph_dosing_stopped        pH more than 0.5 from its setpoint, no pump on for 60+ s
  - marks `transient` for 30 s after any setpoint change or recording gap, and for 15 s
    after a stirring setpoint change, so steady-state training can skip them
  - label = "normal" when there are no issues, else "issue"
"""
import json, sys, pathlib
from datetime import datetime, timezone

DATA = pathlib.Path(sys.argv[1] if len(sys.argv) > 1 else "data")
OUT = pathlib.Path(sys.argv[2] if len(sys.argv) > 2 else DATA / "bioreactor_dataset.json")

# Firmware history (UTC, from git log on 2026-12-09). Each recording starts after one of these.
FIRMWARE = [
    ("2026-12-09T10:42:16Z", {"acid_pump_pin": "D6", "ph_dose": "1 s every 16 s", "temperature": "linear"}),
    ("2026-12-09T15:29:44Z", {"acid_pump_pin": "D4", "ph_dose": "1 s every 16 s", "temperature": "linear"}),
    ("2026-12-09T16:00:00Z", {"acid_pump_pin": "D4", "ph_dose": "0.3 s every 30 s", "temperature": "linear"}),
    ("2026-12-09T16:06:41Z", {"acid_pump_pin": "D4", "ph_dose": "0.3 s every 30 s", "temperature": "corrected"}),
]

# Heating team's offset correction (controller/Heating.cpp), continued linearly outside 25-35 C
A, B, C = 0.020473, 1.258587, 31.896852
def correct(tl):
    if tl is None:
        return None
    xc = min(max(tl, 25.0), 35.0) - 30.0
    return round(A * xc * xc + B * xc + C + (2 * A * xc + B) * (tl - (xc + 30.0)), 2)

def parse_ts(s):
    return datetime.fromisoformat(s.replace("Z", "+00:00"))

def firmware_at(t):
    fw = None
    for start, info in FIRMWARE:
        if parse_ts(start) <= t:
            fw = info
    return fw

def clean(name, rows):
    rows = [r for r in rows if any(r[k]["mean"] is not None for k in ("pH", "rpm"))
            or any(v is not None for v in r["actuators_avg"].values())]
    t0 = parse_ts(rows[0]["ts"])
    fw = firmware_at(t0)
    out, notes = [], set()
    last_change, stall_run = -1e9, 0
    last_rpm_change = -1e9
    last_dose = 0.0
    prev = None
    for r in rows:
        t = (parse_ts(r["ts"]) - t0).total_seconds()
        if prev is not None:
            if r["setpoints"] != prev["setpoints"] or t - prev["t_s"] > 3:
                last_change = t
            if r["setpoints"]["rpm"] != prev["setpoints"]["rpm"]:
                last_rpm_change = t
        note = r.get("label")
        if note and note != "normal":
            notes.add(note)

        ph, rpm, sp_rpm = r["pH"]["mean"], r["rpm"]["mean"], r["setpoints"]["rpm"]
        motor = r["actuators_avg"]["motor_pwm"]
        issues = []
        if ph is None:
            issues.append("ph_probe_disconnected")
        elif ph < 3.5:
            issues.append("ph_reading_implausible")
        stalled = (sp_rpm or 0) > 0 and rpm is not None and rpm < 0.2 * sp_rpm and (motor or 0) >= 60
        stall_run = stall_run + 1 if stalled else 0
        if stall_run >= 3:
            issues.append("stirring_stall")
        act = r["actuators_avg"]
        if (act["acid_pwm"] or 0) > 0 or (act["base_pwm"] or 0) > 0:
            last_dose = t
        if ph is not None and abs(ph - r["setpoints"]["pH"]) > 0.5 and t - last_dose >= 60:
            issues.append("ph_dosing_stopped")
        if fw["acid_pump_pin"] == "D6":
            issues.append("acid_pump_unwired")

        sample = {
            "recording": name,
            "ts": r["ts"],
            "t_s": round(t, 1),
            "temperature_C": {"mean": r["temperature_C"]["mean"],
                              "corrected": r["temperature_C"]["mean"] if fw["temperature"] == "corrected"
                              else correct(r["temperature_C"]["mean"])},
            "pH": {"mean": ph},
            "rpm": {"mean": rpm},
            "setpoints": r["setpoints"],
            "actuators_avg": r["actuators_avg"],
            "faults": {"last_active": issues},
            "label": "issue" if issues else "normal",
            "issues": issues,
            "transient": t - last_change < 30 or t - last_rpm_change < 15,
        }
        out.append(sample)
        prev = sample
    # back-fill the first two rows of each stall run
    for i, s in enumerate(out):
        if "stirring_stall" in s["issues"]:
            for j in (i - 1, i - 2):
                if j >= 0 and "stirring_stall" not in out[j]["issues"] and \
                        out[j]["rpm"]["mean"] is not None and out[j]["rpm"]["mean"] < 0.2 * (out[j]["setpoints"]["rpm"] or 1):
                    out[j]["issues"].append("stirring_stall")
                    out[j]["label"] = "issue"
    meta = {
        "recording": name,
        "file": f"{name}.jsonl",
        "start": rows[0]["ts"],
        "end": rows[-1]["ts"],
        "samples": len(out),
        "dropped_rows": None,
        "firmware": fw,
        "dashboard_notes": sorted(notes),
    }
    return meta, out

def main():
    recordings, samples = [], []
    for path in sorted(DATA.glob("*.jsonl")):
        raw = [json.loads(l) for l in path.read_text().splitlines() if l.startswith("{")]
        if not raw:
            continue
        meta, rows = clean(path.stem, raw)
        meta["dropped_rows"] = len(raw) - len(rows)
        recordings.append(meta)
        samples.extend(rows)
    recordings.sort(key=lambda m: m["start"])
    samples.sort(key=lambda s: s["ts"])
    dataset = {
        "description": "Team 13 bioreactor, real hardware recordings from the Node-RED recorder "
                       "(one sample every 2 s, actuator values are % on-time over those 2 s). "
                       "See tools/clean_data.py for the cleaning rules.",
        "generated": datetime.now(timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ"),
        "fields": {
            "temperature_C.mean": "temperature as the controller read it at the time",
            "temperature_C.corrected": "same reading with the heating team's offset correction, "
                                       "so all recordings are on one scale",
            "pH.mean": "pH reading (PH_SLOPE 14.899, PH_OFFSET -23.663)",
            "rpm.mean": "stirrer speed from the Hall sensor",
            "setpoints": "targets sent from the dashboard",
            "actuators_avg": "heater, motor, acid pump and alkali (base) pump, % on-time",
            "label": "normal | issue",
            "issues": "list of problems found by rule (see tools/clean_data.py)",
            "faults.last_active": "same as issues, so analyse.py counts these rows as fault-active",
            "transient": "true just after a setpoint change or a gap: exclude for steady-state baselines",
        },
        "known_problems": [
            "The pH reading falls about 0.8 pH/min while the heater is on and rises about 0.5 "
            "pH/min when it is off (working3), with no dosing. That is electrical interference "
            "from the heater on the pH probe, not real pH change.",
            "working3: the alkali pump dosed 10 times without the pH reading improving, so the "
            "controller's STUCK lock stopped dosing after about 550 s; no dosing after that.",
            "working1: the pH probe was not connected, and the stirrer stalled from about 203 s "
            "(motor up to 100%, 0 rpm) to the end.",
            "first_recording: acid pump commands went to D6 but the pump is wired to D4.",
            "working2: 1 s doses were far too large, so the pH swung between about 2 and 7.5.",
        ],
        "recordings": recordings,
        "summary": {
            "samples": len(samples),
            "normal": sum(s["label"] == "normal" for s in samples),
            "normal_steady": sum(s["label"] == "normal" and not s["transient"] for s in samples),
            "issue": sum(s["label"] == "issue" for s in samples),
            "by_issue": {k: sum(k in s["issues"] for s in samples)
                         for k in sorted({i for s in samples for i in s["issues"]})},
        },
        "samples": samples,
    }
    OUT.write_text(json.dumps(dataset, indent=1))
    print(f"wrote {OUT}: {len(samples)} samples from {len(recordings)} recordings")
    print(json.dumps(dataset["summary"], indent=1))

if __name__ == "__main__":
    main()
