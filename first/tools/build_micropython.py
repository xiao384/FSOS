"""Build the same MicroPython port used by fsos.py for the CMake kernel."""
import argparse
import os

from kernel_build import BuildContext, IncrementalCache, SectionLog, step_micropython


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build-dir", required=True)
    parser.add_argument("--cc")
    parser.add_argument("--ar")
    args = parser.parse_args()
    ctx = BuildContext(with_python=True)
    if args.cc:
        ctx.facts.tools["cc"] = args.cc
    if args.ar:
        ctx.facts.tools["ar"] = args.ar
    ctx.mp_build_dir = os.path.abspath(args.build_dir)
    os.makedirs(ctx.mp_build_dir, exist_ok=True)
    step_micropython(ctx, SectionLog(ctx.facts),
                     IncrementalCache(ctx.mp_build_dir), ctx.mp_build_dir)


if __name__ == "__main__":
    main()
