#include <Base/InitializerList.h>
#include <Core/Hash/Sha256.h>
#include <Core/Math/MathUtility.h>
#include <RenderBase/LcgFractionStream.h>
#include <RenderBase/NoiseTextures.h>
#include <TestSupport/Test.h>

// noise 시스템 텍스처 시험이다(Docs/Design/RenderBase 11.5절): 두 테이블이 UE 5.8 알고리즘(독립
// Python 모델로 계산한 SHA-256 golden)과 byte 단위로 같고, desc·성질(2D 성분 값·A 0, 3D 경계 복제·A
// = 내적 + 127)이 맞는다. 팩이 두 텍스처를 만드는지는 BuiltinResourcesTests가 본다.
using namespace rocks;
using namespace rocks::render;

namespace noise_textures_tests_file {

// UE SystemTextures.cpp의 생성 절차를 따로 옮긴 Python 모델로 계산한 SHA-256이다(11.5절 8항).
constexpr char Gradient2DSha256[] =
    "b5912ef59469abca3ab27758ca0593fea07226ed3201e5f44dbb885dfa158d56";
constexpr char Gradient3DSha256[] =
    "fd01a19cf42c9e66bb281833ddb0620b77375d9c12f22c9fecdfe621146b8006";
// Tools/BlueNoise/generate.py 출력 테이블의 SHA-256이다(11.6절 6항).
constexpr char BlueNoiseSha256[] =
    "a0d9ba51b522c10064f3c184b9e832940ec7654760a4685e1f413043bf97fdbe";
// 파란 잡음 저주파 고리(DFT 반지름 < 8)의 평균 power 상한(전체 평균 대비 — 백색 잡음이면 1
// 근처)이다.
constexpr int32 BlueNoiseLowRadius = 8;
constexpr double BlueNoiseLowPowerRatio = 0.1;
constexpr double BlueNoiseTwoPi = 6.28318530717958647692;

bool DigestIs(Span<const uint8> bytes,
              const char (&expected)[Sha256Digest::HexBytes + 1]) noexcept {
    char hex[Sha256Digest::HexBytes + 1] = {};
    Sha256::Hash(bytes).ToHex(hex);
    for (usize index = 0; index < Sha256Digest::HexBytes; ++index) {
        if (hex[index] != expected[index]) {
            return false;
        }
    }

    return true;
}

// 3D 표 texel 하나의 시작 byte 위치다.
usize Texel3D(uint32 x, uint32 y, uint32 z) noexcept {
    constexpr uint32 Extent = PerlinGradient3DExtent;
    return (static_cast<usize>(z) * Extent * Extent + static_cast<usize>(y) * Extent + x) *
           NoiseTexelBytes;
}

TEST(RenderBase_NoiseTexturesMatchUeData) {
    const Span<const uint8> gradient2D = PerlinGradient2DTexels();
    const Span<const uint8> gradient3D = PerlinGradient3DTexels();
    REQUIRE(gradient2D.Size() == PerlinGradient2DBytes && PerlinGradient2DBytes == 65536);
    REQUIRE(gradient3D.Size() == PerlinGradient3DBytes && PerlinGradient3DBytes == 16384);
    CHECK(DigestIs(gradient2D, Gradient2DSha256));
    CHECK(DigestIs(gradient3D, Gradient3DSha256));
    // 앞 texel 넷(모델 출력 그대로 — 표 번호 5·7·6·9).
    const uint8 first2D[] = {0xff, 0x00, 0x88, 0x00, 0x00, 0x88, 0xff, 0x00,
                             0x88, 0x00, 0xff, 0x00, 0x00, 0x00, 0x88, 0x00};
    const uint8 first3D[] = {0xfe, 0xfe, 0x7f, 0x7f, 0xfe, 0x7f, 0x00, 0x80,
                             0x00, 0x00, 0x7f, 0x7d, 0x7f, 0xfe, 0xfe, 0x7f};
    for (usize index = 0; index < sizeof(first2D); ++index) {
        CHECK(gradient2D[index] == first2D[index]);
        CHECK(gradient3D[index] == first3D[index]);
    }

    // 2D: 성분은 0·0x88·0xff뿐이고 A는 0이다. 같은 seed의 두 번째 호출도 같은 byte다(정적 표).
    bool components = true;
    for (usize index = 0; index < gradient2D.Size(); ++index) {
        const uint8 value = gradient2D[index];
        components = components &&
                     (index % NoiseTexelBytes == 3 ? value == 0
                                                   : value == 0 || value == 0x88 || value == 0xff);
    }

    CHECK(components);
    CHECK(PerlinGradient2DTexels().Data() == gradient2D.Data());

    // 3D: 마지막 면은 첫 면의 복제이고, A는 성분(0·0x7f·0xfe → −1·0·1)과 좌표의 내적 + 127이다.
    constexpr uint32 Extent = PerlinGradient3DExtent;
    constexpr uint32 Last = Extent - 1;
    bool borders = true;
    bool dots = true;
    for (uint32 z = 0; z < Extent; ++z) {
        for (uint32 y = 0; y < Extent; ++y) {
            for (uint32 x = 0; x < Extent; ++x) {
                const usize at = Texel3D(x, y, z);
                const uint32 sx = x == Last ? 0 : x;
                const uint32 sy = y == Last ? 0 : y;
                const uint32 sz = z == Last ? 0 : z;
                const usize source = Texel3D(sx, sy, sz);
                int32 dot = 0;
                const int32 coordinates[3] = {static_cast<int32>(x), static_cast<int32>(y),
                                              static_cast<int32>(z)};
                for (uint32 channel = 0; channel < 3; ++channel) {
                    const uint8 value = gradient3D[at + channel];
                    borders = borders && value == gradient3D[source + channel];
                    dots = dots && (value == 0 || value == 0x7f || value == 0xfe);
                    dot += (value / 0x7f - 1) * coordinates[channel];
                }

                dots = dots && gradient3D[at + 3] == static_cast<uint8>(dot + 127);
            }
        }
    }

    CHECK(borders);
    CHECK(dots);
}

// LcgFractionStream은 UE FRandomStream과 같은 수열을 낸다(seed·mutate 식 Seed × 196314165 +
// 907633515, 분수 (Seed >> 9) × 2^-23 — 기대값은 따로 계산한 수). 상수식으로도 같다.
TEST(RenderBase_LcgFractionStreamMatchesUe) {
    LcgFractionStream stream(0xDE4DC0DEu);
    CHECK(stream.NextFraction() == 0.7221493721008301f);
    CHECK(stream.NextFraction() == 0.3354811668395996f);
    LcgFractionStream zero(0u);
    CHECK(zero.NextFraction() == static_cast<float>(907633515u >> 9) / 8388608.0f);
    CHECK(zero.State() == 907633515u);
    constexpr float folded = [] {
        LcgFractionStream constant(0xDE4DC0DEu);
        return constant.NextFraction();
    }();
    static_assert(folded == 0.7221493721008301f);
    // 분수는 [0, 1)이다.
    LcgFractionStream range(1u);
    bool inside = true;
    for (uint32 index = 0; index < 4096; ++index) {
        const float value = range.NextFraction();
        inside = inside && value >= 0.0f && value < 1.0f;
    }

    CHECK(inside);
}

// 건너뛰기는 하나씩 진행한 것과 같다(seed가 음수여도, 건너뛸 수가 0이거나 매우 커도).
TEST(RenderBase_LcgFractionStreamSkips) {
    for (const uint32 seed : {0u, 1u, 42u, static_cast<uint32>(-7)}) {
        LcgFractionStream stepped(seed);
        bool same = true;
        for (uint32 count = 0; count < 300; ++count) {
            LcgFractionStream skipped(seed);
            skipped.Skip(count);
            same = same && skipped.State() == stepped.State();
            (void)stepped.NextFraction();
        }

        CHECK(same);
        // 주기가 2^32라 2^32 − 1번 뒤에 한 번 더 가면 처음 상태다.
        LcgFractionStream around(seed);
        around.Skip(0xFFFFFFFFu);
        around.Skip(1);
        CHECK(around.State() == seed);
    }
}

TEST(RenderBase_BlueNoiseTable) {
    const Span<const uint8> table = BlueNoise2DTexels();
    REQUIRE(table.Size() == BlueNoise2DBytes);
    CHECK(DigestIs(table, BlueNoiseSha256));
    // 8bit 값마다 texel 64개다(고른 분포).
    uint32 counts[256] = {};
    for (const uint8 value : table) {
        ++counts[value];
    }

    bool uniform = true;
    for (const uint32 count : counts) {
        uniform = uniform && count == BlueNoise2DBytes / 256;
    }

    CHECK(uniform);
    // 저주파 power: 평균을 뺀 값의 DFT를 반지름 < 8 고리에서만 계산해 Parseval 전체 평균과
    // 비교한다.
    constexpr int32 Extent = static_cast<int32>(BlueNoise2DExtent);
    double values[BlueNoise2DBytes];
    double mean = 0.0;
    for (usize index = 0; index < BlueNoise2DBytes; ++index) {
        values[index] = (table[index] + 0.5) / 256.0;
        mean += values[index];
    }

    mean /= static_cast<double>(BlueNoise2DBytes);
    double energy = 0.0;
    for (double& value : values) {
        value -= mean;
        energy += value * value;
    }

    double cosines[Extent];
    double sines[Extent];
    for (int32 index = 0; index < Extent; ++index) {
        cosines[index] = math::Cos(BlueNoiseTwoPi * index / Extent);
        sines[index] = math::Sin(BlueNoiseTwoPi * index / Extent);
    }

    double lowPower = 0.0;
    uint32 lowCount = 0;
    for (int32 ky = -BlueNoiseLowRadius; ky <= BlueNoiseLowRadius; ++ky) {
        for (int32 kx = -BlueNoiseLowRadius; kx <= BlueNoiseLowRadius; ++kx) {
            const int32 squared = kx * kx + ky * ky;
            if (squared == 0 || squared >= BlueNoiseLowRadius * BlueNoiseLowRadius) {
                continue;
            }

            double real = 0.0;
            double imaginary = 0.0;
            for (int32 y = 0; y < Extent; ++y) {
                for (int32 x = 0; x < Extent; ++x) {
                    const int32 phase = ((kx * x + ky * y) % Extent + Extent) % Extent;
                    const double value = values[y * Extent + x];
                    real += value * cosines[phase];
                    imaginary -= value * sines[phase];
                }
            }

            lowPower += real * real + imaginary * imaginary;
            ++lowCount;
        }
    }

    // Parseval: 모든 주파수 power 합 = N · Σx², 0 주파수는 평균을 뺐으므로 0이다.
    const double count = static_cast<double>(BlueNoise2DBytes);
    const double averagePower = count * energy / (count - 1.0);
    REQUIRE(lowCount > 0);
    CHECK(lowPower / lowCount < BlueNoiseLowPowerRatio * averagePower);

    const graphics::TextureDesc desc = BlueNoise2DDesc();
    CHECK(desc.dimension == graphics::TextureDimension::Texture2D &&
          desc.width == BlueNoise2DExtent && desc.height == BlueNoise2DExtent && desc.depth == 1 &&
          desc.mipLevels == 1);
    CHECK(desc.format == graphics::PixelFormat::R8Unorm &&
          desc.usage == graphics::TextureUsage::Sampled);
    CHECK(desc.sampler.filter == graphics::Filter::Point &&
          desc.sampler.addressU == graphics::AddressMode::Wrap &&
          desc.sampler.addressV == graphics::AddressMode::Wrap && !desc.sampler.comparison);
    CHECK(graphics::TextureMipPlaneBytes(desc, 0, 0) == BlueNoise2DBytes);
}

TEST(RenderBase_NoiseTextureDescs) {
    const graphics::TextureDesc gradient2D = PerlinGradient2DDesc();
    CHECK(gradient2D.dimension == graphics::TextureDimension::Texture2D);
    CHECK(gradient2D.width == PerlinGradient2DExtent &&
          gradient2D.height == PerlinGradient2DExtent && gradient2D.depth == 1 &&
          gradient2D.arraySize == 1 && gradient2D.mipLevels == 1);
    CHECK(gradient2D.format == graphics::PixelFormat::RGBA8Unorm);
    CHECK(gradient2D.usage == graphics::TextureUsage::Sampled && gradient2D.sampleCount == 1);
    CHECK(gradient2D.sampler.filter == graphics::Filter::Point &&
          gradient2D.sampler.addressU == graphics::AddressMode::Wrap &&
          gradient2D.sampler.addressV == graphics::AddressMode::Wrap &&
          gradient2D.sampler.addressW == graphics::AddressMode::Wrap &&
          !gradient2D.sampler.comparison);
    CHECK(graphics::TextureMipPlaneBytes(gradient2D, 0, 0) == PerlinGradient2DBytes);

    const graphics::TextureDesc gradient3D = PerlinGradient3DDesc();
    CHECK(gradient3D.dimension == graphics::TextureDimension::Texture3D);
    CHECK(gradient3D.width == PerlinGradient3DExtent &&
          gradient3D.height == PerlinGradient3DExtent &&
          gradient3D.depth == PerlinGradient3DExtent && gradient3D.arraySize == 1 &&
          gradient3D.mipLevels == 1);
    CHECK(gradient3D.format == graphics::PixelFormat::RGBA8Unorm);
    CHECK(gradient3D.sampler.filter == graphics::Filter::Bilinear &&
          gradient3D.sampler.addressU == graphics::AddressMode::Wrap &&
          gradient3D.sampler.addressV == graphics::AddressMode::Wrap &&
          gradient3D.sampler.addressW == graphics::AddressMode::Wrap &&
          !gradient3D.sampler.comparison);
    CHECK(graphics::TextureMipPlaneBytes(gradient3D, 0, 0) == PerlinGradient3DBytes);
}

} // namespace noise_textures_tests_file
