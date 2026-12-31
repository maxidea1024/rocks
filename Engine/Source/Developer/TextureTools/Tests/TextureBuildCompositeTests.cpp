#include "CompositeGoldenImages.h"
#include "ProcessingGoldenSupport.h"
#include "../Private/TextureBuildSteps.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <TextureTools/TextureBuild.h>

#include <stdio.h>
#include <string.h>

// 합성(CompositeTexture) 시험이다(Docs/Design/AssetSystem 12.18 TP4): 법선 사슬과 Toksvig 적용이 UE
// 원본 probe golden과 같고(경우 표는 CompositeGoldenImages.h), BuildTexture가 본 사슬 전체에
// 적용하며 알파 판정은 그대로이고, 입력 계약·늘림 실패·병렬·할당 실패가 맞다.
using namespace rocks;
namespace texture_build_composite_tests_file {

namespace {

namespace pg = rocks::test::processing_golden;
using test::processing_golden::LoadGolden;
using test::processing_golden::Reader;
using test::processing_golden::SameBits;
using texture_build_detail::Level;
using texture_build_detail::build_composite::ApplyComposite;
using texture_build_detail::build_composite::BuildNormalChain;

constexpr StringView CompositeGoldenPath =
    "/Engine/Source/Developer/TextureTools/Tests/Fixtures/TextureProcessingGolden/"
    "CompositeGolden.bin";
constexpr uint32 CompositeGoldenVersion = 1;

bool NormalLevel(const pg::CompositeCase& one, Level& out) noexcept {
    if (!out.Allocate(one.normalX, one.normalY, 1, one.normalSlices)) {
        return false;
    }

    pg::GenerateCompositeNormal(one, out.texels.Data());
    return true;
}

bool DestChain(Allocator& allocator, const pg::CompositeCase& one, Array<Level>& out) noexcept {
    const uint32 levels = pg::CompositeDestLevels(one);
    if (!out.TryReserve(levels)) {
        return false;
    }

    for (uint32 level = 0; level < levels; ++level) {
        Level mip(allocator);
        if (!mip.Allocate(pg::CompositeDestSize(one.destX, level),
                          pg::CompositeDestSize(one.destY, level), 1, one.destSlices)) {
            return false;
        }

        pg::GenerateCompositeDest(one, level, mip.texels.Data());
        (void)out.TryPushBack(rocks::Move(mip));
    }

    return true;
}

uint64 HashLevel(const Level& level) noexcept {
    return pg::Fnv1a64(reinterpret_cast<const unsigned char*>(level.texels.Data()),
                       level.texels.Size() * sizeof(float));
}

TextureBuildSettings FloatSettings(uint32 x, uint32 y, uint32 slices) noexcept {
    TextureBuildSettings settings;
    settings.format = TextureSourceFormat::RGBA32F;
    settings.sizeX = x;
    settings.sizeY = y;
    settings.numSlices = slices;
    settings.srgb = false;
    settings.compression = TextureCompressionSettings::HDR_F32;
    return settings;
}

} // namespace

// golden(12.18 TP4): 법선 사슬(정규화 → 커널 7 top mip → 커널 6 사슬, 새·옛 경로)의 mip 해시와
// 적용한 대상 사슬(같은 크기·법선이 작음·큼·늘림·2의 거듭제곱 아님·slice 둘)이 UE와 bit까지 같고,
// slice 둘 늘림은 실패한다.
TEST(TextureBuild_CompositeMatchesUe) {
    SystemAllocator allocator;
    Array<uint8> file(allocator);
    REQUIRE(LoadGolden(CompositeGoldenPath, file));
    Reader reader{file.View()};
    const Span<const uint8> magic = reader.Take(4);
    REQUIRE(reader.ok && memcmp(magic.Data(), "RTPC", 4) == 0 &&
            reader.U32() == CompositeGoldenVersion);
    REQUIRE(reader.U32() == pg::CompositeCaseCount);
    for (const pg::CompositeCase& one : pg::CompositeCases) {
        Level normal(allocator);
        REQUIRE(NormalLevel(one, normal));
        Array<Level> normals(allocator);
        REQUIRE(BuildNormalChain(allocator, normal, one.useNewMipFilter, normals));
        Array<Level> dest(allocator);
        REQUIRE(DestChain(allocator, one, dest));
        auto applied = ApplyComposite(allocator, dest, normals,
                                      static_cast<TextureCompositeMode>(one.mode), one.power);
        const bool ok = reader.U32() != 0;
        CHECK(static_cast<bool>(applied) == ok);
        if (!ok) {
            CHECK(!applied && applied.Error() == ErrorCode::Unsupported);
        }

        REQUIRE(reader.U32() == normals.Size());
        uint32 normalMismatches = 0;
        for (const Level& mip : normals) {
            normalMismatches += HashLevel(mip) == reader.U64() ? 0 : 1;
        }

        REQUIRE(reader.U32() == dest.Size());
        uint32 mismatches = 0;
        if (ok) {
            for (const Level& mip : dest) {
                for (const float value : mip.texels) {
                    mismatches += SameBits(value, reader.F32()) ? 0 : 1;
                }
            }
        }

        if (normalMismatches != 0 || mismatches != 0) {
            fprintf(stderr, "composite case %s: %u normal mips, %u floats differ\n", one.name,
                    normalMismatches, mismatches);
        }

        CHECK(normalMismatches == 0 && mismatches == 0);
    }

    REQUIRE(reader.ok && reader.at == file.Size());
}

// BuildTexture 경로(12.18 TP4): 합성은 본 사슬 전체(쿠킹 편향으로 버릴 mip 포함)에 쓰고, 합성 없이
// 만든 사슬에 함수로 적용한 값과 같다. 알파 판정은 원본에서 끝나 NormalRoughnessToAlpha가 형식을
// 바꾸지 않는다.
TEST(TextureBuild_CompositeThroughBuildTexture) {
    SystemAllocator allocator;
    const pg::CompositeCase& one = pg::CompositeCases[4];
    Level normal(allocator);
    REQUIRE(NormalLevel(one, normal));
    const Span<const uint8> normalBytes(reinterpret_cast<const uint8*>(normal.texels.Data()),
                                        normal.texels.Size() * sizeof(float));
    Array<Level> source(allocator);
    REQUIRE(DestChain(allocator, one, source));
    const Span<const uint8> pixels(reinterpret_cast<const uint8*>(source[0].texels.Data()),
                                   source[0].texels.Size() * sizeof(float));
    for (const bool useNew : {false, true}) {
        TextureBuildSettings plain = FloatSettings(one.destX, one.destY, 1);
        plain.useNewMipFilter = useNew;
        plain.lodBias = 1;
        TextureBuildResult unmixed(allocator);
        REQUIRE(BuildTexture(allocator, plain, pixels, unmixed));
        TextureBuildSettings mixed = plain;
        mixed.compositeMode = TextureCompositeMode::NormalRoughnessToBlue;
        mixed.compositePower = one.power;
        mixed.compositeFormat = TextureSourceFormat::RGBA32F;
        mixed.compositeSizeX = one.normalX;
        mixed.compositeSizeY = one.normalY;
        mixed.compositeSlices = 1;
        const TextureCompositeSource composite{normalBytes};
        TextureBuildResult result(allocator);
        REQUIRE(BuildTexture(allocator, mixed, pixels, result, {}, &composite));
        REQUIRE(result.mips.Size() == unmixed.mips.Size());

        // 기대값: 편향 전 사슬을 다시 만들어(편향 0) 함수로 합성한 뒤 같은 mip을 고른다.
        TextureBuildSettings whole = plain;
        whole.lodBias = 0;
        TextureBuildResult chain(allocator);
        REQUIRE(BuildTexture(allocator, whole, pixels, chain));
        Array<Level> expected(allocator);
        REQUIRE(expected.TryReserve(chain.mips.Size()));
        for (const TextureBuiltMip& mip : chain.mips) {
            Level level(allocator);
            REQUIRE(level.Allocate(mip.sizeX, mip.sizeY, 1, 1));
            memcpy(level.texels.Data(), mip.bytes.Data(), mip.bytes.Size());
            (void)expected.TryPushBack(rocks::Move(level));
        }

        Level copy(allocator);
        REQUIRE(NormalLevel(one, copy));
        Array<Level> normals(allocator);
        REQUIRE(BuildNormalChain(allocator, copy, useNew, normals));
        REQUIRE(ApplyComposite(allocator, expected, normals, mixed.compositeMode, one.power));
        const usize dropped = expected.Size() - result.mips.Size();
        for (usize mip = 0; mip < result.mips.Size(); ++mip) {
            const Level& level = expected[mip + dropped];
            CHECK(result.mips[mip].bytes.Size() == level.texels.Size() * sizeof(float) &&
                  memcmp(result.mips[mip].bytes.Data(), level.texels.Data(),
                         result.mips[mip].bytes.Size()) == 0);
        }
    }

    // 알파 판정: 불투명 8비트 원본은 A에 합성해도 BC1이다.
    constexpr uint32 Size = 16;
    uint8 bytes[Size * Size * 4];
    for (uint32 index = 0; index < Size * Size * 4; ++index) {
        bytes[index] = index % 4 == 3 ? 255 : static_cast<uint8>(index * 11);
    }

    TextureBuildSettings settings;
    settings.format = TextureSourceFormat::RGBA8;
    settings.sizeX = Size;
    settings.sizeY = Size;
    settings.numSlices = 1;
    settings.compositeMode = TextureCompositeMode::NormalRoughnessToAlpha;
    settings.compositeFormat = TextureSourceFormat::RGBA32F;
    settings.compositeSizeX = one.normalX;
    settings.compositeSizeY = one.normalY;
    settings.compositeSlices = 1;
    const TextureCompositeSource composite{normalBytes};
    TextureBuildResult result(allocator);
    REQUIRE(BuildTexture(allocator, settings, Span<const uint8>(bytes), result, {}, &composite));
    CHECK(!result.alphaTransparent && result.pixelFormat == graphics::PixelFormat::BC1UnormSrgb);
}

// Cube 합성(12.18.4 보강 — UE: Cube는 합성 원본의 slice를 모두 쓴다): 같은 크기 6면 법선 사슬로
// 면마다 Toksvig를 쓰고, 합성 없이 만든 Cube 사슬에 함수로 적용한 값과 같다.
TEST(TextureBuild_CompositeCube) {
    SystemAllocator allocator;
    const pg::CompositeCase cube{"cube", 1200, 8, 8, 6, 8, 8, 6, 2, 1.0f, true};
    Level normal(allocator);
    REQUIRE(NormalLevel(cube, normal));
    const Span<const uint8> normalBytes(reinterpret_cast<const uint8*>(normal.texels.Data()),
                                        normal.texels.Size() * sizeof(float));
    Array<Level> source(allocator);
    REQUIRE(DestChain(allocator, cube, source));
    const Span<const uint8> pixels(reinterpret_cast<const uint8*>(source[0].texels.Data()),
                                   source[0].texels.Size() * sizeof(float));
    TextureBuildSettings plain = FloatSettings(8, 8, 6);
    plain.dimension = TextureDimension::TextureCube;
    TextureBuildResult unmixed(allocator);
    REQUIRE(BuildTexture(allocator, plain, pixels, unmixed));
    TextureBuildSettings mixed = plain;
    mixed.compositeMode = TextureCompositeMode::NormalRoughnessToGreen;
    mixed.compositeFormat = TextureSourceFormat::RGBA32F;
    mixed.compositeSizeX = 8;
    mixed.compositeSizeY = 8;
    mixed.compositeSlices = 6;
    const TextureCompositeSource composite{normalBytes};
    TextureBuildResult result(allocator);
    REQUIRE(BuildTexture(allocator, mixed, pixels, result, {}, &composite));
    REQUIRE(result.mips.Size() == unmixed.mips.Size());

    Array<Level> expected(allocator);
    REQUIRE(expected.TryReserve(unmixed.mips.Size()));
    for (const TextureBuiltMip& mip : unmixed.mips) {
        Level level(allocator);
        REQUIRE(level.Allocate(mip.sizeX, mip.sizeY, 1, 6));
        memcpy(level.texels.Data(), mip.bytes.Data(), mip.bytes.Size());
        (void)expected.TryPushBack(rocks::Move(level));
    }

    Level copy(allocator);
    REQUIRE(NormalLevel(cube, copy));
    Array<Level> normals(allocator);
    REQUIRE(BuildNormalChain(allocator, copy, mixed.useNewMipFilter, normals));
    REQUIRE(ApplyComposite(allocator, expected, normals, mixed.compositeMode, 1.0f));
    bool same = true;
    bool changed = false;
    for (usize mip = 0; mip < result.mips.Size(); ++mip) {
        same = same && result.mips[mip].bytes.Size() == expected[mip].texels.Size() * 4 &&
               memcmp(result.mips[mip].bytes.Data(), expected[mip].texels.Data(),
                      result.mips[mip].bytes.Size()) == 0;
        changed = changed || memcmp(result.mips[mip].bytes.Data(), unmixed.mips[mip].bytes.Data(),
                                    result.mips[mip].bytes.Size()) != 0;
    }

    CHECK(same);
    CHECK(changed);
}

// 입력 계약(12.18 TP4): 모드가 켜졌는데 합성 원본이 없거나 byte 수가 다르면 InvalidSource, slice 둘
// 사슬에 늘림이 필요하면 InvalidSetting·Unsupported다.
TEST(TextureBuild_CompositeContract) {
    SystemAllocator allocator;
    float texels[8 * 8 * 2 * 4] = {};
    const Span<const uint8> pixels(reinterpret_cast<const uint8*>(texels), sizeof(texels));
    float normals[8 * 4 * 2 * 4];
    for (float& value : normals) {
        value = 0.5f;
    }

    TextureBuildSettings settings = FloatSettings(8, 8, 2);
    settings.dimension = TextureDimension::Texture2DArray;
    settings.compositeMode = TextureCompositeMode::NormalRoughnessToRed;
    settings.compositeFormat = TextureSourceFormat::RGBA32F;
    settings.compositeSizeX = 8;
    settings.compositeSizeY = 4;
    settings.compositeSlices = 2;
    TextureBuildResult result(allocator);
    CHECK(!BuildTexture(allocator, settings, pixels, result) &&
          result.failure.code == AssetDiagnosticCode::InvalidSource);
    const TextureCompositeSource shortSource{
        Span<const uint8>(reinterpret_cast<const uint8*>(normals), sizeof(normals) - 4)};
    CHECK(!BuildTexture(allocator, settings, pixels, result, {}, &shortSource) &&
          result.failure.code == AssetDiagnosticCode::InvalidSource);
    const TextureCompositeSource source{
        Span<const uint8>(reinterpret_cast<const uint8*>(normals), sizeof(normals))};
    auto built = BuildTexture(allocator, settings, pixels, result, {}, &source);
    CHECK(!built && built.Error() == ErrorCode::Unsupported &&
          result.failure.code == AssetDiagnosticCode::InvalidSetting);
    settings.compositeMode = TextureCompositeMode::Disabled;
    CHECK(BuildTexture(allocator, settings, pixels, result));
}

// 행 병렬(12.18 TP4): 법선 사슬이 scheduler 참여자 1·2·5에서 byte까지 같다(여러 batch).
TEST(TextureBuild_CompositeParallelMatchesSerial) {
    SystemAllocator allocator;
    const pg::CompositeCase big{"big", 1100, 192, 160, 1, 192, 160, 1, 4, 1.0f, true};
    for (const bool useNew : {false, true}) {
        Level serialSource(allocator);
        REQUIRE(NormalLevel(big, serialSource));
        Array<Level> serial(allocator);
        REQUIRE(BuildNormalChain(allocator, serialSource, useNew, serial));
        for (const uint32 workers : {1u, 4u}) {
            WorkerScheduler scheduler(allocator);
            WorkerSchedulerConfig config;
            config.workerCount = workers;
            REQUIRE(scheduler.Start(config));
            TextureBuildExecution execution;
            execution.scheduler = &scheduler;
            execution.scratch = &allocator;
            Level source(allocator);
            REQUIRE(NormalLevel(big, source));
            Array<Level> parallel(allocator);
            REQUIRE(BuildNormalChain(allocator, source, useNew, parallel, execution));
            REQUIRE(parallel.Size() == serial.Size());
            for (usize mip = 0; mip < serial.Size(); ++mip) {
                CHECK(HashLevel(parallel[mip]) == HashLevel(serial[mip]));
            }

            REQUIRE(scheduler.Shutdown());
        }
    }
}

// 할당 실패(12.18 TP4): 법선 사슬과 늘림(법선 길이 평면)의 모든 할당 지점이 OutOfMemory로 끝난다.
TEST(TextureBuild_CompositeAllocationFailures) {
    SystemAllocator system;
    test::NFailAllocator failing(system);
    const pg::CompositeCase& one = pg::CompositeCases[5];
    uint32 failures = 0;
    for (uint64 attempt = 1;; ++attempt) {
        Level normal(system);
        REQUIRE(NormalLevel(one, normal));
        Array<Level> dest(system);
        REQUIRE(DestChain(system, one, dest));
        failing.FailOnAttempt(attempt);
        Array<Level> normals(failing);
        auto done = BuildNormalChain(failing, normal, one.useNewMipFilter, normals);
        if (done) {
            done = ApplyComposite(failing, dest, normals,
                                  static_cast<TextureCompositeMode>(one.mode), one.power);
        }

        const bool hit = failing.Attempts() >= attempt;
        failing.DisableFailure();
        if (!hit) {
            REQUIRE(done);
            break;
        }

        CHECK(!done && done.Error() == ErrorCode::OutOfMemory);
        ++failures;
    }

    CHECK(failures > 3);
}

} // namespace texture_build_composite_tests_file
