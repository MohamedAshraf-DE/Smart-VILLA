"""Check the north shadow handoff in a daytime --mountain --record capture."""

import argparse
from pathlib import Path

from PIL import Image, ImageStat


def brightness(folder, index):
    with Image.open(folder / f"f{index:05d}.jpg") as image:
        sample = image.convert("L").resize((160, 90))
        return ImageStat.Stat(sample).mean[0]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path)
    args = parser.parse_args()
    # Cover the exit and the approach to the first bend, before the seat cut.
    values = [brightness(args.folder, i) for i in range(185, 267)]
    jump, frame = max((abs(b - a), i) for i, (a, b) in enumerate(zip(values, values[1:]), 186))
    print(f"Peak frame mean luma change {jump:.2f}/255 at frame {frame}")
    # A camera passing a pole changes local contrast. The original shadow
    # handoff darkened nearly the entire image by 21 levels in one frame.
    if jump > 10:
        raise SystemExit("Inspect the north road shadow transition.")


if __name__ == "__main__":
    main()
