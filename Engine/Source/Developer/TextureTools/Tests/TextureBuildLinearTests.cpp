#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <GraphicsTypes/GraphicsPlatform.h>
#include <TestSupport/Test.h>
#include <TextureTools/TextureBuild.h>
#include <TextureTools/TextureCook.h>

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

// 선형 빌드 첫 mip 첫 texel이다(swizzle이 있으면 결과 swizzle도 쓴다).
bool FirstTexel(Allocator& allocator, const Source& source, float (&out)[Channels],
                TextureLinearChannels channels = TextureLinearChannels::Swizzled,
                TextureSwizzle* swizzle = nullptr) noexcept {
    TextureBuildResult built(allocator);
    if (!BuildTextureLinear(allocator, source.settings, source.bytes.View(), built, {}, nullptr,
                            channels)) {
        return false;
    }

    for (usize index = 0; swizzle != nullptr && index < Channels; ++index) {
        swizzle[index] = built.swizzle[index];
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

bool SameSwizzle(const TextureSwizzle (&value)[Channels], TextureSwizzle r, TextureSwizzle g,
                 TextureSwizzle b, TextureSwizzle a) noexcept {
    return value[0] == r && value[1] == g && value[2] == b && value[3] == a;
}

// 크기 대조 경우 하나다. edit은 기본 설정(RGBA32F Texture2D·SimpleAverage)을 바꾼다.
struct ShapeCase {
    const char* name;
    void (*edit)(TextureBuildSettings& settings);
};

// 거리장 설정이다(둘레 여백이 크기에 더해지는 유일한 경우 — 해석이 함께 쓰는 압축·mip 조합).
void DistanceFieldShape(TextureBuildSettings& settings) noexcept {
    settings.compression = TextureCompressionSettings::HalfFloat;
    settings.mipGenSettings = TextureMipGenSettings::NoMipmaps;
    settings.distanceFieldSpread = 2;
}

// 설정이 요구하는 byte 수의 원본(texel 0.5)이다.
void FillSource(const TextureBuildSettings& settings, Array<uint8>& bytes) noexcept {
    const bool volume = settings.dimension == TextureDimension::Volume;
    uint64 texels = 0;
    for (uint32 mip = 0; mip < settings.sourceMips; ++mip) {
        const auto extent = [mip](uint32 value) noexcept {
            const uint32 shrunk = value >> mip;
            return uint64{shrunk > 0 ? shrunk : 1u};
        };
        const uint64 slices = volume ? extent(settings.numSlices) : settings.numSlices;
        texels += extent(settings.sizeX) * extent(settings.sizeY) * slices;
    }

    const float texel[Channels] = {0.5f, 0.5f, 0.5f, 1.0f};
    bytes.Clear();
    for (uint64 index = 0; index < texels; ++index) {
        CHECK(
            bytes.TryAppend(Span<const uint8>(reinterpret_cast<const uint8*>(texel), sizeof(texel)))
                .IsOk());
    }
}

TextureBuildSettings ShapeSettings(const ShapeCase& one) noexcept {
    TextureBuildSettings settings;
    settings.format = TextureSourceFormat::RGBA32F;
    settings.sizeX = 16;
    settings.sizeY = 16;
    settings.numSlices = 1;
    settings.srgb = false;
    settings.compression = TextureCompressionSettings::HDR_F32;
    settings.mipGenSettings = TextureMipGenSettings::SimpleAverage;
    one.edit(settings);
    return settings;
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

// Stored는 view swizzle을 적용하지 않은 값(항등 view로 읽은 값)이고, 적용하지 않은 swizzle을 결과로
// 알린다(Ignis IGD57). 단일 채널 형식은 (r, 0, 0, 1)이다.
TEST(TextureBuildLinear_StoredChannels) {
    SystemAllocator allocator;
    Source source(allocator);
    float value[Channels] = {};
    TextureSwizzle swizzle[Channels] = {};
    constexpr auto R = TextureSwizzle::R;
    constexpr auto G = TextureSwizzle::G;
    constexpr auto A = TextureSwizzle::A;

    // Alpha(BC4): Swizzled면 (r, r, r, r)인 값이 (r, 0, 0, 1)이다.
    {
        const float texel[Channels] = {0.25f, 0.5f, 0.75f, 0.125f};
        MakeSource(texel, TextureCompressionSettings::Alpha, source);
        REQUIRE(FirstTexel(allocator, source, value, TextureLinearChannels::Stored, swizzle));
        CHECK(Same(value, 0.25f, 0.0f, 0.0f, 1.0f));
        CHECK(SameSwizzle(swizzle, R, R, R, R));
        REQUIRE(FirstTexel(allocator, source, value, TextureLinearChannels::Swizzled, swizzle));
        CHECK(SameSwizzle(swizzle, R, G, TextureSwizzle::B, A));
    }

    // Normalmap BC5: 두 값이 같다.
    {
        const float texel[Channels] = {0.75f, 0.25f, 0.5f, 0.125f};
        MakeSource(texel, TextureCompressionSettings::Normalmap, source);
        REQUIRE(FirstTexel(allocator, source, value, TextureLinearChannels::Stored, swizzle));
        CHECK(Same(value, 0.75f, 0.25f, 0.0f, 1.0f));
    }

    // Android 노멀(ASTC NormalLa): 저장 채널은 RGB = R, A = G이고 swizzle이 Y의 자리(A)를 알린다.
    {
        const float texel[Channels] = {0.75f, 0.25f, 0.5f, 0.125f};
        MakeSource(texel, TextureCompressionSettings::Normalmap, source);
        source.settings.cookPlatform = static_cast<uint8>(graphics::GraphicsPlatform::Android);
        REQUIRE(FirstTexel(allocator, source, value, TextureLinearChannels::Stored, swizzle));
        CHECK(Same(value, 0.75f, 0.75f, 0.75f, 0.25f));
        CHECK(SameSwizzle(swizzle, R, A, TextureSwizzle::Zero, TextureSwizzle::One));
    }
}

// DescribeTextureLinear의 크기·slice·mip 수는 BuildTextureLinear 결과와, 쿠킹 칸은 BuildTexture
// 결과와 같다.
TEST(TextureBuildLinear_DescribeMatchesBuild) {
    const ShapeCase cases[] = {
        {"plain", [](TextureBuildSettings&) {}},
        {"non-power-of-two",
         [](TextureBuildSettings& settings) {
             settings.sizeX = 12;
             settings.sizeY = 5;
         }},
        {"max size", [](TextureBuildSettings& settings) { settings.maxTextureSize = 4; }},
        {"cook bias", [](TextureBuildSettings& settings) { settings.lodBias = 2; }},
        {"no mipmaps",
         [](TextureBuildSettings& settings) {
             settings.mipGenSettings = TextureMipGenSettings::NoMipmaps;
         }},
        {"pad to square",
         [](TextureBuildSettings& settings) {
             settings.sizeX = 12;
             settings.sizeY = 5;
             settings.powerOfTwoMode = TexturePowerOfTwoSetting::PadToSquarePowerOfTwo;
         }},
        {"existing mips",
         [](TextureBuildSettings& settings) {
             settings.mipGenSettings = TextureMipGenSettings::LeaveExistingMips;
             settings.sourceMips = 3;
         }},
        {"existing mips over max size",
         [](TextureBuildSettings& settings) {
             settings.mipGenSettings = TextureMipGenSettings::LeaveExistingMips;
             settings.sourceMips = 3;
             settings.maxTextureSize = 8;
         }},
        {"cube",
         [](TextureBuildSettings& settings) {
             settings.dimension = TextureDimension::TextureCube;
             settings.numSlices = 6;
         }},
        {"longitude latitude cube",
         [](TextureBuildSettings& settings) {
             settings.dimension = TextureDimension::TextureCube;
             settings.sizeX = 32;
             settings.longLatCubemap = true;
         }},
        {"array",
         [](TextureBuildSettings& settings) {
             settings.dimension = TextureDimension::Texture2DArray;
             settings.numSlices = 3;
         }},
        {"volume",
         [](TextureBuildSettings& settings) {
             settings.dimension = TextureDimension::Volume;
             settings.numSlices = 20;
         }},
        {"volume over max size",
         [](TextureBuildSettings& settings) {
             settings.dimension = TextureDimension::Volume;
             settings.numSlices = 20;
             settings.maxTextureSize = 8;
         }},
        {"distance field", DistanceFieldShape},
        {"distance field over max size",
         [](TextureBuildSettings& settings) {
             DistanceFieldShape(settings);
             settings.maxTextureSize = 12;
         }},
    };
    SystemAllocator allocator;
    for (const ShapeCase& one : cases) {
        const TextureBuildSettings settings = ShapeSettings(one);
        Array<uint8> bytes(allocator);
        FillSource(settings, bytes);
        TextureLinearInfo info;
        TextureBuildFailure failure;
        TextureBuildResult linear(allocator);
        TextureBuildResult cooked(allocator);
        const bool ready = DescribeTextureLinear(settings, info, failure).IsOk() &&
                           BuildTextureLinear(allocator, settings, bytes.View(), linear).IsOk() &&
                           BuildTexture(allocator, settings, bytes.View(), cooked).IsOk() &&
                           !linear.mips.IsEmpty() && !cooked.mips.IsEmpty();
        const bool same =
            ready && info.sizeX == linear.mips[0].sizeX && info.sizeY == linear.mips[0].sizeY &&
            info.sizeZ == linear.mips[0].sizeZ && info.numSlices == linear.numSlices &&
            info.numMips == linear.mips.Size() && info.cookedSizeX == cooked.mips[0].sizeX &&
            info.cookedSizeY == cooked.mips[0].sizeY && info.cookedMips == cooked.mips.Size();
        if (!same) {
            printf("  %s: ready %d, %u x %u x %u, %u slices, %u mips\n", one.name, ready ? 1 : 0,
                   info.sizeX, info.sizeY, info.sizeZ, info.numSlices, info.numMips);
        }

        CHECK(same);
    }
}

// 잘못된 설정은 픽셀을 읽지 않는 DescribeTextureLinear도 빌드와 같은 진단으로 거부한다.
TEST(TextureBuildLinear_DescribeFailsLikeBuild) {
    const ShapeCase cases[] = {
        {"hidden compression",
         [](TextureBuildSettings& settings) {
             constexpr uint8 HiddenLq = 13;
             settings.compression = static_cast<TextureCompressionSettings>(HiddenLq);
         }},
        {"too many source mips", [](TextureBuildSettings& settings) { settings.sourceMips = 9; }},
        {"cube slices",
         [](TextureBuildSettings& settings) {
             settings.dimension = TextureDimension::TextureCube;
             settings.numSlices = 5;
         }},
        {"cube shape",
         [](TextureBuildSettings& settings) {
             settings.dimension = TextureDimension::TextureCube;
             settings.numSlices = 6;
             settings.sizeY = 8;
         }},
        {"resized existing mips",
         [](TextureBuildSettings& settings) {
             settings.sizeX = 12;
             settings.mipGenSettings = TextureMipGenSettings::LeaveExistingMips;
             settings.powerOfTwoMode = TexturePowerOfTwoSetting::StretchToPowerOfTwo;
         }},
        {"downscale with mips", [](TextureBuildSettings& settings) { settings.downscale = 2.0f; }},
        {"distance field compression",
         [](TextureBuildSettings& settings) {
             settings.distanceFieldSpread = 2;
             settings.mipGenSettings = TextureMipGenSettings::NoMipmaps;
         }},
        {"longitude latitude slices",
         [](TextureBuildSettings& settings) {
             settings.dimension = TextureDimension::TextureCube;
             settings.numSlices = 2;
             settings.longLatCubemap = true;
         }},
    };
    SystemAllocator allocator;
    for (const ShapeCase& one : cases) {
        const TextureBuildSettings settings = ShapeSettings(one);
        Array<uint8> bytes(allocator);
        FillSource(settings, bytes);
        TextureLinearInfo info;
        TextureBuildFailure failure;
        TextureBuildResult linear(allocator);
        const auto described = DescribeTextureLinear(settings, info, failure);
        const auto built = BuildTextureLinear(allocator, settings, bytes.View(), linear);
        const bool same = !described && !built && described.Error() == built.Error() &&
                          failure.code == linear.failure.code &&
                          failure.code != AssetDiagnosticCode::None &&
                          failure.error == linear.failure.error;
        if (!same) {
            printf("  %s: described %u, built %u\n", one.name, static_cast<unsigned>(failure.code),
                   static_cast<unsigned>(linear.failure.code));
        }

        CHECK(same);
    }
}

// OnlyFirstMip 판정(12.5.1절 7 SC2): 2의 거듭제곱인 Texture2D의 사슬만이고, Default는 그룹 값이다.
TEST(TextureBuildLinear_OnlyFirstMipRule) {
    constexpr auto Only = TextureMipLoadOptions::OnlyFirstMip;
    constexpr auto Plane = TextureDimension::Texture2D;
    CHECK(TextureKeepsOnlyFirstMip(Only, Plane, 16, 4, 5));
    CHECK(!TextureKeepsOnlyFirstMip(Only, Plane, 16, 5, 5));
    CHECK(!TextureKeepsOnlyFirstMip(Only, Plane, 12, 4, 4));
    CHECK(!TextureKeepsOnlyFirstMip(Only, Plane, 16, 16, 1));
    CHECK(!TextureKeepsOnlyFirstMip(Only, TextureDimension::TextureCube, 16, 16, 5));
    CHECK(!TextureKeepsOnlyFirstMip(TextureMipLoadOptions::AllMips, Plane, 16, 16, 5));

    TextureLodGroup group;
    group.mipLoadOptions = Only;
    CHECK(TextureEffectiveMipLoad(TextureMipLoadOptions::Default, group) == Only);
    CHECK(TextureEffectiveMipLoad(TextureMipLoadOptions::AllMips, group) ==
          TextureMipLoadOptions::AllMips);
}

} // namespace texture_build_linear_tests_file
