#!/usr/bin/env python3
"""Check compiled elish DTBs with fdtget; does not build or modify a tree."""
import pathlib
import subprocess
import sys

if len(sys.argv) != 2:
    raise SystemExit(f"Usage: {sys.argv[0]} /path/to/compiled/qcom-dtbs")
directory = pathlib.Path(sys.argv[1])

for panel in ("boe", "csot"):
    for sensor in ("goodix", "fpc"):
        suffix = "-fpc" if sensor == "fpc" else ""
        name = f"sm8250-xiaomi-elish-{panel}{suffix}"
        dtb = directory / (name + ".dtb")

        def get(node, prop, kind="s"):
            return subprocess.check_output(
                ["fdtget", "-t", kind, str(dtb), node, prop], text=True
            ).strip()

        def cells(node, prop):
            return [int(x) for x in get(node, prop, "u").split()]

        if get("/fingerprint", "compatible") != "goodix,gf3626":
            raise SystemExit(f"{name}: lost original Goodix node")
        if sensor == "fpc":
            assert get("/fingerprint", "status") == "disabled", name
            node = "/fingerprint-fpc"
            assert get(node, "compatible") == "xiaomi,elish-fpc-qsee", name
            assert get(node, "firmware-name") == "fpcenu", name
            rail = "/soc@0/rsc@18200000/regulators-1/ldo4"
            assert cells(rail, "regulator-min-microvolt") == [1800000], name
            assert cells(rail, "regulator-max-microvolt") == [1800000], name
            assert cells(node, "vdd-supply") == cells(rail, "phandle"), name
        else:
            node = "/fingerprint"
            assert get(node, "firmware-name") == "gfenu", name
            rail = "/soc@0/rsc@18200000/regulators-0/ldo10"
            assert cells(rail, "regulator-min-microvolt") == [3008000], name
            assert cells(node, "vdd-supply") == cells(rail, "phandle"), name
            result = subprocess.run(
                ["fdtget", str(dtb), "/fingerprint-fpc", "compatible"],
                capture_output=True,
            )
            assert result.returncode != 0, name
        # GPIO_ACTIVE_LOW = 1; IRQ_TYPE_EDGE_RISING = 1.
        assert cells(node, "reset-gpios")[1:] == [125, 1], name
        assert cells(node, "interrupts") == [23, 1], name
        print(f"{name}: {sensor}, GPIO125/23, supply and node selection PASS")
