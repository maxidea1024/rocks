#!/usr/bin/env python3
"""지형 장면의 두 벌의 화면을 견준다(Docs/Design/Terrain 9.7.7절, 16.11절).

사용: python compare_views.py [--views=<화면>,...] [--at-least=<최소 평균 차이>]
                              <기준 화면 이름> <견줄 화면 이름>
                              [<최대 평균 차이> <최대 먼 화소 비율>]
  화면 이름은 Overview 화면의 PNG다(`--showcase terrain-mountain --capture`에 준 이름 따위).
  나머지 화면은 그 이름 뒤에 _Middle, _Ground가 붙는다. --views가 없으면 세 화면을 모두 견준다.
  화면마다 두 값을 찍는다.
    mean: 채널 차이(0-255)의 평균
    far:  어느 채널이든 FAR_DIFFERENCE보다 많이 다른 화소의 비율(%)
  한도를 주면 어느 화면이든 넘을 때 1로 끝난다. --at-least는 거꾸로 두 화면이 달라야 할 때 쓰며,
  평균 차이가 그보다 작은 화면이 있으면 1로 끝난다. 크기가 다르거나 파일이 없어도 실패다.
  numpy와 Pillow가 필요하다.
"""
import os
import sys

import numpy as np
from PIL import Image

# 화면마다 파일 이름 뒤에 붙는 말이다.
VIEWS = {"Overview": "", "Middle": "_Middle", "Ground": "_Ground"}
VIEWS_OPTION = "--views="
AT_LEAST_OPTION = "--at-least="
# 8비트 값의 차이가 이보다 크면 눈에 띄게 다른 화소로 센다.
FAR_DIFFERENCE = 24


def load(name, suffix):
    root, extension = os.path.splitext(name)
    with Image.open(root + suffix + extension) as image:
        return np.asarray(image.convert("RGB"), dtype=np.int16)


def main():
    arguments = sys.argv[1:]
    names = list(VIEWS)
    least = 0.0
    while arguments and arguments[0].startswith("--"):
        option = arguments.pop(0)
        if option.startswith(VIEWS_OPTION):
            names = option[len(VIEWS_OPTION):].split(",")
        elif option.startswith(AT_LEAST_OPTION):
            least = float(option[len(AT_LEAST_OPTION):])
        else:
            sys.exit(__doc__)

    if len(arguments) not in (2, 4) or any(name not in VIEWS for name in names):
        sys.exit(__doc__)

    limits = tuple(map(float, arguments[2:])) if len(arguments) == 4 else None
    passed = True
    for name in names:
        source, cooked = load(arguments[0], VIEWS[name]), load(arguments[1], VIEWS[name])
        if source.shape != cooked.shape:
            sys.exit(f"{name}: the pictures differ in size ({source.shape}, {cooked.shape})")

        difference = np.abs(source - cooked)
        mean = float(difference.mean())
        far = float((difference.max(axis=2) > FAR_DIFFERENCE).mean()) * 100.0
        verdict = ""
        if limits is not None and (mean > limits[0] or far > limits[1]):
            verdict = " - over the limit"
        elif mean < least:
            verdict = " - almost the same"

        passed &= not verdict
        print(f"{name}: mean {mean:.3f}, far {far:.3f}%{verdict}")

    return 0 if passed else 1


if __name__ == "__main__":
    sys.exit(main())
