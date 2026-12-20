#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <GraphicsTypes/GraphicsPlatform.h>
#include <TestSupport/Test.h>
#include <TextureTools/TextureBuild.h>

#include <stdio.h>
#include <string.h>

// 굽기용 빌드 값 시험이다(Docs/Design/AssetSystem 12.13.1절 — Ignis 14.8.4절 "TextureTools API"):
// BuildTextureLinear는 BuildTexture와 같은 단계를 돌고, 쿠킹 LOD 편향을 하지 않으며, 고른 형식을
// GPU가 표본한 값에서 양자화만 뺀 RGBA32F 선형 값을 낸다(인코더 채널 배치 → 값 범위 → view
// swizzle).
using namespace rocks;
namespace texture_build_linear_tests_file {

using graphics::PixelFormat;

namespace {

// 시험 원본 한 변이다(블록 형식 4 × 4 한 블록).
constexpr uint32 Size = 4;
constexpr usize Channels = 4;

// RGBA32F 원본(texel 모두 같은 값) 설정과 byte다.
struct Source {
    explicit Source(Allocator& allocator) noexcept : bytes(allocator) {
    }

    TextureBuildSettings settings;
    Array<uint8> bytes;
};

void MakeSource(const float (&texel)[Channels], TextureCompressionSettings compression,
                Source& out) noexcept {
    out.settings = TextureBuildSettings{};
    out.settings.format = TextureSourceFormat::RGBA32F;
    out.settings.sizeX = Size;
    out.settings.sizeY = Size;
    out.settings.numSlices = 1;
    out.settings.srgb = false;
    out.settings.compression = compression;
    out.settings.mipGenSettings = TextureMipGenSettings::NoMipmaps;
    out.bytes.Clear();
    for (uint32 index = 0; index < Size * Size; ++index) {
        CHECK(
            out.bytes
                .TryAppend(Span<const uint8>(reinterpret_cast<const uint8*>(texel), sizeof(texel)))
                .IsOk());
    }
}

// 선형 빌드 첫 mip 첫 texel이다.
bool FirstTexel(Allocator& allocator, const Source& source, float (&out)[Channels]) noexcept {
    TextureBuildResult built(allocator);
    if (!BuildTextureLinear(allocator, source.settings, source.bytes.View(), built)) {
        return false;
    }

    if (built.pixelFormat != PixelFormat::RGBA32Float || built.srgb || built.mips.IsEmpty() ||
        built.mips[0].bytes.Size() != usize{Size} * Size * Channels * sizeof(float)) {
        return false;
    }

    memcpy(out, built.mips[0].bytes.Data(), sizeof(out));
    return true;
}

bool Same(const float (&value)[Channels], float r, float g, float b, float a) noexcept {
    const bool same = value[0] == r && value[1] == g && value[2] == b && value[3] == a;
    if (!same) {
        printf("  value (%g, %g, %g, %g), expected (%g, %g, %g, %g)\n",
               static_cast<double>(value[0]), static_cast<double>(value[1]),
               static_cast<double>(value[2]), static_cast<double>(value[3]), static_cast<double>(r),
               static_cast<double>(g), static_cast<double>(b), static_cast<double>(a));
    }

    return same;
}

} // namespace

// 출력이 RGBA32F인 설정(HDR_F32)이면 BuildTexture 결과와 bit가 같다(값 범위 ±FLT_MAX — 형식 변환
// 없음).
TEST(TextureBuildLinear_SingleFloatMatchesBuild) {
    SystemAllocator allocator;
    Source source(allocator);
    const float texel[Channels] = {3.5f, -2.0f, 70000.0f, 0.25f};
    MakeSource(texel, TextureCompressionSettings::HDR_F32, source);
    source.settings.mipGenSettings = TextureMipGenSettings::SimpleAverage;
    TextureBuildResult cooked(allocator);
    REQUIRE(BuildTexture(allocator, source.settings, source.bytes.View(), cooked).IsOk());
    REQUIRE(cooked.pixelFormat == PixelFormat::RGBA32Float);
    TextureBuildResult linear(allocator);
    REQUIRE(BuildTextureLinear(allocator, source.settings, source.bytes.View(), linear).IsOk());
    REQUIRE(linear.mips.Size() == cooked.mips.Size());
    for (usize mip = 0; mip < cooked.mips.Size(); ++mip) {
        REQUIRE(linear.mips[mip].bytes.Size() == cooked.mips[mip].bytes.Size());
        CHECK(memcmp(linear.mips[mip].bytes.Data(), cooked.mips[mip].bytes.Data(),
                     cooked.mips[mip].bytes.Size()) == 0);
    }
}

// 쿠킹 LOD 편향(mip 버리기)은 하지 않는다(UE 에디터 자원은 mip 전부 — 편향은 쿠킹 저장 때만).
TEST(TextureBuildLinear_NoCookBias) {
    SystemAllocator allocator;
    Source source(allocator);
    const float texel[Channels] = {0.5f, 0.5f, 0.5f, 1.0f};
    MakeSource(texel, TextureCompressionSettings::HDR_F32, source);
    source.settings.mipGenSettings = TextureMipGenSettings::SimpleAverage;
    source.settings.lodBias = 1;
    TextureBuildResult cooked(allocator);
    REQUIRE(BuildTexture(allocator, source.settings, source.bytes.View(), cooked).IsOk());
    TextureBuildResult linear(allocator);
    REQUIRE(BuildTextureLinear(allocator, source.settings, source.bytes.View(), linear).IsOk());
    REQUIRE(!linear.mips.IsEmpty() && !cooked.mips.IsEmpty());
    CHECK(linear.mips.Size() == cooked.mips.Size() + 1);
    CHECK(linear.mips[0].sizeX == Size);
    CHECK(cooked.mips[0].sizeX == Size / 2);
}

// 형식 표본 규칙: 인코더 채널 배치 → 값 범위(NaN → 0) → view swizzle.
TEST(TextureBuildLinear_FormatSampling) {
    SystemAllocator allocator;
    Source source(allocator);
    float value[Channels] = {};

    // Default 불투명(BC1): [0, 1]로 자르고 A = 1.
    {
        const float texel[Channels] = {2.0f, -0.5f, 0.25f, 1.0f};
        MakeSource(texel, TextureCompressionSettings::Default, source);
        REQUIRE(TextureBuildOutput(source.settings, false).pixelFormat == PixelFormat::BC1Unorm);
        REQUIRE(FirstTexel(allocator, source, value));
        CHECK(Same(value, 1.0f, 0.0f, 0.25f, 1.0f));
    }

    // HDR_Compressed(BC6H UF16): 음수 → 0, 65504로 자르고 A = 1.
    {
        const float texel[Channels] = {70000.0f, -3.0f, 1.5f, 0.25f};
        MakeSource(texel, TextureCompressionSettings::HDR_Compressed, source);
        REQUIRE(TextureBuildOutput(source.settings, false).pixelFormat == PixelFormat::BC6HUfloat);
        REQUIRE(FirstTexel(allocator, source, value));
        CHECK(Same(value, 65504.0f, 0.0f, 1.5f, 1.0f));
    }

    // Normalmap(Windows BC5): R·G만, swizzle (R, G, 0, 1).
    {
        const float texel[Channels] = {0.75f, 0.25f, 0.5f, 0.125f};
        MakeSource(texel, TextureCompressionSettings::Normalmap, source);
        REQUIRE(TextureBuildOutput(source.settings, false).pixelFormat == PixelFormat::BC5Unorm);
        REQUIRE(FirstTexel(allocator, source, value));
        CHECK(Same(value, 0.75f, 0.25f, 0.0f, 1.0f));
    }

    // HalfFloat(R16F, 항등 swizzle): 1채널 저장이라 G·B = 0, A = 1이고 ±65504로 자른다.
    {
        const float texel[Channels] = {70000.0f, 0.5f, 0.75f, 0.25f};
        MakeSource(texel, TextureCompressionSettings::HalfFloat, source);
        REQUIRE(TextureBuildOutput(source.settings, false).pixelFormat == PixelFormat::R16Float);
        REQUIRE(FirstTexel(allocator, source, value));
        CHECK(Same(value, 65504.0f, 0.0f, 0.0f, 1.0f));
    }

    // Alpha(BC4): R 복제 뒤 1채널 저장, swizzle (R, R, R, R) — [0, 1]로 자른다.
    {
        const float texel[Channels] = {0.25f, 0.5f, 0.75f, 0.125f};
        MakeSource(texel, TextureCompressionSettings::Alpha, source);
        REQUIRE(TextureBuildOutput(source.settings, false).pixelFormat == PixelFormat::BC4Unorm);
        REQUIRE(FirstTexel(allocator, source, value));
        CHECK(Same(value, 0.25f, 0.25f, 0.25f, 0.25f));
    }

    // BC7: 무알파 프로필(compressionNoAlpha)이면 A = 1, 알파 프로필이면 A를 담는다.
    {
        const float texel[Channels] = {0.25f, 0.5f, 2.0f, 0.25f};
        MakeSource(texel, TextureCompressionSettings::BC7, source);
        source.settings.compressionNoAlpha = true;
        REQUIRE(TextureBuildOutput(source.settings, false).pixelFormat == PixelFormat::BC7Unorm);
        REQUIRE(FirstTexel(allocator, source, value));
        CHECK(Same(value, 0.25f, 0.5f, 1.0f, 1.0f));
        source.settings.compressionNoAlpha = false;
        REQUIRE(FirstTexel(allocator, source, value));
        CHECK(Same(value, 0.25f, 0.5f, 1.0f, 0.25f));
    }

    // norm16 대체(G16 원본·norm16Supported 거짓 → R16F [0, 1]): R 복제, swizzle (R, R, R, R).
    {
        constexpr uint16 Half = 0x8000;
        constexpr float Unorm16Max = 65535.0f;
        MakeSource({}, TextureCompressionSettings::Grayscale, source);
        source.settings.format = TextureSourceFormat::G16;
        source.settings.norm16Supported = false;
        source.bytes.Clear();
        for (uint32 index = 0; index < Size * Size; ++index) {
            const uint8 bytes[sizeof(uint16)] = {static_cast<uint8>(Half & 0xff),
                                                 static_cast<uint8>(Half >> 8)};
            CHECK(source.bytes.TryAppend(Span<const uint8>(bytes, sizeof(bytes))).IsOk());
        }

        REQUIRE(TextureBuildOutput(source.settings, false).pixelFormat == PixelFormat::R16Float);
        REQUIRE(FirstTexel(allocator, source, value));
        const float expected = static_cast<float>(Half) / Unorm16Max;
        CHECK(Same(value, expected, expected, expected, expected));
    }

    // Android 노멀(ASTC NormalLa): RGB = R, A = G를 swizzle (R, A, 0, 1)로 읽어 (R, G, 0, 1).
    {
        const float texel[Channels] = {0.75f, 0.25f, 0.5f, 0.125f};
        MakeSource(texel, TextureCompressionSettings::Normalmap, source);
        source.settings.cookPlatform = static_cast<uint8>(graphics::GraphicsPlatform::Android);
        REQUIRE(FirstTexel(allocator, source, value));
        CHECK(Same(value, 0.75f, 0.25f, 0.0f, 1.0f));
    }
}

} // namespace texture_build_linear_tests_file
