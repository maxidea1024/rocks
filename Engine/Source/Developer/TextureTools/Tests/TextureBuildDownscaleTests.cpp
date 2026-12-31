#include "DownscaleGoldenImages.h"
#include "ProcessingGoldenSupport.h"
#include "../Private/TextureBuildSteps.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Meta/GeneratedType.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <Texture/Texture.generated.h>
#include <TextureTools/TextureBuild.h>

#include <math.h>
#include <stdio.h>
#include <string.h>

// Downscale 시험이다(Docs/Design/AssetSystem 12.18 TP3): 크기·옛 경로가 UE 원본 probe golden과
// 같고, 새 경로가 UE stb_image_resize2 결과와 허용 오차 안이며, 해석·적용 조건·경고·직접 설정
// 계약·BuildTexture 크기 계획·병렬·할당 실패가 맞다.
using namespace rocks;
namespace texture_build_downscale_tests_file {

namespace {

namespace pg = rocks::test::processing_golden;
using test::processing_golden::LoadGolden;
using test::processing_golden::Reader;
using test::processing_golden::SameBits;
using texture_build_detail::Level;
using texture_build_detail::build_downscale::Downscale;
using texture_build_detail::build_downscale::DownscaleSizeFor;

constexpr StringView DownscaleGoldenPath =
    "/Engine/Source/Developer/TextureTools/Tests/Fixtures/TextureProcessingGolden/"
    "DownscaleGolden.bin";
constexpr uint32 DownscaleGoldenVersion = 1;
// 새 경로와 stb_image_resize2의 허용 오차다(절대값 — double 누적·늘 정규화 대 float 누적·조건부
// 정규화, 값 범위 [−0.1, 1.2] — 측정값은 대조표 14.1.131).
constexpr float StbirTolerance = 2.0e-6f;

bool OpenGolden(Array<uint8>& file, Reader& reader) noexcept {
    if (!LoadGolden(DownscaleGoldenPath, file)) {
        return false;
    }

    reader = Reader{file.View()};
    const Span<const uint8> magic = reader.Take(4);
    return reader.ok && memcmp(magic.Data(), "RTPS", 4) == 0 &&
           reader.U32() == DownscaleGoldenVersion;
}

bool LevelOf(const pg::DownscaleImageCase& one, Level& out) noexcept {
    if (!out.Allocate(one.sizeX, one.sizeY, 1, 1)) {
        return false;
    }

    pg::GenerateDownscale(one, out.texels.Data());
    return true;
}

TextureBuildSettings FloatSettings(uint32 x, uint32 y) noexcept {
    TextureBuildSettings settings;
    settings.format = TextureSourceFormat::RGBA32F;
    settings.sizeX = x;
    settings.sizeY = y;
    settings.numSlices = 1;
    settings.srgb = false;
    settings.compression = TextureCompressionSettings::HDR_F32;
    settings.mipGenSettings = TextureMipGenSettings::NoMipmaps;
    return settings;
}

} // namespace

// 크기(12.18 TP3): 새·옛 경로 × 블록 정렬·비정렬·GCD 격자·8 초과·블록 0이 UE
// GetDownscaleFinalSizeAndClampedDownscale와 같다.
TEST(TextureBuild_DownscaleSizesMatchUe) {
    SystemAllocator allocator;
    Array<uint8> file(allocator);
    Reader reader{};
    REQUIRE(OpenGolden(file, reader));
    REQUIRE(reader.U32() == pg::DownscaleSizeCaseCount);
    for (const pg::DownscaleSizeCase& one : pg::DownscaleSizeCases) {
        uint32 x = 0;
        uint32 y = 0;
        DownscaleSizeFor(one.sizeX, one.sizeY, one.downscale, one.useNewMipFilter, x, y);
        const uint32 expectedX = reader.U32();
        const uint32 expectedY = reader.U32();
        if (x != expectedX || y != expectedY) {
            fprintf(stderr, "downscale size %ux%u by %g (new %d): %ux%u, UE %ux%u\n", one.sizeX,
                    one.sizeY, static_cast<double>(one.downscale), one.useNewMipFilter ? 1 : 0, x,
                    y, expectedX, expectedY);
        }

        CHECK(x == expectedX && y == expectedY);
    }

    REQUIRE(reader.ok);
}

// 그림(12.18 TP3): 옛 경로(Unfiltered·SimpleAverage·Sharpen × 배율 2·3·5.5·8 × 정렬·비정렬)는 UE
// DownscaleImage와 bit까지 같고, 새 경로(옵션 14개 × 정렬·비정렬·두 축 같은 길이)는 UE
// stb_image_resize2 결과와 허용 오차 안이다.
TEST(TextureBuild_DownscaleImagesMatchUe) {
    SystemAllocator allocator;
    Array<uint8> file(allocator);
    Reader reader{};
    REQUIRE(OpenGolden(file, reader));
    const uint32 sizes = reader.U32();
    (void)reader.Take(usize{sizes} * 2 * sizeof(uint32));
    REQUIRE(reader.U32() == pg::DownscaleImageCaseCount);
    float largest = 0.0f;
    for (uint32 index = 0; index < pg::DownscaleImageCaseCount; ++index) {
        const pg::DownscaleImageCase one = pg::DownscaleImageCaseAt(index);
        Level level(allocator);
        REQUIRE(LevelOf(one, level));
        REQUIRE(Downscale(allocator, level, one.downscale,
                          static_cast<TextureDownscaleOptions>(one.options), one.useNewMipFilter));
        const uint32 x = reader.U32();
        const uint32 y = reader.U32();
        REQUIRE(level.width == x && level.height == y);
        uint32 mismatches = 0;
        float worst = 0.0f;
        for (usize value = 0; value < usize{x} * y * 4; ++value) {
            const float expected = reader.F32();
            const float actual = level.texels[value];
            if (one.useNewMipFilter) {
                const float difference = fabsf(actual - expected);
                worst = difference > worst ? difference : worst;
                mismatches += difference <= StbirTolerance ? 0 : 1;
            } else {
                mismatches += SameBits(actual, expected) ? 0 : 1;
            }
        }

        largest = worst > largest ? worst : largest;
        if (mismatches != 0) {
            fprintf(stderr,
                    "downscale case %u (%ux%u by %g, options %u, new %d): %u differ, worst %g\n",
                    index, one.sizeX, one.sizeY, static_cast<double>(one.downscale), one.options,
                    one.useNewMipFilter ? 1 : 0, mismatches, static_cast<double>(worst));
        }

        CHECK(mismatches == 0);
    }

    fprintf(stderr, "downscale new path largest difference from stbir: %g\n",
            static_cast<double>(largest));
    REQUIRE(reader.ok && reader.at == file.Size());
}

// BuildTexture 경로(12.18 TP3): 최대 크기 뒤 Downscale이 보정 앞에 오고, 크기 계획이 Downscale
// 크기를 형식 선택에 쓴다(블록 정렬 결과는 BC, 4의 배수가 아니면 비압축).
TEST(TextureBuild_DownscaleThroughBuildTexture) {
    SystemAllocator allocator;
    for (const bool useNew : {false, true}) {
        constexpr uint32 Width = 40;
        constexpr uint32 Height = 24;
        Array<float> texels(allocator);
        REQUIRE(texels.TryResize(usize{Width} * Height * 4));
        const pg::DownscaleImageCase pattern{900, Width, Height, 1.0f, 0, false};
        pg::GenerateDownscale(pattern, texels.Data());
        TextureBuildSettings settings = FloatSettings(Width, Height);
        settings.useNewMipFilter = useNew;
        settings.downscale = 2.5f;
        settings.downscaleOptions = TextureDownscaleOptions::Sharpen5;
        settings.maxTextureSize = 32;
        settings.adjustBrightness = 0.5f;
        const Span<const uint8> pixels(reinterpret_cast<const uint8*>(texels.Data()),
                                       texels.Size() * sizeof(float));
        TextureBuildResult result(allocator);
        REQUIRE(BuildTexture(allocator, settings, pixels, result));
        REQUIRE(result.mips.Size() == 1);

        // 기대값: 최대 크기(40×24 → 20×12, 새 경로는 재표본·옛 경로는 2×2 단계) → Downscale → 보정.
        Level expected(allocator);
        REQUIRE(expected.Allocate(Width, Height, 1, 1));
        memcpy(expected.texels.Data(), texels.Data(), texels.Size() * sizeof(float));
        if (useNew) {
            REQUIRE(texture_build_detail::build_resize::Resample(allocator, expected, 20, 12));
        } else {
            Array<Level> next(allocator);
            REQUIRE(next.TryReserve(1));
            REQUIRE(texture_build_detail::build_mips::GenerateMipChain(
                allocator, texture_build_detail::build_mips::MipChainParamsFor(settings), expected,
                1, next));
            expected = rocks::Move(next[0]);
        }

        REQUIRE(
            Downscale(allocator, expected, settings.downscale, settings.downscaleOptions, useNew));
        const auto params = texture_build_detail::build_adjust::AdjustParamsFor(settings);
        texture_build_detail::build_adjust::AdjustColors(params, expected.texels.Data(),
                                                         usize{expected.width} * expected.height);
        CHECK(result.mips[0].sizeX == expected.width && result.mips[0].sizeY == expected.height);
        REQUIRE(result.mips[0].bytes.Size() == expected.texels.Size() * sizeof(float));
        CHECK(memcmp(result.mips[0].bytes.Data(), expected.texels.Data(),
                     expected.texels.Size() * sizeof(float)) == 0);
    }

    // 형식 선택: 64×32 배율 3 새 경로는 24×12(블록 정렬 — BC1), 30×17 배율 3은 10×6(비압축).
    struct FormatCase {
        uint32 x;
        uint32 y;
        uint32 outX;
        uint32 outY;
        bool block;
    };
    const FormatCase formats[] = {{64, 32, 24, 12, true}, {30, 17, 10, 6, false}};
    for (const FormatCase& one : formats) {
        Array<uint8> bytes(allocator);
        REQUIRE(bytes.TryResize(usize{one.x} * one.y * 4));
        for (usize index = 0; index < bytes.Size(); ++index) {
            bytes[index] = index % 4 == 3 ? 255 : static_cast<uint8>(index * 13);
        }

        TextureBuildSettings settings;
        settings.format = TextureSourceFormat::RGBA8;
        settings.sizeX = one.x;
        settings.sizeY = one.y;
        settings.numSlices = 1;
        settings.mipGenSettings = TextureMipGenSettings::NoMipmaps;
        settings.useNewMipFilter = true;
        settings.downscale = 3.0f;
        uint32 topX = 0;
        uint32 topY = 0;
        REQUIRE(TextureBuildTopMipSize(settings, topX, topY));
        CHECK(topX == one.outX && topY == one.outY);
        TextureBuildResult result(allocator);
        REQUIRE(BuildTexture(allocator, settings, bytes.View(), result));
        REQUIRE(result.mips.Size() == 1);
        CHECK(result.mips[0].sizeX == one.outX && result.mips[0].sizeY == one.outY);
        CHECK((result.pixelFormat == graphics::PixelFormat::BC1UnormSrgb) == one.block);
    }
}

// 직접 채운 설정의 계약(12.18 TP3): Downscale > 1인데 mip이 있거나 Texture2D가 아니거나, 옛
// 경로인데 옵션이 Default면 InvalidSetting이다. 1 이하는 그대로다.
TEST(TextureBuild_DownscaleContract) {
    SystemAllocator allocator;
    float texels[8 * 8 * 4] = {};
    const Span<const uint8> pixels(reinterpret_cast<const uint8*>(texels), sizeof(texels));
    struct Case {
        TextureMipGenSettings mipGen;
        TextureDimension dimension;
        uint32 slices;
        bool useNew;
        TextureDownscaleOptions options;
        float downscale;
        bool ok;
    };
    const Case cases[] = {
        {TextureMipGenSettings::NoMipmaps, TextureDimension::Texture2D, 1, false,
         TextureDownscaleOptions::SimpleAverage, 2.0f, true},
        {TextureMipGenSettings::NoMipmaps, TextureDimension::Texture2D, 1, true,
         TextureDownscaleOptions::Default, 2.0f, true},
        {TextureMipGenSettings::NoMipmaps, TextureDimension::Texture2D, 1, false,
         TextureDownscaleOptions::Default, 2.0f, false},
        {TextureMipGenSettings::SimpleAverage, TextureDimension::Texture2D, 1, true,
         TextureDownscaleOptions::Default, 2.0f, false},
        {TextureMipGenSettings::NoMipmaps, TextureDimension::Texture2DArray, 1, true,
         TextureDownscaleOptions::Default, 2.0f, false},
        {TextureMipGenSettings::SimpleAverage, TextureDimension::Texture2DArray, 1, false,
         TextureDownscaleOptions::Default, 1.0f, true},
    };
    for (const Case& one : cases) {
        TextureBuildSettings settings = FloatSettings(8, 8);
        settings.mipGenSettings = one.mipGen;
        settings.dimension = one.dimension;
        settings.numSlices = one.slices;
        settings.useNewMipFilter = one.useNew;
        settings.downscaleOptions = one.options;
        settings.downscale = one.downscale;
        TextureBuildResult result(allocator);
        const bool built = static_cast<bool>(BuildTexture(allocator, settings, pixels, result));
        CHECK(built == one.ok);
        if (!one.ok) {
            CHECK(result.failure.code == AssetDiagnosticCode::InvalidSetting);
        }
    }
}

// 해석과 경고(12.18 TP3 — UE GetDownscaleOptions·TDD 1389–1410): 그룹 값 [1, 8], 그룹 옵션
// Default는 옛 경로면 SimpleAverage, 텍스처 값이 1 미만이면 그룹 값, 텍스처 옵션 Default는 그룹
// 옵션, mip이 있거나 Texture2D가 아니면 버리고 DownscaleIgnored 경고(detail 1·2).
TEST(TextureBuild_DownscaleResolveAndWarning) {
    SystemAllocator allocator;
    SystemAllocator objects;
    TypeRegistry types(objects);
    ModuleRegistration registration(types, objects);
    REQUIRE(RegisterTextureTypes(registration));
    {
        ObjectRegistry registry(objects, types, ContextId{0x54584453ull, 1});
        auto created = registry.NewObject<Texture>(registry.OwnerAccess(), TypeIdOf<Texture2D>());
        REQUIRE(created);
        auto borrowed =
            registry.ResolveForWrite<Texture>(registry.OwnerAccess(), created.Value().Handle());
        REQUIRE(borrowed);
        auto value = borrowed.Value().Get();
        REQUIRE(value);
        Texture& texture = *value.Value();
        texture.source.format = TextureSourceFormat::G8;
        texture.source.sizeX = 16;
        texture.source.sizeY = 16;
        texture.source.numSlices = 1;
        texture.mipGenSettings = TextureMipGenSettings::NoMipmaps;
        struct Case {
            bool useNew;
            float textureValue;
            TextureDownscaleOptions textureOptions;
            float groupValue;
            TextureDownscaleOptions groupOptions;
            float downscale;
            TextureDownscaleOptions options;
        };
        const Case cases[] = {
            {false, 0.0f, TextureDownscaleOptions::Default, 12.0f, TextureDownscaleOptions::Default,
             8.0f, TextureDownscaleOptions::SimpleAverage},
            {true, 0.0f, TextureDownscaleOptions::Default, 0.5f, TextureDownscaleOptions::Default,
             1.0f, TextureDownscaleOptions::Default},
            {true, 3.0f, TextureDownscaleOptions::Sharpen2, 2.0f,
             TextureDownscaleOptions::Unfiltered, 3.0f, TextureDownscaleOptions::Sharpen2},
            {false, 0.9f, TextureDownscaleOptions::Default, 2.0f, TextureDownscaleOptions::Sharpen7,
             2.0f, TextureDownscaleOptions::Sharpen7},
            {false, 10.0f, TextureDownscaleOptions::Unfiltered, 1.0f,
             TextureDownscaleOptions::Default, 10.0f, TextureDownscaleOptions::Unfiltered},
        };
        for (const Case& one : cases) {
            texture.useNewMipFilter = one.useNew;
            texture.downscale.defaultValue = one.textureValue;
            texture.downscaleOptions = one.textureOptions;
            TextureLodGroupValues group;
            group.mipGenSettings = TextureMipGenSettings::SimpleAverage;
            group.downscale = one.groupValue;
            group.downscaleOptions = one.groupOptions;
            TextureBuildSettings settings;
            TextureBuildResult result(allocator);
            REQUIRE(ResolveTextureBuildSettings(texture, TextureDimension::Texture2D, group,
                                                settings, result));
            CHECK(settings.downscale == one.downscale && settings.downscaleOptions == one.options &&
                  settings.ignoredDownscale == 0.0f);
        }

        // mip이 있으면 버리고 경고 detail 1, 1이면 경고 없음.
        texture.mipGenSettings = TextureMipGenSettings::SimpleAverage;
        texture.downscale.defaultValue = 2.0f;
        TextureLodGroupValues group;
        TextureBuildSettings settings;
        TextureBuildResult result(allocator);
        REQUIRE(ResolveTextureBuildSettings(texture, TextureDimension::Texture2D, group, settings,
                                            result));
        CHECK(settings.downscale == 1.0f && settings.ignoredDownscale == 2.0f);
        TextureBuildWarning warnings[TextureBuildMaxWarnings];
        usize count = TextureBuildWarnings(settings, false, warnings);
        bool found = false;
        for (usize index = 0; index < count; ++index) {
            found = found || (warnings[index].code == AssetDiagnosticCode::DownscaleIgnored &&
                              warnings[index].detail == 1);
        }

        CHECK(found);
        texture.downscale.defaultValue = 1.0f;
        REQUIRE(ResolveTextureBuildSettings(texture, TextureDimension::Texture2D, group, settings,
                                            result));
        CHECK(settings.ignoredDownscale == 0.0f);
        count = TextureBuildWarnings(settings, false, warnings);
        for (usize index = 0; index < count; ++index) {
            CHECK(warnings[index].code != AssetDiagnosticCode::DownscaleIgnored);
        }
    }

    {
        // Texture2D가 아니면(Cube) detail 2.
        ObjectRegistry registry(objects, types, ContextId{0x54584453ull, 2});
        auto created = registry.NewObject<Texture>(registry.OwnerAccess(), TypeIdOf<TextureCube>());
        REQUIRE(created);
        auto borrowed =
            registry.ResolveForWrite<Texture>(registry.OwnerAccess(), created.Value().Handle());
        REQUIRE(borrowed);
        auto value = borrowed.Value().Get();
        REQUIRE(value);
        Texture& texture = *value.Value();
        texture.source.format = TextureSourceFormat::G8;
        texture.source.sizeX = 8;
        texture.source.sizeY = 8;
        texture.source.numSlices = 6;
        texture.mipGenSettings = TextureMipGenSettings::NoMipmaps;
        texture.downscale.defaultValue = 4.0f;
        TextureBuildSettings settings;
        TextureBuildResult result(allocator);
        REQUIRE(ResolveTextureBuildSettings(texture, TextureDimension::TextureCube,
                                            TextureLodGroupValues{}, settings, result));
        CHECK(settings.downscale == 1.0f && settings.ignoredDownscale == 4.0f);
        TextureBuildWarning warnings[TextureBuildMaxWarnings];
        const usize count = TextureBuildWarnings(settings, false, warnings);
        bool found = false;
        for (usize index = 0; index < count; ++index) {
            found = found || (warnings[index].code == AssetDiagnosticCode::DownscaleIgnored &&
                              warnings[index].detail == 2);
        }

        CHECK(found);
    }

    CHECK(registration.Unregister());
}

// 행 병렬(12.18 TP3): 옛 경로(반 줄이기·마지막 표본)가 scheduler 참여자 1·2·5에서 byte까지 같다.
TEST(TextureBuild_DownscaleParallelMatchesSerial) {
    SystemAllocator allocator;
    const pg::DownscaleImageCase pattern{950, 300, 260, 1.0f, 0, false};
    const TextureDownscaleOptions options[] = {TextureDownscaleOptions::Unfiltered,
                                               TextureDownscaleOptions::SimpleAverage,
                                               TextureDownscaleOptions::Sharpen4};
    for (const uint32 workers : {1u, 4u}) {
        WorkerScheduler scheduler(allocator);
        WorkerSchedulerConfig config;
        config.workerCount = workers;
        REQUIRE(scheduler.Start(config));
        TextureBuildExecution execution;
        execution.scheduler = &scheduler;
        execution.scratch = &allocator;
        for (const TextureDownscaleOptions option : options) {
            Level serial(allocator);
            Level parallel(allocator);
            REQUIRE(LevelOf(pattern, serial) && LevelOf(pattern, parallel));
            REQUIRE(Downscale(allocator, serial, 5.5f, option, false));
            REQUIRE(Downscale(allocator, parallel, 5.5f, option, false, execution));
            CHECK(serial.width == parallel.width && serial.height == parallel.height &&
                  memcmp(serial.texels.Data(), parallel.texels.Data(),
                         serial.texels.Size() * sizeof(float)) == 0);
        }

        REQUIRE(scheduler.Shutdown());
    }
}

// 할당 실패(12.18 TP3): 두 경로의 모든 할당 지점이 OutOfMemory로 끝난다.
TEST(TextureBuild_DownscaleAllocationFailures) {
    SystemAllocator system;
    test::NFailAllocator failing(system);
    // 64×48 배율 5.5: 옛 경로는 16×12 목표에 2× 단계 한 번 + 마지막 표본(할당 지점 둘 이상).
    const pg::DownscaleImageCase pattern{960, 64, 48, 1.0f, 0, false};
    for (const bool useNew : {false, true}) {
        uint32 failures = 0;
        for (uint64 attempt = 1;; ++attempt) {
            Level level(system);
            REQUIRE(LevelOf(pattern, level));
            failing.FailOnAttempt(attempt);
            auto done = Downscale(failing, level, 5.5f, TextureDownscaleOptions::Sharpen5, useNew);
            const bool hit = failing.Attempts() >= attempt;
            failing.DisableFailure();
            if (!hit) {
                REQUIRE(done);
                break;
            }

            CHECK(!done && done.Error() == ErrorCode::OutOfMemory);
            ++failures;
        }

        CHECK(failures > 1);
    }
}

} // namespace texture_build_downscale_tests_file
