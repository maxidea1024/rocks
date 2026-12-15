#!/usr/bin/env python3
# 원천 모드 머티리얼 공급 끝 시험(Docs/Design/MaterialSystem 11.6절 MDS-4 세부 확인 절차)이다.
#
# TestContent의 작업 복사본(out/MaterialSourceCheck/TestContent — 빈 쿠킹 루트)을 만들고,
# SandboxSource 원천 모드(RocksStrata STD217)로 M_CarPaint 전시물을 공급이 가라앉은 뒤 찍는다(실행 A). 복사본의 M_CarPaint 바탕색
# 상수 둘(바탕·flake)의 R·G를 바꿔 asset-reimport로 다시 저장하고(빨강 → 초록), 다시 시작해 찍는다
# (실행 B). 원본 TestContent는 바꾸지 않는다. 캡처는 사람이 아니라 머티리얼 세션이 직접 본다 —
# 이 스크립트는 실행·로그 요약·캡처 경로만 낸다.
#
# 사용: python Programs/Sandbox/TestContent/Sources/Showcase/check_source_mode.py
#       [--sandbox <SandboxSource.exe>] [--commandlet <RocksCommandlet.exe>] [--frames <상한>]
# 필요: Python 3.10+, SandboxSource·RocksCommandlet 비출시 빌드.
# 종료: 두 실행과 다시 저장이 모두 0이면 0, 아니면 1.

import argparse
import json
import os
import shutil
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.normpath(os.path.join(HERE, "..", "..", "..", "..", ".."))
PROJECT = os.path.join(REPO, "Programs", "Sandbox", "TestContent")
WORK = os.path.join(REPO, "out", "MaterialSourceCheck")
COPY = os.path.join(WORK, "TestContent")

# 복사본에 넣는 것이다(Saved·Intermediate는 빼서 빈 쿠킹 루트로 시작한다).
COPIED_DIRECTORIES = ("Config", "Content", os.path.join("Sources", "Showcase"))
PROJECT_FILE = "SandboxTestContent.rocksproject"

CAR_PAINT_PATH = "/Game/Showcase/Materials/M_CarPaint"
CAR_PAINT_SOURCE = os.path.join("Sources", "Showcase", "Materials", "M_CarPaint.rmaterial")
# M_CarPaint 바탕색 lerp의 Constant3 수다(바탕·flake — make_showcase.py).
CAR_PAINT_CONSTANTS = 2

# 가라앉은 뒤 찍을 프레임 수다 — 쿠킹 쇼케이스 시험(CheckMaterialShowcase)이 300 프레임 실행의
# 299번째 프레임에 찍는 것과 같다(노출이 같은 수만큼 적응한다).
CAPTURE_AFTER_SUPPLY = 299
# 프레임 상한(가라앉지 않으면 SandboxSource가 Error와 종료 1)이다. 창 프레임 간격(약 16 ms)으로 10분쯤이다.
DEFAULT_FRAME_LIMIT = 36000

# 로그 요약에 남기는 줄이다.
SUMMARY_MARKERS = (
    "editor asset source is ready",
    "Material showcase supply",
    "Screen capture written",
    "[Error]",
    "[Fatal]",
)


def make_copy():
    if os.path.isdir(WORK):
        shutil.rmtree(WORK)
    os.makedirs(COPY)
    for directory in COPIED_DIRECTORIES:
        shutil.copytree(os.path.join(PROJECT, directory), os.path.join(COPY, directory))
    shutil.copy2(os.path.join(PROJECT, PROJECT_FILE), os.path.join(COPY, PROJECT_FILE))


def run_logged(arguments, log_path):
    with open(log_path, "w", encoding="utf-8", errors="replace") as log:
        completed = subprocess.run(arguments, cwd=REPO, stdout=log, stderr=subprocess.STDOUT)
    return completed.returncode


def summarize(log_path):
    with open(log_path, encoding="utf-8", errors="replace") as log:
        lines = [line.rstrip() for line in log if any(m in line for m in SUMMARY_MARKERS)]
    supply = [line for line in lines if "Material showcase supply at frame" in line]
    # 공급 수 줄은 바뀔 때마다 나오므로 처음·끝 몇 줄만 보인다.
    shown = [line for line in lines if line not in supply] + supply[:3] + supply[-3:]
    for line in shown:
        print("    " + line)


def run_showcase(sandbox, frames, name):
    capture = os.path.join(WORK, name + ".png")
    log_path = os.path.join(WORK, name + ".log")
    arguments = [
        sandbox, "--editor-source=" + COPY, "--engine", "--window", "--no-splash",
        "--graphics=d3d12", "--showcase", "materials", "--showcase-focus", "M_CarPaint",
        "--ignore-input", "--fixed-frame-delta", "--frames", str(frames), "--capture", capture,
        "--capture-after-supply", str(CAPTURE_AFTER_SUPPLY),
    ]
    code = run_logged(arguments, log_path)
    print(f"run {name}: exit {code}, capture {capture}, log {log_path}")
    summarize(log_path)
    return code


def recolor_car_paint():
    path = os.path.join(COPY, CAR_PAINT_SOURCE)
    with open(path, encoding="utf-8") as source:
        text = source.read()
    # 원천은 머리 주석 줄(`// ...`) 뒤 JSON이다(make_showcase.py) — 주석은 그대로 다시 붙인다.
    lines = text.splitlines(keepends=True)
    header = 0
    while header < len(lines) and lines[header].lstrip().startswith("//"):
        header += 1
    document = json.loads("".join(lines[header:]))

    changed = 0

    def visit(node):
        nonlocal changed
        if isinstance(node, dict):
            if node.get("type") == "Material.Constant3":
                color = node["properties"]["value"]["constant"]
                color["r"], color["g"] = color["g"], color["r"]
                changed += 1
            for value in node.values():
                visit(value)
        elif isinstance(node, list):
            for value in node:
                visit(value)

    visit(document)
    if changed != CAR_PAINT_CONSTANTS:
        sys.exit(f"check_source_mode.py: M_CarPaint has {changed} Constant3 nodes, "
                 f"expected {CAR_PAINT_CONSTANTS} (make_showcase.py changed?)")
    with open(path, "w", encoding="utf-8", newline="\n") as source:
        source.write("".join(lines[:header]))
        json.dump(document, source, indent=2, ensure_ascii=False)
        source.write("\n")
    return path


def main():
    parser = argparse.ArgumentParser(
        description="Source-mode material supply check (MaterialSystem 11.6 MDS-4)")
    parser.add_argument("--sandbox", default=os.path.join(
        REPO, "out", "dotnet-windows-sandboxsource-debug", "bin", "SandboxSource.exe"))
    parser.add_argument("--commandlet", default=os.path.join(
        REPO, "out", "dotnet-windows-commandlet-debug", "bin", "RocksCommandlet.exe"))
    parser.add_argument("--frames", type=int, default=DEFAULT_FRAME_LIMIT)
    options = parser.parse_args()

    make_copy()
    print(f"work copy: {COPY}")
    first = run_showcase(options.sandbox, options.frames, "A")

    source = recolor_car_paint()
    reimport_log = os.path.join(WORK, "reimport.log")
    reimport = run_logged([
        options.commandlet, "asset-reimport", CAR_PAINT_PATH, "--source=" + source,
        "--project=" + COPY,
    ], reimport_log)
    print(f"asset-reimport {CAR_PAINT_PATH}: exit {reimport}, log {reimport_log}")

    second = run_showcase(options.sandbox, options.frames, "B") if reimport == 0 else 1
    return 0 if first == 0 and reimport == 0 and second == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
