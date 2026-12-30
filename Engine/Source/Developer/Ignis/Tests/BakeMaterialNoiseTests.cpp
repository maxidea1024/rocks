// 머티리얼 해석기 Noise 이식 시험이다(Docs/Design/Ignis 14.9.2절 IG4a2b "라이브러리"·14.9.7절).
// 기대값은 원문 식에서 손으로 낸 값(격자점·원점), RenderBase noise 표 byte, 따로 옮긴 PCG 정수
// hash다. 원문 전체와의 대조는 IG4a2c WARP 하네스가 한다.
#include "../Private/Material/BakeMaterialNoise.h"

#include <Platform/Memory.h>
#include <RenderBase/NoiseTextures.h>
#include <TestSupport/Test.h>

using namespace rocks;
namespace bake_material_noise_tests_file {

using namespace rocks::bake_material_noise;

namespace {

constexpr float ByteMax = 255.0f;
constexpr uint32 Function2DTex = 0;
constexpr uint32 FunctionGradientTex = 1;
constexpr uint32 FunctionPerlinTex3D = 2;
constexpr uint32 FunctionGradientAlu = 3;
constexpr uint32 FunctionValueAlu = 4;
constexpr uint32 FunctionVoronoi = 5;
constexpr uint32 NoiseFunctionCount = 6;
constexpr uint32 VectorFunctionCount = 5;
constexpr uint32 VectorFunctionVoronoi = 4;
constexpr float NoiseBound = 4.0f;

uint32 Bits(float value) noexcept {
    uint32 bits = 0;
    platform::MemoryCopy(&bits, &value, sizeof(bits));
    return bits;
}

bool SameBits(NoiseFloat4 a, NoiseFloat4 b) noexcept {
    return Bits(a.x) == Bits(b.x) && Bits(a.y) == Bits(b.y) && Bits(a.z) == Bits(b.z) &&
           Bits(a.w) == Bits(b.w);
}

bool Finite(float value) noexcept {
    return value == value && value < NoiseBound && value > -NoiseBound;
}

// UE Rand3DPCG16을 따로 옮긴 정수 hash다(평가기 구현과 다른 표기 — LCG 뒤 Feistel 여섯 단계).
void ReferencePcg16(int32 px, int32 py, int32 pz, uint32 (&out)[3]) noexcept {
    uint32 v[3] = {static_cast<uint32>(px), static_cast<uint32>(py), static_cast<uint32>(pz)};
    for (uint32& component : v) {
        component = component * 1664525u + 1013904223u;
    }

    for (uint32 round = 0; round < 2; ++round) {
        v[0] += v[1] * v[2];
        v[1] += v[2] * v[0];
        v[2] += v[0] * v[1];
    }

    for (uint32 index = 0; index < 3; ++index) {
        out[index] = v[index] >> 16;
    }
}

BakeMaterialNoiseSettings Settings(uint32 function) noexcept {
    BakeMaterialNoiseSettings settings;
    settings.function = static_cast<int32>(function);
    settings.quality = 1;
    settings.levels = 1;
    settings.outputMin = 0.0f;
    settings.outputMax = 1.0f;
    return settings;
}

} // namespace

// 2D 표: texel 중심 uv는 그 texel byte × 2 / 255 − 1이고, uv ± 1(wrap)과 음수 좌표도 같은
// texel이다.
TEST(BakeMaterialNoise_GradientTexelMatchesTable) {
    const Span<const uint8> texels = render::PerlinGradient2DTexels();
    constexpr uint32 Extent = render::PerlinGradient2DExtent;
    const uint32 probes[][2] = {{0, 0}, {1, 0}, {127, 5}, {64, 127}, {31, 90}};
    for (const auto& probe : probes) {
        const float u = (static_cast<float>(probe[0]) + 0.5f) / static_cast<float>(Extent);
        const float v = (static_cast<float>(probe[1]) + 0.5f) / static_cast<float>(Extent);
        const usize offset =
            (static_cast<usize>(probe[1]) * Extent + probe[0]) * render::NoiseTexelBytes;
        const NoiseFloat3 expected = {
            static_cast<float>(texels[offset]) / ByteMax * 2.0f - 1.0f,
            static_cast<float>(texels[offset + 1]) / ByteMax * 2.0f - 1.0f,
            static_cast<float>(texels[offset + 2]) / ByteMax * 2.0f - 1.0f};
        const float shifts[] = {0.0f, 1.0f, -1.0f, 3.0f};
        for (const float shift : shifts) {
            const NoiseFloat3 actual = NoiseGradientTexel(u + shift, v - shift);
            CHECK(Bits(actual.x) == Bits(expected.x));
            CHECK(Bits(actual.y) == Bits(expected.y));
            CHECK(Bits(actual.z) == Bits(expected.z));
        }
    }
}

// 3D 표: texel 중심은 filter 무게가 0이라 그 texel byte / 255 그대로다. 두 texel 사이 가운데는 두
// 값의 평균이고, 끝 texel 다음은 wrap으로 첫 texel이다.
TEST(BakeMaterialNoise_VolumeSampleMatchesTable) {
    const Span<const uint8> texels = render::PerlinGradient3DTexels();
    constexpr uint32 Extent = render::PerlinGradient3DExtent;
    const auto texel = [&texels](uint32 x, uint32 y, uint32 z, uint32 channel) {
        const usize offset =
            ((static_cast<usize>(z) * Extent + y) * Extent + x) * render::NoiseTexelBytes;
        return static_cast<float>(texels[offset + channel]) / ByteMax;
    };

    const auto center = [](uint32 index) {
        return (static_cast<float>(index) + 0.5f) / static_cast<float>(Extent);
    };

    const uint32 probes[][3] = {{0, 0, 0}, {3, 7, 11}, {15, 15, 15}, {8, 0, 15}};
    for (const auto& probe : probes) {
        const NoiseFloat4 sample =
            NoiseVolumeSample({center(probe[0]), center(probe[1]), center(probe[2])});
        CHECK(Bits(sample.x) == Bits(texel(probe[0], probe[1], probe[2], 0)));
        CHECK(Bits(sample.y) == Bits(texel(probe[0], probe[1], probe[2], 1)));
        CHECK(Bits(sample.z) == Bits(texel(probe[0], probe[1], probe[2], 2)));
        CHECK(Bits(sample.w) == Bits(texel(probe[0], probe[1], probe[2], 3)));
    }

    // x 방향 반 texel: 0.5 × a + 0.5 × b(무게가 정확해 bit가 같다).
    const NoiseFloat4 between =
        NoiseVolumeSample({1.0f / static_cast<float>(Extent), center(2), center(4)});
    CHECK(Bits(between.w) == Bits(0.5f * texel(0, 2, 4, 3) + 0.5f * texel(1, 2, 4, 3)));
    // 마지막 texel과 다음(wrap → 0)의 가운데다.
    const NoiseFloat4 wrapped = NoiseVolumeSample({1.0f, center(2), center(4)});
    CHECK(Bits(wrapped.w) == Bits(0.5f * texel(15, 2, 4, 3) + 0.5f * texel(0, 2, 4, 3)));
}

// 격자점에서 gradient noise(ALU·LUT)는 0이라 Noise 결과는 출력 범위 가운데, turbulence면 최소다.
// value noise는 원점 seed 0 → RandBbs(0) = 0 → −1이라 최소다.
TEST(BakeMaterialNoise_LatticePointValues) {
    const NoiseFloat3 lattice[] = {{0.0f, 0.0f, 0.0f}, {3.0f, -2.0f, 7.0f}, {-11.0f, 5.0f, 1.0f}};
    const uint32 gradientFunctions[] = {FunctionGradientAlu, FunctionGradientTex};
    for (const uint32 function : gradientFunctions) {
        for (const NoiseFloat3& position : lattice) {
            BakeMaterialNoiseSettings settings = Settings(function);
            settings.repeatSize = 64.0f;
            settings.outputMin = -3.0f;
            settings.outputMax = 5.0f;
            CHECK(BakeMaterialNoise(position, 0.0f, settings) == 1.0f);
            settings.turbulence = true;
            settings.levels = 4;
            CHECK(BakeMaterialNoise(position, 0.0f, settings) == -3.0f);
        }
    }

    const BakeMaterialNoiseSettings value = Settings(FunctionValueAlu);
    CHECK(BakeMaterialNoise({0.0f, 0.0f, 0.0f}, 0.0f, value) == 0.0f);
    // PerlinTex3D 원점: texel (0, 0, 0)의 A = 내적 0 + 127이라 d ≈ 0, 결과 ≈ 0.
    BakeMaterialNoiseSettings perlin = Settings(FunctionPerlinTex3D);
    perlin.outputMin = -1.0f;
    const float origin = BakeMaterialNoise({0.0f, 0.0f, 0.0f}, 0.0f, perlin);
    CHECK(origin > -1.0e-5f && origin < 1.0e-5f);
}

// filterWidth ≥ 1이면 첫 옥타브 무게가 saturate(1 − w) = 0이라 결과는 0.5 쪽(lerp 가운데)이다.
// 나머지 함수 번호는 원문 기본 분기(0)다.
TEST(BakeMaterialNoise_FilterWidthAndDefaultFunction) {
    for (uint32 function = 0; function < NoiseFunctionCount; ++function) {
        const BakeMaterialNoiseSettings settings = Settings(function);
        CHECK(BakeMaterialNoise({0.3f, 1.7f, -2.2f}, 1.0f, settings) == 0.5f);
    }

    const BakeMaterialNoiseSettings unknown = Settings(NoiseFunctionCount + 3);
    CHECK(BakeMaterialNoise({0.3f, 1.7f, -2.2f}, 0.0f, unknown) == 0.5f);
}

// VectorNoise 0(cellnoise)은 floor(위치) 칸의 PCG hash / 0xffff, w는 1이다.
TEST(BakeMaterialNoise_CellnoiseMatchesPcg) {
    const NoiseFloat3 positions[] = {
        {0.25f, 0.5f, 0.75f}, {-3.5f, 12.25f, 7.0f}, {100.9f, -0.1f, 2.0f}};
    const int32 cells[][3] = {{0, 0, 0}, {-4, 12, 7}, {100, -1, 2}};
    for (uint32 index = 0; index < 3; ++index) {
        uint32 hash[3] = {};
        ReferencePcg16(cells[index][0], cells[index][1], cells[index][2], hash);
        const NoiseFloat4 result = BakeMaterialVectorNoise(positions[index], 1, 0, false, 0.0f);
        CHECK(result.x == static_cast<float>(hash[0]) / 65535.0f);
        CHECK(result.y == static_cast<float>(hash[1]) / 65535.0f);
        CHECK(result.z == static_cast<float>(hash[2]) / 65535.0f);
        CHECK(result.w == 1.0f);
    }

    // tiling: 반복 크기 4면 (5.5, 1, 2) 칸은 (1, 1, 2) 칸과 같다.
    const NoiseFloat4 tiled = BakeMaterialVectorNoise({5.5f, 1.0f, 2.0f}, 1, 0, true, 4.0f);
    const NoiseFloat4 base = BakeMaterialVectorNoise({1.5f, 1.0f, 2.0f}, 1, 0, false, 0.0f);
    CHECK(SameBits(tiled, base));
}

// 모든 함수 번호·품질이 유한한 값을 내고, 같은 입력은 같은 bit다. curl(3)은 gradient(2)와 다른
// 값이다.
TEST(BakeMaterialNoise_AllFunctionsDeterministic) {
    const NoiseFloat3 position = {1.37f, -4.21f, 9.83f};
    for (uint32 function = 0; function < NoiseFunctionCount; ++function) {
        for (int32 quality = 1; quality <= 4; ++quality) {
            BakeMaterialNoiseSettings settings = Settings(function);
            settings.quality = quality;
            settings.levels = 3;
            settings.tiling = function != Function2DTex;
            settings.repeatSize = 16.0f;
            const float first = BakeMaterialNoise(position, 0.01f, settings);
            const float second = BakeMaterialNoise(position, 0.01f, settings);
            CHECK(Bits(first) == Bits(second));
            CHECK(Finite(first));
        }
    }

    for (uint32 function = 0; function < VectorFunctionCount; ++function) {
        for (int32 quality = 1; quality <= 4; ++quality) {
            const NoiseFloat4 first = BakeMaterialVectorNoise(
                position, quality, static_cast<int32>(function), true, 8.0f);
            const NoiseFloat4 second = BakeMaterialVectorNoise(
                position, quality, static_cast<int32>(function), true, 8.0f);
            CHECK(SameBits(first, second));
            // Voronoi의 xyz는 가장 가까운 점의 위치다(값 범위는 넣은 위치에서 잰다).
            const NoiseFloat3 origin =
                function == VectorFunctionVoronoi ? position : NoiseFloat3{0.0f, 0.0f, 0.0f};
            CHECK(Finite(first.x - origin.x) && Finite(first.y - origin.y) &&
                  Finite(first.z - origin.z) && Finite(first.w));
        }
    }

    const NoiseFloat4 gradient = BakeMaterialVectorNoise(position, 1, 2, false, 0.0f);
    const NoiseFloat4 curl = BakeMaterialVectorNoise(position, 1, 3, false, 0.0f);
    CHECK(!SameBits(gradient, curl));
    // Voronoi(4 이상은 원문 기본 분기 — 같은 값)다.
    CHECK(SameBits(BakeMaterialVectorNoise(position, 2, 4, false, 0.0f),
                   BakeMaterialVectorNoise(position, 2, 9, false, 0.0f)));
    (void)FunctionVoronoi;
}

// tiling 크기 0: frac(v / 0)이 NaN이라 칸 seed는 고정값 0이다(14.9.2절 — 어느 위치든 (0, 0, 0) 칸,
// WARP 대조에서는 뺀다). ALU 함수도 같은 입력에 같은 bit다.
TEST(BakeMaterialNoise_TilingSizeZero) {
    uint32 hash[3] = {};
    ReferencePcg16(0, 0, 0, hash);
    const NoiseFloat3 positions[] = {{5.5f, 1.0f, 2.0f}, {-3.25f, 0.0f, 7.0f}};
    for (const NoiseFloat3& position : positions) {
        const NoiseFloat4 result = BakeMaterialVectorNoise(position, 1, 0, true, 0.0f);
        CHECK(result.x == static_cast<float>(hash[0]) / 65535.0f);
        CHECK(result.y == static_cast<float>(hash[1]) / 65535.0f);
        CHECK(result.z == static_cast<float>(hash[2]) / 65535.0f);
        CHECK(result.w == 1.0f);
    }

    BakeMaterialNoiseSettings settings = Settings(FunctionGradientAlu);
    settings.tiling = true;
    settings.repeatSize = 0.0f;
    const float first = BakeMaterialNoise(positions[0], 0.0f, settings);
    CHECK(Bits(first) == Bits(BakeMaterialNoise(positions[0], 0.0f, settings)));
}

// Double 위치는 tile 안 오프셋으로 낮춘 float 판과 같다(작은 값은 tile 0 — 그대로).
TEST(BakeMaterialNoise_DoublePositionLowersToTile) {
    const BakeMaterialNoiseSettings settings = Settings(FunctionGradientAlu);
    const material::MaterialDoubleParts small[3] = {{0.0f, 1.25f}, {0.0f, -3.5f}, {0.0f, 7.75f}};
    CHECK(Bits(BakeMaterialNoiseDouble(small, 0.0f, settings)) ==
          Bits(BakeMaterialNoise({1.25f, -3.5f, 7.75f}, 0.0f, settings)));
    // tile 1 + offset −2,097,150 → 정규화 tile 0, 오프셋 2.
    const material::MaterialDoubleParts tiled[3] = {
        {1.0f, -2097150.0f}, {0.0f, 0.5f}, {0.0f, 0.5f}};
    CHECK(Bits(BakeMaterialNoiseDouble(tiled, 0.0f, settings)) ==
          Bits(BakeMaterialNoise({2.0f, 0.5f, 0.5f}, 0.0f, settings)));
}

} // namespace bake_material_noise_tests_file
