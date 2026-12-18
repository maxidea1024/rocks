#include "../../../../Shaders/Shared/GpuSceneLayout.h"
#include "RendererTestMaterials.h"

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

    // 바깥 행 항목: 이전 = 현재 변환, bounds는 local, actor는 상위 기준 상대다.
    const shader::ShaderFloat4* entry = UploadedEntry(bench.gpu, 1);
    REQUIRE(entry != nullptr);
    CHECK(entry[GpuSceneCurrentPositionFloat4].x == 200.0f &&
          entry[GpuScenePreviousPositionFloat4].x == 200.0f &&
          entry[GpuScenePreviousPositionFloat4].w == 90.0f &&
          entry[GpuSceneBoundsCenterFloat4].x == 63.0f &&
          entry[GpuSceneBoundsExtentFloat4].z == 10.0f && entry[GpuSceneActorFloat4].x == 0.0f);

    const RenderTerrainUpdate updates[] = {{Terrain(0), TerrainAt(500.0)}};
    SceneChangeList second;
    second.terrainUpdates = updates;
    REQUIRE(bench.Apply(second));
    CHECK(bench.table.Find(Terrain(0)) != nullptr &&
          bench.table.Find(Terrain(0))->localToWorld.At(3, 0) == 500.0);
    CHECK(bench.Users() == 2 && bench.table.GpuRow(0) == 0);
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
// 거듭제곱이 아닌 정점 수·7칸 미만), 최대 LOD를 넘는 LOD 번호·강제 LOD, 0인 blend 범위. 모두
// 세고 Error를 남기며 사용자·GPU 행을 잡지 않는다.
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
    const RenderTerrainAdd bad[] = {
        {Terrain(0, 2), TerrainAt(0.0)}, {Terrain(1, 0), TerrainAt(0.0)}, {Terrain(2), noTexture},
        {Terrain(3), outOfRange},        {Terrain(4), shortLods},         {Terrain(5), dead},
        {Terrain(6), badLayout},         {Terrain(7), tooFine},           {Terrain(8), zeroBlend},
        {Terrain(11), tinyLayout},       {Terrain(12), forcedTooFine}};
    const RenderTerrainUpdate badUpdates[] = {{Terrain(9), TerrainAt(0.0)}, {Terrain(0), dead}};
    const RenderTerrainId badRemoves[] = {Terrain(10)};
    SceneChangeList changes;
    changes.terrainAdds = bad;
    changes.terrainUpdates = badUpdates;
    changes.terrainRemoves = badRemoves;
    REQUIRE(bench.Apply(changes));
    CHECK(bench.table.ContractViolations() == 14 && bench.table.LiveCount() == 1);
    CHECK(logs.Count(LogLevel::Error, ViolationTemplate) == 14);
    CHECK(bench.Users() == 1 && bench.gpu.ExternalRowCount() == 1);
    // 거부된 갱신은 값을 바꾸지 않는다.
    CHECK(bench.table.Find(Terrain(0))->materials[0] == renderer_test::DrawMaterialId);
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

} // namespace render_terrain_table_tests_file
