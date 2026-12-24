#!/usr/bin/env python3
"""쿠킹한 산맥 레벨의 화면을 소스 쇼케이스의 화면과 견준다(Docs/Design/Terrain 9.7.7절).

사용: python compare_views.py <소스 화면 이름> <쿠킹 화면 이름> [<최대 평균 차이> <최대 먼 화소 비율>]
  <소스 화면 이름>은 `--showcase terrain-mountain --capture`에 준 PNG다. 나머지 두 화면은 그 이름
  뒤에 _Middle, _Ground가 붙는다. <쿠킹 화면 이름>도 같은 규칙이다. 화면마다 두 값을 찍는다.
    mean: 채널 차이(0-255)의 평균
    far:  어느 채널이든 FAR_DIFFERENCE보다 많이 다른 화소의 비율(%)
  한도를 주면 어느 화면이든 넘을 때 1로 끝난다. 크기가 다르거나 파일이 없어도 실패다.
  numpy와 Pillow가 필요하다.
"""
import os
import sys

import numpy as np
from PIL import Image

VIEWS = ("", "_Middle", "_Ground")
# 8비트 값의 차이가 이보다 크면 눈에 띄게 다른 화소로 센다.
FAR_DIFFERENCE = 24


def load(name, suffix):
    root, extension = os.path.splitext(name)
    with Image.open(root + suffix + extension) as image:
        return np.asarray(image.convert("RGB"), dtype=np.int16)


def main():
    if len(sys.argv) not in (3, 5):
        sys.exit(__doc__)

    limits = tuple(map(float, sys.argv[3:])) if len(sys.argv) == 5 else None
    passed = True
    for suffix in VIEWS:
        source, cooked = load(sys.argv[1], suffix), load(sys.argv[2], suffix)
        name = suffix[1:] or "Overview"
        if source.shape != cooked.shape:
            sys.exit(f"{name}: the pictures differ in size ({source.shape}, {cooked.shape})")

        difference = np.abs(source - cooked)
        mean = float(difference.mean())
        far = float((difference.max(axis=2) > FAR_DIFFERENCE).mean()) * 100.0
        within = limits is None or (mean <= limits[0] and far <= limits[1])
        passed &= within
        print(f"{name}: mean {mean:.3f}, far {far:.3f}%{'' if within else ' - over the limit'}")

    return 0 if passed else 1


if __name__ == "__main__":
    sys.exit(main())
