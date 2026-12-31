#include "AngularGoldenImages.h"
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

// Angular mip 필터 시험이다(Docs/Design/AssetSystem 12.18 TP6): 사슬이 UE 원본 probe golden과
// 같고(경우 표는 AngularGoldenImages.h), 원뿔 각·입력 mip 규칙, BuildTexture의 TextureCube
// 경로(크기 계획·쿠킹 편향·출력 알파 0·1×1), 입력 계약·병렬·할당 실패가 맞다.
using namespace rocks;
namespace texture_build_angular_tests_file {

namespace {

namespace pg = rocks::test::processing_golden;
using test::processing_golden::LoadGolden;
using test::processing_golden::Reader;
using test::processing_golden::SameBits;
using texture_build_detail::Level;
using texture_build_detail::build_angular::AngularConeAngle;
using texture_build_detail::build_angular::AngularInputMip;
using texture_build_detail::build_angular::GenerateAngularMips;

constexpr StringView AngularGoldenPath =
    "/Engine/Source/Developer/TextureTools/Tests/Fixtures/TextureProcessingGolden/"
    "AngularGolden.bin";
constexpr uint32 AngularGoldenVersion = 1;
constexpr uint32 Faces = 6;
constexpr float HalfPi = 3.1415926535897932f / 2.0f;

// 경우 one의 원본 mip 0 하나짜리 사슬을 만든다.
bool SourceChain(Allocator& allocator, const pg::AngularCase& one, Array<Level>& out) noexcept {
    Level top(allocator);
    if (!top.Allocate(one.extent, one.extent, 1, Faces) || !out.TryReserve(1)) {
        return false;
    }

    pg::GenerateAngularFaces(one, top.texels.Data());
    (void)out.TryPushBack(rocks::Move(top));
    return true;
}

uint64 HashLevel(const Level& level) noexcept {
    return pg::Fnv1a64(reinterpret_cast<const unsigned char*>(level.texels.Data()),
                       level.texels.Size() * sizeof(float));
}

TextureBuildSettings CubeSettings(uint32 extent) noexcept {
    TextureBuildSettings settings;
    settings.format = TextureSourceFormat::RGBA32F;
    settings.dimension = TextureDimension::TextureCube;
    settings.sizeX = extent;
    settings.sizeY = extent;
    settings.numSlices = Faces;
    settings.srgb = false;
    settings.compression = TextureCompressionSettings::HDR_F32;
    settings.mipGenSettings = TextureMipGenSettings::Angular;
    return settings;
}

} // namespace

// golden(12.18 TP6): 면 8(mip 4개 — 모두 π/2)·16·6(2의 거듭제곱 아님 — 출력 4, 분모 감김)·32·128
// (UE 비동기 갈래) 사슬의 mip 크기·해시가 UE와 bit까지 같고, 작은 사슬은 float 전부가 같다.
TEST(TextureBuild_AngularMatchesUe) {
    SystemAllocator allocator;
    Array<uint8> file(allocator);
    REQUIRE(LoadGolden(AngularGoldenPath, file));
    Reader reader{file.View()};
    const Span<const uint8> magic = reader.Take(4);
    REQUIRE(reader.ok && memcmp(magic.Data(), "RTPG", 4) == 0 &&
            reader.U32() == AngularGoldenVersion);
    REQUIRE(reader.U32() == pg::AngularCaseCount);
    for (const pg::AngularCase& one : pg::AngularCases) {
        const uint32 numMips = pg::AngularMipCount(one.extent);
        Array<Level> chain(allocator);
        REQUIRE(SourceChain(allocator, one, chain));
        REQUIRE(GenerateAngularMips(allocator, chain, numMips));
        REQUIRE(reader.U32() == numMips);
        REQUIRE(chain.Size() == numMips);
        uint32 mismatches = 0;
        usize floats = 0;
        for (const Level& mip : chain) {
            const uint32 extent = reader.U32();
            mismatches += mip.width == extent && mip.height == extent && mip.layers == Faces &&
                                  HashLevel(mip) == reader.U64()
                              ? 0
                              : 1;
            floats += mip.texels.Size();
        }

        if (floats <= pg::FullDataFloats) {
            for (const Level& mip : chain) {
                for (const float value : mip.texels) {
                    mismatches += SameBits(value, reader.F32()) ? 0 : 1;
                }
            }
        }

        if (mismatches != 0) {
            fprintf(stderr, "angular case %s: %u mips or floats differ\n", one.name, mismatches);
        }

        CHECK(mismatches == 0);
    }

    REQUIRE(reader.ok && reader.at == file.Size());
}

// 원뿔 각·입력 mip(12.18 TP6): mip 4개면 모두 π/2, mip 0은 π/2 · 2^−(n−1)(하한 0.002), 각은 mip을
// 따라 줄지 않고 π/2에서 멈춘다. π/2는 mip 수 8에서 원본 mip 4, 하한 각은 0이다. mip 3개(분모 부호
// 없는 감김)는 각이 거의 그대로다.
TEST(TextureBuild_AngularConeRules) {
    for (uint32 mip = 0; mip < 4; ++mip) {
        CHECK(AngularConeAngle(mip, 4) == HalfPi);
    }

    for (uint32 numMips = 5; numMips <= 12; ++numMips) {
        const float base = static_cast<float>(1u << (numMips - 1));
        const float expected = HalfPi * (1.0f / base);
        CHECK(AngularConeAngle(0, numMips) == (expected < 0.002f ? 0.002f : expected));
        float previous = 0.0f;
        for (uint32 mip = 0; mip < numMips; ++mip) {
            const float angle = AngularConeAngle(mip, numMips);
            CHECK(angle >= previous && angle >= 0.002f && angle <= HalfPi);
            previous = angle;
        }

        CHECK(AngularConeAngle(numMips - 1, numMips) == HalfPi);
    }

    CHECK(AngularInputMip(HalfPi, 8) == 4 && AngularInputMip(0.002f, 8) == 0);
    CHECK(AngularInputMip(HalfPi, 1) == 0);
    const float wrapped = AngularConeAngle(2, 3);
    CHECK(wrapped >= HalfPi * 0.25f && wrapped < HalfPi * 0.2501f);
}

// BuildTexture 경로(12.18 TP6): Cube Angular는 2의 거듭제곱으로 내린 크기부터 사슬을 만들고(6 → 4·
// 2·1), 결과가 사슬 함수와 같고 알파는 0이다. 쿠킹 편향은 만든 사슬에서 버리고, 1×1은 Angular를
// 거치지 않는다(UE — 만들 mip이 없다). Cube가 아닌 직접 설정은 거부한다.
TEST(TextureBuild_AngularThroughBuildTexture) {
    SystemAllocator allocator;
    for (const pg::AngularCase& one : {pg::AngularCases[2], pg::AngularCases[1]}) {
        Array<Level> source(allocator);
        REQUIRE(SourceChain(allocator, one, source));
        const Span<const uint8> pixels(reinterpret_cast<const uint8*>(source[0].texels.Data()),
                                       source[0].texels.Size() * sizeof(float));
        const uint32 numMips = pg::AngularMipCount(one.extent);
        Array<Level> expected(allocator);
        REQUIRE(SourceChain(allocator, one, expected));
        REQUIRE(GenerateAngularMips(allocator, expected, numMips));
        for (const int32 lodBias : {0, 1}) {
            TextureBuildSettings settings = CubeSettings(one.extent);
            settings.lodBias = lodBias;
            TextureBuildResult result(allocator);
            REQUIRE(BuildTexture(allocator, settings, pixels, result));
            REQUIRE(result.mips.Size() == numMips - static_cast<uint32>(lodBias));
            CHECK(result.numSlices == Faces && !result.alphaTransparent);
            for (usize mip = 0; mip < result.mips.Size(); ++mip) {
                const Level& level = expected[mip + static_cast<usize>(lodBias)];
                const TextureBuiltMip& built = result.mips[mip];
                CHECK(built.sizeX == level.width && built.sizeY == level.height &&
                      built.bytes.Size() == level.texels.Size() * sizeof(float) &&
                      memcmp(built.bytes.Data(), level.texels.Data(), built.bytes.Size()) == 0);
                for (usize index = 3; index < level.texels.Size(); index += 4) {
                    CHECK(level.texels[index] == 0.0f);
                }
            }
        }
    }

    CHECK(pg::AngularMipCount(6) == 3);

    // 1×1: Angular 없이 복사 mip 하나(알파 유지).
    float tiny[Faces * 4];
    for (uint32 index = 0; index < Faces * 4; ++index) {
        tiny[index] = static_cast<float>(index) * 0.125f;
    }

    TextureBuildResult single(allocator);
    REQUIRE(BuildTexture(allocator, CubeSettings(1),
                         Span<const uint8>(reinterpret_cast<const uint8*>(tiny), sizeof(tiny)),
                         single));
    REQUIRE(single.mips.Size() == 1 && single.mips[0].bytes.Size() == sizeof(tiny));
    CHECK(memcmp(single.mips[0].bytes.Data(), tiny, sizeof(tiny)) == 0);

    // 직접 채운 Texture2D Angular는 해석이 만들지 않는 값이다.
    TextureBuildSettings flat = CubeSettings(2);
    flat.dimension = TextureDimension::Texture2D;
    flat.numSlices = 1;
    float plane[2 * 2 * 4] = {};
    TextureBuildResult rejected(allocator);
    auto built = BuildTexture(
        allocator, flat, Span<const uint8>(reinterpret_cast<const uint8*>(plane), sizeof(plane)),
        rejected);
    CHECK(!built && built.Error() == ErrorCode::Unsupported &&
          rejected.failure.code == AssetDiagnosticCode::UnsupportedSetting);
}

// 입력 계약(12.18 TP6): 빈 사슬·면 6이 아님·정사각형 아님·mip 수 0·원본 사슬 길이 초과·받은
// 사슬보다 작음·둘째 mip 크기 틀림은 InvalidArgument다. 범위 밖 mip 수의 원뿔 각은 π/2다.
TEST(TextureBuild_AngularContract) {
    SystemAllocator allocator;
    Array<Level> empty(allocator);
    auto failed = GenerateAngularMips(allocator, empty, 1);
    CHECK(!failed && failed.Error() == ErrorCode::InvalidArgument);
    const auto chainOf = [&](uint32 width, uint32 height, uint32 layers,
                             Array<Level>& out) noexcept {
        Level level(allocator);
        return level.Allocate(width, height, 1, layers) && out.TryPushBack(rocks::Move(level));
    };
    struct Case {
        uint32 width;
        uint32 height;
        uint32 layers;
        uint32 numMips;
    };
    const Case cases[] = {{4, 4, 1, 3}, {4, 2, 6, 3},  {4, 4, 6, 0},
                          {4, 4, 6, 4}, {4, 4, 6, 33}, {6, 6, 6, 4}};
    for (const Case& one : cases) {
        Array<Level> chain(allocator);
        REQUIRE(chainOf(one.width, one.height, one.layers, chain));
        failed = GenerateAngularMips(allocator, chain, one.numMips);
        CHECK(!failed && failed.Error() == ErrorCode::InvalidArgument && chain.Size() == 1);
    }

    Array<Level> two(allocator);
    REQUIRE(chainOf(4, 4, 6, two) && chainOf(2, 2, 6, two));
    failed = GenerateAngularMips(allocator, two, 1);
    CHECK(!failed && failed.Error() == ErrorCode::InvalidArgument);
    Array<Level> wrong(allocator);
    REQUIRE(chainOf(4, 4, 6, wrong) && chainOf(4, 4, 6, wrong));
    failed = GenerateAngularMips(allocator, wrong, 3);
    CHECK(!failed && failed.Error() == ErrorCode::InvalidArgument);
    REQUIRE(GenerateAngularMips(allocator, two, 3));
    CHECK(two.Size() == 3);
    CHECK(AngularConeAngle(0, 0) == HalfPi && AngularConeAngle(0, 33) == HalfPi);
}

// 병렬(12.18 TP6): 대상 (면, 행) batch가 scheduler 참여자 1·2·5에서 byte까지 같다.
TEST(TextureBuild_AngularParallelMatchesSerial) {
    SystemAllocator allocator;
    const pg::AngularCase& one = pg::AngularCases[3];
    const uint32 numMips = pg::AngularMipCount(one.extent);
    Array<Level> serial(allocator);
    REQUIRE(SourceChain(allocator, one, serial));
    REQUIRE(GenerateAngularMips(allocator, serial, numMips));
    for (const uint32 workers : {1u, 4u}) {
        WorkerScheduler scheduler(allocator);
        WorkerSchedulerConfig config;
        config.workerCount = workers;
        REQUIRE(scheduler.Start(config));
        TextureBuildExecution execution;
        execution.scheduler = &scheduler;
        execution.scratch = &allocator;
        Array<Level> parallel(allocator);
        REQUIRE(SourceChain(allocator, one, parallel));
        REQUIRE(GenerateAngularMips(allocator, parallel, numMips, execution));
        REQUIRE(parallel.Size() == serial.Size());
        for (usize mip = 0; mip < serial.Size(); ++mip) {
            CHECK(HashLevel(parallel[mip]) == HashLevel(serial[mip]));
        }

        REQUIRE(scheduler.Shutdown());
    }
}

// 할당 실패(12.18 TP6): 평균 사슬·출력 mip·사슬 배열의 모든 할당 지점이 OutOfMemory로 끝난다.
TEST(TextureBuild_AngularAllocationFailures) {
    SystemAllocator system;
    test::NFailAllocator failing(system);
    const pg::AngularCase& one = pg::AngularCases[2];
    uint32 failures = 0;
    for (uint64 attempt = 1;; ++attempt) {
        Array<Level> chain(system);
        REQUIRE(SourceChain(system, one, chain));
        failing.FailOnAttempt(attempt);
        auto done = GenerateAngularMips(failing, chain, pg::AngularMipCount(one.extent));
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

} // namespace texture_build_angular_tests_file
