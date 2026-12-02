"""Record the ENGF0001 simulator streams to JSONL files (one message per line).

Usage: python3 record.py [outdir]   (Ctrl-C to stop; files are appended to)
Needs mosquitto_sub on PATH and the UCL network or VPN.
"""
import subprocess, sys, pathlib, signal

STREAMS = ["nofaults", "single_fault", "three_faults", "variable_setpoints"]
outdir = pathlib.Path(sys.argv[1] if len(sys.argv) > 1 else "recordings")
outdir.mkdir(parents=True, exist_ok=True)

procs = []
for s in STREAMS:
    f = open(outdir / f"{s}.jsonl", "a")
    procs.append(subprocess.Popen(
        ["mosquitto_sub", "-h", "engf0001.cs.ucl.ac.uk", "-p", "1883",
         "-i", f"team13-recorder-{s}", "-k", "30",
         "-t", f"bioreactor_sim/{s}/telemetry/summary"],
        stdout=f))
print(f"Recording {', '.join(STREAMS)} to {outdir}/ (Ctrl-C to stop)")
try:
    signal.pause()
except KeyboardInterrupt:
    pass
finally:
    for p in procs:
        p.terminate()
