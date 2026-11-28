# Usage: python -I gen_ini.py <dir with <build>.txt headers> <out.ini>
# Generates the per-build sections of offsets.ini verbatim from the user's headers.
import re, sys, pathlib

WANT = [  # (ini key, namespace, name)
    ("world",            "FiveM",             "World"),
    ("replay_interface", "FiveM",             "ReplayInterface"),
    ("viewport",         "FiveM",             "Viewport"),
    ("local_ped",        "CPedFactory",       "LocalPed"),
    ("visual_pos",       "CPed",              "VisualPos"),
    ("health",           "CPed",              "Health"),
    ("max_health",       "CPed",              "MaxHealth"),
    ("player_info",      "CPed",              "PlayerInfo"),
    ("ped_interface",    "CReplayInterface",  "PedInterface"),
    ("ped_list",         "CPedInterface",     "PedList"),
    ("ped_count",        "CPedInterface",     "PedCount"),
    ("view_matrix",      "CViewport",         "ViewMatrix"),
    ("velocity",         "CPed",              "Velocity"),
    ("current_vehicle",  "CPed",              "CurrentVehicle"),
    ("handling_data",    "CVehicle",          "HandlingData"),
    ("acceleration",     "CHandlingData",     "Acceleration"),
    ("brake_force",      "CHandlingData",     "BrakeForce"),
    ("traction_curve_max","CHandlingData",    "TractionCurveMax"),
]

def parse(text):
    ns, out = [], {}
    for line in text.replace("\r", "").splitlines():
        m = re.match(r"\s*namespace\s+(\w+)", line)
        if m: ns.append(m.group(1)); continue
        if line.strip() == "}" and ns: ns.pop(); continue
        m = re.match(r"\s*constexpr\s+\w+\s+(\w+)\s*=\s*(0x[0-9A-Fa-f]+)\s*;", line)
        if m: out[(ns[-1] if ns else "", m.group(1))] = m.group(2)
    return out

src, dst = pathlib.Path(sys.argv[1]), pathlib.Path(sys.argv[2])
chunks = []
for f in sorted(src.glob("*.txt"), key=lambda p: int(p.stem)):
    d = parse(f.read_text(encoding="utf-8-sig"))
    lines = [f"[build_{f.stem}]"]
    for key, ns, name in WANT:
        v = d.get((ns, name))
        if v is None: sys.exit(f"{f.name}: missing {ns}::{name}")
        lines.append(f"{key:<17}= {v}")
    chunks.append("\n".join(lines))
dst.write_text("\n\n".join(chunks) + "\n", encoding="utf-8")
print(f"{len(chunks)} builds written")
