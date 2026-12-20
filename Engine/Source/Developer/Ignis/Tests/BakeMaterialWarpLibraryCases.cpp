#include "BakeMaterialWarpCaseBuilder.h"
#include "BakeMaterialWarpCases.h"

#include <MaterialCompiler/MaterialIrLibrary.h>
#include <MaterialCompiler/MaterialIrOp.h>

// 라이브러리 묶음 경우 표다(Docs/Design/Ignis 14.9.2절 IG4a2c "시험 목록" 라이브러리): Noise 함수
// 번호 0–5(LUT 셋 — 하네스가 RenderBase noise 표를 시스템 텍스처로 묶는다)와 범위 밖 6, VectorNoise
// 0–4와 범위 밖 5, 품질·tiling·levels 견본, Double3 위치 판이다. NaN 입력과 tiling 크기 0은
// 뺀다(정수 변환 고정값이 든다).
namespace rocks::bake_material_warp {

namespace warp_library_cases_file {

using material::IrOp;

// 위치·filter 폭 범위다.
constexpr float PositionLimit = 24.0f;
constexpr float FilterLow = 0.01f;
constexpr float FilterHigh = 0.5f;
// Noise 정적 인자다(UE 노드 기본값 근처 — scale 1, levelScale 2, 출력 [−1, 1]).
constexpr float NoiseScale = 1.0f;
constexpr float NoiseLevelScale = 2.0f;
constexpr float NoiseOutputMin = -1.0f;
constexpr float NoiseOutputMax = 1.0f;
// parameter2 플래그다: 위치가 Double3(world 위치)인가.
constexpr uint64 DoublePosition = 1;
// Double 위치 칸의 홀수 칸 tile 1 + 큰 음수 offset이다(정규화 경로).
constexpr float FarOffset = -2097150.0f;
constexpr float FarStep = 0.375f;
// tiling이 꺼진 경우의 반복 크기다(원문이 tiling과 관계없이 인자로 넘긴다 — 0은 정수 변환 고정값이
// 들 수 있어 뺀다).
constexpr uint64 UnusedRepeat = 64;
// 3D bilinear LUT를 표본하는 Noise 함수 번호(NoisePerlinTex3D)와 즉시값의 함수 번호 mask다.
constexpr uint64 LutVolumeFunction = 2;
constexpr uint64 NoiseFunctionMask = 0xFF;

constexpr uint64 Word(float value) noexcept {
    return __builtin_bit_cast(uint32, value);
}

constexpr uint64 NoiseWord(uint64 function, uint64 quality, bool turbulence, bool tiling,
                           uint64 levels, uint64 repeatSize) noexcept {
    return function | (quality << material::IrLibraryQualityShift) |
           (uint64{turbulence} << material::IrLibraryNoiseTurbulenceShift) |
           (uint64{tiling} << material::IrLibraryNoiseTilingShift) |
           (levels << material::IrLibraryNoiseLevelsShift) |
           (repeatSize << material::IrLibraryHighWordShift);
}

constexpr uint64 VectorNoiseWord(uint64 function, uint64 quality, bool tiling,
                                 uint64 tileSize) noexcept {
    return function | (quality << material::IrLibraryQualityShift) |
           (uint64{tiling} << material::IrLibraryVectorNoiseTilingShift) |
           (tileSize << material::IrLibraryHighWordShift);
}

// Noise 경우의 오차 줄이다: 3D LUT 함수는 filter 무게 줄, 나머지는 (c) 묶음이다(개정 40).
constexpr WarpTolerance NoiseTolerance(uint64 word) noexcept {
    return (word & NoiseFunctionMask) == LutVolumeFunction ? WarpLutVolume : WarpDriverDefined;
}

// Double 위치 판: 홀수 칸 x를 tile 1 + 큰 음수 offset으로 둔다(값은 작은 양수 — 정규화한다).
void FillDoublePosition(const WarpCase& item, WarpInputs& inputs) noexcept {
    (void)item;
    for (uint32 pixel = 0; pixel < WarpPixelCount; ++pixel) {
        if (pixel % 2 == 1) {
            inputs.pixels[pixel][WarpWorldTileFloat] = 1.0f;
            inputs.pixels[pixel][WarpWorldOffsetFloat] =
                FarOffset + FarStep * static_cast<float>(pixel);
        }
    }
}

// Noise(위치, filter 폭)다. 위치는 피연산자 0(Float3) 또는 world 위치(Double3), filter 폭은
// 피연산자 1 첫 성분이다.
material::IrValueId BuildNoise(WarpCaseBuilder& b, const WarpCase& item) noexcept {
    const material::IrValueId position =
        (item.parameter2 & DoublePosition) != 0 ? b.WorldPosition() : b.Operand(0, 3);
    const material::IrValueId arguments[] = {position, b.Operand(1, 1)};
    const uint64 parameters[] = {
        item.parameter,
        Word(NoiseScale) | (Word(NoiseLevelScale) << material::IrLibraryHighWordShift),
        Word(NoiseOutputMin) | (Word(NoiseOutputMax) << material::IrLibraryHighWordShift)};
    return b.Pack(b.Take(b.Ir().Library(static_cast<uint32>(material::IrLibraryFunction::Noise),
                                        parameters, material::IrFloat(1), arguments)));
}

material::IrValueId BuildVectorNoise(WarpCaseBuilder& b, const WarpCase& item) noexcept {
    const material::IrValueId arguments[] = {b.Operand(0, 3)};
    const uint64 parameters[] = {item.parameter};
    return b.Take(b.Ir().Library(static_cast<uint32>(material::IrLibraryFunction::VectorNoise),
                                 parameters, material::IrFloat(4), arguments));
}

#define IGNIS_WARP_NOISE(caseName, word, flags, filler)                                            \
    {.name = caseName,                                                                             \
     .op = IrOp::Library,                                                                          \
     .build = BuildNoise,                                                                          \
     .low = {-PositionLimit, FilterLow, WarpDefaultLow, WarpDefaultLow},                           \
     .high = {PositionLimit, FilterHigh, WarpDefaultHigh, WarpDefaultHigh},                        \
     .tolerance = NoiseTolerance(word),                                                            \
     .fill = filler,                                                                               \
     .parameter = word,                                                                            \
     .parameter2 = flags}
#define IGNIS_WARP_VECTOR_NOISE(caseName, word)                                                    \
    {.name = caseName,                                                                             \
     .op = IrOp::Library,                                                                          \
     .build = BuildVectorNoise,                                                                    \
     IGNIS_WARP_FLOAT_RANGE(-PositionLimit, PositionLimit),                                        \
     .tolerance = WarpDriverDefined,                                                               \
     .parameter = word}

const WarpCase LibraryCases[] = {
    // Noise 함수마다(품질 1, turbulence, levels 3)다. 0–2는 LUT 함수다.
    IGNIS_WARP_NOISE("Noise.f0", NoiseWord(0, 1, true, false, 3, UnusedRepeat), 0, nullptr),
    IGNIS_WARP_NOISE("Noise.f1", NoiseWord(1, 1, true, false, 3, UnusedRepeat), 0, nullptr),
    IGNIS_WARP_NOISE("Noise.f2", NoiseWord(2, 1, true, false, 3, UnusedRepeat), 0, nullptr),
    IGNIS_WARP_NOISE("Noise.f3", NoiseWord(3, 1, true, false, 3, UnusedRepeat), 0, nullptr),
    IGNIS_WARP_NOISE("Noise.f4", NoiseWord(4, 1, true, false, 3, UnusedRepeat), 0, nullptr),
    IGNIS_WARP_NOISE("Noise.f5", NoiseWord(5, 1, true, false, 3, UnusedRepeat), 0, nullptr),
    // 범위 밖 함수 번호(MaterialNoise3D 기본 0)다.
    IGNIS_WARP_NOISE("Noise.f6", NoiseWord(6, 1, true, false, 3, UnusedRepeat), 0, nullptr),
    // 견본: 품질·tiling·levels·turbulence 거짓·Double3 위치다.
    IGNIS_WARP_NOISE("Noise.f3.quality4", NoiseWord(3, 4, true, false, 3, UnusedRepeat), 0,
                     nullptr),
    IGNIS_WARP_NOISE("Noise.f5.quality3", NoiseWord(5, 3, true, false, 2, UnusedRepeat), 0,
                     nullptr),
    IGNIS_WARP_NOISE("Noise.f1.tiling", NoiseWord(1, 1, true, true, 3, 32), 0, nullptr),
    IGNIS_WARP_NOISE("Noise.f3.tiling", NoiseWord(3, 2, true, true, 3, 16), 0, nullptr),
    IGNIS_WARP_NOISE("Noise.f4.levels6", NoiseWord(4, 1, false, false, 6, UnusedRepeat), 0,
                     nullptr),
    IGNIS_WARP_NOISE("Noise.f0.levels1", NoiseWord(0, 1, false, false, 1, UnusedRepeat), 0,
                     nullptr),
    IGNIS_WARP_NOISE("Noise.f3.double", NoiseWord(3, 1, true, false, 3, UnusedRepeat),
                     DoublePosition, FillDoublePosition),
    IGNIS_WARP_NOISE("Noise.f2.double", NoiseWord(2, 1, true, false, 3, UnusedRepeat),
                     DoublePosition, FillDoublePosition),
    // VectorNoise 함수마다(품질 1)와 범위 밖 5(기본 분기 = Voronoi)다.
    IGNIS_WARP_VECTOR_NOISE("VectorNoise.f0", VectorNoiseWord(0, 1, false, UnusedRepeat)),
    IGNIS_WARP_VECTOR_NOISE("VectorNoise.f1", VectorNoiseWord(1, 1, false, UnusedRepeat)),
    IGNIS_WARP_VECTOR_NOISE("VectorNoise.f2", VectorNoiseWord(2, 1, false, UnusedRepeat)),
    IGNIS_WARP_VECTOR_NOISE("VectorNoise.f3", VectorNoiseWord(3, 1, false, UnusedRepeat)),
    IGNIS_WARP_VECTOR_NOISE("VectorNoise.f4", VectorNoiseWord(4, 1, false, UnusedRepeat)),
    IGNIS_WARP_VECTOR_NOISE("VectorNoise.f5", VectorNoiseWord(5, 1, false, UnusedRepeat)),
    IGNIS_WARP_VECTOR_NOISE("VectorNoise.f0.tiling", VectorNoiseWord(0, 1, true, 16)),
    IGNIS_WARP_VECTOR_NOISE("VectorNoise.f4.quality3", VectorNoiseWord(4, 3, false, UnusedRepeat)),
    IGNIS_WARP_VECTOR_NOISE("VectorNoise.f4.tiling", VectorNoiseWord(4, 2, true, 8)),
};

#undef IGNIS_WARP_VECTOR_NOISE
#undef IGNIS_WARP_NOISE

} // namespace warp_library_cases_file

Span<const WarpCase> WarpLibraryCases() noexcept {
    return warp_library_cases_file::LibraryCases;
}

} // namespace rocks::bake_material_warp
