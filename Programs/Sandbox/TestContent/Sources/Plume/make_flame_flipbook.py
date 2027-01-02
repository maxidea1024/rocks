"""불 장면(Docs/Design/Plume 10.22.2절)의 불꽃 flipbook 텍스처를 만든다.

8 × 8칸(64 프레임), 칸마다 128 px, 전체 1024 × 1024 회색 한 채널 PNG다. 한 칸은 불꽃 혀 하나가
태어나 위로 솟고 끝이 찢어지며 사라지는 한 순간이다(SubUV Animation Linear — 수명에 따라
0번 칸부터 63번 칸까지). 밝기는 흰색에서 검정까지의 회색이다(입자 색이 물들인다 — 임포트는
Grayscale, 선형). 남의 에셋을 쓰지 않고 값 잡음(value noise)으로만 만든다. 같은 시드면 같은 byte다.

사용: python -X utf8 make_flame_flipbook.py [출력 PNG] [--sheet 미리보기 PNG]
"""
import sys

import numpy as np
from PIL import Image

COLUMNS = 8
ROWS = 8
CELL = 128
SEED = 20270102


def lattice(seed, shape):
    return np.random.default_rng(seed).random(shape, dtype=np.float64)


def value_noise(table, x, y):
    # 격자 값을 smoothstep으로 잇는다. table은 주기 격자(가로·세로 모두 감싼다)다.
    h, w = table.shape
    x0 = np.floor(x).astype(np.int64)
    y0 = np.floor(y).astype(np.int64)
    fx = x - x0
    fy = y - y0
    fx = fx * fx * (3.0 - 2.0 * fx)
    fy = fy * fy * (3.0 - 2.0 * fy)
    x0 %= w
    y0 %= h
    x1 = (x0 + 1) % w
    y1 = (y0 + 1) % h
    a = table[y0, x0]
    b = table[y0, x1]
    c = table[y1, x0]
    d = table[y1, x1]
    return (a * (1 - fx) + b * fx) * (1 - fy) + (c * (1 - fx) + d * fx) * fy


def fbm(tables, x, y):
    total = np.zeros_like(x)
    amplitude = 0.5
    scale = 1.0
    norm = 0.0
    for table in tables:
        total += amplitude * value_noise(table, x * scale, y * scale)
        norm += amplitude
        amplitude *= 0.5
        scale *= 2.0
    return total / norm


def smoothstep(e0, e1, x):
    t = np.clip((x - e0) / (e1 - e0), 0.0, 1.0)
    return t * t * (3.0 - 2.0 * t)


def frame(tables, warp_tables, t):
    # 칸 좌표: u는 가로 −1..1, v는 아래 0에서 위 1.
    pixels = (np.arange(CELL) + 0.5) / CELL
    u = np.broadcast_to(pixels[None, :] * 2.0 - 1.0, (CELL, CELL))
    v = np.broadcast_to(1.0 - pixels[:, None], (CELL, CELL))

    # 잡음은 위로 흐른다(시간 t에 따라 y가 내려감 — 불길이 솟는 결). 위쪽일수록 좌우로 흔든다.
    rise = t * 4.0
    sway = fbm(warp_tables, u * 1.2 + 7.0, v * 1.8 - rise) - 0.5
    x = u + sway * 0.8 * np.clip(v - 0.1, 0.0, 1.0)

    # 눈물방울: 중심 높이 c 아래는 둥글고 위는 꼭대기 h로 뾰족하다. 나이에 따라 키가 자랐다가
    # 줄고 폭도 준다.
    grow = min(1.0, t / 0.3)
    h = 0.62 + 0.33 * grow - 0.45 * max(0.0, t - 0.3) / 0.7
    c = 0.26
    radius = 0.6 - 0.22 * t
    below = radius * np.sqrt(np.clip(1.0 - ((c - v) / (c - 0.02)) ** 2, 0.0, 1.0))
    above = radius * np.power(np.clip(1.0 - (v - c) / max(h - c, 1e-3), 0.0, 1.0), 1.25)
    width = np.where(v < c, below, above)
    d = np.abs(x) / np.maximum(width, 1e-4)

    # 테두리를 잡음으로 깎아 혀를 만든다: 위로 갈수록 세게 깎는다. 속은 깎지 않는다.
    detail = fbm(tables, x * 3.4 + 3.0, v * 4.2 - rise * 1.5) - 0.5
    carve = 0.7 + 2.0 * np.clip((v - c) / max(h - c, 1e-3), 0.0, 1.0)
    e = d + detail * carve
    intensity = 1.0 - smoothstep(0.25, 1.0, e)
    intensity = np.where(width > 1e-4, intensity, 0.0)

    # 속이 더 밝다(가산이라 겹친 곳이 흰빛에 가까워진다). 마지막 30%에서 사라진다.
    intensity = np.power(np.clip(intensity, 0.0, 1.0), 1.4)
    # 속에도 흐르는 결을 둔다(고르게 꽉 찬 덩어리가 되지 않게).
    streak = fbm(tables, x * 5.0 + 11.0, v * 6.0 - rise * 2.0)
    intensity *= 0.7 + 0.6 * streak
    intensity *= 1.0 - smoothstep(0.7, 1.0, t)
    return np.clip(intensity, 0.0, 1.0)


def build():
    tables = [lattice(SEED + i, (32, 32)) for i in range(5)]
    warp_tables = [lattice(SEED + 100 + i, (32, 32)) for i in range(4)]
    sheet = np.zeros((ROWS * CELL, COLUMNS * CELL), dtype=np.float64)
    count = COLUMNS * ROWS
    for index in range(count):
        t = index / (count - 1)
        row, column = divmod(index, COLUMNS)
        sheet[row * CELL:(row + 1) * CELL, column * CELL:(column + 1) * CELL] = frame(
            tables, warp_tables, t)
    gray = np.round(sheet * 255.0).astype(np.uint8)
    return Image.fromarray(gray, "L")


def main(argv):
    output = "T_FlameFlipbook.png"
    preview = None
    args = list(argv)
    if "--sheet" in args:
        at = args.index("--sheet")
        preview = args[at + 1]
        del args[at:at + 2]
    if args:
        output = args[0]
    image = build()
    image.save(output, optimize=True)
    if preview:
        # 어두운 바탕에 주황으로 물들인 미리보기(사람이 보기 위한 것 — 임포트하지 않는다).
        a = np.asarray(image, dtype=np.float64)[..., None] / 255.0
        tint = np.array([1.0, 0.5, 0.12])
        colored = np.clip(a * tint * 1.6 + np.power(a, 3.0) * 0.6, 0.0, 1.0)
        base = np.array([0.03, 0.025, 0.04])
        shown = base * (1.0 - a) + colored
        Image.fromarray(np.round(np.clip(shown, 0, 1) * 255).astype(np.uint8), "RGB").save(preview)


if __name__ == "__main__":
    main(sys.argv[1:])
