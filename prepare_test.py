from pathlib import Path

example = Path("device.example.yaml").read_text()
start = example.index("  pc_power:")
end = example.index("wifi:")
Path("test.yaml").write_text(example[:start] + "  pc_power: !include pc-power.yaml\n\n" + example[end:])
