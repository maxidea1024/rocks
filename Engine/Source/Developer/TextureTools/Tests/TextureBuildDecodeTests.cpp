#include "ProcessingGoldenSupport.h"
#include "../Private/TextureBuildSteps.h"

#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <TextureTools/TextureBuild.h>

#include <string.h>

// 8·16비트 원본 디코딩 시험이다(Docs/Design/AssetSystem 12.18 TP2a — 대조표 14.1.129): UE sRGB
// 표·Pow22 표·v × (1/255)가 UE 원본(probe가 Color.h·Color.cpp 리터럴을 컴파일한 golden)과 bit까지
// 같고, 빌드 선형화(8비트 sRGB·레거시 감마·선형·알파, 16비트 선형·알파)와 PaddingColor가 그 값을
// 쓴다.
using namespace rocks;
namespace texture_build_decode_tests_file {

namespace {

using test::processing_golden::LoadGolden;
using test::processing_golden::Reader;
using test::processing_golden::SameBits;

constexpr StringView DecodeGoldenPath =
    "/Engine/Source/Developer/TextureTools/Tests/Fixtures/TextureProcessingGolden/DecodeGolden.bin";
constexpr uint32 DecodeGoldenVersion = 1;
constexpr uint32 ByteValues = 256;
constexpr uint32 ShortValues = 65536;

struct DecodeGolden {
    float srgb[ByteValues];
    float pow22[ByteValues];
    float unorm8[ByteValues];
};

bool ReadGolden(Allocator& allocator, DecodeGolden& out) noexcept {
    Array<uint8> file(allocator);
    if (!LoadGolden(DecodeGoldenPath, file)) {
        return false;
    }

    Reader reader{file.View()};
    const Span<const uint8> magic = reader.Take(4);
    if (!reader.ok || memcmp(magic.Data(), "RTPD", 4) != 0 || reader.U32() != DecodeGoldenVersion) {
        return false;
    }

    for (float& value : out.srgb) {
        value = reader.F32();
    }

    for (float& value : out.pow22) {
        value = reader.F32();
    }

    for (float& value : out.unorm8) {
        value = reader.F32();
    }

    return reader.ok && reader.at == file.Size();
}

// 원본을 RGBA32Float(HDR_F32 — 양자화 없음)·mip 없이 빌드해 mip 0 float를 돌려준다.
bool BuildFloats(Allocator& allocator, TextureBuildSettings settings, Span<const uint8> pixels,
                 Array<float>& out) noexcept {
    settings.compression = TextureCompressionSettings::HDR_F32;
    settings.mipGenSettings = TextureMipGenSettings::NoMipmaps;
    TextureBuildResult result(allocator);
    if (!BuildTexture(allocator, settings, pixels, result) || result.mips.IsEmpty() ||
        result.pixelFormat != graphics::PixelFormat::RGBA32Float) {
        return false;
    }

    const Array<uint8>& bytes = result.mips[0].bytes;
    if (!out.TryResize(bytes.Size() / sizeof(float))) {
        return false;
    }

    memcpy(out.Data(), bytes.Data(), bytes.Size());
    return true;
}

TextureBuildSettings Settings(TextureSourceFormat format, uint32 x, uint32 y) noexcept {
    TextureBuildSettings settings;
    settings.format = format;
    settings.sizeX = x;
    settings.sizeY = y;
    settings.numSlices = 1;
    settings.srgb = false;
    return settings;
}

} // namespace

// 표(12.18 TP2a): Rocks UE 표와 역수 곱이 UE 원본 리터럴·식과 bit까지 같다.
TEST(TextureBuild_UeDecodeTablesMatchUe) {
    SystemAllocator allocator;
    DecodeGolden golden;
    REQUIRE(ReadGolden(allocator, golden));
    for (uint32 value = 0; value < ByteValues; ++value) {
        CHECK(SameBits(texture_build_detail::UeSrgbToLinearTable[value], golden.srgb[value]));
        CHECK(SameBits(texture_build_detail::UePow22OneOver255Table[value], golden.pow22[value]));
        CHECK(SameBits(texture_build_detail::UeUnorm8ToFloat(value), golden.unorm8[value]));
    }
}

// 빌드 선형화(12.18 TP2a): G8 256값을 sRGB·레거시 감마·선형으로, GA8의 알파, G16
// 65536값(선형·알파)을 빌드하면 float가 UE 값과 bit까지 같다(회색은 R = G = B).
TEST(TextureBuild_SourceDecodeMatchesUe) {
    SystemAllocator allocator;
    DecodeGolden golden;
    REQUIRE(ReadGolden(allocator, golden));
    uint8 gray[ByteValues];
    for (uint32 value = 0; value < ByteValues; ++value) {
        gray[value] = static_cast<uint8>(value);
    }

    struct Mode {
        bool srgb;
        bool legacy;
        const float* expected;
    };
    const Mode modes[] = {
        {true, false, golden.srgb}, {true, true, golden.pow22}, {false, false, golden.unorm8}};
    for (const Mode& mode : modes) {
        TextureBuildSettings settings = Settings(TextureSourceFormat::G8, ByteValues, 1);
        settings.srgb = mode.srgb;
        settings.useLegacyGamma = mode.legacy;
        Array<float> floats(allocator);
        REQUIRE(BuildFloats(allocator, settings, gray, floats));
        REQUIRE(floats.Size() == ByteValues * 4);
        for (uint32 value = 0; value < ByteValues; ++value) {
            const float* texel = floats.Data() + value * 4;
            CHECK(SameBits(texel[0], mode.expected[value]) && SameBits(texel[1], texel[0]) &&
                  SameBits(texel[2], texel[0]) && texel[3] == 1.0f);
        }
    }

    // GA8 알파는 SRGB와 무관하게 v × (1/255)다.
    uint8 grayAlpha[ByteValues * 2];
    for (uint32 value = 0; value < ByteValues; ++value) {
        grayAlpha[value * 2] = 128;
        grayAlpha[value * 2 + 1] = static_cast<uint8>(value);
    }

    TextureBuildSettings alpha = Settings(TextureSourceFormat::GA8, ByteValues, 1);
    alpha.srgb = true;
    Array<float> floats(allocator);
    REQUIRE(BuildFloats(allocator, alpha, grayAlpha, floats));
    for (uint32 value = 0; value < ByteValues; ++value) {
        CHECK(SameBits(floats[value * 4 + 3], golden.unorm8[value]) &&
              SameBits(floats[value * 4], golden.srgb[128]));
    }

    // G16 65536값(선형)과 GA16 알파는 UE v × (1/65535)다.
    Array<uint8> shorts(allocator);
    REQUIRE(shorts.TryResize(ShortValues * 2));
    for (uint32 value = 0; value < ShortValues; ++value) {
        shorts[value * 2] = static_cast<uint8>(value);
        shorts[value * 2 + 1] = static_cast<uint8>(value >> 8);
    }

    REQUIRE(BuildFloats(allocator, Settings(TextureSourceFormat::G16, 256, 256), shorts.View(),
                        floats));
    REQUIRE(floats.Size() == ShortValues * 4);
    uint32 mismatches = 0;
    for (uint32 value = 0; value < ShortValues; ++value) {
        const float expected = static_cast<float>(value) * (1.0f / 65535.0f);
        mismatches += SameBits(floats[value * 4], expected) ? 0 : 1;
    }

    CHECK(mismatches == 0);
}

// PaddingColor(12.18 TP2a): Pad로 늘어난 texel은 UE FLinearColor(FColor) — sRGB 표와 알파 v ×
// (1/255)다.
TEST(TextureBuild_PaddingColorMatchesUe) {
    SystemAllocator allocator;
    DecodeGolden golden;
    REQUIRE(ReadGolden(allocator, golden));
    TextureBuildSettings settings = Settings(TextureSourceFormat::G8, 3, 3);
    settings.powerOfTwoMode = TexturePowerOfTwoSetting::PadToPowerOfTwo;
    settings.paddingColor = Color{11, 77, 132, 128};
    const uint8 pixels[9] = {};
    Array<float> floats(allocator);
    REQUIRE(BuildFloats(allocator, settings, pixels, floats));
    REQUIRE(floats.Size() == 4 * 4 * 4);
    const float* padded = floats.Data() + (3 * 4 + 3) * 4;
    CHECK(SameBits(padded[0], golden.srgb[11]) && SameBits(padded[1], golden.srgb[77]) &&
          SameBits(padded[2], golden.srgb[132]) && SameBits(padded[3], golden.unorm8[128]));
}

} // namespace texture_build_decode_tests_file
