"""Save the thermistor logger's output to a CSV file and send it commands.

Usage:
    python log_thermistor.py COM5              port from Arduino IDE > Tools > Port
    python log_thermistor.py COM5 run1.csv     choose the file name

Needs pyserial:  python -m pip install pyserial
Close the Arduino IDE Serial Monitor first: only one program can use the port.

Type commands (r 31.2, h 30, s 30, off, p 200, quiet on, ?) and press Enter;
they go straight to the board. Ctrl+C stops and saves.

The file gets a pc_time column in front of the board's columns. Lines starting
with # (references typed, cutoffs, faults) are kept, so read it with
pandas.read_csv(path, comment="#").
"""
import datetime
import pathlib
import sys
import threading

try:
    import serial
except ImportError:
    sys.exit("pyserial is missing. Run:  python -m pip install pyserial")

if len(sys.argv) < 2:
    sys.exit(__doc__)

port = sys.argv[1]
default_name = datetime.datetime.now().strftime("thermistor_%Y%m%d_%H%M%S.csv")
out = pathlib.Path(sys.argv[2] if len(sys.argv) > 2 else default_name)

try:
    link = serial.Serial(port, 115200, timeout=1)
except serial.SerialException as e:
    sys.exit(f"Can't open {port}: {e}\nIs the Serial Monitor still open, or is the port wrong?")


def forward_keyboard():
    while True:
        try:
            line = input()
        except (EOFError, KeyboardInterrupt):
            return
        link.write((line.strip() + "\n").encode())


threading.Thread(target=forward_keyboard, daemon=True).start()
link.write(b"hdr\n")  # the board prints its header at boot, which we may have missed

rows = 0
header_written = False
print(f"Logging {port} to {out.resolve()}  (Ctrl+C to stop)")
with out.open("w", newline="") as f:
    try:
        while True:
            line = link.readline().decode(errors="replace").strip()
            if not line:
                continue
            print(line)
            if line.startswith("#"):
                f.write(line + "\n")
            elif line.startswith("time_s,"):
                if not header_written:  # the header can arrive twice (boot and hdr)
                    f.write("pc_time," + line + "\n")
                    header_written = True
            elif header_written:
                now = datetime.datetime.now().isoformat(timespec="milliseconds")
                f.write(f"{now},{line}\n")
                rows += 1
            f.flush()
    except KeyboardInterrupt:
        pass
    finally:
        link.close()

print(f"\nSaved {rows} rows to {out.resolve()}")
