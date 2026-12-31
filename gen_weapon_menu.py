"""Writes menu-rows.hpp from the manifest's settings. Run: python -I gen_weapon_menu.py"""
import json
import sys
from pathlib import Path

folder = Path(__file__).resolve().parent
manifest = json.loads((folder / "openrac-mod.json").read_text(encoding="utf-8"))


def c(text):
    return json.dumps(str(text))


rows = []
for s in manifest["settings"]:
    kind = s["type"]
    if kind == "bool":
        rows.append(f'    {{{c(s["key"])}, {c(s["name"])}, {c(s["group"])}, MenuKind::Switch, 0, 0, 0, {{}}, {{}}}},')
    elif kind == "float":
        rows.append(
            f'    {{{c(s["key"])}, {c(s["name"])}, {c(s["group"])}, MenuKind::Number, '
            f'{float(s["min"])!r}, {float(s["max"])!r}, {float(s["step"])!r}, {{}}, {{}}}},'
        )
    elif kind == "choice":
        values = ", ".join(c(ch["value"]) for ch in s["choices"])
        names = ", ".join(c(ch["name"]) for ch in s["choices"])
        rows.append(
            f'    {{{c(s["key"])}, {c(s["name"])}, {c(s["group"])}, MenuKind::Choice, 0, 0, 0, '
            f'{{{values}}}, {{{names}}}}},'
        )
    else:
        raise SystemExit(f"unsupported setting type {kind} for {s['key']}")

max_choices = max(len(s.get("choices", [])) for s in manifest["settings"])
out = [
    "#pragma once",
    "// Generated from openrac-mod.json by gen_weapon_menu.py: one row of the Weapon Tweaks tab per setting.",
    "#include <array>",
    "",
    "enum class MenuKind { Switch, Number, Choice };",
    "",
    f"constexpr int kMenuMaxChoices = {max_choices};",
    "",
    "struct MenuRow {",
    "    const char* key;",
    "    const char* label;",
    "    const char* group;",
    "    MenuKind kind;",
    "    double min, max, step;",
    "    std::array<const char*, kMenuMaxChoices> values;",
    "    std::array<const char*, kMenuMaxChoices> names;",
    "};",
    "",
    f"constexpr std::array<MenuRow, {len(rows)}> kMenuRows{{{{",
    *rows,
    "}};",
    "",
]
(folder / "menu-rows.hpp").write_text("\n".join(out), encoding="utf-8", newline="\n")
print("rows", len(rows), "max choices", max_choices)
