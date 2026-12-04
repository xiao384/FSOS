"""Retired entry point; embedded MicroPython is no longer part of FSOS builds."""
import sys


def main():
    print("MicroPython delivery builds have been removed. Historical sources are retained only.",
          file=sys.stderr)
    return 5


if __name__ == "__main__":
    raise SystemExit(main())
