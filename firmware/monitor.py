"""Diagnostic helper for testing StickS3 USB serial reset line behavior."""
import serial
import sys
import time

if len(sys.argv) < 2:
    print("Usage: python monitor.py COMx")
    print("Example: python monitor.py COM6")
    sys.exit(2)

port = sys.argv[1]

# Each combo: (label, dtr, rts, dtr_pulse, rts_pulse)
# Pulse means briefly toggle then restore
combos = [
    # RTS-only pulse (most common: RTS -> EN)
    ("RTS low pulse (dtr=1)",      True,  True,  False, True),
    ("RTS high pulse (dtr=1)",     True,  False, False, True),
    # DTR-only pulse
    ("DTR low pulse (rts=1)",      True,  True,  True,  False),
    ("DTR high pulse (rts=1)",     False, True,  True,  False),
    # Both pulse
    ("DTR+RTS low pulse",          True,  True,  True,  True),
    ("DTR+RTS high pulse",         False, False, True,  True),
    # DTR low + RTS pulse
    ("DTR=0, RTS low pulse",       False, True,  False, True),
    ("DTR=0, RTS high pulse",      False, False, False, True),
    # DTR high + RTS pulse
    ("DTR=1, RTS low pulse",       True,  True,  False, True),
    ("DTR=1, RTS high pulse",      True,  False, False, True),
    # RTS low + DTR pulse
    ("RTS=0, DTR low pulse",       True,  False, True,  False),
    ("RTS=0, DTR high pulse",      False, False, True,  False),
]

for label, init_dtr, init_rts, do_dtr_pulse, do_rts_pulse in combos:
    try:
        ser = serial.Serial(port, 115200, timeout=0.3)
    except Exception as e:
        print(f"ERR: {e}")
        continue

    # Set initial state
    ser.dtr = init_dtr
    ser.rts = init_rts
    time.sleep(0.3)

    # Do pulses if requested
    if do_dtr_pulse:
        ser.dtr = not init_dtr
        time.sleep(0.1)
        ser.dtr = init_dtr
        time.sleep(0.3)

    if do_rts_pulse:
        ser.rts = not init_rts
        time.sleep(0.1)
        ser.rts = init_rts
        time.sleep(0.3)

    # Read any output
    lines = []
    for _ in range(10):
        line = ser.readline()
        if line:
            text = line.decode('utf-8', errors='replace').rstrip()
            if text:
                lines.append(text)

    ser.close()

    if lines:
        print(f"\n*** SUCCESS: {label} ***")
        for l in lines:
            print(f"  {l}")
        break
    else:
        print(f"  {label}: (nothing)")

print("\nDone.")
