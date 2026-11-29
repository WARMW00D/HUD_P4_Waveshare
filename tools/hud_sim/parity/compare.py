"""Compare fifteen native RGB565 frames against the original Python 0.2.58 renderer."""
import argparse
import subprocess
import tempfile
from pathlib import Path

import numpy as np
from PIL import Image

CASES = (
    "four-lane exit", "counterclockwise roundabout", "clockwise roundabout",
    "approaching roundabout", "U-turn with lights", "open doors and camera",
    "turn without lane data", "standby / no route", "end of limit / near target", "moving ACC target",
    "eight lanes and right exit", "scrolling signpost and camera", "sixteen-lane split",
    "right U-turn with amber signal", "missing telemetry and secondary sign",
)
REGIONS = ((0, 0, 467, 401), (467, 0, 847, 401), (847, 0, 1280, 401), (0, 401, 1280, 480))


def compare(executable):
    references = Path(__file__).resolve().parent / "reference"
    success = True
    with tempfile.TemporaryDirectory() as folder:
        subprocess.run([str(executable.resolve()), folder], check=True)
        for index, title in enumerate(CASES):
            raw = np.fromfile(Path(folder) / f"case{index}.rgb", dtype="<u2")
            raw = raw.astype(np.int32).reshape((480, 1280))
            frame = np.stack([(raw >> 11) << 3, ((raw >> 5) & 63) << 2, (raw & 31) << 3], axis=2)
            with Image.open(references / f"python{index}.png") as reference:
                difference = np.abs(frame - np.asarray(reference.convert("RGB"), dtype=np.int32))
            peaks = difference.max(axis=2)
            region_error = max(difference[y:Y, x:X].mean() for x, y, X, Y in REGIONS)
            mismatch = np.mean(peaks > 16)
            passed = mismatch < 0.0003 and region_error < 0.3
            success &= passed
            print(f"{title:28} exact {100*np.mean(peaks == 0):6.2f}%  "
                  f">16 {100*mismatch:.4f}%  region MAE {region_error:.3f}  "
                  f"{'PASS' if passed else 'FAIL'}")
    return success


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path, help="path to the built hud_parity executable")
    raise SystemExit(0 if compare(parser.parse_args().executable) else 1)
