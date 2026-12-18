#!/usr/bin/env python3
"""Authenticate ARM32-4 isolated shared outcomes against both prior records."""
import json
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def normalized(result):
    if result is None:
        return None
    return {"exit": result["exit"], "assertions": [
        line.replace("\\", "/").replace(ROOT.as_posix() + "/", "")
        for line in result["assertions"]]}


def main():
    previous = json.loads((ROOT / "docs/arm32/ARM32-3-shared-comparison.json").read_text(encoding="utf-8"))
    report, failed = {}, False
    for config in ("debug", "release"):
        path = ROOT / f"build-arm32-{config}/arm32-4-shared-final/results.json"
        current = json.loads(path.read_text(encoding="utf-8"))
        old = {r["test"]: r["candidate"] for r in previous[config]["results"]}
        rows = current["results"]
        differences = [r["test"] for r in rows
                       if normalized(r["baseline"]) != normalized(r["candidate"])
                       or normalized(old.get(r["test"])) != normalized(r["candidate"])]
        missing = sorted(set(old) - {r["test"] for r in rows})
        passed = sum(r["candidate"]["exit"] == 0 for r in rows)
        report[config] = {"baseline": current["baseline"], "subtests": len(rows),
                          "passed": passed, "failed": len(rows)-passed,
                          "differences": differences, "missing": missing, "results": rows}
        failed |= len(rows) != 92 or bool(differences or missing)
        print(f"{config}: {len(rows)} tests, {passed} passed, {len(differences)} differences")
    (ROOT / "docs/arm32/ARM32-4-shared-comparison.json").write_text(
        json.dumps(report, indent=2) + "\n", encoding="utf-8")
    return int(failed)


if __name__ == "__main__":
    raise SystemExit(main())
