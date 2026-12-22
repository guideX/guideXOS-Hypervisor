#!/usr/bin/env python3
"""Bundle and cross-check fresh Debug and Release reference observations."""
import argparse
import hashlib
import json
from pathlib import Path


def main():
    parser = argparse.ArgumentParser()
    for name in ("debug", "release", "output"):
        parser.add_argument("--" + name, type=Path, required=True)
    args = parser.parse_args()
    fields = {
        "foundation": ("machine_code_hex", "initial_registers", "initial_cpsr", "instruction_results"),
        "banked": ("machine_code_hex", "initial", "steps", "final"),
        "exceptions": ("fixtures",), "control": ("fixtures",),
        "memory": ("boundaries", "reference_adjustments", "memory_hex"),
        "bic": ("boundaries",),
    }
    bundle = {"qualification": "fresh post-fix", "configurations": {}, "fixtures": {}}
    for name, keys in fields.items():
        observations = []
        for config in ("debug", "release"):
            path = getattr(args, config) / (name + ".json")
            raw = path.read_bytes()
            observations.append(json.loads(raw))
            bundle["configurations"].setdefault(config, {})[name] = {
                "evidence_sha256": hashlib.sha256(raw).hexdigest()}
        if any(observations[0][k] != observations[1][k] for k in keys):
            raise SystemExit(f"{name}: Debug and Release reference observations differ")
        bundle["fixtures"][name] = observations[0]
        for config in ("debug", "release"):
            bundle["configurations"][config][name]["observations_match"] = True
    for config in ("debug", "release"):
        run = json.loads((getattr(args, config) / "run.json").read_text(encoding="utf-8"))
        bundle["configurations"][config]["run"] = run
    args.output.write_text(json.dumps(bundle, indent=2) + "\n", encoding="utf-8")
    print("All six reference records agree across configurations")


if __name__ == "__main__":
    main()
