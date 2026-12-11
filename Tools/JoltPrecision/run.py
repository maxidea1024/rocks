"""Jolt float·double 위치 build의 비용·정밀도를 견준다(Docs/Design/PhysicsModule 10.3절 PH11a — 전체 구현 계획 16.5절 PC07).

Usage: python Tools/JoltPrecision/run.py [--clang <clang++>] [--work <directory>] [--runs <count>] [--jobs <count>] [--rebuild]

The script compiles the Jolt sources of the repository (Engine/Source/ThirdParty/Jolt/ThirdParty.json translation units,
include directories and defines, Rocks.patch already applied in the tree) twice with the pinned clang++: once with the
manifest defines without JPH_DOUBLE_PRECISION (float positions) and once with it (double positions). Each build is linked with JoltPrecisionProbe.cpp.
The probes run alternately --runs times; times are medians. The report prints the pile step time, query times, their
double/float ratios, the stack precision rows and the decision of section 10.4 (double when both ratios are at most 1.20).
Exit code 0 when both probes ran, 1 otherwise.
"""

import argparse
import concurrent.futures
import json
import os
import pathlib
import statistics
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[2]
LIBRARY = ROOT / 'Engine/Source/ThirdParty/Jolt'
PROBE = pathlib.Path(__file__).resolve().parent / 'JoltPrecisionProbe.cpp'
# Rocks 빌드와 같은 부동소수점 규칙이다(어댑터 경계 10.2절 — ISA 인자 없음, 수축 끔).
FLAGS = ['-std=c++17', '-O2', '-DNDEBUG', '-ffp-contract=off', '-fno-fast-math']
DOUBLE_DEFINE = 'JPH_DOUBLE_PRECISION'
# 판정 기준(10.4절): 두 비율이 모두 이 값 이하면 double을 쓴다.
ADOPT_RATIO = 1.20
BUILDS = ('float', 'double')


def find_clang() -> pathlib.Path:
    if os.environ.get('ROCKS_CLANGXX'):
        return pathlib.Path(os.environ['ROCKS_CLANGXX'])
    if os.name == 'nt':
        base = pathlib.Path(os.environ.get('LOCALAPPDATA', '')) / 'Rocks'
        candidates = sorted(base.glob('toolchains/llvm-*/bin/clang++.exe')) + sorted(base.glob('out/toolchains/llvm-*/bin/clang++.exe'))
        if candidates:
            return candidates[-1]
        sys.exit('no clang++ under ' + str(base) + ' (set ROCKS_CLANGXX or pass --clang)')
    return pathlib.Path('clang++')


def read_manifest() -> dict:
    return json.loads((LIBRARY / 'ThirdParty.json').read_text(encoding='utf-8'))


def compile_build(clang: pathlib.Path, manifest: dict, build: str, directory: pathlib.Path, jobs: int, rebuild: bool) -> pathlib.Path:
    directory.mkdir(parents=True, exist_ok=True)
    defines = [define for define in manifest['defines'] if define != DOUBLE_DEFINE] + ([DOUBLE_DEFINE] if build == 'double' else [])
    if manifest.get('platformDefines'):
        sys.exit('platformDefines are not supported by this tool; extend run.py')
    includes = [arg for directory_name in manifest['includeDirectories'] for arg in ('-I', str(LIBRARY / directory_name))]
    common = [*FLAGS, *('-D' + define for define in defines), *includes]
    units = [LIBRARY / unit for unit in manifest['translationUnits']]
    suffix = '.obj' if os.name == 'nt' else '.o'

    def compile_unit(index_unit):
        index, unit = index_unit
        obj = directory / f'{index:03}_{unit.stem}{suffix}'
        if rebuild or not obj.is_file():
            subprocess.run([str(clang), *common, '-w', '-c', str(unit), '-o', str(obj)], check=True)
        return obj

    with concurrent.futures.ThreadPoolExecutor(max_workers=jobs) as pool:
        objects = list(pool.map(compile_unit, enumerate(units)))

    probe = directory / ('JoltPrecisionProbe.exe' if os.name == 'nt' else 'JoltPrecisionProbe')
    response = directory / 'link.rsp'
    response.write_text('\n'.join('"' + str(obj).replace('\\', '/') + '"' for obj in objects), encoding='utf-8')
    subprocess.run([str(clang), *common, str(PROBE), '@' + str(response), '-o', str(probe)], check=True)
    print(f'{build}: {len(objects)} translation units, defines {" ".join(defines)}')
    return probe


def run_probe(probe: pathlib.Path) -> list:
    completed = subprocess.run([str(probe)], capture_output=True, text=True)
    if completed.returncode != 0:
        sys.stderr.write(completed.stderr)
        sys.exit(f'{probe} failed with exit code {completed.returncode}')
    return [json.loads(line) for line in completed.stdout.splitlines() if line.strip()]


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--clang')
    parser.add_argument('--work')
    parser.add_argument('--runs', type=int, default=5)
    parser.add_argument('--jobs', type=int, default=max(1, (os.cpu_count() or 2) // 2))
    parser.add_argument('--rebuild', action='store_true')
    args = parser.parse_args()
    clang = pathlib.Path(args.clang) if args.clang else find_clang()
    work = pathlib.Path(args.work) if args.work else pathlib.Path(tempfile.gettempdir()) / 'RocksJoltPrecision'
    manifest = read_manifest()
    print('clang:', clang)
    print('work directory:', work)
    probes = {build: compile_build(clang, manifest, build, work / build, args.jobs, args.rebuild) for build in BUILDS}

    samples = {build: {'stepMs': [], 'rayUs': [], 'sweepUs': []} for build in BUILDS}
    stacks = {}
    hits = {}
    for run in range(args.runs):
        for build in BUILDS:
            for row in run_probe(probes[build]):
                if row['scene'] == 'pile':
                    samples[build]['stepMs'].append(row['stepMs'])
                elif row['scene'] == 'query':
                    samples[build]['rayUs'].append(row['rayUs'])
                    samples[build]['sweepUs'].append(row['sweepUs'])
                    hits[build] = (row['rayHits'], row['sweepHits'])
                elif row['scene'] == 'stack' and run == 0:
                    stacks.setdefault(build, []).append(row)

    medians = {build: {key: statistics.median(values) for key, values in samples[build].items()} for build in BUILDS}
    print()
    print(f'{"measure":10} {"float":>12} {"double":>12} {"ratio":>8}')
    ratios = {}
    for key in ('stepMs', 'rayUs', 'sweepUs'):
        ratio = medians['double'][key] / medians['float'][key]
        ratios[key] = ratio
        print(f'{key:10} {medians["float"][key]:12.4f} {medians["double"][key]:12.4f} {ratio:8.3f}')
    print(f'query hits (ray, sweep): float {hits["float"]}, double {hits["double"]}')

    print()
    print(f'{"build":7} {"distance m":>11} {"max error m":>13} {"max speed m/s":>14} {"asleep":>7} {"top y m":>12}')
    for build in BUILDS:
        for row in stacks[build]:
            print(f'{build:7} {row["distance"]:11.0f} {row["maxError"]:13.9f} {row["maxSpeed"]:14.9f} '
                  f'{str(row["asleep"]):>7} {row["topHeight"]:12.6f}')

    query_ratio = max(ratios['rayUs'], ratios['sweepUs'])
    adopt = ratios['stepMs'] <= ADOPT_RATIO and query_ratio <= ADOPT_RATIO
    print()
    print(f'decision (section 10.4, limit {ADOPT_RATIO:.2f}): step ratio {ratios["stepMs"]:.3f}, '
          f'query ratio {query_ratio:.3f} -> {"double" if adopt else "float"}')
    return 0


if __name__ == '__main__':
    sys.exit(main())
