// 할당 파일을 atlas로 모으는 시험(Docs/Design/Ignis 14.15.9·14.15.10절): Level마다 나눈 atlas와
// 항목, 나눠 만드는 차례, 스케줄러 유무에서 같은 byte, 깨진 할당 파일의 진단, 취소.
#include "../../IgnisRunner/Tests/BakeRunFolder.h"

#include <Base/InitializerList.h>
#include <Core/CancelToken.h>
#include <Core/Memory/SystemAllocator.h>
#include <Ignis/BakeExtractResult.h>
#include <Ignis/BakeWorkerRunResult.h>
#include <Ignis/BakedLightmapBuilder.h>
#include <IgnisCore/Lightmap/BakePostProcessVersion.h>
#include <IgnisCore/Lightmap/BakedAllocationFile.h>
#include <IgnisCore/Lightmap/LightmapTexelMarkFile.h>
#include <IgnisCore/Worker/BakeWorkerFiles.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/Test.h>

namespace rocks::baked_lightmap_builder_tests_file {

namespace {

using ignis::BakeNoIndex;

constexpr AssetId MainLevel{Guid{0x41544c4153000000ull, 1}};
constexpr AssetId SubLevel{Guid{0x41544c4153000000ull, 2}};
constexpr AssetId PlacedLevel{Guid{0x41544c4153000000ull, 3}};
constexpr Guid Placement{0x504c4143ull, 1};
constexpr uint32 MainIndex = 0;
constexpr uint32 SubIndex = 1;

constexpr uint32 Side = 16;
// 32 × 16인 atlas 하나에 할당 둘이 들어간다.
constexpr int32 AtlasWidth = 32;
constexpr uint32 PerAtlas = 2;
constexpr uint32 LightCount = 3;
constexpr uint32 LitLayers =
    ignis::BakedHighQualityLayer | ignis::BakedLowQualityLayer | ignis::BakedShadowLayer(0);
constexpr uint32 ColorBytes = 4;

// 할당마다 다른 값이라 자리가 바뀌면 드러난다.
uint8 ValueOf(uint32 allocation, uint32 coefficient) noexcept {
    return static_cast<uint8>(1 + allocation * 5 + coefficient);
}

// 할당 파일을 결과와 어긋나게 하는 방법이다.
enum class Damage : uint8 {
    None,
    Missing,
    Byte,
    Layers,
    OtherAllocation,
    Size,
    Revision,
    PostProcess
};

// 추출 결과와 worker 결과를 손으로 만들고 할당 파일을 쓴다.
struct BuildScene {
    BuildScene() noexcept : folder(allocator) {
        extracted.scene.settings.packedLightAndShadowMapTextureSize = AtlasWidth;
        extracted.mainLevel = MainLevel;
        CHECK(static_cast<bool>(extracted.publishLevels.TryPushBack(MainLevel)));
        CHECK(static_cast<bool>(extracted.publishLevels.TryPushBack(SubLevel)));
        CHECK(static_cast<bool>(extracted.scene.lights.TryResize(LightCount)));
        run.status = BakeWorkerRunStatus::Ok;
        run.file.sceneRevision.bytes[0] = 7;
    }

    bool Add(const BakeTargetLevel& level, uint32 layers, uint32 side = Side) noexcept {
        BakeScene& scene = extracted.scene;
        const auto index = static_cast<uint32>(scene.allocations.Size());
        BakeAllocation allocation;
        allocation.instance = index;
        allocation.resolution = side;
        ignis::BakeAllocationResult result;
        result.layers = layers;
        return scene.allocations.TryPushBack(allocation) &&
               extracted.instanceLevels.TryPushBack(level) &&
               run.file.allocations.TryPushBack(result) && Write(index, layers);
    }

    bool Write(uint32 index, uint32 layers, Damage damage = Damage::None) noexcept {
        ignis::BakedAllocation baked(allocator);
        const uint32 side =
            extracted.scene.allocations[index].resolution * (damage == Damage::Size ? 2u : 1u);
        baked.key.sceneRevision = run.file.sceneRevision;
        baked.key.postProcessVersion = ignis::BakePostProcessVersion;
        baked.key.allocation = index;
        baked.key.width = side;
        baked.key.height = side;
        if (damage == Damage::Revision) {
            baked.key.sceneRevision.bytes[0] ^= 1;
        } else if (damage == Damage::PostProcess) {
            ++baked.key.postProcessVersion;
        }

        baked.layers = layers;
        baked.coveredTexels = side * side;
        baked.quantization.scaleVectors[0] = Vec4(static_cast<float>(index), 0.0f, 0.0f, 0.0f);
        const uint32 relevant[] = {0};
        const uint32 irrelevant[] = {index % LightCount};
        bool isFilled = baked.relevantStaticLights.TryAppend(Span<const uint32>(relevant)) &&
                        baked.irrelevantLights.TryAppend(Span<const uint32>(irrelevant));
        if (layers != 0) {
            const usize texels = usize{side} * side;
            baked.invUniformPenumbraSize.x = 20.0f;
            isFilled = isFilled &&
                       Fill(baked.coverage, texels,
                            ignis::BakedLightmapCoverage |
                                static_cast<uint8>(ignis::BakedShadowLayer(0))) &&
                       Fill(baked.shadows[0], texels, ValueOf(index, LightmapCoefficientCount));
            for (uint32 coefficient = 0; coefficient < LightmapCoefficientCount; ++coefficient) {
                isFilled = isFilled && Fill(baked.coefficients[coefficient], texels * ColorBytes,
                                            ValueOf(index, coefficient));
            }
        }

        Array<uint8> bytes(allocator);
        return isFilled && ignis::WriteBakedAllocationFile(baked, bytes) &&
               WriteBytes(index, bytes.View());
    }

    // 지금 있는 할당 파일의 texel 상태를 쓴다. 할당마다 다르고 행마다 다르다.
    bool WriteMarks(uint32 index) noexcept {
        auto name = NameOf(index);
        auto marksName = MarksNameOf(index);
        Array<uint8> bytes(allocator);
        if (!name || !marksName || !folder.Read(name.Value().View(), bytes)) {
            return false;
        }

        auto file = ignis::ReadBakedAllocationFile(bytes.View(), LightCount, allocator);
        const uint32 side = extracted.scene.allocations[index].resolution;
        Array<uint8> marks(allocator);
        if (!file || !marks.TryResize(usize{side} * side)) {
            return false;
        }

        for (usize texel = 0; texel < marks.Size(); ++texel) {
            marks[texel] = MarkOf(index, static_cast<uint32>(texel / side));
        }

        return ignis::WriteLightmapTexelMarkFile({file.Value().hash, side, side}, marks.View(),
                                                 bytes) &&
               folder.WriteOut(marksName.Value().View(), bytes.View());
    }

    // Outside와 Unknown은 worker가 쓰지 않는다.
    static uint8 MarkOf(uint32 allocation, uint32 row) noexcept {
        return static_cast<uint8>(1 + (allocation + row) % 4);
    }

    Result<String> MarksNameOf(uint32 index) noexcept {
        return TryFormat(allocator, "{}/{:08x}{}", ignis::BakeAllocationFolderName, index,
                         ignis::BakeTexelMarkFileExtension);
    }

    bool WriteBytes(uint32 index, Span<const uint8> bytes) noexcept {
        auto name = NameOf(index);
        return name && folder.WriteOut(name.Value().View(), bytes);
    }

    Result<String> NameOf(uint32 index) noexcept {
        return TryFormat(allocator, "{}/{:08x}{}", ignis::BakeAllocationFolderName, index,
                         ignis::BakeAllocationFileExtension);
    }

    static bool Fill(Array<uint8>& out, usize count, uint8 value) noexcept {
        if (!out.TryResize(count)) {
            return false;
        }

        for (uint8& entry : out) {
            entry = value;
        }

        return true;
    }

    BakedLightmapBuildDesc Desc(WorkerScheduler* scheduler = nullptr) const noexcept {
        BakedLightmapBuildDesc desc;
        desc.extracted = &extracted;
        desc.run = &run;
        desc.outDirectory = folder.Out();
        desc.scheduler = scheduler;
        return desc;
    }

    SystemAllocator allocator;
    ignis::test::BakeRunFolder folder;
    BakeExtractResult extracted;
    BakeWorkerRunResult run;
};

// 끝까지 만든 결과다.
struct Built {
    explicit Built(Allocator& allocator) noexcept : images(allocator) {
    }

    bool Build(const BakedLightmapBuildDesc& desc, Allocator& allocator) noexcept {
        if (!builder.Prepare(desc)) {
            return false;
        }

        Array<BakedLightmapImages> made(allocator);
        while (!builder.IsDone()) {
            if (!builder.BuildNext(made) || made.Size() > BakedLightmapBuilder::MaxAtlasesPerStep) {
                return false;
            }

            ++steps;
            for (BakedLightmapImages& atlas : made) {
                if (atlas.atlas != images.Size() || !images.TryPushBack(Move(atlas))) {
                    return false;
                }
            }
        }

        return images.Size() == builder.Atlases().Size();
    }

    BakedLightmapBuilder builder;
    Array<BakedLightmapImages> images;
    uint32 steps = 0;
};

bool IsSame(const Array<uint8>& left, const Array<uint8>& right) noexcept {
    return left.Size() == right.Size() &&
           (left.IsEmpty() || platform::MemoryCompare(left.Data(), right.Data(), left.Size()) == 0);
}

bool IsSame(const ignis::LightmapAtlasImages& left,
            const ignis::LightmapAtlasImages& right) noexcept {
    return IsSame(left.hqCoefficients, right.hqCoefficients) &&
           IsSame(left.lqCoefficients, right.lqCoefficients) &&
           IsSame(left.skyOcclusion, right.skyOcclusion) &&
           IsSame(left.staticShadow, right.staticShadow);
}

// 항목의 좌표가 가리키는 자리에 그 할당의 값이 있는지다.
bool HasValuesAtEntry(const Built& built, uint32 allocation) noexcept {
    const BakedLightmapEntry& entry = built.builder.Entries()[allocation];
    if (entry.atlas >= built.images.Size()) {
        return false;
    }

    const ignis::LightmapAtlasImages& images = built.images[entry.atlas].images;
    constexpr float Center = 0.5f;
    const auto width = static_cast<float>(images.size.width);
    const auto height = static_cast<float>(images.size.height);
    const auto x = static_cast<usize>(
        (entry.coordinateScaleBias.x * Center + entry.coordinateScaleBias.z) * width);
    const auto y = static_cast<usize>(
        (entry.coordinateScaleBias.y * Center + entry.coordinateScaleBias.w) * height);
    const usize upper = y * images.size.width + x;
    const usize lower = upper + usize{images.size.width} * images.size.height;
    return images.hqCoefficients[upper * ColorBytes] == ValueOf(allocation, 0) &&
           images.hqCoefficients[lower * ColorBytes] == ValueOf(allocation, 1) &&
           images.lqCoefficients[upper * ColorBytes] == ValueOf(allocation, 2) &&
           images.lqCoefficients[lower * ColorBytes] == ValueOf(allocation, 3) &&
           images.shadowBytesPerTexel == 1 &&
           images.staticShadow[upper] == ValueOf(allocation, LightmapCoefficientCount);
}

// 만들다 실패한 오류다. 모두 성공하면 None이다.
ErrorCode BuildError(BakedLightmapBuilder& builder, const BakedLightmapBuildDesc& desc,
                     Allocator& allocator) noexcept {
    if (auto prepared = builder.Prepare(desc); !prepared) {
        return prepared.Error();
    }

    Array<BakedLightmapImages> made(allocator);
    while (!builder.IsDone()) {
        if (auto next = builder.BuildNext(made); !next) {
            return next.Error();
        }
    }

    return ErrorCode::None;
}

} // namespace

// Level이 다르면 atlas가 다르고, Level 인스턴스의 할당은 주 Level의 atlas에 들어간다. 여러 번에
// 나눠 만들어도 스케줄러가 있을 때와 byte가 같다.
TEST(BakedLightmapBuilder_BuildsAtlasesPerLevel) {
    constexpr uint32 MainCount = 13;
    constexpr uint32 PlacedCount = 7;
    constexpr uint32 SubCount = 3;
    constexpr uint32 UnlitCount = 2;
    BuildScene scene;
    for (uint32 index = 0; index < MainCount; ++index) {
        REQUIRE(scene.Add(BakeTargetLevel{MainLevel, Guid{}}, LitLayers));
    }

    for (uint32 index = 0; index < PlacedCount; ++index) {
        REQUIRE(scene.Add(BakeTargetLevel{PlacedLevel, Placement}, LitLayers));
    }

    for (uint32 index = 0; index < SubCount; ++index) {
        REQUIRE(scene.Add(BakeTargetLevel{SubLevel, Guid{}}, LitLayers));
    }

    for (uint32 index = 0; index < UnlitCount; ++index) {
        REQUIRE(scene.Add(BakeTargetLevel{SubLevel, Guid{}}, 0));
    }

    Built serial(scene.allocator);
    REQUIRE(serial.Build(scene.Desc(), scene.allocator));
    const Span<const BakedLightmapAtlas> atlases = serial.builder.Atlases();
    constexpr uint32 MainAtlases = (MainCount + PlacedCount) / PerAtlas;
    constexpr uint32 SubAtlases = 2;
    REQUIRE(atlases.Size() == MainAtlases + SubAtlases);
    // 마지막 묶음은 라이트맵이 없는 할당이다.
    CHECK(serial.steps ==
          (MainAtlases + SubAtlases + 1 + BakedLightmapBuilder::MaxAtlasesPerStep - 1) /
              BakedLightmapBuilder::MaxAtlasesPerStep);
    uint32 nextInLevel[2] = {};
    for (const BakedLightmapAtlas& atlas : atlases) {
        REQUIRE(atlas.level <= SubIndex);
        CHECK(atlas.indexInLevel == nextInLevel[atlas.level]++);
        CHECK(atlas.size.width == Side * PerAtlas && atlas.size.height == Side);
    }

    CHECK(nextInLevel[MainIndex] == MainAtlases && nextInLevel[SubIndex] == SubAtlases);
    const Span<const BakedLightmapEntry> entries = serial.builder.Entries();
    constexpr uint32 LitCount = MainCount + PlacedCount + SubCount;
    REQUIRE(entries.Size() == LitCount + UnlitCount);
    for (uint32 index = 0; index < entries.Size(); ++index) {
        const BakedLightmapEntry& entry = entries[index];
        const bool isLit = index < LitCount;
        CHECK(entry.level == (index < MainCount + PlacedCount ? MainIndex : SubIndex));
        CHECK(entry.layers == (isLit ? LitLayers : 0));
        CHECK(entry.quantization.scaleVectors[0].x == static_cast<float>(index));
        REQUIRE(entry.relevantStaticLights.Size() == 1 && entry.irrelevantLights.Size() == 1);
        CHECK(entry.relevantStaticLights[0] == 0);
        CHECK(entry.irrelevantLights[0] == index % LightCount);
        if (isLit) {
            CHECK(atlases[entry.atlas].level == entry.level);
            CHECK(HasValuesAtEntry(serial, index));
        } else {
            CHECK(entry.atlas == BakeNoIndex);
        }
    }

    WorkerScheduler workers(scene.allocator);
    WorkerSchedulerConfig config;
    config.workerCount = 4;
    REQUIRE(static_cast<bool>(workers.Start(config)));
    Built parallel(scene.allocator);
    REQUIRE(parallel.Build(scene.Desc(&workers), scene.allocator));
    REQUIRE(parallel.images.Size() == serial.images.Size());
    for (usize atlas = 0; atlas < serial.images.Size(); ++atlas) {
        CHECK(IsSame(serial.images[atlas].images, parallel.images[atlas].images));
    }
}

// 스트리밍 셀(묶음)이 다르면 atlas를 나눠 쓰지 않는다. 묶음 수가 할당 수와 다르면 거부한다.
TEST(BakedLightmapBuilder_SeparatesGroups) {
    constexpr uint32 Groups[] = {1, 0, 2, 1, 0};
    BuildScene scene;
    for (usize index = 0; index < sizeof(Groups) / sizeof(Groups[0]); ++index) {
        REQUIRE(scene.Add(BakeTargetLevel{MainLevel, Guid{}}, LitLayers));
    }

    Built together(scene.allocator);
    REQUIRE(together.Build(scene.Desc(), scene.allocator));
    CHECK(together.builder.Atlases().Size() == 3);

    REQUIRE(scene.extracted.allocationGroups.TryAppend(Span<const uint32>(Groups)));
    Built apart(scene.allocator);
    REQUIRE(apart.Build(scene.Desc(), scene.allocator));
    const Span<const BakedLightmapAtlas> atlases = apart.builder.Atlases();
    const Span<const BakedLightmapEntry> entries = apart.builder.Entries();
    REQUIRE((atlases.Size() == 3 && entries.Size() == 5));
    for (uint32 index = 0; index < entries.Size(); ++index) {
        CHECK(atlases[entries[index].atlas].size.group == Groups[index]);
        CHECK(HasValuesAtEntry(apart, index));
    }

    CHECK((entries[0].atlas == entries[3].atlas && entries[1].atlas == entries[4].atlas));

    REQUIRE(scene.extracted.allocationGroups.TryPopBack());
    Built wrong(scene.allocator);
    CHECK(!wrong.Build(scene.Desc(), scene.allocator));
}

// 할당의 texel 상태를 atlas의 자리로 옮긴다. 상태 파일이 없거나, 상했거나, 다른 굽기의 것이면 그
// 할당만 모름이고 게시는 그대로 이어진다.
TEST(BakedLightmapBuilder_CollectsTexelMarks) {
    constexpr uint32 Count = 5;
    constexpr uint32 MissingMarks = 1;
    constexpr uint32 DamagedMarks = 2;
    constexpr uint32 StaleMarks = 3;
    BuildScene scene;
    for (uint32 index = 0; index < Count; ++index) {
        REQUIRE(scene.Add(BakeTargetLevel{MainLevel, Guid{}}, LitLayers));
        REQUIRE((index == MissingMarks || scene.WriteMarks(index)));
    }

    auto damaged = scene.MarksNameOf(DamagedMarks);
    auto stale = scene.MarksNameOf(StaleMarks);
    auto other = scene.MarksNameOf(0);
    REQUIRE((damaged && stale && other));
    Array<uint8> bytes(scene.allocator);
    REQUIRE(scene.folder.Read(damaged.Value().View(), bytes));
    bytes[bytes.Size() - 1] ^= 1;
    REQUIRE(scene.folder.WriteOut(damaged.Value().View(), bytes.View()));
    REQUIRE(scene.folder.Read(other.Value().View(), bytes));
    REQUIRE(scene.folder.WriteOut(stale.Value().View(), bytes.View()));

    Built built(scene.allocator);
    REQUIRE(built.Build(scene.Desc(), scene.allocator));
    CHECK(built.builder.Diagnostics().IsEmpty());
    REQUIRE(built.images.Size() == 3);
    uint32 outsideCount = 0;
    for (const BakedLightmapImages& atlas : built.images) {
        REQUIRE(atlas.texelMarks.Size() ==
                usize{atlas.images.size.width} * atlas.images.size.height);
        for (const uint8 mark : atlas.texelMarks) {
            outsideCount += mark == static_cast<uint8>(ignis::LightmapTexelMark::Outside) ? 1 : 0;
        }
    }

    // 할당 다섯이 세 atlas(자리 여섯)에 들어간다.
    CHECK(outsideCount == Side * Side);
    for (uint32 index = 0; index < Count; ++index) {
        const BakedLightmapEntry& entry = built.builder.Entries()[index];
        const BakedLightmapImages& atlas = built.images[entry.atlas];
        const auto width = static_cast<float>(atlas.images.size.width);
        const auto height = static_cast<float>(atlas.images.size.height);
        // 테두리 1 texel을 뺀 안쪽의 시작이다.
        const auto x = static_cast<uint32>(entry.coordinateScaleBias.z * width + 0.5f) - 1;
        const auto y = static_cast<uint32>(entry.coordinateScaleBias.w * height + 0.5f) - 1;
        const bool isKnown = index == 0 || index == Count - 1;
        for (uint32 row = 0; row < Side; ++row) {
            for (uint32 column = 0; column < Side; ++column) {
                const uint8 mark =
                    atlas.texelMarks[usize{y + row} * atlas.images.size.width + x + column];
                CHECK(mark == (isKnown ? BuildScene::MarkOf(index, row)
                                       : static_cast<uint8>(ignis::LightmapTexelMark::Unknown)));
            }
        }
    }
}

// 할당이 없거나 라이트맵이 하나도 없으면 atlas가 없다. 광원 목록은 그래도 읽는다.
TEST(BakedLightmapBuilder_HandlesNoLightmaps) {
    BuildScene empty;
    Built none(empty.allocator);
    REQUIRE(none.Build(empty.Desc(), empty.allocator));
    CHECK(none.builder.Atlases().IsEmpty() && none.builder.Entries().IsEmpty());

    BuildScene unlit;
    REQUIRE(unlit.Add(BakeTargetLevel{MainLevel, Guid{}}, 0));
    Built built(unlit.allocator);
    REQUIRE(built.Build(unlit.Desc(), unlit.allocator));
    CHECK(built.steps == 1 && built.images.IsEmpty());
    REQUIRE(built.builder.Entries().Size() == 1);
    CHECK(built.builder.Entries()[0].atlas == BakeNoIndex);
    CHECK(built.builder.Entries()[0].relevantStaticLights.Size() == 1);
}

// 결과와 맞지 않는 할당 파일은 그 할당의 IGN018이고 실패다.
TEST(BakedLightmapBuilder_ReportsBrokenAllocations) {
    constexpr Damage Damages[] = {Damage::Missing,         Damage::Byte, Damage::Layers,
                                  Damage::OtherAllocation, Damage::Size, Damage::Revision,
                                  Damage::PostProcess};
    constexpr uint32 Broken = 1;
    constexpr uint32 Count = 3;
    for (const Damage damage : Damages) {
        BuildScene scene;
        for (uint32 index = 0; index < Count; ++index) {
            REQUIRE(scene.Add(BakeTargetLevel{MainLevel, Guid{}}, LitLayers));
        }

        auto name = scene.NameOf(Broken);
        REQUIRE(static_cast<bool>(name));
        Array<uint8> bytes(scene.allocator);
        REQUIRE(scene.folder.Read(name.Value().View(), bytes));
        switch (damage) {
        case Damage::Missing:
            REQUIRE(scene.folder.Remove(name.Value().View()));
            break;
        case Damage::Byte:
            bytes[bytes.Size() / 2] ^= 1;
            REQUIRE(scene.WriteBytes(Broken, bytes.View()));
            break;
        case Damage::Layers:
            REQUIRE(scene.Write(Broken, 0));
            break;
        case Damage::OtherAllocation:
            REQUIRE(scene.Write(Broken + 1, LitLayers));
            REQUIRE(scene.WriteBytes(Broken + 1, bytes.View()));
            break;
        default:
            REQUIRE(scene.Write(Broken, LitLayers, damage));
            break;
        }

        BakedLightmapBuilder builder;
        CHECK(BuildError(builder, scene.Desc(), scene.allocator) == ErrorCode::CorruptData);
        const Span<const ignis::BakeRunDiagnostic> diagnostics = builder.Diagnostics();
        REQUIRE(diagnostics.Size() == 1);
        CHECK(diagnostics[0].code == IgnisDiagnosticCode::ResultChecksumMismatch);
        CHECK(diagnostics[0].severity == IgnisDiagnosticSeverity::Error);
        CHECK(diagnostics[0].allocation ==
              (damage == Damage::OtherAllocation ? Broken + 1 : Broken));
    }
}

// 라이트맵이 없는 할당의 파일도 확인한다.
TEST(BakedLightmapBuilder_ChecksUnlitAllocations) {
    BuildScene scene;
    REQUIRE(scene.Add(BakeTargetLevel{MainLevel, Guid{}}, LitLayers));
    REQUIRE(scene.Add(BakeTargetLevel{MainLevel, Guid{}}, 0));
    REQUIRE(scene.Write(1, 0, Damage::Revision));
    BakedLightmapBuilder builder;
    CHECK(BuildError(builder, scene.Desc(), scene.allocator) == ErrorCode::CorruptData);
    REQUIRE(builder.Diagnostics().Size() == 1);
    CHECK(builder.Diagnostics()[0].allocation == 1);
}

// 여럿이 깨졌으면 스레드 순서와 상관없이 앞 atlas의 것 하나를 알린다.
TEST(BakedLightmapBuilder_ReportsFirstBrokenAtlas) {
    constexpr uint32 AtlasCount = 6;
    constexpr uint32 FirstBroken = 5;
    BuildScene scene;
    for (uint32 index = 0; index < AtlasCount * PerAtlas; ++index) {
        REQUIRE(scene.Add(BakeTargetLevel{MainLevel, Guid{}}, LitLayers));
    }

    for (uint32 index = FirstBroken; index < AtlasCount * PerAtlas; ++index) {
        REQUIRE(scene.Write(index, LitLayers, Damage::Revision));
    }

    WorkerScheduler workers(scene.allocator);
    WorkerSchedulerConfig config;
    config.workerCount = 4;
    REQUIRE(static_cast<bool>(workers.Start(config)));
    for (WorkerScheduler* const scheduler : {static_cast<WorkerScheduler*>(nullptr), &workers}) {
        BakedLightmapBuilder builder;
        CHECK(BuildError(builder, scene.Desc(scheduler), scene.allocator) ==
              ErrorCode::CorruptData);
        REQUIRE(builder.Diagnostics().Size() == 1);
        CHECK(builder.Diagnostics()[0].allocation == FirstBroken);
    }
}

// atlas 상한보다 큰 할당은 큰 atlas를 받고, 한 변이 2인 할당은 테두리 없이 들어간다.
TEST(BakedLightmapBuilder_HandlesExtremeSizes) {
    constexpr uint32 LargeSide = 64;
    constexpr uint32 TinySide = 2;
    BuildScene scene;
    REQUIRE(scene.Add(BakeTargetLevel{MainLevel, Guid{}}, LitLayers, TinySide));
    REQUIRE(scene.Add(BakeTargetLevel{MainLevel, Guid{}}, LitLayers, LargeSide));
    Built built(scene.allocator);
    REQUIRE(built.Build(scene.Desc(), scene.allocator));
    const Span<const BakedLightmapEntry> entries = built.builder.Entries();
    REQUIRE((built.images.Size() == 1 && entries.Size() == 2));
    CHECK(built.builder.Atlases()[0].size.width == LargeSide * 2);
    CHECK((HasValuesAtEntry(built, 0) && HasValuesAtEntry(built, 1)));
    CHECK(entries[0].coordinateScaleBias.x ==
          static_cast<float>(TinySide) / static_cast<float>(LargeSide * 2));
}

// 한 번에 만드는 양을 texel 수로도 묶는다. 결과는 같다.
TEST(BakedLightmapBuilder_LimitsTexelsPerStep) {
    constexpr uint32 AtlasCount = 5;
    constexpr uint64 AtlasTexels = uint64{Side} * PerAtlas * Side;
    BuildScene scene;
    for (uint32 index = 0; index < AtlasCount * PerAtlas; ++index) {
        REQUIRE(scene.Add(BakeTargetLevel{MainLevel, Guid{}}, LitLayers));
    }

    Built whole(scene.allocator);
    REQUIRE(whole.Build(scene.Desc(), scene.allocator));
    CHECK(whole.steps == 1);
    struct Case {
        uint64 limit;
        uint32 steps;
    };
    constexpr Case Cases[] = {{AtlasTexels * 2, 3}, {AtlasTexels, 5}, {1, 5}};
    for (const Case& item : Cases) {
        BakedLightmapBuildDesc desc = scene.Desc();
        desc.maxTexelsPerStep = item.limit;
        Built built(scene.allocator);
        REQUIRE(built.Build(desc, scene.allocator));
        CHECK(built.steps == item.steps);
        for (usize atlas = 0; atlas < whole.images.Size(); ++atlas) {
            CHECK(IsSame(whole.images[atlas].images, built.images[atlas].images));
        }
    }
}

TEST(BakedLightmapBuilder_RejectsWrongInput) {
    BuildScene scene;
    REQUIRE(scene.Add(BakeTargetLevel{MainLevel, Guid{}}, LitLayers));
    const auto errorOf = [&](const BakedLightmapBuildDesc& desc) noexcept {
        BakedLightmapBuilder builder;
        const auto prepared = builder.Prepare(desc);
        return prepared ? ErrorCode::None : prepared.Error();
    };
    CHECK(errorOf(scene.Desc()) == ErrorCode::None);
    BakedLightmapBuildDesc desc = scene.Desc();
    desc.extracted = nullptr;
    CHECK(errorOf(desc) == ErrorCode::InvalidArgument);
    desc = scene.Desc();
    desc.run = nullptr;
    CHECK(errorOf(desc) == ErrorCode::InvalidArgument);
    desc = scene.Desc();
    desc.outDirectory = StringView();
    CHECK(errorOf(desc) == ErrorCode::InvalidArgument);

    scene.run.status = BakeWorkerRunStatus::Cancelled;
    CHECK(errorOf(scene.Desc()) == ErrorCode::InvalidArgument);
    scene.run.status = BakeWorkerRunStatus::Ok;
    scene.extracted.status = BakeExtractStatus::Blocked;
    CHECK(errorOf(scene.Desc()) == ErrorCode::InvalidArgument);
    scene.extracted.status = BakeExtractStatus::Ok;

    // 게시하지 않는 Level의 할당이다.
    scene.extracted.instanceLevels[0].level = PlacedLevel;
    CHECK(errorOf(scene.Desc()) == ErrorCode::InvalidArgument);
    scene.extracted.instanceLevels[0].level = MainLevel;
    REQUIRE(
        static_cast<bool>(scene.run.file.allocations.TryPushBack(ignis::BakeAllocationResult{})));
    CHECK(errorOf(scene.Desc()) == ErrorCode::InvalidArgument);
}

TEST(BakedLightmapBuilder_Cancels) {
    BuildScene scene;
    REQUIRE(scene.Add(BakeTargetLevel{MainLevel, Guid{}}, LitLayers));
    auto cancel = CancelSource::Create(scene.allocator);
    REQUIRE(static_cast<bool>(cancel));
    cancel.Value().Cancel();
    BakedLightmapBuildDesc desc = scene.Desc();
    desc.cancel = cancel.Value().Token();
    BakedLightmapBuilder builder;
    CHECK(BuildError(builder, desc, scene.allocator) == ErrorCode::Cancelled);
    CHECK(builder.Diagnostics().IsEmpty());

    // 첫 차례를 만든 뒤 취소한다.
    for (uint32 index = 1; index <= BakedLightmapBuilder::MaxAtlasesPerStep * PerAtlas; ++index) {
        REQUIRE(scene.Add(BakeTargetLevel{MainLevel, Guid{}}, LitLayers));
    }

    auto later = CancelSource::Create(scene.allocator);
    REQUIRE(static_cast<bool>(later));
    desc.cancel = later.Value().Token();
    BakedLightmapBuilder second;
    Array<BakedLightmapImages> made(scene.allocator);
    REQUIRE(static_cast<bool>(second.Prepare(desc)));
    REQUIRE(static_cast<bool>(second.BuildNext(made)));
    CHECK((made.Size() == BakedLightmapBuilder::MaxAtlasesPerStep && !second.IsDone()));
    later.Value().Cancel();
    CHECK(second.BuildNext(made).Error() == ErrorCode::Cancelled);
    CHECK((made.IsEmpty() && second.Diagnostics().IsEmpty()));
}

} // namespace rocks::baked_lightmap_builder_tests_file
