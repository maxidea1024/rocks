#include "../../../../Shaders/Shared/GpuSceneLayout.h"
#include "RendererTestMaterials.h"

#include <Core/Containers/Array.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Math/Matrix4.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Fatal.h>
#include <RenderData/RenderTerrainDesc.h>
#include <RenderData/SceneChangeList.h>
#include <Renderer/GpuScene.h>
#include <Renderer/RenderMeshTable.h>
#include <Renderer/RenderScene.h>
#include <Renderer/RenderTerrainTable.h>
#include <Renderer/TerrainLod.h>
#include <TestSupport/Test.h>
#include <string.h>

// TNR1a 시험이다(Docs/Design/Renderer 45.2.3절·45.4절): 장면 지형 테이블(제거 → 추가 → 값 교체,
// 거부 — 모르는 id, 텍스처 null, 머티리얼 목록 밖 lodToMaterial, 살아 있지 않은 머티리얼, UE가
// 받지 않는 subsection 배치 — 와 머티리얼 사용자 수), GPU Scene 바깥 행(잡기·갱신·놓기·격리·
// 재동기화·용량)이다.
using namespace rocks;

namespace render_terrain_table_tests_file {

using render::GpuScene;
using render::GpuSceneActorFloat4;
using render::GpuSceneBoundsCenterFloat4;
using render::GpuSceneBoundsExtentFloat4;
using render::GpuSceneCurrentPositionFloat4;
using render::GpuSceneDesc;
using render::GpuSceneExternalEntry;
using render::GpuSceneInstanceFlagFree;
using render::GpuSceneInstanceFlagSingleSampleShadow;
using render::GpuScenePreviousPositionFloat4;
using render::NoTerrainGpuRow;
using render::RenderMaterialId;
using render::RenderTerrainAdd;
using render::RenderTerrainId;
using render::RenderTerrainTable;
using render::RenderTerrainUpdate;
using render::SceneChangeList;
using render::TerrainRenderDesc;

namespace {

constexpr render::RenderSceneId Scene{11, 1, 0};
constexpr uint32 FrameSlots = 2;
// subsection 63칸 × 2 = component 126칸(UE 기본 배치 하나 — 최대 LOD 5)이다.
constexpr uint32 SubsectionQuads = 63;
constexpr uint32 Subsections = 2;
constexpr int32 MaxLod = 5;
// 126칸을 8칸 묶음으로 나눈 수다(한 변 16).
constexpr usize HeightBlocks = 16 * 16;

const char ViolationTemplate[] =
    "Render terrain {Command} ignored for terrain {Index}:{Generation}: {Reason}";

// 로그 수준·템플릿을 세는 sink다(Manual 모드에서 Pump로 받는다).
class TerrainTemplateCapture final : public RuntimeLogSink {
public:
    static constexpr uint32 MaxRecords = 32;
    static constexpr usize TextBytes = 128;

    Result<void> Write(const LogEvent& event) noexcept override {
        if (count < MaxRecords) {
            levels[count] = event.level;
            const usize bytes = event.messageTemplate.ByteCount() < TextBytes - 1
                                    ? event.messageTemplate.ByteCount()
                                    : TextBytes - 1;
            memcpy(templates[count], event.messageTemplate.Data(), bytes);
            templates[count][bytes] = 0;
            ++count;
        }

        return Result<void>::Success();
    }

    uint32 Count(LogLevel level, const char* text) const noexcept {
        uint32 matches = 0;
        for (uint32 index = 0; index < count; ++index) {
            matches += levels[index] == level && strcmp(templates[index], text) == 0 ? 1u : 0u;
        }

        return matches;
    }

    LogLevel levels[MaxRecords]{};
    char templates[MaxRecords][TextBytes]{};
    uint32 count = 0;
};

struct TerrainCapturedLogs {
    TerrainCapturedLogs() noexcept : logs(allocator, MakeConfig()) {
        {
            LogSystem reset(allocator, LogSystemConfig::ForTool());
            (void)reset.Start();
            LogInstallScope drained(reset);
        }

        if (!logs.Start() || !logs.AddSink(capture)) {
            platform::Fatal("Manual log system did not start");
        }
    }

    static LogSystemConfig MakeConfig() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Debug;
        return config;
    }

    uint32 Count(LogLevel level, const char* text) noexcept {
        (void)logs.Pump();
        return capture.Count(level, text);
    }

    SystemAllocator allocator;
    TerrainTemplateCapture capture;
    LogSystem logs;
};

RenderTerrainId Terrain(uint32 index, uint32 generation = 1) noexcept {
    return RenderTerrainId{SlotHandle{index, generation}};
}

// 머티리얼 하나·LOD 0–5가 모두 그 머티리얼인 component 값이다(Span은 정적 배열).
const RenderMaterialId TerrainMaterials[1] = {renderer_test::DrawMaterialId};
const uint8 TerrainLodMaterials[MaxLod + 1] = {0, 0, 0, 0, 0, 0};
const RenderMaterialId DeadMaterials[1] = {RenderMaterialId{SlotHandle{40, 1}}};
const uint8 OutOfRangeLods[MaxLod + 1] = {0, 0, 1, 0, 0, 0};

TerrainRenderDesc TerrainAt(double x) noexcept {
    TerrainRenderDesc desc;
    desc.componentSizeQuads = SubsectionQuads * Subsections;
    desc.subsectionSizeQuads = SubsectionQuads;
    desc.numSubsections = Subsections;
    desc.localToWorld = Mat4d::Identity();
    desc.localToWorld.At(3, 0) = x;
    desc.actorWorldPosition = Vec3d(x, 0.0, 0.0);
    desc.localBounds.center = Vec3d(63.0, 63.0, 0.0);
    desc.localBounds.extent = Vec3d(63.0, 63.0, 10.0);
    desc.localBounds.sphereRadius = 90.0;
    desc.bounds.origin = Vec3d(x + 63.0, 63.0, 0.0);
    desc.bounds.boxExtent = Vec3d(63.0, 63.0, 10.0);
    desc.bounds.sphereRadius = 90.0;
    desc.heightmap = render::RenderTextureRef{SlotHandle{3, 1}};
    desc.heightmapSize = IntVec2(256, 256);
    // component마다 다른 LOD 격자 칸이다(100 cm마다 한 칸 — 같은 칸 거부에 걸리지 않는다).
    desc.gridCoord = IntVec2(static_cast<int32>(x / 100.0), 0);
    desc.materials = TerrainMaterials;
    desc.lodToMaterial = TerrainLodMaterials;
    desc.lastLodIndex = MaxLod;
    return desc;
}

// 지형 테이블·GPU Scene 묶음이다(프레임마다 Apply → GPU Scene Update).
struct TerrainBench {
    explicit TerrainBench(uint32 capacity = 16) noexcept
        : meshes(allocator), materials(allocator), scene(allocator, Scene), table(allocator),
          gpu(allocator, GpuSceneDesc{capacity, FrameSlots}) {
    }

    ~TerrainBench() {
        table.Clear(materials);
    }

    bool Apply(const SceneChangeList& changes) noexcept {
        ++frame;
        if (!table.Reserve(changes)) {
            return false;
        }

        table.Apply(changes, materials, gpu);
        if (!gpu.Update(scene, meshes, frame)) {
            return false;
        }

        if (markUploads) {
            gpu.MarkUploaded();
        }

        return true;
    }

    uint32 Users() noexcept {
        return materials.table.UserCount(renderer_test::DrawMaterialId);
    }

    SystemAllocator allocator;
    render::RenderMeshTable meshes;
    renderer_test::ReadyMaterials materials;
    render::RenderScene scene;
    RenderTerrainTable table;
    GpuScene gpu;
    uint64 frame = 0;
    bool markUploads = true;
};

// 업로드 자료에서 GPU 행의 항목(float4 11개)을 찾는다(없으면 null).
const shader::ShaderFloat4* UploadedEntry(const GpuScene& gpu, uint32 gpuRow) noexcept {
    for (const render::GpuSceneUploadRange& range : gpu.UploadRanges()) {
        if (gpuRow >= range.firstRow && gpuRow < range.firstRow + range.rowCount) {
            return gpu.UploadData().Data() + range.firstFloat4 +
                   (gpuRow - range.firstRow) * render::GpuSceneInstanceFloat4Count;
        }
    }

    return nullptr;
}

} // namespace

// 추가는 GPU Scene 바깥 행과 머티리얼 사용자를 잡고, 값 교체는 행을 다시 올리고, 제거는 사용자를
// 놓고 행을 격리한다. 다시 추가는 새 generation만 받는다.
TEST(Renderer_TerrainTableApplies) {
    TerrainBench bench;
    REQUIRE(bench.materials.ready);
    CHECK(RenderTerrainTable::ValidateDesc(TerrainAt(0.0)) == nullptr);

    const RenderTerrainAdd adds[] = {{Terrain(0), TerrainAt(0.0)}, {Terrain(2), TerrainAt(200.0)}};
    SceneChangeList first;
    first.terrainAdds = adds;
    REQUIRE(bench.Apply(first));
    CHECK(bench.table.LiveCount() == 2 && bench.table.RowCount() == 3 &&
          !bench.table.IsRowAlive(1) && bench.table.IsRowAlive(2));
    CHECK(bench.Users() == 2 && bench.gpu.ExternalRowCount() == 2);
    CHECK(bench.table.GpuRow(0) == 0 && bench.table.GpuRow(2) == 1 &&
          bench.gpu.InstanceCount() == 2);
    // 값 사본은 테이블이 갖는다(호출자 배열과 다른 메모리).
    CHECK(bench.table.Desc(0).materials.Data() != TerrainMaterials &&
          bench.table.Desc(0).lodToMaterial.Size() == MaxLod + 1);
    CHECK(bench.table.Desc(0).heightBlocks.IsEmpty());

    // 바깥 행 항목: 이전 = 현재 변환, bounds는 local, actor는 상위 기준 상대다.
    const shader::ShaderFloat4* entry = UploadedEntry(bench.gpu, 1);
    REQUIRE(entry != nullptr);
    CHECK(entry[GpuSceneCurrentPositionFloat4].x == 200.0f &&
          entry[GpuScenePreviousPositionFloat4].x == 200.0f &&
          entry[GpuScenePreviousPositionFloat4].w == 90.0f &&
          entry[GpuSceneBoundsCenterFloat4].x == 63.0f &&
          entry[GpuSceneBoundsExtentFloat4].z == 10.0f && entry[GpuSceneActorFloat4].x == 0.0f);
    // 지형은 볼륨 라이트맵에서 한 점 그림자를 읽는다(30.7.7절 RS7e5d).
    CHECK(entry[GpuSceneCurrentPositionFloat4].w ==
          static_cast<float>(GpuSceneInstanceFlagSingleSampleShadow));

    // 높이 묶음도 사본이다(126칸은 한 변 16묶음).
    Array<Vec2> blocks(bench.allocator);
    REQUIRE(blocks.TryResize(HeightBlocks));
    blocks[HeightBlocks - 1] = Vec2(-3.0f, 4.0f);
    TerrainRenderDesc moved = TerrainAt(500.0);
    moved.heightBlocks = blocks.View();
    const RenderTerrainUpdate updates[] = {{Terrain(0), moved}};
    SceneChangeList second;
    second.terrainUpdates = updates;
    REQUIRE(bench.Apply(second));
    CHECK(bench.table.Find(Terrain(0)) != nullptr &&
          bench.table.Find(Terrain(0))->localToWorld.At(3, 0) == 500.0);
    CHECK(bench.Users() == 2 && bench.table.GpuRow(0) == 0);
    const Span<const Vec2> kept = bench.table.Desc(0).heightBlocks;
    REQUIRE(kept.Size() == HeightBlocks);
    CHECK(kept.Data() != blocks.Data() && kept[HeightBlocks - 1].x == -3.0f &&
          kept[HeightBlocks - 1].y == 4.0f);
    entry = UploadedEntry(bench.gpu, 0);
    REQUIRE(entry != nullptr);
    CHECK(entry[GpuSceneCurrentPositionFloat4].x == 500.0f);

    // 제거: 사용자를 놓고 행을 격리한다. 같은 index는 새 generation으로만 다시 들어오고 다른 GPU
    // 행을 받는다(격리 중).
    const RenderTerrainId removes[] = {Terrain(0)};
    const RenderTerrainAdd readd[] = {{Terrain(0, 2), TerrainAt(0.0)}};
    SceneChangeList third;
    third.terrainRemoves = removes;
    third.terrainAdds = readd;
    REQUIRE(bench.Apply(third));
    CHECK(bench.table.LiveCount() == 2 && bench.table.Find(Terrain(0, 1)) == nullptr &&
          bench.table.Find(Terrain(0, 2)) != nullptr);
    CHECK(bench.Users() == 2 && bench.gpu.QuarantinedCount() == 1 && bench.table.GpuRow(0) == 2);
}

// 거부: 모르는 id 제거·갱신, 이미 산 index, 오래된 generation, 텍스처 null, 목록 밖 lodToMaterial,
// LOD 수와 다른 lodToMaterial, 살아 있지 않은 머티리얼, UE가 받지 않는 subsection 배치(2의
// 거듭제곱이 아닌 정점 수·7칸 미만), 최대 LOD를 넘는 LOD 번호·강제 LOD, 마지막 LOD와 다른 강제
// LOD, UE 불변식을 어긴 화면 크기(LOD0² = LOD1²·분포² = 1), ±2^24 밖 격자 좌표·시작 칸, 0인 blend
// 범위. 모두 세고 Error를 남기며 사용자·GPU 행을 잡지 않는다.
TEST(Renderer_TerrainTableRejects) {
    TerrainCapturedLogs logs;
    LogInstallScope installed(logs.logs);
    TerrainBench bench;
    REQUIRE(bench.materials.ready);
    const RenderTerrainAdd first[] = {{Terrain(0), TerrainAt(0.0)}};
    SceneChangeList setup;
    setup.terrainAdds = first;
    REQUIRE(bench.Apply(setup));

    TerrainRenderDesc noTexture = TerrainAt(0.0);
    noTexture.heightmap = render::RenderTextureRef{};
    TerrainRenderDesc outOfRange = TerrainAt(0.0);
    outOfRange.lodToMaterial = OutOfRangeLods;
    TerrainRenderDesc shortLods = TerrainAt(0.0);
    shortLods.lodToMaterial = Span<const uint8>(TerrainLodMaterials, 3);
    TerrainRenderDesc dead = TerrainAt(0.0);
    dead.materials = DeadMaterials;
    TerrainRenderDesc badLayout = TerrainAt(0.0);
    badLayout.subsectionSizeQuads = 64;
    TerrainRenderDesc tooFine = TerrainAt(0.0);
    tooFine.lastLodIndex = MaxLod + 1;
    TerrainRenderDesc zeroBlend = TerrainAt(0.0);
    zeroBlend.lodBlendRange = 0.0f;
    TerrainRenderDesc tinyLayout = TerrainAt(0.0);
    tinyLayout.subsectionSizeQuads = 3;
    tinyLayout.componentSizeQuads = 3 * Subsections;
    TerrainRenderDesc forcedTooFine = TerrainAt(0.0);
    forcedTooFine.forcedLod = MaxLod + 1;
    TerrainRenderDesc forcedNotLast = TerrainAt(0.0);
    forcedNotLast.forcedLod = MaxLod - 1;
    TerrainRenderDesc sameScreenSize = TerrainAt(0.0);
    sameScreenSize.lod1ScreenSizeSquared = sameScreenSize.lod0ScreenSizeSquared;
    TerrainRenderDesc flatDistribution = TerrainAt(0.0);
    flatDistribution.lodOnePlusDistributionScalarSquared = 1.0f;
    TerrainRenderDesc farGrid = TerrainAt(0.0);
    farGrid.gridCoord = IntVec2(render::TerrainMaxGridCoord + 1, 0);
    TerrainRenderDesc farBase = TerrainAt(0.0);
    farBase.sectionBase = IntVec2(0, -render::TerrainMaxGridCoord - 1);
    // 높이 묶음: 수가 배치와 다르거나 최소가 최대보다 크다.
    Array<Vec2> flatBlocks(bench.allocator);
    REQUIRE(flatBlocks.TryResize(HeightBlocks));
    TerrainRenderDesc shortBlocks = TerrainAt(0.0);
    shortBlocks.heightBlocks = flatBlocks.View().Slice(0, HeightBlocks - 1);
    CHECK(RenderTerrainTable::ValidateDesc(shortBlocks) != nullptr);
    shortBlocks.heightBlocks = flatBlocks.View();
    CHECK(RenderTerrainTable::ValidateDesc(shortBlocks) == nullptr);
    flatBlocks[1] = Vec2(2.0f, 1.0f);
    CHECK(RenderTerrainTable::ValidateDesc(shortBlocks) != nullptr);
    // 높이 차의 표는 LOD 여섯의 짝마다 하나이거나 비어 있다.
    const float deltas[16] = {};
    TerrainRenderDesc measured = TerrainAt(0.0);
    measured.mipToMipMaxDeltas = Span<const float>(deltas, 15);
    CHECK(RenderTerrainTable::ValidateDesc(measured) == nullptr);
    measured.mipToMipMaxDeltas = Span<const float>(deltas, 14);
    CHECK(RenderTerrainTable::ValidateDesc(measured) != nullptr);
    measured.mipToMipMaxDeltas = Span<const float>(deltas, 16);
    CHECK(RenderTerrainTable::ValidateDesc(measured) != nullptr);
    // 구멍의 channel은 넷뿐이다.
    TerrainRenderDesc holed = TerrainAt(0.0);
    holed.holeChannel = 3;
    CHECK(RenderTerrainTable::ValidateDesc(holed) == nullptr);
    holed.holeChannel = 4;
    CHECK(RenderTerrainTable::ValidateDesc(holed) != nullptr);
    const RenderTerrainAdd bad[] = {
        {Terrain(0, 2), TerrainAt(0.0)}, {Terrain(1, 0), TerrainAt(0.0)},
        {Terrain(2), noTexture},         {Terrain(3), outOfRange},
        {Terrain(4), shortLods},         {Terrain(5), dead},
        {Terrain(6), badLayout},         {Terrain(7), tooFine},
        {Terrain(8), zeroBlend},         {Terrain(11), tinyLayout},
        {Terrain(12), forcedTooFine},    {Terrain(13), forcedNotLast},
        {Terrain(14), sameScreenSize},   {Terrain(15), flatDistribution},
        {Terrain(16), farGrid},          {Terrain(17), farBase}};
    const RenderTerrainUpdate badUpdates[] = {{Terrain(9), TerrainAt(0.0)}, {Terrain(0), dead}};
    const RenderTerrainId badRemoves[] = {Terrain(10)};
    SceneChangeList changes;
    changes.terrainAdds = bad;
    changes.terrainUpdates = badUpdates;
    changes.terrainRemoves = badRemoves;
    REQUIRE(bench.Apply(changes));
    CHECK(bench.table.ContractViolations() == 19 && bench.table.LiveCount() == 1);
    CHECK(logs.Count(LogLevel::Error, ViolationTemplate) == 19);
    CHECK(bench.Users() == 1 && bench.gpu.ExternalRowCount() == 1);
    // 거부된 갱신은 값을 바꾸지 않는다.
    CHECK(bench.table.Find(Terrain(0))->materials[0] == renderer_test::DrawMaterialId);
}

// 가상 텍스처의 값도 검사하고, 목록은 사본을 갖는다. 주 pass에서 뺀 값은 다음 값 교체까지 간다.
TEST(Renderer_TerrainTableVirtualTextureValues) {
    TerrainBench bench;
    REQUIRE(bench.materials.ready);
    const render::RenderVirtualTextureId textures[] = {
        render::RenderVirtualTextureId{AssetId{Guid{0x5454, 1}}},
        render::RenderVirtualTextureId{AssetId{Guid{0x5454, 2}}}};
    TerrainRenderDesc desc = TerrainAt(0.0);
    desc.castShadow = false;
    desc.virtualTexture.textures = textures;
    const int32 last = static_cast<int32>(desc.componentSizeQuads);
    desc.virtualTextureEdit.max = IntVec2(last, last);
    CHECK(RenderTerrainTable::ValidateDesc(desc) == nullptr);
    TerrainRenderDesc bad = desc;
    bad.virtualTextureNumLods = render::TerrainMaxVirtualTextureLods + 1;
    CHECK(RenderTerrainTable::ValidateDesc(bad) != nullptr);
    bad = desc;
    bad.virtualTextureHeight = static_cast<render::RenderTerrainVirtualTextureHeight>(3);
    CHECK(RenderTerrainTable::ValidateDesc(bad) != nullptr);
    bad = desc;
    bad.virtualTextureEdit.max.x = last + 1;
    CHECK(RenderTerrainTable::ValidateDesc(bad) != nullptr);
    bad.virtualTextureEdit.max.x = last;
    bad.virtualTextureEdit.min.y = -1;
    CHECK(RenderTerrainTable::ValidateDesc(bad) != nullptr);
    bad = desc;
    const render::RenderVirtualTextureId none;
    bad.virtualTexture.textures = Span<const render::RenderVirtualTextureId>(&none, 1);
    CHECK(RenderTerrainTable::ValidateDesc(bad) != nullptr);

    const render::RenderTextureRef weightmap{SlotHandle{9, 1}};
    desc.weightmaps = Span<const render::RenderTextureRef>(&weightmap, 1);
    const RenderTerrainAdd add{Terrain(0), desc};
    SceneChangeList changes;
    changes.terrainAdds = Span<const RenderTerrainAdd>(&add, 1);
    REQUIRE(bench.Apply(changes));
    const uint64 added = bench.table.ChangeCount();
    const TerrainRenderDesc& kept = bench.table.Desc(0);
    REQUIRE(kept.virtualTexture.textures.Size() == 2);
    CHECK(kept.virtualTexture.textures.Data() != textures && kept.weightmaps.IsEmpty());
    CHECK(kept.virtualTexture.textures[1] == textures[1]);
    CHECK(bench.table.SentFlags(0) == render::RenderInstanceVisible);

    const uint64 revision = bench.table.Revision(0);
    CHECK(!bench.table.SetMainPass(0, true, false) && bench.table.Revision(0) == revision);
    CHECK(bench.table.SetMainPass(0, false, false) && bench.table.Revision(0) > revision);
    CHECK(!bench.table.Desc(0).visibleInMainPass);
    CHECK(bench.table.SentFlags(0) == render::RenderInstanceVisible);
    REQUIRE(bench.Apply(SceneChangeList{}));
    CHECK(!bench.table.Desc(0).visibleInMainPass && bench.table.ChangeCount() == added);
    const RenderTerrainUpdate update{Terrain(0), desc};
    SceneChangeList updated;
    updated.terrainUpdates = Span<const RenderTerrainUpdate>(&update, 1);
    REQUIRE(bench.Apply(updated));
    CHECK(bench.table.Desc(0).visibleInMainPass && bench.table.ChangeCount() == added + 1);
}

// GPU 행이 모자라면 component는 테이블에 남아 기다리고(Error), 행이 풀리면(격리 뒤) 다시 잡는다.
TEST(Renderer_TerrainTableWaitsForGpuRows) {
    TerrainCapturedLogs logs;
    LogInstallScope installed(logs.logs);
    TerrainBench bench(1);
    REQUIRE(bench.materials.ready);
    const RenderTerrainAdd adds[] = {{Terrain(0), TerrainAt(0.0)}, {Terrain(1), TerrainAt(100.0)}};
    SceneChangeList first;
    first.terrainAdds = adds;
    REQUIRE(bench.Apply(first));
    CHECK(bench.table.LiveCount() == 2 && bench.table.WaitingCount() == 1 &&
          bench.table.GpuRow(1) == NoTerrainGpuRow);

    const RenderTerrainId removes[] = {Terrain(0)};
    SceneChangeList second;
    second.terrainRemoves = removes;
    REQUIRE(bench.Apply(second));
    CHECK(bench.table.WaitingCount() == 1);
    // 격리(해제 프레임 + slot 수)가 끝난 Update가 행을 풀고, 그다음 Apply가 기다리던 component에
    // 준다.
    for (uint32 frame = 0; frame < FrameSlots; ++frame) {
        REQUIRE(bench.Apply(SceneChangeList{}));
        CHECK(bench.table.WaitingCount() == 1);
    }

    REQUIRE(bench.Apply(SceneChangeList{}));
    CHECK(bench.table.WaitingCount() == 0 && bench.table.GpuRow(1) == 0);
}

// 바깥 행: 잡기는 다음 Update가 올리고, 갱신은 그 행만 다시 올리고, 놓기는 다음 Update가 해제
// 표시를 올리고 격리한다. 놓은 행의 갱신·두 번 놓기는 거부·무동작이고, 놓은 번호를 다시 쓴 새
// 행과 섞이지 않는다. 올리지 않은 프레임 뒤 재동기화는 잡힌 바깥 행을 모두 다시 올린다.
TEST(GpuScene_ExternalRowsLifecycle) {
    TerrainBench bench;
    GpuSceneExternalEntry entry;
    entry.localToWorld.At(3, 2) = 7.0;
    entry.localBounds.extent = Vec3d(1.0, 2.0, 3.0);
    entry.localBounds.sphereRadius = 4.0;
    auto first = bench.gpu.AcquireExternalRow(entry);
    auto second = bench.gpu.AcquireExternalRow(entry);
    REQUIRE(first.IsOk() && second.IsOk());
    CHECK(first.Value() == 0 && second.Value() == 1 && bench.gpu.ExternalRowCount() == 2);
    REQUIRE(bench.Apply(SceneChangeList{}));
    CHECK(bench.gpu.UploadRanges().Size() == 1 && bench.gpu.UploadRanges()[0].rowCount == 2);
    CHECK(UploadedEntry(bench.gpu, 0)[GpuSceneCurrentPositionFloat4].z == 7.0f);
    CHECK(UploadedEntry(bench.gpu, 0)[GpuSceneCurrentPositionFloat4].w == 0.0f);

    entry.localToWorld.At(3, 2) = 9.0;
    REQUIRE(bench.gpu.UpdateExternalRow(second.Value(), entry).IsOk());
    REQUIRE(bench.Apply(SceneChangeList{}));
    CHECK(bench.gpu.UploadRanges().Size() == 1 && bench.gpu.UploadRanges()[0].firstRow == 1 &&
          bench.gpu.UploadRanges()[0].rowCount == 1);
    CHECK(UploadedEntry(bench.gpu, 1)[GpuSceneCurrentPositionFloat4].z == 9.0f);

    bench.gpu.ReleaseExternalRow(first.Value());
    bench.gpu.ReleaseExternalRow(first.Value());
    CHECK(bench.gpu.UpdateExternalRow(first.Value(), entry).Error() == ErrorCode::InvalidArgument);
    // 놓은 번호를 바로 다시 쓰지만 GPU 행은 격리 전이라 새 행이다. 옛 행 갱신은 여전히 거부다.
    auto third = bench.gpu.AcquireExternalRow(entry);
    REQUIRE(third.IsOk());
    CHECK(third.Value() == 2 && bench.gpu.ExternalRowCount() == 2);
    CHECK(bench.gpu.UpdateExternalRow(first.Value(), entry).Error() == ErrorCode::InvalidArgument);
    REQUIRE(bench.Apply(SceneChangeList{}));
    const shader::ShaderFloat4* freed = UploadedEntry(bench.gpu, 0);
    REQUIRE(freed != nullptr);
    CHECK(freed[GpuSceneCurrentPositionFloat4].w == static_cast<float>(GpuSceneInstanceFlagFree));
    CHECK(bench.gpu.QuarantinedCount() == 1 && UploadedEntry(bench.gpu, 2) != nullptr);

    // 올리지 않은 프레임 뒤 재동기화: 잡힌 바깥 행(1·2)을 모두 다시 올린다.
    bench.markUploads = false;
    REQUIRE(bench.Apply(SceneChangeList{}));
    bench.markUploads = true;
    REQUIRE(bench.Apply(SceneChangeList{}));
    CHECK(UploadedEntry(bench.gpu, 1) != nullptr && UploadedEntry(bench.gpu, 2) != nullptr);

    // 값 검사·용량: 유한하지 않거나 음수 bounds는 InvalidArgument, 행이 모자라면
    // CapacityExceeded다.
    GpuSceneExternalEntry negative = entry;
    negative.localBounds.sphereRadius = -1.0;
    CHECK(bench.gpu.AcquireExternalRow(negative).Error() == ErrorCode::InvalidArgument);
    TerrainBench small(1);
    REQUIRE(small.gpu.AcquireExternalRow(entry).IsOk());
    CHECK(small.gpu.AcquireExternalRow(entry).Error() == ErrorCode::CapacityExceeded);
}

// LOD 그룹 격자(45.2.7절 TNR1b1): 키 오름차순 그룹, 그룹 격자는 격자 좌표 최소·최대 사각형,
// offset은 앞 그룹 칸 수의 합이다. 같은 칸의 둘째 행은 그리지 않고 Error, 제거·격자 좌표 교체는
// 다시 만든다. view LOD 블록의 빈 칸은 −1, 그리는 칸은 그 view LOD다.
TEST(Renderer_TerrainTableLodGroups) {
    TerrainCapturedLogs logs;
    LogInstallScope installed(logs.logs);
    TerrainBench bench;
    REQUIRE(bench.materials.ready);
    const auto at = [](uint64 key, int32 x, int32 y, int32 forcedLod) noexcept {
        TerrainRenderDesc desc = TerrainAt(0.0);
        desc.lodGroupKey = key;
        desc.gridCoord = IntVec2(x, y);
        // 강제 LOD는 마지막 LOD와 같다(ValidateDesc — UE 규칙).
        desc.forcedLod = forcedLod;
        desc.lastLodIndex = forcedLod;
        desc.lodToMaterial =
            Span<const uint8>(TerrainLodMaterials, static_cast<usize>(forcedLod) + 1);
        return desc;
    };
    const RenderTerrainAdd adds[] = {{Terrain(0), at(7, 2, 3, 1)},
                                     {Terrain(1), at(7, 3, 3, 2)},
                                     {Terrain(2), at(1, 0, 0, 3)},
                                     {Terrain(3), at(7, 2, 5, 4)},
                                     {Terrain(4), at(7, 3, 3, 5)}};
    SceneChangeList first;
    first.terrainAdds = adds;
    REQUIRE(bench.Apply(first));
    REQUIRE(bench.table.LodGroups().Size() == 2);
    const render::TerrainLodGroup& small = bench.table.LodGroups()[0];
    const render::TerrainLodGroup& large = bench.table.LodGroups()[1];
    CHECK(small.key == 1 && small.offset == 0 && small.size == IntVec2(1, 1));
    CHECK(large.key == 7 && large.offset == 1 && large.min == IntVec2(2, 3) &&
          large.size == IntVec2(2, 3));
    CHECK(bench.table.LodCellCount() == 7);
    CHECK(bench.table.LodCell(2) == 0 && bench.table.LodCell(0) == 1 &&
          bench.table.LodCell(1) == 2 && bench.table.LodCell(3) == 5);
    CHECK(bench.table.LodGroupOf(0) == 1 && bench.table.LodGroupOf(2) == 0);
    // 같은 칸(7, (3, 3))의 뒤 행(4)은 그리지 않는다.
    CHECK(bench.table.LodCell(4) == render::NoTerrainLodCell);
    CHECK(logs.Count(LogLevel::Error,
                     "Render terrain {Index} shares LOD group {Key} grid cell ({X}, {Y}) with "
                     "terrain {Other}; it is not drawn") == 1);

    // view 블록: 강제 LOD가 칸 값이고 빈 칸은 −1이다(view 강제 값은 모두를 이긴다).
    float block[7] = {};
    render::FillTerrainLodBlock(bench.table, Vec3d(), Mat4d::Identity(), {}, block);
    CHECK(block[0] == 3.0f && block[1] == 1.0f && block[2] == 2.0f && block[5] == 4.0f);
    CHECK(block[3] == render::TerrainMissingLod && block[4] == render::TerrainMissingLod &&
          block[6] == render::TerrainMissingLod);
    render::TerrainLodOverrides overrides;
    overrides.view = 0;
    render::FillTerrainLodBlock(bench.table, Vec3d(), Mat4d::Identity(), overrides, block);
    CHECK(block[0] == 0.0f && block[5] == 0.0f && block[3] == render::TerrainMissingLod);
    // 블록 크기가 다르면 쓰지 않는다.
    float wrong[3] = {9.0f, 9.0f, 9.0f};
    render::FillTerrainLodBlock(bench.table, Vec3d(), Mat4d::Identity(), {}, wrong);
    CHECK(wrong[0] == 9.0f);

    // 제거하면 다시 만든다: (2, 5)가 빠지면 그룹 7은 2×1이고, 같은 칸을 놓친 행 4가 이제 그린다.
    const RenderTerrainId removes[] = {Terrain(3), Terrain(1)};
    SceneChangeList second;
    second.terrainRemoves = removes;
    REQUIRE(bench.Apply(second));
    CHECK(bench.table.LodCellCount() == 3 && bench.table.LodGroups()[1].size == IntVec2(2, 1));
    CHECK(bench.table.LodCell(4) == 2 && bench.table.LodCell(3) == render::NoTerrainLodCell);

    // 격자 좌표 교체도 다시 만든다(같은 좌표 교체는 그대로다).
    const RenderTerrainUpdate updates[] = {{Terrain(4), at(7, 6, 3, 5)}};
    SceneChangeList third;
    third.terrainUpdates = updates;
    REQUIRE(bench.Apply(third));
    CHECK(bench.table.LodGroups()[1].size == IntVec2(5, 1) && bench.table.LodCellCount() == 6);
    CHECK(bench.table.LodCell(4) == 5);
}

} // namespace render_terrain_table_tests_file
