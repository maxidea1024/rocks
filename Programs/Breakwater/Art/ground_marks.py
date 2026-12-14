"""Rowan street decals. Generate albedo/coverage and native deferred decal materials."""

import json
import re
import subprocess
from uuid import NAMESPACE_URL, uuid5

import numpy as np
from PIL import Image, ImageDraw

# Map dimensions and wet/dry microsurface roughness.
FINISHES = {
    "Wheelwash": (2048, 1024, 0.43),
    "HoofTrail": (2048, 512, 0.66),
    "Threshing": (1024, 1024, 0.84),
    "Rainpool": (1024, 1024, 0.19),
    "Lichen": (1024, 512, 0.92),
}


def saturate(x):
    return np.clip(x, 0, 1)


def stamp(name, width, height):
    rng = np.random.default_rng(716 + list(FINISHES).index(name))

    def noise(n):
        grid = rng.normal(size=(n, n * width // height)).astype("f")
        return np.asarray(Image.fromarray(grid).resize((width, height), Image.Resampling.BICUBIC))

    y, x = np.indices((height, width), dtype="f")
    x = x / width * 2 - 1
    y = y / height * 2 - 1
    grit = rng.normal(size=x.shape).astype("f")
    coarse = noise(5) * 0.52 + noise(12) * 0.32 + noise(25) * 0.21
    detail = noise(54) * 0.27 + noise(113) * 0.18 + noise(232) * 0.14 + grit * 0.10
    soil = coarse + detail
    edge = saturate((1 - np.maximum(abs(x), abs(y))) * 8 - 0.15)
    tone = 1 + coarse * 0.14 + detail * 0.32 + grit * 0.12
    color = [67, 45, 29]
    if name == "Wheelwash":
        # 두 줄의 바퀴 자국. 압착된 가장자리와 중심의 벗겨진 진흙을 구분한다.
        track = y - 0.058 * x**2 + 0.041 * x + 0.008 * soil
        d = abs(abs(track) - 0.55 + 0.006 * np.sin(9 * x))
        rim = np.exp(-(((d - 0.044) / 0.014) ** 2))
        dirt = saturate(1 - d * 5 + soil * 0.34)
        flecks = saturate((detail - 0.48) * 5) * saturate(1.35 - d * 4)
        alpha = (dirt * 0.55 + rim * 0.37 + flecks * 0.6) * saturate(0.84 + soil * 0.59)
        tone += rim * 0.49
    elif name == "HoofTrail":
        # 두 보폭 사이에 뒷발이 겹쳐 찍힌 편자, 압착된 흙, 진행 방향의 튄 자국.
        alpha = np.zeros_like(x)
        for k in range(9):
            side = (-1) ** k
            for j in range(2):
                cx = -0.86 + k * 0.21 + j * 0.057 + rng.uniform(-0.012, 0.012)
                cy = side * 0.239 + 0.13 * np.sin(k * 0.62) + rng.uniform(-0.08, 0.08)
                a = rng.uniform(-0.17, 0.17) - side * 0.07
                u, v = (x - cx) * 4, y - cy
                p = (u * np.cos(a) + v * np.sin(a)) / 0.114 + detail * 0.13
                q = (-u * np.sin(a) + v * np.cos(a)) / 0.093 + detail * 0.11
                r = np.hypot(p, q)
                arch = saturate((0.21 - abs(r - 0.86)) * 12) * saturate((p + 0.66) * 19)
                toe = saturate((1.11 - r) * 5) * (0.34 + detail * 0.36)
                splash = saturate((2.4 - r) * 0.7) * saturate((detail - 0.54) * 4)
                alpha = np.maximum(alpha, (toe + 0.58 * arch + splash) * rng.uniform(0.62, 1.04))
        alpha *= saturate(0.86 + soil * 0.26)
        color = [55, 38, 24]
    elif name == "Rainpool":
        # 수막은 포석 무늬가 보이도록 색 농도를 제한한다.
        d = np.hypot(x, y) - coarse * 0.145 - detail * 0.074
        film = saturate((0.60 - d) * 28)
        rim = np.exp(-(((d - 0.61) / 0.053) ** 2))
        alpha = (
            0.59 * film
            + 0.21 * rim
            + saturate((0.86 - d) * 3) * saturate((detail - 0.47) * 3) * 0.28
        )
        color = [59, 54, 46]
        tone = 0.96 + soil * 0.06
    elif name == "Lichen":
        d = np.hypot(x * 0.88, y) - 0.24 * soil
        alpha = saturate((0.72 - d) * 6) * saturate(0.57 + 0.46 * detail + 0.12 * grit)
        color = [85, 88, 37]
        tone += noise(142) * 0.19
    else:
        # 곡물 가판 아래의 부스러기와 짚. 절단면과 마디에 밝은 선을 남긴다.
        stalks = Image.new("L", (width, height))
        draw = ImageDraw.Draw(stalks)
        for _ in range(1060):
            u, v = rng.normal(0.5, 0.191, 2) * width
            a = rng.uniform(-np.pi, np.pi)
            length = rng.uniform(4, 64)
            du, dv = np.cos(a) * length, np.sin(a) * length
            size = int(rng.integers(2, 6))
            draw.line([u, v, u + du, v + dv], int(rng.integers(92, 197)), size)
            draw.line([u, v, u + du * 0.84, v + dv * 0.84], int(rng.integers(177, 255)), 1)
        straw = np.asarray(stalks) / 255.0
        scatter = saturate(1 - np.hypot(x, y) + soil * 0.26)
        alpha = np.where(straw > 0, 0.84, scatter * saturate(0.24 + detail * 0.44))
        tone *= 0.58 + straw * 0.8
        color = [185, 144, 73]

    pixels = np.empty((height, width, 4), dtype=np.uint8)
    pixels[:, :, :3] = np.clip(tone[:, :, None] * np.array(color), 0, 255)
    pixels[:, :, 3] = np.rint(255 * saturate(alpha) * edge)
    return Image.fromarray(pixels)


def material(name, texture_id, roughness):
    def uid(index):
        return str(uuid5(NAMESPACE_URL, f"rocks/Breakwater/{name}/{index}"))

    def node(index, kind, **values):
        data = {"id": uid(index), "type": "Material." + kind, "typeVersion": 1}
        if values:
            data["properties"] = {"type": kind + "Properties", "value": values}
        return data

    def wire(src, output, target, pin):
        return {"from": [uid(src), output], "to": [uid(target), pin]}

    nodes = [
        node(1, "Output"),
        node(2, "SurfaceFromShadingModel", shadingModelOverride="DefaultLit"),
        node(
            3,
            "TextureSample",
            texture={"assetId": texture_id, "expectedClass": "Texture2D"},
            samplerType="Color",
            samplerSource="FromTextureAsset",
        ),
        node(4, "Constant", r=roughness),
    ]
    edges = [
        wire(2, "Result", 1, "Surface"),
        wire(3, "RGB", 2, "BaseColor"),
        wire(3, "A", 2, "Opacity"),
        wire(4, "Result", 2, "Roughness"),
    ]
    graph = {
        "id": uid(0),
        "role": "Main",
        "nodes": nodes,
        "edges": edges,
        "comments": [],
        "bookmarks": [],
    }
    return {
        "format": "rocks.material-source",
        "formatVersion": 1,
        "properties": {"traits.domain": "DeferredDecal", "traits.blendMode": "Translucent"},
        "graph": {
            "format": "rocks.graph-document",
            "formatVersion": 1,
            "domain": "Material",
            "documentFormatVersion": 1,
            "mainGraph": uid(0),
            "graphs": [graph],
        },
    }


def import_marks(commandlet, project):
    def publish(path):
        asset = "/Game/Breakwater/" + path.stem
        saved = project / "Content" / "Breakwater" / (path.stem + ".rasset")
        args = ["asset-reimport", asset] if saved.is_file() else ["asset-import", asset, str(path)]
        report = subprocess.check_output(
            [str(commandlet), *args, f"--project={project}"], cwd=project
        )
        print(report.decode("utf8"), end="")
        match = re.search(re.escape(asset) + r" ([0-9a-fA-F-]{36})", report.decode("utf8"))
        if not match:
            raise RuntimeError("Missing asset id for " + asset)
        return match.group(1)

    for name, (width, height, roughness) in FINISHES.items():
        image = project / "Sources" / ("T_" + name + ".png")
        source = project / "Sources" / ("M_" + name + ".rmaterial")
        stamp(name, width, height).save(image)
        graph = material(name, publish(image), roughness)
        source.write_text(json.dumps(graph, indent=2), encoding="utf8")
        publish(source)
