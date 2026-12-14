"""Download Poly Haven CC0 source maps for the Citadel demo. https://polyhaven.com/license"""

import hashlib
import json
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from urllib.request import Request, urlopen

TARGET = Path(__file__).resolve().parents[1] / "Station" / "Sources" / "Rowan"
SETS = {
    "brown_mud_leaves_01": "2k",
    "cobblestone_floor_07": "2k",
    "weathered_brown_planks": "1k",
    "rough_plaster_brick_02": "1k",
    "clay_roof_tiles_02": "1k",
    "reed_roof_04": "1k",
    "wood_peeling_paint_weathered": "1k",
    "worn_cracked_plaster": "1k",
    "old_stone_wall_02": "2k",
    "stone_wall_02": "2k",
    "mossy_stone_wall": "2k",
    "castle_brick_02_white": "2k",
    "roof_slates_02": "1k",
    "red_slate_roof_tiles_01": "1k",
    "medieval_wood": "1k",
    "rough_plaster_03": "1k",
    "rock_face_03": "2k",
    "grass_ground": "2k",
    "grassy_cobblestone": "2k",
    "aerial_grass_rock": "1k",
}


HEIGHTS = {
    "brown_mud_leaves_01",
    "cobblestone_floor_07",
    "grass_ground",
    "grassy_cobblestone",
    "old_stone_wall_02",
    "stone_wall_02",
    "mossy_stone_wall",
    "castle_brick_02_white",
    "weathered_brown_planks",
    "rough_plaster_brick_02",
    "rock_face_03",
    "roof_slates_02",
}


def fetch(url):
    req = Request(url, headers={"User-Agent": "Rocks-Breakwater-local/1.0"})
    with urlopen(req, timeout=90) as response:
        return response.read()


SCANS = ("rock_moss_set_01", "rock_moss_set_02", "rock_face_01", "coastal_cliff_02")


def scan(asset, meta):
    resolution = (
        "4k" if asset in ("coastal_cliff_02", "rock_face_01") else "2k" if asset in SCANS else "1k"
    )
    src = meta["gltf"][resolution]["gltf"]
    root = TARGET / asset
    root.mkdir(exist_ok=True)
    for name, item in [(asset + ".gltf", src), *src["include"].items()]:
        path = (root / name).resolve()
        if not path.is_relative_to(root.resolve()):
            raise ValueError(name)
        path.parent.mkdir(exist_ok=True, parents=True)
        if path.is_file() and hashlib.md5(path.read_bytes()).hexdigest() == item["md5"]:
            continue
        data = fetch(item["url"])
        if hashlib.md5(data).hexdigest() != item["md5"]:
            raise ValueError(name)
        path.write_bytes(data)


def download(asset):
    meta = json.loads(fetch("https://api.polyhaven.com/files/" + asset))
    if asset in ("tree_small_02", "grass_bermuda_01"):
        scan(asset, meta)
    if asset in SCANS:
        return scan(asset, meta)
    if asset == "fir_tree_01":
        items = {k: meta[k]["1k"]["jpg"] for k in ("twig_diff", "twig_alpha")}
    elif asset == "tree_small_02":
        items = {k: meta[k]["1k"]["jpg"] for k in ("leaves_diff", "leaves_alpha", "leaves_nor_gl")}
    elif asset in ("shrub_02", "grass_bermuda_01"):
        items = {k: meta[k]["1k"]["jpg"] for k in ("Diffuse", "Alpha", "nor_gl")}
    elif asset == "alps_field":
        items = {"sky": meta["hdri"]["4k"]["hdr"]}
    else:
        items = {k: meta[k][SETS[asset]]["jpg"] for k in ("Diffuse", "Rough", "nor_gl")}
    if asset in HEIGHTS:
        items["Displacement"] = meta["Displacement"][SETS[asset]]["jpg"]
    for key, src in items.items():
        ext = Path(src["url"]).suffix
        path = TARGET / (asset + "_" + key + ext)
        if path.is_file() and hashlib.md5(path.read_bytes()).hexdigest() == src["md5"]:
            continue
        data = fetch(src["url"])
        if len(data) != src["size"] or hashlib.md5(data).hexdigest() != src["md5"]:
            raise ValueError(path)
        path.write_bytes(data)
    print(asset, flush=True)


if __name__ == "__main__":
    TARGET.mkdir(exist_ok=True, parents=True)
    with ThreadPoolExecutor(max_workers=4) as pool:
        list(
            pool.map(
                download,
                [
                    *SCANS,
                    *SETS,
                    "fir_tree_01",
                    "shrub_02",
                    "tree_small_02",
                    "grass_bermuda_01",
                    "alps_field",
                ],
            )
        )
