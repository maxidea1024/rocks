#include "CompositeGoldenImages.h"
#include "ProcessingGoldenSupport.h"
#include "YCoCgGoldenImages.h"
#include "../Private/TextureBuildSteps.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Memory.h>
#include <TestSupport/Test.h>
#include <TextureTools/TextureBuild.h>

#include <math.h>
#include <stdio.h>
#include <string.h>

// YCoCg 블록 스케일 시험이다(Docs/Design/AssetSystem 12.18 TP7): 결과가 UE 원본 probe golden과
// 같고(경우 표는 YCoCgGoldenImages.h), NaN을 UE처럼 다루며, BuildTexture가 쿠킹 편향 전 사슬
// 전체에 합성보다 먼저 적용한다.
using namespace rocks;
namespace texture_build_ycocg_tests_file {

namespace {

namespace pg = rocks::test::processing_golden;
using test::processing_golden::LoadGolden;
using test::processing_golden::Reader;
using test::processing_golden::SameBits;
using texture_build_detail::Level;
using texture_build_detail::build_adjust::ApplyYCoCgBlockScale;
using texture_build_detail::build_composite::ApplyComposite;
using texture_build_detail::build_composite::BuildNormalChain;

constexpr StringView YCoCgGoldenPath =
    "/Engine/Source/Developer/TextureTools/Tests/Fixtures/TextureProcessingGolden/"
    "YCoCgGolden.bin";
constexpr uint32 YCoCgGoldenVersion = 1;
constexpr uint32 QuietNanBits = 0x7FC00000u;
constexpr float Center = 128.f / 255.f;

TextureBuildSettings FloatSettings(uint32 x, uint32 y) noexcept {
    TextureBuildSettings settings;
    settings.format = TextureSourceFormat::RGBA32F;
    settings.sizeX = x;
    settings.sizeY = y;
    settings.numSlices = 1;
    settings.srgb = false;
    settings.compression = TextureCompressionSettings::HDR_F32;
    return settings;
}

// 결과 사슬을 Level로 되돌린다(HDR_F32는 RGBA float 그대로다).
bool LevelsOf(Allocator& allocator, const TextureBuildResult& result, Array<Level>& out) noexcept {
    if (!out.TryReserve(result.mips.Size())) {
        return false;
    }

    for (const TextureBuiltMip& mip : result.mips) {
        Level level(allocator);
        if (!level.Allocate(mip.sizeX, mip.sizeY, 1, 1)) {
            return false;
        }

        memcpy(level.texels.Data(), mip.bytes.Data(), mip.bytes.Size());
        (void)out.TryPushBack(rocks::Move(level));
    }

    return true;
}

bool SameLevels(const TextureBuildResult& result, const Array<Level>& expected,
                usize dropped) noexcept {
    if (result.mips.Size() + dropped != expected.Size()) {
        return false;
    }

    for (usize mip = 0; mip < result.mips.Size(); ++mip) {
        const Level& level = expected[mip + dropped];
        if (result.mips[mip].bytes.Size() != level.texels.Size() * sizeof(float) ||
            memcmp(result.mips[mip].bytes.Data(), level.texels.Data(),
                   result.mips[mip].bytes.Size()) != 0) {
            return false;
        }
    }

    return true;
}

} // namespace

// golden(12.18 TP7): 블록마다 배율 4·2·1, 남는 행·열, 블록 없음, slice 둘, 4 미만 mip이 있는 사슬이
// UE와 bit까지 같다.
TEST(TextureBuild_YCoCgMatchesUe) {
    SystemAllocator allocator;
    Array<uint8> file(allocator);
    REQUIRE(LoadGolden(YCoCgGoldenPath, file));
    Reader reader{file.View()};
    const Span<const uint8> magic = reader.Take(4);
    REQUIRE(reader.ok && memcmp(magic.Data(), "RTPY", 4) == 0 &&
            reader.U32() == YCoCgGoldenVersion);
    REQUIRE(reader.U32() == pg::YCoCgCaseCount);
    for (const pg::YCoCgCase& one : pg::YCoCgCases) {
        REQUIRE(reader.U32() == one.levels);
        uint32 mismatches = 0;
        for (uint32 level = 0; level < one.levels; ++level) {
            Level mip(allocator);
            REQUIRE(mip.Allocate(pg::YCoCgSize(one.x, level), pg::YCoCgSize(one.y, level), 1,
                                 one.slices));
            pg::GenerateYCoCgLevel(one, level, mip.texels.Data());
            ApplyYCoCgBlockScale(mip);
            for (const float value : mip.texels) {
                mismatches += SameBits(value, reader.F32()) ? 0 : 1;
            }
        }

        if (mismatches != 0) {
            fprintf(stderr, "ycocg case %s: %u floats differ\n", one.name, mismatches);
        }

        CHECK(mismatches == 0);
    }

    REQUIRE(reader.ok && reader.at == file.Size());
}

// NaN(12.18 TP7): 최댓값 접기는 NaN을 무시하고(UE Max — B < A ? A : B) NaN texel의 출력 R은 NaN,
// 나머지는 그 블록 배율(4)로 늘어난다. Volume 깊이 평면도 따로 처리한다.
TEST(TextureBuild_YCoCgNanAndVolume) {
    SystemAllocator allocator;
    Level level(allocator);
    REQUIRE(level.Allocate(4, 4, 2, 1));
    for (usize index = 0; index < level.texels.Size(); index += 4) {
        level.texels[index] = Center + 0.01f;
        level.texels[index + 1] = Center;
        level.texels[index + 2] = 0.5f;
        level.texels[index + 3] = 0.25f;
    }

    level.texels[0] = platform::BitCast<float>(QuietNanBits);
    // 깊이 1 평면은 폭을 넓혀 배율 1이다.
    level.At(0, 1, 0, 0)[0] = Center + 0.4f;
    ApplyYCoCgBlockScale(level);
    CHECK(isnan(level.texels[0]));
    const float* second = level.At(0, 0, 0, 1);
    CHECK(second[0] == (Center + 0.01f - Center) * 4.f + Center && second[1] == Center &&
          second[2] == 3.f * 8.f / 255.f && second[3] == 0.25f);
    const float* deep = level.At(0, 1, 1, 1);
    CHECK(deep[0] == (Center + 0.01f - Center) * 1.f + Center && deep[2] == 0.f);
}

// BuildTexture 경로(12.18 TP7): 켜면 쿠킹 편향 전 사슬 전체(4 미만 mip은 그대로)에 적용하고, 합성은
// 그 뒤라 합성 채널(B)이 블록 배율을 덮는다. 끄면 결과가 그대로다.
TEST(TextureBuild_YCoCgThroughBuildTexture) {
    SystemAllocator allocator;
    const pg::YCoCgCase& one = pg::YCoCgCases[4];
    Level top(allocator);
    REQUIRE(top.Allocate(one.x, one.y, 1, 1));
    pg::GenerateYCoCgLevel(one, 0, top.texels.Data());
    const Span<const uint8> pixels(reinterpret_cast<const uint8*>(top.texels.Data()),
                                   top.texels.Size() * sizeof(float));
    TextureBuildSettings plain = FloatSettings(one.x, one.y);
    TextureBuildResult whole(allocator);
    REQUIRE(BuildTexture(allocator, plain, pixels, whole));
    Array<Level> expected(allocator);
    REQUIRE(LevelsOf(allocator, whole, expected));
    for (Level& mip : expected) {
        ApplyYCoCgBlockScale(mip);
    }

    for (const int32 lodBias : {0, 1}) {
        TextureBuildSettings scaled = plain;
        scaled.applyYCoCgBlockScale = true;
        scaled.lodBias = lodBias;
        TextureBuildResult result(allocator);
        REQUIRE(BuildTexture(allocator, scaled, pixels, result));
        CHECK(SameLevels(result, expected, static_cast<usize>(lodBias)));
    }

    // 합성은 YCoCg 뒤다.
    const pg::CompositeCase& normalCase = pg::CompositeCases[0];
    Level normal(allocator);
    REQUIRE(normal.Allocate(normalCase.normalX, normalCase.normalY, 1, 1));
    pg::GenerateCompositeNormal(normalCase, normal.texels.Data());
    const Span<const uint8> normalBytes(reinterpret_cast<const uint8*>(normal.texels.Data()),
                                        normal.texels.Size() * sizeof(float));
    TextureBuildSettings mixed = plain;
    mixed.applyYCoCgBlockScale = true;
    mixed.compositeMode = TextureCompositeMode::NormalRoughnessToBlue;
    mixed.compositePower = 1.0f;
    mixed.compositeFormat = TextureSourceFormat::RGBA32F;
    mixed.compositeSizeX = normalCase.normalX;
    mixed.compositeSizeY = normalCase.normalY;
    mixed.compositeSlices = 1;
    const TextureCompositeSource composite{normalBytes};
    TextureBuildResult result(allocator);
    REQUIRE(BuildTexture(allocator, mixed, pixels, result, {}, &composite));
    Level copy(allocator);
    REQUIRE(copy.Allocate(normalCase.normalX, normalCase.normalY, 1, 1));
    pg::GenerateCompositeNormal(normalCase, copy.texels.Data());
    Array<Level> normals(allocator);
    REQUIRE(BuildNormalChain(allocator, copy, plain.useNewMipFilter, normals));
    REQUIRE(ApplyComposite(allocator, expected, normals, mixed.compositeMode, 1.0f));
    CHECK(SameLevels(result, expected, 0));
}

} // namespace texture_build_ycocg_tests_file
