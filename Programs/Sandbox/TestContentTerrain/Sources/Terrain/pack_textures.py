#!/usr/bin/env python3
"""산맥 지형의 layer 텍스처를 묶는다(Docs/Design/Terrain 14.7.5절 TN5g2).

Poly Haven에서 받은 CC0 원본 네 장(색, 법선, AO·거칠기, 높이)을 layer마다 두 장으로 묶는다.
  T_Terrain<layer>_BH.png  — RGB 색(sRGB), A 높이
  T_Terrain<layer>_NRA.png — RG 법선 XY(+V 방향이 초록), B 거칠기, A 가림(선형)

사용: python -I pack_textures.py <원본 폴더> [<출력 폴더>]
  원본 폴더에 없는 파일은 Poly Haven에서 받아 넣는다. md5가 다르면 멈춘다. 같은 원본이면 픽셀이
  같다. numpy와 Pillow가 필요하다. 원본은 저장소에 넣지 않으므로 폴더는 저장소 밖에 둔다.
"""
import hashlib
import os
import site
import sys
import urllib.request

# -I는 사용자 site-packages를 빼므로 다시 넣는다.
sys.path.append(site.getusersitepackages())

import numpy as np
from PIL import Image

# (layer, Poly Haven 에셋, 색·법선·AO/거칠기·높이의 md5)
LAYERS = [
    ("Grass", "forrest_ground_01",
     {"diff": "8b85fb10bc45ac4969262edb5965133f", "nor_dx": "409b8ede6c25d27c20f9a616319ee9aa",
      "arm": "e6d08b420397de4144e872a10317c997", "disp": "99be1c0e8b6c6856f1c41e4731a24922"}),
    ("Scree", "rocky_trail",
     {"diff": "ec2633210495bda16b05b05fe2128aed", "nor_dx": "570506305dd9bd3424b81f83e182b394",
      "arm": "6a1df6eea0954ae1cf8ec3be15e6b2db", "disp": "117ca975110f58ee5b3f268d17412b5f"}),
    ("Rock", "marble_cliff_02",
     {"diff": "33cbff598c3bf8c6ff28c78f1fe2aedd", "nor_dx": "6bc5d65609aef78ebdfd832438cbc6ba",
      "arm": "379685ea9b80c0ceeec2a76095b5f0f2", "disp": "c5c15b41ebb05cc501010cc4c84f997f"}),
    ("Snow", "snow_02",
     {"diff": "7fd13580f5e8e4c7b7ca7eb02b5e0c1b", "nor_dx": "4e3122971e1c85a2a227af754006d0d7",
      "arm": "4dc88ca22b319dc7ac5e1ae139be8ce8", "disp": "ac190f15723eb0850917e8812b7a6808"}),
]

DOWNLOAD_URL = "https://dl.polyhaven.org/file/ph-assets/Textures/png/1k/{asset}/{file}"
DOWNLOAD_TIMEOUT_SECONDS = 120
# 기본 User-Agent는 서버가 거절한다.
DOWNLOAD_HEADERS = {"User-Agent": "Mozilla/5.0"}

# 높이를 펴는 백분위다. 몇 안 되는 튀는 값이 범위를 정하지 않게 한다.
LOW_PERCENTILE = 1.0
HIGH_PERCENTILE = 99.0
MAX_BYTE = 255.0
# 법선 texel의 0이다. 셰이더가 푸는 식(값 × 2 − 1)의 0과 같다.
NORMAL_CENTER = 127.5


def original(source, asset, name, md5):
    """원본 파일의 경로다. 없으면 받고, md5가 다르면 멈춘다(받은 것이 다르면 저장하지 않는다)."""
    file_name = f"{asset}_{name}_1k.png"
    path = os.path.join(source, file_name)
    downloaded = not os.path.exists(path)
    if downloaded:
        request = urllib.request.Request(DOWNLOAD_URL.format(asset=asset, file=file_name),
                                         headers=DOWNLOAD_HEADERS)
        with urllib.request.urlopen(request, timeout=DOWNLOAD_TIMEOUT_SECONDS) as response:
            data = response.read()
    else:
        with open(path, "rb") as file:
            data = file.read()

    digest = hashlib.md5(data).hexdigest()
    if digest != md5:
        raise SystemExit(f"{file_name}: md5 {digest}, expected {md5}")

    if downloaded:
        os.makedirs(source, exist_ok=True)
        with open(path, "wb") as file:
            file.write(data)
    return path


def load(source, asset, name, md5):
    path = original(source, asset, name, md5)
    pixels = np.asarray(Image.open(path)).astype(np.float64)
    return pixels.reshape(pixels.shape[0], pixels.shape[1], -1)


def to_byte(values):
    return np.clip(np.floor(values + 0.5), 0.0, MAX_BYTE).astype(np.uint8)


def stretched_height(height):
    low, high = np.percentile(height, [LOW_PERCENTILE, HIGH_PERCENTILE])
    return np.clip((height - low) / (high - low), 0.0, 1.0) * MAX_BYTE


def level_normal(normal):
    """법선 XY에서 평균 기울기를 뺀다. 이어 붙는 높이 무늬의 평균 기울기는 0이어야 하고, 남으면
    넓은 땅 전체가 한쪽으로 기운 것처럼 밝아진다(사진 측량 원본에는 이 기울기가 남아 있다)."""
    xy = normal[:, :, :2] / NORMAL_CENTER - 1.0
    z = np.sqrt(np.maximum(1.0 - np.sum(xy * xy, axis=2), 1e-4))
    slope = xy / z[:, :, None]
    slope = slope - slope.mean(axis=(0, 1))
    unit = slope / np.sqrt(1.0 + np.sum(slope * slope, axis=2))[:, :, None]
    return (unit + 1.0) * NORMAL_CENTER


def save(pixels, path):
    Image.fromarray(pixels).save(path, optimize=True)
    print(os.path.basename(path), os.path.getsize(path), hashlib.md5(pixels.tobytes()).hexdigest())


def main():
    if len(sys.argv) < 2:
        raise SystemExit(__doc__)
    source = sys.argv[1]
    output = sys.argv[2] if len(sys.argv) > 2 else os.path.dirname(os.path.abspath(__file__))
    for layer, asset, md5 in LAYERS:
        color = load(source, asset, "diff", md5["diff"])[:, :, :3]
        normal = load(source, asset, "nor_dx", md5["nor_dx"])
        occlusion_roughness = load(source, asset, "arm", md5["arm"])
        height = load(source, asset, "disp", md5["disp"])[:, :, 0]
        save(to_byte(np.dstack([color, stretched_height(height)])),
             os.path.join(output, f"T_Terrain{layer}_BH.png"))
        save(to_byte(np.dstack([level_normal(normal), occlusion_roughness[:, :, 1],
                                occlusion_roughness[:, :, 0]])),
             os.path.join(output, f"T_Terrain{layer}_NRA.png"))


if __name__ == "__main__":
    main()
