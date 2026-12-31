"""Prepare the local held models from an existing OpenRAC extraction."""

import argparse
import json
import math
import shutil
import struct
from pathlib import Path


TABLES = {"ntsc": 0x239BA0, "ntsc2": 0x239B20, "pal": 0x239BA0}
RECORD_SIZE = 0xE0


def read_json(path):
    return json.loads(path.read_text(encoding="utf-8-sig"))


def weapon_table(image, address):
    offset = struct.unpack_from("<I", image, 28)[0]
    size, count = struct.unpack_from("<HH", image, 42)
    for index in range(count):
        kind, start, virtual, _, length = struct.unpack_from("<5I", image, offset + size * index)
        if kind == 1 and virtual <= address and address + 119 * RECORD_SIZE <= virtual + length:
            start += address - virtual
            return memoryview(image)[start : start + 119 * RECORD_SIZE]
    raise ValueError("The game's weapon table was not found in the extracted executable")


def model_classes(table, settings):
    classes = set()
    for setting in settings:
        key = setting["key"]
        if not key.endswith("_model"):
            continue
        item = int(key.split("_")[1])
        if item == 10:
            classes.update((71, 6021, 6022))
            continue
        next_version = struct.unpack_from("<H", table, item * RECORD_SIZE + 0x4A)[0]
        for record in (item, next_version):
            if 0 < record < 119:
                classes.add(struct.unpack_from("<I", table, record * RECORD_SIZE + 0x14)[0])
    return sorted(classes - {0})


def copy_model(level, record, model, output):
    mesh = Path(record["mesh"])
    src = (level / mesh).resolve()
    if not src.is_relative_to(level):
        raise ValueError(f"Model path outside the extraction: {src}")
    glb = src.read_bytes()
    length = struct.unpack_from("<I", glb, 12)[0]
    description = json.loads(glb[20 : 20 + length])
    destination = output / str(model)
    for image in description.get("images", []):
        uri = image.get("uri", "")
        if not uri or uri.startswith("data:"):
            continue
        asset = (src.parent / uri).resolve()
        if not asset.is_relative_to(level) or not asset.is_file():
            raise ValueError(f"Missing model texture in {level.name}: {uri}")
        target = destination / asset.relative_to(level)
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(asset, target)
    target = destination / "mobys" / f"moby_{model}.glb"
    target.parent.mkdir(parents=True, exist_ok=True)
    target.write_bytes(glb)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("game_data", type=Path)
    parser.add_argument("mod_folder", type=Path)
    parser.add_argument("header", type=Path)
    args = parser.parse_args()
    disc_dir = args.game_data / "iso_data" / "rac2"
    disc = read_json(disc_dir / "buildinfo.json")[0]
    version = disc["version"].split("/")[-1]
    elf = disc_dir / disc["serial"]
    table = weapon_table(elf.read_bytes(), TABLES[version])
    settings = read_json(Path(__file__).with_name("openrac-mod.json"))["settings"]
    levels = []
    for path in sorted((args.game_data / "port" / version).glob("level_*/manifest.json")):
        levels.append((path.parent.resolve(), read_json(path)["classes"]["moby"]))
    if not levels:
        raise ValueError("OpenRAC's extracted level meshes were not found")
    rows = []
    missing = []
    for model in model_classes(table, settings):
        for level, records in levels:
            record = records.get(str(model), {})
            scale = record.get("scale", 0)
            if not record.get("mesh") or not math.isfinite(scale) or scale <= 0:
                continue
            try:
                copy_model(level, record, model, args.mod_folder / "held-models")
            except (FileNotFoundError, ValueError):
                continue
            rows.append(f"    {{{model}, {float(scale):.9f}f}},")
            break
        else:
            missing.append(model)
    if not rows:
        raise ValueError("None of the weapon models could be prepared")
    header = "// Generated from OpenRAC's extracted weapon models.\n#pragma once\n\n"
    header += "struct ModelScale { int model; float scale; };\n"
    header += "constexpr ModelScale modelScales[] = {\n" + "\n".join(rows) + "\n};\n"
    args.header.write_text(header, encoding="utf-8")
    print(f"Prepared {len(rows)} weapon models from {version}; unavailable classes: {missing}")


if __name__ == "__main__":
    main()
