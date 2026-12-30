"""Builds and runs the texture processing golden probe (Docs/Design/AssetSystem section 12.18 TP-D4).

Usage: python make_golden.py <Unreal Engine 5.8 clone> [--clang <clang++>] [--work <directory>]

The script cuts function ranges out of TextureCompressorModule.cpp, TextureLODSettings.cpp, Color.cpp,
UnrealMath.cpp, ImageParallelFor.cpp and TextureBuildUtilities.cpp (UE 5.8.4, commit f45729c0b6f0 - every range is checked by its first and last line), compiles them with ProbeShim.h
twice and writes the reference build output to Engine/Source/Developer/TextureTools/Tests/Fixtures/TextureProcessingGolden.
The reference build computes transcendental functions with Rocks DeterministicMath and rounds to float (the Rocks
build values); the UE build calls the host
float libm like UE FMath. The script prints how many floats differ between the two builds and the largest ulp distance.
UE sources are not copied into the repository. Without --clang the script uses the Rocks LLVM toolchain under
%LOCALAPPDATA%/Rocks/out/toolchains.
"""

import argparse
import os
import pathlib
import struct
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[2]
HERE = pathlib.Path(__file__).resolve().parent
TCM_RELATIVE = pathlib.Path('Engine/Source/Developer/TextureCompressor/Private/TextureCompressorModule.cpp')
LOD_RELATIVE = pathlib.Path('Engine/Source/Runtime/Engine/Private/TextureLODSettings.cpp')
COLOR_H_RELATIVE = pathlib.Path('Engine/Source/Runtime/Core/Public/Math/Color.h')
COLOR_CPP_RELATIVE = pathlib.Path('Engine/Source/Runtime/Core/Private/Math/Color.cpp')
IMAGE_PARALLEL_RELATIVE = pathlib.Path('Engine/Source/Runtime/ImageCore/Private/ImageParallelFor.cpp')
IMAGE_CORE_RELATIVE = pathlib.Path('Engine/Source/Runtime/ImageCore/Private/ImageCore.cpp')
STB_RESIZE_RELATIVE = pathlib.Path('Engine/Source/ThirdParty/stb_image_resize')
UNREAL_MATH_RELATIVE = pathlib.Path('Engine/Source/Runtime/Core/Private/Math/UnrealMath.cpp')
BUILD_UTILITIES_RELATIVE = pathlib.Path('Engine/Source/Developer/TextureBuildUtilities/Private/TextureBuildUtilities.cpp')
OUTPUT = ROOT / 'Engine/Source/Developer/TextureTools/Tests/Fixtures/TextureProcessingGolden'
EXPECTED_COMMIT = 'f45729c0b6f097038e72b52d366a62baeca3275b'
OUTPUT_FILES = ['KernelGolden.bin', 'MipChainGolden.bin', 'DecodeGolden.bin', 'AdjustGolden.bin',
                'DownscaleGolden.bin', 'CompositeGolden.bin', 'AngularGolden.bin',
                'YCoCgGolden.bin', 'LongLatGolden.bin']
DETERMINISTIC_MATH = ROOT / 'Core/Source/Runtime/DeterministicMath'

# 잘라 올 구간이다: (원본, 첫 줄, 마지막 줄, 마지막 줄 뒤 더 가져올 줄 수) — 양 끝을 포함하고
# 내용으로 찾는다(줄 번호에 기대지 않는다). 마지막 줄이 None이면 첫 줄 뒤 처음 나오는 '}' 줄까지다.
RANGES = [
    # 위도·경도 Cube 면 크기(Renderer 28.10절 RS5h1) — 전역 함수로 맨 앞에 둔다(ProbeShim이 UE 이름으로 잇는다).
    (BUILD_UTILITIES_RELATIVE, 'uint32 ComputeLongLatCubemapExtents(int32 SrcImageSizeX, uint32 MaxCubemapTextureResolution)', None, 0),
    (TCM_RELATIVE, 'enum EMipGenAddressMode', '\tfloat KernelWeights1D[MaxKernelExtend];', 1),
    (TCM_RELATIVE, 'static float DetermineScaledThreshold(float Threshold, float Scale)', '\treturn AddressMode;', 1),
    # 합성(12.18 TP4): top mip.
    (TCM_RELATIVE, 'static void GenerateTopMip(const FImage& SrcImage, FImage& DestImage, const FTextureBuildSettings& Settings)', None, 0),
    # Downscale(12.18 TP3): 옛 경로 bilinear 조회와 크기·축소 구간.
    (TCM_RELATIVE, 'static FLinearColor Bilerp(', None, 0),
    (TCM_RELATIVE, 'static FLinearColor LookupSourceMipBilinear(const FImageView2D& SourceImageData, float X, float Y)', None, 0),
    # 합성(12.18 TP4): 법선 길이 bilinear.
    (TCM_RELATIVE, 'static float LookupFloatBilinear(const float * FloatPlane,int32 SizeX,int32 SizeY, float X, float Y)', None, 0),
    (TCM_RELATIVE, 'static float LookupFloatBilinearUV(const float * FloatPlane,int32 SizeX,int32 SizeY, float U, float V)', None, 0),
    (TCM_RELATIVE, 'struct FTextureDownscaleSettings', '};', 0),
    (TCM_RELATIVE, 'static float GetDownscaleFinalSizeAndClampedDownscale(int32 SrcImageWidth, int32 SrcImageHeight,  const FTextureDownscaleSettings& Settings, int32& OutWidth, int32& OutHeight)', None, 0),
    (TCM_RELATIVE, 'static void DownscaleImage(const FImage& SrcImage, FImage& DstImage, const FTextureDownscaleSettings& Settings)', None, 0),
    (TCM_RELATIVE, 'void ITextureCompressorModule::GenerateMipChain(', '\t\t\tLowLevelTasks::ETaskPriority::BackgroundNormal);', 2),
    # 위도·경도 조회(Renderer 28.10절 RS5h1).
    (TCM_RELATIVE, 'struct FImageViewLongLat', '};', 0),
    # Angular(12.18 TP6): 면 방향·원뿔·사분 래스터·적분·넓이(계산만)·mip·사슬.
    (TCM_RELATIVE, 'static inline FVector TransformSideToWorldSpace(uint32 CubemapFace, const FVector & InDirection)', None, 0),
    (TCM_RELATIVE, 'static inline FVector TransformWorldToSideSpace(uint32 CubemapFace, const FVector & InDirection)', None, 0),
    (TCM_RELATIVE, 'static inline FVector ComputeSSCubeDirectionAtTexelCenter(uint32 x, uint32 y, float InvSideExtent)', None, 0),
    (TCM_RELATIVE, 'static inline FVector ComputeWSCubeDirectionAtTexelCenter(uint32 CubemapFace, uint32 x, uint32 y, float InvSideExtent)', None, 0),
    # 위도·경도 → Cube 면 6장(Renderer 28.10절 RS5h1).
    (TCM_RELATIVE, 'void ITextureCompressorModule::GenerateBaseCubeMipFromLongitudeLatitude2D(FImage* OutMip, const FImage& SrcImage, const FTextureBuildSettings& InBuildSettings)', None, 0),
    (TCM_RELATIVE, 'class FTexelProcessor', '};', 0),
    (TCM_RELATIVE, 'template <class TVisitor>', None, 0),
    (TCM_RELATIVE, 'static FLinearColor IntegrateAngularArea(FImage& Image, FVector FilterDirectionWS, float ConeAngle, const float* TexelAreaArray)', None, 0),
    (TCM_RELATIVE, 'static inline float TriangleArea2_3D(FVector A, FVector B, FVector C)', None, 0),
    (TCM_RELATIVE, 'static inline float ComputeTexelArea(uint32 x, uint32 y, float InvSideExtentMul2)', None, 0),
    (TCM_RELATIVE, 'static void GenerateAngularFilteredMip(FImage* DestMip, FImage& SrcMip, float ConeAngle)', None, 0),
    (TCM_RELATIVE, 'void ITextureCompressorModule::GenerateAngularFilteredMips(TArray<FImage>& InOutMipChain, int32 NumMips, uint32 DiffuseConvolveMipLevel)', None, 0),
    # 색 보정·알파 판정·Bokeh(12.18 TP2b).
    (TCM_RELATIVE, 'static bool NeedAdjustImageColors(const FTextureBuildSettings& InBuildSettings)', None, 0),
    (TCM_RELATIVE, 'static inline void AdjustColorsOld(FLinearColor * Colors,int64 Count, const FTextureBuildSettings& InBuildSettings)', None, 0),
    (TCM_RELATIVE, 'static inline void AdjustColorsNew(FLinearColor* Colors, int64 Count, const FTextureBuildSettings& InBuildSettings)', None, 0),
    (TCM_RELATIVE, 'bool ITextureCompressorModule::DetermineAlphaChannelTransparency(const FTextureBuildSettings& InBuildSettings, const FLinearColor& InChannelMin, const FLinearColor& InChannelMax, bool& bOutAlphaIsTransparent)', None, 0),
    (TCM_RELATIVE, 'static void ComputeBokehAlpha(FImage& Image)', None, 0),
    # YCoCg 블록 스케일(12.18 TP7).
    (TCM_RELATIVE, 'static void ApplyYCoCgBlockScale(TArray<FImage>& InOutMipChain)', None, 0),
    # 합성(12.18 TP4): Toksvig·적용·법선 정규화.
    (TCM_RELATIVE, 'static float CompositeNormalLengthToRoughness(const float LengthN, float Roughness, float CompositePower)', None, 0),
    (TCM_RELATIVE, 'static float CompositeNormalToRoughness(const FLinearColor & NormalColor, float Roughness, float CompositePower)', None, 0),
    (TCM_RELATIVE, 'static bool ApplyCompositeTexture(FImage& DestRoughness, const FImage& SourceNormals, uint8 CompositeTextureMode, float CompositePower)', None, 0),
    (TCM_RELATIVE, 'static void NormalizeMip(FImage& InOutMip)', None, 0),
    (COLOR_CPP_RELATIVE, 'FLinearColor FLinearColor::LinearRGBToHSV() const', None, 0),
    (COLOR_CPP_RELATIVE, 'FLinearColor FLinearColor::HSVToLinearRGB() const', None, 0),
    (COLOR_CPP_RELATIVE, 'float FLinearColor::Pow22OneOver255Table[256] =', '};', 0),
    (IMAGE_PARALLEL_RELATIVE, 'static inline FLinearColor SumColors(const TArrayView64<FLinearColor> & Colors)', None, 0),
    (IMAGE_PARALLEL_RELATIVE, 'IMAGECORE_API FLinearColor FImageCore::ComputeImageLinearAverage(const FImageView & Image)', None, 0),
    (IMAGE_PARALLEL_RELATIVE, 'namespace', '};', 0),
    (IMAGE_PARALLEL_RELATIVE, 'static void ComputeChannelLinearMinMax_Generic(const FImageView & Image, FLinearColor & OutMin, FLinearColor & OutMax)', None, 0),
    # stb_image_resize2 필터 대응(UE FilterIsNopWhenSameSize·pulse_cubic_mitchell_B·MapFilterToStb).
    (IMAGE_CORE_RELATIVE, 'static bool FilterIsNopWhenSameSize(EResizeImageFilter FilterWithFlags)', '\t\t\treturn STBIR_FILTER_DEFAULT;', 2),
    (UNREAL_MATH_RELATIVE, 'bool FMath::SphereConeIntersection(const FVector& SphereCenter, float SphereRadius, const FVector& ConeAxis, float ConeAngleSin, float ConeAngleCos)', None, 0),
    (LOD_RELATIVE, 'void UTextureLODSettings::GetMipGenSettings(const UTexture& Texture, TextureMipGenSettings& OutMipGenSettings, float& OutSharpen, uint32& OutKernelSize, bool& bOutDownsampleWithAverage, bool& bOutSharpenWithoutColorShift, bool &bOutBorderColorBlack) const', None, 0),
]


def default_clang() -> pathlib.Path:
    base = pathlib.Path(os.environ.get('LOCALAPPDATA', '')) / 'Rocks/out/toolchains'
    candidates = sorted(base.glob('llvm-*/bin/clang++.exe')) + sorted(base.glob('llvm-*/bin/clang++'))
    if not candidates:
        sys.exit('no clang++ under ' + str(base) + ' (pass --clang)')
    return candidates[-1]


def extract(unreal: pathlib.Path) -> str:
    pieces = []
    cursors = {}
    cache = {}
    for relative, first, last, tail in RANGES:
        if relative not in cache:
            cache[relative] = (unreal / relative).read_text(encoding='utf-8-sig').splitlines()
        lines = cache[relative]
        cursor = cursors.get(relative, 0)
        try:
            start = next(i for i in range(cursor, len(lines)) if lines[i] == first)
            if last is None:
                end = next(i for i in range(start, len(lines)) if lines[i] == '}')
            else:
                end = next(i for i in range(start, len(lines)) if lines[i] == last) + tail
        except StopIteration:
            sys.exit('range not found in ' + str(relative) + ': ' + first[:60])
        pieces.append('#line {} "{}"'.format(start + 1, relative.name))
        pieces.extend(lines[start:end + 1])
        cursors[relative] = end + 1
    return '\n'.join(pieces) + '\n'


# FTextureCompressorModule 멤버 구간이다(클래스 밖에서 컴파일하도록 probe가 struct 안에 include한다 —
# TcmClassExtract.inc). 들여쓴 '\t}'가 끝이다.
CLASS_RANGES = [
    (TCM_RELATIVE, '\tbool ApplyCompositeTextureToMips(TArray<FImage>& DestRoughnessMips, const TArray<FImage>& NormalSourceMips, uint8 CompositeTextureMode, float CompositePower, int32 DestLODBias)', '\t}', 0),
]


def extract_class(unreal: pathlib.Path) -> str:
    pieces = []
    for relative, first, last, tail in CLASS_RANGES:
        lines = (unreal / relative).read_text(encoding='utf-8-sig').splitlines()
        try:
            start = next(i for i in range(len(lines)) if lines[i] == first)
            end = next(i for i in range(start, len(lines)) if lines[i] == last) + tail
        except StopIteration:
            sys.exit('range not found in ' + str(relative) + ': ' + first[:60])
        pieces.append('#line {} "{}"'.format(start + 1, relative.name))
        pieces.extend(lines[start:end + 1])
    return '\n'.join(pieces) + '\n'


# FLinearColor shim 안에 include하는 Color.h sRGB 표 구간이다(클래스 멤버 선언 그대로).
COLOR_TABLE = (COLOR_H_RELATIVE, '\tstatic constexpr float sRGBToLinearTable[] =', '\t};')


def extract_color_table(unreal: pathlib.Path) -> str:
    relative, first, last = COLOR_TABLE
    lines = (unreal / relative).read_text(encoding='utf-8-sig').splitlines()
    try:
        start = next(i for i in range(len(lines)) if lines[i] == first)
        end = next(i for i in range(start, len(lines)) if lines[i] == last)
    except StopIteration:
        sys.exit('range not found in ' + str(relative) + ': ' + first.strip())
    return '\n'.join(lines[start:end + 1]) + '\n'


def build(clang: pathlib.Path, work: pathlib.Path, ue_libm: bool, unreal: pathlib.Path) -> pathlib.Path:
    name = 'TextureProcessingProbe' + ('Ue' if ue_libm else 'Reference')
    probe = work / (name + ('.exe' if os.name == 'nt' else ''))
    command = [
        str(clang), '-std=c++20', '-O2', '-msse2', '-mno-avx', '-mno-avx2', '-mno-fma', '-ffp-contract=off',
        '-fno-fast-math', '-DNDEBUG', '-DROCKS_PROBE_UE_LIBM=' + ('1' if ue_libm else '0'), '-w',
        '-I', str(work), '-I', str(HERE), '-I', str(unreal / STB_RESIZE_RELATIVE),
        str(HERE / 'TextureProcessingProbe.cpp'), '-o', str(probe),
    ]
    if not ue_libm:
        # 기준 판은 Rocks DeterministicMath를 같이 컴파일한다(정의상 Rocks 빌드와 같은 값).
        command += [
            '-DROCKS_DETERMINISTICMATH_API=', '-DROCKS_PLATFORMBASE_API=', '-DROCKS_BASE_API=', '-I', str(DETERMINISTIC_MATH / 'Public'),
            '-I', str(ROOT / 'Core/Source/Runtime/Base/Public'),
            '-I', str(ROOT / 'Core/Source/Runtime/PlatformBase/Public'),
            str(DETERMINISTIC_MATH / 'Private/DeterministicMath.cpp'),
        ]
    subprocess.run(command, check=True)
    return probe


def float_distance(a: bytes, b: bytes) -> tuple:
    # 같은 배치의 두 파일에서 4 byte 단위로 float 차이를 센다(머리·정수 칸은 두 판이 같다).
    count = 0
    largest = 0
    for offset in range(0, min(len(a), len(b)) - 3, 4):
        x, = struct.unpack_from('<i', a, offset)
        y, = struct.unpack_from('<i', b, offset)
        if x != y:
            count += 1
            # 부호 있는 정수 순서로 바꾼 거리(같은 부호 float의 ulp 거리)
            to_ordered = lambda v: v if v >= 0 else -(v & 0x7FFFFFFF)
            largest = max(largest, abs(to_ordered(x) - to_ordered(y)))
    return count, largest


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument('unreal')
    parser.add_argument('--clang')
    parser.add_argument('--work')
    args = parser.parse_args()

    unreal = pathlib.Path(args.unreal)
    for relative in (TCM_RELATIVE, LOD_RELATIVE, COLOR_H_RELATIVE, COLOR_CPP_RELATIVE, IMAGE_PARALLEL_RELATIVE,
                     IMAGE_CORE_RELATIVE, UNREAL_MATH_RELATIVE, BUILD_UTILITIES_RELATIVE,
                     STB_RESIZE_RELATIVE / 'stb_image_resize2.h'):
        if not (unreal / relative).is_file():
            sys.exit(str(relative) + ' not found under ' + str(unreal))

    head = subprocess.run(['git', '-C', str(unreal), 'rev-parse', 'HEAD'], capture_output=True, text=True)
    if head.returncode != 0 or head.stdout.strip() != EXPECTED_COMMIT:
        sys.exit('the UE clone must be at commit ' + EXPECTED_COMMIT + ' (found ' + head.stdout.strip() + ')')

    clang = pathlib.Path(args.clang) if args.clang else default_clang()
    work = pathlib.Path(args.work) if args.work else pathlib.Path(tempfile.mkdtemp(prefix='texture-processing-'))
    work.mkdir(parents=True, exist_ok=True)
    (work / 'TcmExtract.inc').write_text(extract(unreal), encoding='utf-8')
    (work / 'ColorTables.inc').write_text(extract_color_table(unreal), encoding='utf-8')
    (work / 'TcmClassExtract.inc').write_text(extract_class(unreal), encoding='utf-8')

    reference = build(clang, work, False, unreal)
    ue = build(clang, work, True, unreal)
    OUTPUT.mkdir(parents=True, exist_ok=True)
    ue_output = work / 'ue'
    ue_output.mkdir(exist_ok=True)
    subprocess.run([str(reference), str(OUTPUT)], check=True)
    subprocess.run([str(ue), str(ue_output)], check=True)
    for name in OUTPUT_FILES:
        count, largest = float_distance((OUTPUT / name).read_bytes(), (ue_output / name).read_bytes())
        print('{}: {} floats differ from the UE libm build (largest distance {} ulp)'.format(name, count, largest))
    print('golden:', OUTPUT)
    return 0


if __name__ == '__main__':
    sys.exit(main())
