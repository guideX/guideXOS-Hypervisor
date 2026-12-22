#!/usr/bin/env python3
"""Compare fresh isolated results against the authenticated ARM32-4 record."""
import argparse
import json
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
BASELINE = "eaef27157d3244ec5b68a5041b0c52f2abadc9de"


def normalize(result):
    return {"exit": result["exit"], "assertions": [
        line.replace("\\", "/").replace(ROOT.as_posix() + "/", "")
        for line in result["assertions"]]}


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--debug", type=Path, required=True)
    parser.add_argument("--release", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    prior = json.loads((ROOT / "docs/arm32/ARM32-4-shared-comparison.json").read_text(encoding="utf-8"))
    report, failed = {}, False
    for config in ("debug", "release"):
        current = json.loads(getattr(args, config).read_text(encoding="utf-8"))
        previous = {r["test"]: normalize(r["candidate"]) for r in prior[config]["results"]}
        rows = current["results"]
        names = {r["test"] for r in rows}
        differences = [r["test"] for r in rows
                       if normalize(r["baseline"]) != normalize(r["candidate"])
                       or previous.get(r["test"]) != normalize(r["candidate"])]
        missing = sorted(set(previous) - names)
        passed = sum(r["candidate"]["exit"] == 0 for r in rows)
        valid = (current["baseline"] == BASELINE and len(rows) == len(names) == len(previous) == 92
                 and not differences and not missing)
        failed |= not valid
        report[config] = {"baseline": current["baseline"], "subtests": len(rows), "passed": passed,
                          "failed": len(rows)-passed, "differences": differences, "missing": missing,
                          "authenticated_match": valid, "results": rows}
        print(f"{config}: {passed}/{len(rows)} passed, {len(differences)} differences, {len(missing)} missing")
    args.output.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    return int(failed)


if __name__ == "__main__":
    raise SystemExit(main())
