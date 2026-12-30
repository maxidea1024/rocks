"""Generates the UE 8-bit color decode tables (Docs/Design/AssetSystem section 12.18 TP2a).

Usage: python generate.py <Unreal Engine 5.8 clone>

Reads FLinearColor::sRGBToLinearTable (Engine/Source/Runtime/Core/Public/Math/Color.h) and
FLinearColor::Pow22OneOver255Table (Engine/Source/Runtime/Core/Private/Math/Color.cpp) from the clone at commit
f45729c0b6f0, rounds every decimal literal to the nearest float exactly as a C compiler does (no double rounding) and
writes Engine/Source/Developer/TextureTools/Private/TextureUeColorTables.h as hexadecimal float literals. Run
clang-format on the output afterwards.
"""

import fractions
import pathlib
import re
import struct
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
OUTPUT = ROOT / 'Engine/Source/Developer/TextureTools/Private/TextureUeColorTables.h'
EXPECTED_COMMIT = 'f45729c0b6f097038e72b52d366a62baeca3275b'
TABLES = [
    ('Engine/Source/Runtime/Core/Public/Math/Color.h', 'static constexpr float sRGBToLinearTable[] =', 'UeSrgbToLinearTable'),
    ('Engine/Source/Runtime/Core/Private/Math/Color.cpp', 'float FLinearColor::Pow22OneOver255Table[256] =', 'UePow22OneOver255Table'),
]
LITERAL = re.compile(r'([0-9]+\.?[0-9]*(?:[eE][-+]?[0-9]+)?)f')


def float32_bits(value: float) -> int:
    return struct.unpack('<I', struct.pack('<f', value))[0]


def from_bits(bits: int) -> float:
    return struct.unpack('<f', struct.pack('<I', bits))[0]


def nearest_float32(text: str) -> float:
    # 소수 문자열을 가장 가까운 float로(같은 거리면 짝수) — C 컴파일러의 float 리터럴 변환과 같다.
    exact = fractions.Fraction(text)
    guess = float32_bits(float(exact))
    candidates = [from_bits(bits) for bits in (guess - 1, guess, guess + 1) if 0 <= bits < 0x7F800000]
    best = None
    for candidate in candidates:
        distance = abs(fractions.Fraction(candidate) - exact)
        key = (distance, float32_bits(candidate) & 1)
        if best is None or key < best[0]:
            best = (key, candidate)
    return best[1]


def read_table(unreal: pathlib.Path, relative: str, marker: str) -> list:
    text = (unreal / relative).read_text(encoding='utf-8-sig')
    start = text.index(marker)
    body = text[text.index('{', start) + 1:text.index('};', start)]
    values = [nearest_float32(match) for match in LITERAL.findall(body)]
    if len(values) != 256:
        sys.exit('expected 256 values in ' + relative + ', found ' + str(len(values)))
    return values


def main() -> int:
    if len(sys.argv) != 2:
        sys.exit('usage: python generate.py <Unreal Engine 5.8 clone>')
    unreal = pathlib.Path(sys.argv[1])
    head = subprocess.run(['git', '-C', str(unreal), 'rev-parse', 'HEAD'], capture_output=True, text=True)
    if head.returncode != 0 or head.stdout.strip() != EXPECTED_COMMIT:
        sys.exit('the UE clone must be at commit ' + EXPECTED_COMMIT)

    lines = [
        '#pragma once',
        '',
        '#include <Base/Types.h>',
        '',
        '// UE 5.8 8비트 색 디코딩 표다(Docs/Design/AssetSystem 12.18 TP2a — Tools/UeColorTables/generate.py가',
        '// 만든다, 손으로 고치지 않는다). UE FLinearColor::sRGBToLinearTable(Color.h)·Pow22OneOver255Table',
        '// (Color.cpp)의 리터럴을 C 컴파일러처럼 가장 가까운 float로 옮겼다.',
        'namespace rocks::texture_build_detail {',
        '',
    ]
    for relative, marker, name in TABLES:
        values = read_table(unreal, relative, marker)
        lines.append('inline constexpr float ' + name + '[256] = {')
        lines.extend('    ' + value.hex() + 'f,' for value in values)
        lines.append('};')
        lines.append('')
    lines.append('} // namespace rocks::texture_build_detail')
    lines.append('')
    OUTPUT.write_text('\n'.join(lines), encoding='utf-8', newline='\n')
    print('wrote', OUTPUT)
    return 0


if __name__ == '__main__':
    sys.exit(main())
