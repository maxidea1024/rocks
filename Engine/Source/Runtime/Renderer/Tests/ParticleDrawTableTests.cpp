#include "../../../../Shaders/Shared/ParticleSpriteRecordLayout.h"
#include "../../RenderBase/Tests/CapturedLogs.h"
#include "RendererTestMaterials.h"

#include <Base/InitializerList.h>
#include <Core/Math/Matrix4.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/PlatformMath.h>
#include <Renderer/GpuScene.h>
#include <Renderer/InstanceBatches.h>
#include <Renderer/ParticleDrawTable.h>
#include <Renderer/ParticleSort.h>
#include <Renderer/RenderMeshTable.h>
#include <Renderer/RenderScene.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 입자 그리기 표의 시험이다(Docs/Design/Renderer 53.13절 FU13a): Particles 장면 행, 묶음 검사와
// 상한, 레코드 배치, view마다의 정렬·컬링, 머티리얼 매개변수 덮어쓰기.
using namespace rocks;

namespace particle_draw_table_tests_file {

using render::ParticleDrawTable;
using render::ParticleIdentityIndices;
using render::ParticleIndexRange;
using render::ParticleSortView;
using render::RenderInstanceAdd;
using render::RenderInstanceId;
using render::RenderMaterialId;
using render::RenderParticleBatch;
using render::RenderParticleFrame;
using render::RenderParticleHalfAttribute;
using render::RenderParticleMaterialOverride;
using render::RenderParticleSortMode;
using render::RenderSpriteAttribute;
using render::SceneChangeList;

constexpr render::RenderSceneId Scene{5, 1, 0};
constexpr uint32 MaxElements = 1u << 16;

RenderInstanceId Instance(uint32 index, uint32 generation = 1) noexcept {
    return RenderInstanceId{SlotHandle{index, generation}};
}

RenderMaterialId Material(uint32 index) noexcept {
    return RenderMaterialId{SlotHandle{index, 1}};
}

render::RenderInstanceDesc ParticleObject(const Mat4d& localToWorld = Mat4d::Identity()) noexcept {
    render::RenderInstanceDesc desc;
    desc.kind = render::RenderInstanceKind::Particles;
    desc.localToWorld = localToWorld;
    desc.actorWorldPosition = localToWorld.GetTranslation();
    desc.localBounds.extent = Vec3d(100.0, 100.0, 100.0);
    desc.localBounds.sphereRadius = 174.0;
    return desc;
}

// 장면·머티리얼 표·GPU Scene·입자 표 묶음이다.
struct Bench {
    Bench() noexcept
        : meshes(allocator), materials(allocator), scene(allocator, Scene),
          gpu(allocator, render::GpuSceneDesc{64, 2}), table(allocator) {
        settings.radixSortThreshold = -1;
    }

    ~Bench() {
        scene.Clear(meshes, materials);
    }

    bool Apply(const SceneChangeList& changes) noexcept {
        ++frame;
        return scene.ApplyInstanceChanges(changes, meshes, materials, frame).IsOk();
    }

    bool AddObjects(Span<const RenderInstanceAdd> adds) noexcept {
        SceneChangeList changes;
        changes.adds = adds;
        return Apply(changes);
    }

    // GPU 장면은 같은 프레임을 두 번 받지 않는다(AddObjects가 이미 한 번 올렸다).
    bool Build(const RenderParticleFrame& particles) noexcept {
        ++frame;
        const bool built =
            table.Build(particles, settings, maxElements, meshes, materials, scene, frame).IsOk() &&
            gpu.Update(scene, meshes, frame).IsOk();
        gpu.MarkUploaded();
        table.SetGpuRows(gpu);
        return built;
    }

    // 살아 있는 모든 행의 pass 묶음이다.
    Array<render::InstanceBatch> Batches(render::MeshPass pass,
                                         uint32 skippedSectionStates = 0) noexcept {
        Array<uint32> rows(allocator);
        for (uint32 row = 0; row < scene.RowCount(); ++row) {
            if (scene.IsRowAlive(row)) {
                (void)rows.TryPushBack(row);
            }
        }

        Array<uint32> indices(allocator);
        Array<render::InstanceBatch> batches(allocator);
        (void)render::AppendInstanceBatches(scene, gpu, rows.View(), pass, 1024, allocator, indices,
                                            batches, false, nullptr, 0, nullptr, 0, &table,
                                            skippedSectionStates);
        return batches;
    }

    // 그리기 하나가 고른 입자 번호들이다(색인 목록이 없으면 0, 1, 2 …).
    Array<uint32> Order(const ParticleSortView& view, uint32 draw = 0) noexcept {
        Array<uint32> order(allocator);
        table.BeginView(view);
        const Result<ParticleIndexRange> range = table.Indices(draw, scene);
        CHECK(range.IsOk());
        for (uint32 index = 0; range.IsOk() && index < range.Value().count; ++index) {
            (void)order.TryPushBack(range.Value().start == ParticleIdentityIndices
                                        ? index
                                        : table.Words()[range.Value().start + index]);
        }

        return order;
    }

    SystemAllocator allocator;
    render::RenderMeshTable meshes;
    renderer_test::ReadyMaterials materials;
    render::RenderScene scene;
    render::GpuScene gpu;
    ParticleDrawTable table;
    render::ParticleDrawSettings settings;
    uint32 maxElements = MaxElements;
    uint64 frame = 0;
};

// 위치(SoA x·y·z) 셋만 있는 묶음이다.
RenderParticleBatch PositionBatch(uint32 count) noexcept {
    RenderParticleBatch batch;
    batch.object = Instance(0);
    batch.material = renderer_test::DrawMaterialId;
    batch.count = count;
    batch.floatStride = count;
    batch.attributes.Bind(RenderSpriteAttribute::Position, 0);
    return batch;
}

RenderParticleFrame FrameOf(Span<const float> values, const RenderParticleBatch& batch) noexcept {
    RenderParticleFrame frame;
    frame.values = values;
    frame.batches = Span<const RenderParticleBatch>(&batch, 1);
    return frame;
}

bool Same(const Array<uint32>& order, Span<const uint32> expected) noexcept {
    if (order.Size() != expected.Size()) {
        return false;
    }

    for (usize index = 0; index < expected.Size(); ++index) {
        if (order[index] != expected[index]) {
            return false;
        }
    }

    return true;
}

float WordAsFloat(uint32 word) noexcept {
    return platform::BitCast<float>(word);
}

// 입자 물체는 메시가 없는 장면 행이다: 메시나 section이 있거나 bounds가 유한하지 않으면 거부하고,
// bounds 갱신은 Particles 행만 받는다. 지우면 행이 비고 같은 번호를 다시 쓸 수 있다.
TEST(ParticleDrawTable_ObjectsAreSceneRows) {
    Bench bench;
    render::RenderInstanceDesc withSection = ParticleObject();
    withSection.sectionMaterials = renderer_test::DrawSectionMaterials;
    const uint8 sectionStates[] = {render::RenderSectionHidden};
    render::RenderInstanceDesc withHiddenSection = ParticleObject();
    withHiddenSection.sectionStates = sectionStates;
    render::RenderInstanceDesc badBounds = ParticleObject();
    badBounds.localBounds.extent.x = platform::PlatformMath::QuietNaN<double>();
    const RenderInstanceAdd adds[] = {{Instance(0), ParticleObject()},
                                      {Instance(1), withSection},
                                      {Instance(2), badBounds},
                                      {Instance(3), withHiddenSection}};
    REQUIRE(bench.AddObjects(adds));
    CHECK(bench.scene.IsAlive(Instance(0)));
    CHECK(!bench.scene.IsAlive(Instance(1)));
    CHECK(!bench.scene.IsAlive(Instance(2)));
    CHECK(!bench.scene.IsAlive(Instance(3)));

    render::RenderInstanceBoundsUpdate moved;
    moved.id = Instance(0);
    moved.localBounds.center = Vec3d(500.0, 0.0, 0.0);
    moved.localBounds.extent = Vec3d(10.0, 10.0, 10.0);
    moved.localBounds.sphereRadius = 17.4;
    render::RenderInstanceBoundsUpdate broken = moved;
    broken.localBounds.sphereRadius = platform::PlatformMath::QuietNaN<double>();
    const render::RenderInstanceBoundsUpdate updates[] = {moved, broken};
    SceneChangeList changes;
    changes.boundsUpdates = updates;
    REQUIRE(bench.Apply(changes));
    CHECK(bench.scene.WorldBounds(0).origin.x == 500.0);

    const RenderInstanceId removes[] = {Instance(0)};
    SceneChangeList removal;
    removal.removes = removes;
    REQUIRE(bench.Apply(removal));
    CHECK(!bench.scene.IsAlive(Instance(0)));
    const RenderInstanceAdd again[] = {{Instance(0, 2), ParticleObject()}};
    REQUIRE(bench.AddObjects(again));
    CHECK(bench.scene.IsAlive(Instance(0, 2)));
}

// 묶음은 그 프레임에만 그려진다: 불투명 머티리얼은 MaterialDepth·BasePass에 들고 PositionDepth에는
// 들지 않으며, 다음 프레임에 묶음이 없으면 항목도 없다. 색인이 없으면 인스턴스 번호가 입자 번호다.
TEST(ParticleDrawTable_BatchesFollowTheFrame) {
    Bench bench;
    const RenderInstanceAdd adds[] = {{Instance(0), ParticleObject()}};
    REQUIRE(bench.AddObjects(adds));
    const float values[6] = {0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f};
    const RenderParticleBatch batch = PositionBatch(2);
    REQUIRE(bench.Build(FrameOf(values, batch)));
    REQUIRE(bench.table.Draws().Size() == 1);
    bench.table.BeginView(ParticleSortView{});
    const Array<render::InstanceBatch> base = bench.Batches(render::MeshPass::BasePass);
    REQUIRE(base.Size() == 1);
    CHECK(base[0].particleDraw == 0 && base[0].count == 2);
    CHECK(base[0].offset == ParticleIdentityIndices);
    CHECK(bench.Batches(render::MeshPass::MaterialDepth).Size() == 1);
    CHECK(bench.Batches(render::MeshPass::PositionDepth).IsEmpty());
    REQUIRE(bench.table.EndFrame());
    CHECK(bench.table.Words().Size() % 4 == 0);

    ++bench.frame;
    REQUIRE(bench.Build(RenderParticleFrame{}));
    CHECK(bench.Batches(render::MeshPass::BasePass).IsEmpty());
    CHECK(bench.table.ContractViolations() == 0);
}

// 간추리는 pass의 입자 묶음은 목록에 항목 하나를 둔다(27.10절). 후보 번호는 행의 번호이고, 직접
// 그리는 pass는 항목을 두지 않는다. 목록이 차면 항목이 있어야 하는 묶음만 빠진다.
TEST(ParticleDrawTable_CulledBatchesHaveOneListEntry) {
    constexpr uint32 Final = render::InstanceCandidateFinalGroup;
    Bench bench;
    const RenderInstanceAdd adds[] = {{Instance(0), ParticleObject()},
                                      {Instance(1), ParticleObject()}};
    REQUIRE(bench.AddObjects(adds));
    const float values[9] = {};
    RenderParticleBatch batches[2] = {PositionBatch(3), PositionBatch(2)};
    batches[1].object = Instance(1);
    RenderParticleFrame frame = FrameOf(values, batches[0]);
    frame.batches = batches;
    REQUIRE(bench.Build(frame));
    bench.table.BeginView(ParticleSortView{});
    const uint32 rows[] = {0, 1};
    Array<uint32> indices(bench.allocator);
    Array<uint32> candidates(bench.allocator);
    Array<render::InstanceBatch> drawn(bench.allocator);
    const auto build = [&](uint32 group, usize maxIndices) noexcept {
        indices.Clear();
        candidates.Clear();
        drawn.Clear();
        return render::AppendInstanceBatches(
            bench.scene, bench.gpu, rows, render::MeshPass::BasePass, maxIndices, bench.allocator,
            indices, drawn, false, &candidates, group, nullptr, 0, &bench.table);
    };
    auto undrawn = build(Final, 16);
    REQUIRE((undrawn && undrawn.Value() == 0 && drawn.Size() == 2));
    REQUIRE((indices.Size() == 2 && candidates.Size() == 2));
    for (uint32 index = 0; index < 2; ++index) {
        CHECK(drawn[index].count == 3 - index);
        CHECK(drawn[index].listEntry == index);
        CHECK(drawn[index].offset == ParticleIdentityIndices);
        CHECK(indices[index] == bench.gpu.GpuRowOf(index));
        CHECK(candidates[index] == (index | Final));
    }

    undrawn = build(Final, 1);
    REQUIRE((undrawn && drawn.Size() == 1));
    CHECK((undrawn.Value() == 1 && indices.Size() == 1 && candidates.Size() == 1));
    CHECK((drawn[0].count == 3 && drawn[0].listEntry == 0));

    undrawn = build(render::InstanceCandidateUnculledGroup, 0);
    REQUIRE((undrawn && undrawn.Value() == 0 && drawn.Size() == 2));
    CHECK((indices.IsEmpty() && candidates.IsEmpty()));
    CHECK(drawn[0].listEntry == render::NoBatchListEntry);
}

// 반투명 입자 묶음의 항목이다. 판정 입력이 없는 pass(그림자, 편집 덧그리기)는 항목을 두지 않는다.
TEST(ParticleDrawTable_TranslucentBatchesHaveOneListEntry) {
    constexpr uint32 Final = render::InstanceCandidateFinalGroup;
    constexpr uint32 Always = Final | render::InstanceCandidateAlwaysSelected;
    renderer_test::TestMaterialOptions options;
    options.blendMode = BlendMode::Translucent;
    SystemAllocator allocator;
    const renderer_test::TestMaterial glass(allocator, options);
    Bench bench;
    REQUIRE((glass.ready && bench.materials.table.Add(Material(1), glass.Desc())));
    // 먼 물체가 먼저 그려진다.
    const RenderInstanceAdd adds[] = {
        {Instance(0), ParticleObject(Mat4d::Translation(Vec3d(100.0, 0.0, 0.0)))},
        {Instance(1), ParticleObject(Mat4d::Translation(Vec3d(900.0, 0.0, 0.0)))}};
    REQUIRE(bench.AddObjects(adds));
    const float values[9] = {};
    RenderParticleBatch batches[2] = {PositionBatch(3), PositionBatch(2)};
    batches[0].material = Material(1);
    batches[1].material = Material(1);
    batches[1].object = Instance(1);
    RenderParticleFrame frame = FrameOf(values, batches[0]);
    frame.batches = batches;
    REQUIRE(bench.Build(frame));
    bench.table.BeginView(ParticleSortView{});
    const uint32 rows[] = {0, 1};
    const uint32 candidateList[] = {1};
    const render::DrawRows candidateRows(candidateList);
    Array<uint32> indices(bench.allocator);
    Array<uint32> candidates(bench.allocator);
    Array<render::InstanceBatch> drawn(bench.allocator);
    const auto build = [&](const render::TranslucentCullInputs& cull, usize maxIndices) noexcept {
        indices.Clear();
        candidates.Clear();
        drawn.Clear();
        return render::AppendTranslucentBatches(
            bench.scene, bench.gpu, rows, render::MeshPass::Translucent, Vec3d(), maxIndices,
            bench.allocator, indices, drawn, &candidates, 0, &bench.table, false, {}, cull);
    };
    const render::TranslucentCullInputs cull{&candidateRows, &bench.materials.table};
    auto undrawn = build(cull, 16);
    REQUIRE((undrawn && undrawn.Value() == 0 && drawn.Size() == 2 && indices.Size() == 2));
    CHECK((drawn[0].count == 2 && drawn[0].listEntry == 0));
    CHECK((drawn[1].count == 3 && drawn[1].listEntry == 1));
    CHECK((indices[0] == bench.gpu.GpuRowOf(1) && indices[1] == bench.gpu.GpuRowOf(0)));
    // 행 1은 첫 후보이고 행 0은 후보가 아니다.
    CHECK((candidates[0] == Final && candidates[1] == Always));

    undrawn = build(cull, 1);
    REQUIRE((undrawn && undrawn.Value() == 1 && drawn.Size() == 1));
    CHECK((drawn[0].count == 2 && indices.Size() == 1 && candidates.Size() == 1));

    undrawn = build({}, 0);
    REQUIRE((undrawn && undrawn.Value() == 0 && drawn.Size() == 2));
    CHECK((indices.IsEmpty() && candidates.IsEmpty()));
    CHECK(drawn[0].listEntry == render::NoBatchListEntry);
}

// 입자는 섹션 상태가 없다: 외곽선을 끈 섹션을 거르는 편집 pass(49.10절)에서도 모두 그리고, 집기는
// 섹션 없음으로 읽는다. 물체 둘의 그리기 번호가 섹션 번호로 쓰이지 않는다.
TEST(ParticleDrawTable_EditorPassesHaveNoSections) {
    Bench bench;
    const RenderInstanceAdd adds[] = {{Instance(0), ParticleObject()},
                                      {Instance(1), ParticleObject()}};
    REQUIRE(bench.AddObjects(adds));
    const float values[3] = {0.0f, 0.0f, 0.0f};
    RenderParticleBatch batches[2] = {PositionBatch(1), PositionBatch(1)};
    batches[1].object = Instance(1);
    RenderParticleFrame frame;
    frame.values = values;
    frame.batches = batches;
    REQUIRE(bench.Build(frame));
    bench.table.BeginView(ParticleSortView{});
    const Array<render::InstanceBatch> drawn =
        bench.Batches(render::MeshPass::HitProxy, render::RenderSectionNotOutlined);
    REQUIRE(drawn.Size() == 2);
    CHECK(drawn[0].particleDraw == 0 && drawn[1].particleDraw == 1);
    CHECK(drawn[0].section == render::NoBatchSection && drawn[1].section == render::NoBatchSection);
    CHECK(bench.table.ContractViolations() == 0);
}

// 레코드는 셰이더 배치 그대로다: 값 시작·간격, 플래그, GPU Scene 행, 속성 offset과 기본값.
TEST(ParticleDrawTable_RecordLayout) {
    Bench bench;
    const RenderInstanceAdd adds[] = {{Instance(0), ParticleObject()}};
    REQUIRE(bench.AddObjects(adds));
    float values[10] = {};
    values[4] = 7.0f;
    const uint16 half[3] = {platform::PlatformMath::FloatToHalf(1.0f),
                            platform::PlatformMath::FloatToHalf(2.0f),
                            platform::PlatformMath::FloatToHalf(3.0f)};
    RenderParticleBatch batch = PositionBatch(2);
    batch.firstValue = 4;
    batch.floatStride = 2;
    batch.firstHalf = 1;
    batch.halfStride = 2;
    batch.deltaSeconds = 0.25f;
    batch.attributes.Bind(RenderSpriteAttribute::Rotation, 0, true);
    batch.attributes.SetDefault(RenderSpriteAttribute::Color, Vec4(0.5f, 0.25f, 2.0f, 1.0f));
    batch.sprite.localSpace = true;
    batch.sprite.facing = render::RenderSpriteFacing::FaceCameraPosition;
    batch.sprite.dynamicParameterMask = 5;
    batch.sprite.subImageSize = Vec2(4.0f, 2.0f);
    RenderParticleFrame frame = FrameOf(values, batch);
    frame.halfValues = half;
    REQUIRE(bench.Build(frame));
    REQUIRE(bench.table.Draws().Size() == 1);

    const Span<const uint32> words = bench.table.Words();
    const uint32 record = bench.table.Draws()[0].recordElement * 4;
    const uint32* const sources = words.Data() + record;
    const uint32 valueStart = render::ParticleSpriteRecordUint4Count * 4;
    CHECK(sources[0] == valueStart + 4 && sources[1] == 2);
    CHECK(sources[2] == (valueStart + 10) * 2 + 1 && sources[3] == 2);
    CHECK(WordAsFloat(words[sources[0]]) == 7.0f);
    // half 둘이 dword 하나다(짝수 번호가 하위 비트).
    CHECK(words[valueStart + 10] == (half[0] | (static_cast<uint32>(half[1]) << 16)));
    CHECK(words[valueStart + 11] == half[2]);

    const uint32* const header = sources + render::ParticleSpriteRecordHeaderUint4 * 4;
    CHECK((header[0] & render::ParticleSpriteFlagLocalSpace) != 0);
    CHECK((header[0] & render::ParticleSpriteFlagAccurateMotion) == 0);
    CHECK(((header[0] >> render::ParticleSpriteFacingShift) & render::ParticleSpriteFacingMask) ==
          render::ParticleSpriteFacingCameraPosition);
    CHECK(header[1] == 5);
    CHECK(header[3] == bench.gpu.GpuRowOf(0));
    CHECK(WordAsFloat(sources[render::ParticleSpriteRecordOriginHighUint4 * 4 + 3]) == 0.25f);
    CHECK(WordAsFloat(sources[render::ParticleSpriteRecordSubImageUint4 * 4 + 2]) == 0.25f);

    const uint32* const offsets = sources + render::ParticleSpriteRecordOffsetsUint4 * 4;
    CHECK(offsets[render::ParticleSpriteAttributePosition] == 0);
    CHECK(offsets[render::ParticleSpriteAttributeRotation] == render::ParticleHalfAttributeBit);
    CHECK(offsets[render::ParticleSpriteAttributeVelocity] == render::ParticleNoAttributeOffset);
    const uint32* const color =
        sources +
        (render::ParticleSpriteRecordDefaultsUint4 + render::ParticleSpriteAttributeColor) * 4;
    CHECK(WordAsFloat(color[0]) == 0.5f && WordAsFloat(color[2]) == 2.0f);
}

// 계약을 어긴 묶음은 버리고 센다: 값 범위 밖 속성, 죽은 물체, 유한하지 않은 설정, 범위 밖 덮어쓰기
// 구간. 옳은 묶음은 그대로 그린다.
TEST(ParticleDrawTable_RejectsBrokenBatches) {
    Bench bench;
    const RenderInstanceAdd adds[] = {{Instance(0), ParticleObject()}};
    REQUIRE(bench.AddObjects(adds));
    const float values[6] = {};
    RenderParticleBatch batches[6] = {PositionBatch(2), PositionBatch(2), PositionBatch(2),
                                      PositionBatch(2), PositionBatch(2), PositionBatch(2)};
    batches[0].count = 3;
    batches[1].object = Instance(0, 7);
    batches[2].sprite.worldOrigin.y = platform::PlatformMath::QuietNaN<double>();
    batches[3].overrideCount = 1;
    batches[4].cull.visibilityTagAttribute = 0;
    RenderParticleFrame frame;
    frame.values = values;
    frame.batches = batches;
    REQUIRE(bench.Build(frame));
    CHECK(bench.table.ContractViolations() == 5);
    CHECK(bench.table.Draws().Size() == 1);
}

// Volume 머티리얼은 볼륨 안개에만 그린다(53.13d절 FU13d). 그릴 수 없을 때 표면 머티리얼과 달리 엔진
// 기본 머티리얼로 바꾸지 않는다. 다른 영역의 머티리얼은 계약 위반이다.
TEST(ParticleDrawTable_VolumeMaterialsFillTheFog) {
    Bench bench;
    const renderer_test::TestMaterialOptions options = renderer_test::VolumeMaterialOptions();
    renderer_test::TestMaterialOptions otherFormat = options;
    otherFormat.formatId = "OTHER_SM6";
    renderer_test::TestMaterialOptions decalOptions;
    decalOptions.domain = MaterialDomain::DeferredDecal;
    const renderer_test::TestMaterial volume(bench.allocator, options);
    const renderer_test::TestMaterial unusable(bench.allocator, otherFormat);
    const renderer_test::TestMaterial decal(bench.allocator, decalOptions);
    REQUIRE(volume.ready && unusable.ready && decal.ready);
    REQUIRE(bench.materials.table.Add(Material(1), volume.Desc()));
    REQUIRE(bench.materials.table.Add(Material(2), unusable.Desc()));
    REQUIRE(bench.materials.table.Add(Material(3), decal.Desc()));
    REQUIRE(bench.materials.table.SetEngineDefault(renderer_test::DrawMaterialId));
    const RenderInstanceAdd adds[] = {{Instance(0), ParticleObject()}};
    REQUIRE(bench.AddObjects(adds));

    const float values[6] = {};
    RenderParticleBatch batch = PositionBatch(2);
    batch.material = Material(1);
    REQUIRE(bench.Build(FrameOf(values, batch)));
    const Array<render::InstanceBatch> fog = bench.Batches(render::MeshPass::VolumetricFogVoxelize);
    REQUIRE(fog.Size() == 1);
    CHECK(fog[0].particleDraw == 0 && fog[0].material == Material(1));
    CHECK(fog[0].cull == graphics::CullMode::None);
    for (const render::MeshPass pass :
         {render::MeshPass::MaterialDepth, render::MeshPass::BasePass,
          render::MeshPass::ShadowMaterial, render::MeshPass::Translucent,
          render::MeshPass::HitProxy}) {
        CHECK(bench.Batches(pass).IsEmpty());
    }

    batch.material = Material(2);
    REQUIRE(bench.Build(FrameOf(values, batch)));
    CHECK(bench.Batches(render::MeshPass::VolumetricFogVoxelize).IsEmpty());
    CHECK(bench.Batches(render::MeshPass::BasePass).IsEmpty());
    CHECK(bench.table.ContractViolations() == 0);

    batch.material = Material(3);
    REQUIRE(bench.Build(FrameOf(values, batch)));
    CHECK(bench.table.Draws().IsEmpty() && bench.table.ContractViolations() == 1);
}

// velocity를 켠 반투명 머티리얼의 입자만 반투명 velocity 항목을 갖는다(54.6절 TS5a). 묶음의
// velocity 설정은 불투명 입자의 velocity만 끈다.
TEST(ParticleDrawTable_TranslucentVelocityFollowsTheMaterial) {
    Bench bench;
    renderer_test::TestMaterialOptions plainOptions;
    plainOptions.blendMode = BlendMode::Translucent;
    renderer_test::TestMaterialOptions velocityOptions = plainOptions;
    velocityOptions.writesVelocity = true;
    const renderer_test::TestMaterial plain(bench.allocator, plainOptions);
    const renderer_test::TestMaterial velocity(bench.allocator, velocityOptions);
    REQUIRE(plain.ready && velocity.ready);
    REQUIRE(bench.materials.table.Add(Material(1), plain.Desc()));
    REQUIRE(bench.materials.table.Add(Material(2), velocity.Desc()));
    const RenderInstanceAdd adds[] = {{Instance(0), ParticleObject()}};
    REQUIRE(bench.AddObjects(adds));

    const float values[6] = {};
    RenderParticleBatch batch = PositionBatch(2);
    batch.velocity = false;
    batch.material = Material(1);
    REQUIRE(bench.Build(FrameOf(values, batch)));
    CHECK(bench.Batches(render::MeshPass::Translucent).Size() == 1);
    CHECK(bench.Batches(render::MeshPass::TranslucentVelocity).IsEmpty());

    batch.material = Material(2);
    REQUIRE(bench.Build(FrameOf(values, batch)));
    const Array<render::InstanceBatch> drawn = bench.Batches(render::MeshPass::TranslucentVelocity);
    REQUIRE(drawn.Size() == 1);
    CHECK(drawn[0].material == Material(2) && drawn[0].particleDraw == 0);
    CHECK(bench.Batches(render::MeshPass::MaterialVelocity).IsEmpty());
}

// 앞층 반사(37.5r절 RD9c)를 켠 반투명 머티리얼의 입자는 그 표면에도 그린다.
TEST(ParticleDrawTable_RadiaFrontLayerFollowsTheMaterial) {
    Bench bench;
    renderer_test::TestMaterialOptions options;
    options.blendMode = BlendMode::Translucent;
    options.shadingModels = 1u << static_cast<uint32>(ShadingModel::DefaultLit);
    const renderer_test::TestMaterial plain(bench.allocator, options);
    options.frontLayerTranslucency = true;
    const renderer_test::TestMaterial front(bench.allocator, options);
    REQUIRE(plain.ready && front.ready);
    REQUIRE(bench.materials.table.Add(Material(1), plain.Desc()));
    REQUIRE(bench.materials.table.Add(Material(2), front.Desc()));
    const RenderInstanceAdd adds[] = {{Instance(0), ParticleObject()}};
    REQUIRE(bench.AddObjects(adds));

    const float values[6] = {};
    RenderParticleBatch batch = PositionBatch(2);
    for (const uint32 material : {1u, 2u}) {
        batch.material = Material(material);
        REQUIRE(bench.Build(FrameOf(values, batch)));
        CHECK(bench.Batches(render::MeshPass::Translucent).Size() == 1);
        CHECK(bench.Batches(render::MeshPass::RadiaFrontLayer).Size() == (material == 2 ? 1u : 0u));
    }
}

// motion vector offset 머티리얼(54.7절 TS5b)의 입자는 묶음이 velocity를 켰을 때만 그 pass로 간다.
TEST(ParticleDrawTable_MotionVectorOffsetReplacesTheVelocityPass) {
    Bench bench;
    renderer_test::TestMaterialOptions options;
    options.usesMotionVectorOffset = true;
    const renderer_test::TestMaterial material(bench.allocator, options);
    REQUIRE(material.ready);
    REQUIRE(bench.materials.table.Add(Material(1), material.Desc()));
    const RenderInstanceAdd adds[] = {{Instance(0), ParticleObject()}};
    REQUIRE(bench.AddObjects(adds));

    const float values[6] = {};
    RenderParticleBatch batch = PositionBatch(2);
    batch.material = Material(1);
    for (const bool velocity : {false, true}) {
        batch.velocity = velocity;
        REQUIRE(bench.Build(FrameOf(values, batch)));
        CHECK(bench.Batches(render::MeshPass::MaterialVelocity).IsEmpty());
        CHECK(bench.Batches(render::MeshPass::MotionVectorOffset).Size() == (velocity ? 1u : 0u));
    }
}

// 상한을 넘은 값을 읽는 묶음만 버린다.
TEST(ParticleDrawTable_ValueLimitDropsLaterBatches) {
    Bench bench;
    const RenderInstanceAdd adds[] = {{Instance(0), ParticleObject()}};
    REQUIRE(bench.AddObjects(adds));
    const float values[12] = {};
    RenderParticleBatch batches[2] = {PositionBatch(2), PositionBatch(2)};
    batches[1].firstValue = 6;
    RenderParticleFrame frame;
    frame.values = values;
    frame.batches = batches;
    bench.settings.maxValues = 6;
    REQUIRE(bench.Build(frame));
    CHECK(bench.table.Draws().Size() == 1);
    CHECK(bench.table.DroppedBatches() == 1);

    // 레코드도 들어가지 않는 장치 상한이면 모두 버린다.
    ++bench.frame;
    bench.maxElements = 8;
    REQUIRE(bench.Build(frame));
    CHECK(bench.table.Draws().IsEmpty());
    CHECK(bench.table.DroppedBatches() == 3);

    // 레코드 하나와 값만 들어가는 장치 상한이면 앞 묶음은 남는다.
    ++bench.frame;
    bench.maxElements = render::ParticleSpriteRecordUint4Count + 2;
    REQUIRE(bench.Build(frame));
    CHECK(bench.table.Draws().Size() == 1);
    CHECK(bench.table.DroppedBatches() == 4);
}

// 정렬 방식마다의 순서다. 투명일 때만 정렬하는 설정이면 불투명 묶음은 입자 순이고, 그림자 view는
// 정렬하지 않는다. 같은 키는 입자 번호 순이다.
TEST(ParticleDrawTable_SortModes) {
    Bench bench;
    const RenderInstanceAdd adds[] = {{Instance(0), ParticleObject()}};
    REQUIRE(bench.AddObjects(adds));
    // 위치 네 개: 깊이 10·30·20·30, 옆으로 0·0·100·0. 뒤 넷은 custom 값이다.
    const float values[16] = {10.0f, 30.0f, 20.0f, 30.0f, 0.0f, 0.0f, 100.0f, 0.0f,
                              0.0f,  0.0f,  0.0f,  0.0f,  3.0f, 1.0f, -2.0f,  1.0f};
    const uint32 particleOrder[4] = {0, 1, 2, 3};
    const uint32 depthOrder[4] = {1, 3, 2, 0};
    const uint32 distanceOrder[4] = {2, 1, 3, 0};
    const uint32 ascendingOrder[4] = {2, 1, 3, 0};
    const uint32 descendingOrder[4] = {0, 1, 3, 2};
    struct Case {
        RenderParticleSortMode mode;
        const uint32* expected;
    };

    const Case cases[] = {{RenderParticleSortMode::None, particleOrder},
                          {RenderParticleSortMode::ViewDepth, depthOrder},
                          {RenderParticleSortMode::ViewDistance, distanceOrder},
                          {RenderParticleSortMode::CustomAscending, ascendingOrder},
                          {RenderParticleSortMode::CustomDescending, descendingOrder}};
    for (const Case& entry : cases) {
        // 비교 정렬(−1)과 기수 정렬(0)의 결과가 같다.
        for (int32 threshold = -1; threshold <= 0; ++threshold) {
            ++bench.frame;
            bench.settings.radixSortThreshold = threshold;
            RenderParticleBatch batch = PositionBatch(4);
            batch.sort.mode = entry.mode;
            batch.sort.onlyWhenTranslucent = false;
            batch.sort.customAttribute = 3;
            REQUIRE(bench.Build(FrameOf(values, batch)));
            CHECK(Same(bench.Order(ParticleSortView{}), Span<const uint32>(entry.expected, 4)));

            ParticleSortView shadow;
            shadow.sort = false;
            CHECK(Same(bench.Order(shadow), particleOrder));
        }
    }

    ++bench.frame;
    RenderParticleBatch opaque = PositionBatch(4);
    opaque.sort.mode = RenderParticleSortMode::ViewDepth;
    REQUIRE(bench.Build(FrameOf(values, opaque)));
    CHECK(Same(bench.Order(ParticleSortView{}), particleOrder));
}

// 차례를 기록하면 화면마다, 묶음마다 하나씩 남는다. 묶음 번호는 그 물체의 묶음만 세고(빈 묶음도
// 센다), 색인이 없는 차례는 0, 1, 2 …다. 그림자 view는 남기지 않고, 끄면 다음 Build에서 비운다.
TEST(ParticleDrawTable_RecordsTheOrder) {
    Bench bench;
    const RenderInstanceAdd adds[] = {{Instance(0), ParticleObject()},
                                      {Instance(1), ParticleObject()}};
    REQUIRE(bench.AddObjects(adds));
    const float values[6] = {10.0f, 20.0f, 0.0f, 0.0f, 0.0f, 0.0f};
    RenderParticleBatch batches[4] = {PositionBatch(2), PositionBatch(0), PositionBatch(2),
                                      PositionBatch(2)};
    batches[0].object = Instance(1);
    batches[0].sort.mode = RenderParticleSortMode::ViewDepth;
    batches[0].sort.onlyWhenTranslucent = false;
    batches[3].sort = batches[0].sort;
    RenderParticleFrame particles;
    particles.values = values;
    particles.batches = batches;

    ParticleSortView screens[2];
    screens[0].view = render::ViewId{SlotHandle{3, 1}};
    screens[1].view = render::ViewId{SlotHandle{4, 1}};
    REQUIRE(bench.Build(particles));
    REQUIRE(bench.table.Draws().Size() == 3);
    CHECK(bench.Order(screens[0], 0).Size() == 2);
    CHECK(bench.table.Orders().IsEmpty());

    // 켠 것은 다음 Build부터 듣는다.
    bench.table.SetRecordsOrder(true);
    CHECK(bench.Order(screens[1], 0).Size() == 2);
    CHECK(bench.table.Orders().IsEmpty());
    REQUIRE(bench.Build(particles));
    const uint32 farFirst[2] = {1, 0};
    for (const ParticleSortView& screen : screens) {
        for (uint32 draw = 0; draw < 3; ++draw) {
            CHECK(bench.Order(screen, draw).Size() == 2);
        }

        // 같은 화면에서 다시 물으면 만든 목록을 쓴다.
        CHECK(Same(bench.Order(screen, 0), farFirst));
    }

    ParticleSortView shadow = screens[1];
    shadow.sort = false;
    shadow.view = render::ViewId{};
    CHECK(bench.Order(shadow, 0).Size() == 2);

    const Span<const render::ParticleOrder> orders = bench.table.Orders();
    REQUIRE(orders.Size() == 6);
    for (uint32 index = 0; index < 6; ++index) {
        const render::ParticleOrder& order = orders[index];
        const uint32 draw = index % 3;
        CHECK(order.frame == bench.frame);
        CHECK(order.view == screens[index / 3].view);
        CHECK(order.object == (draw == 0 ? Instance(1) : Instance(0)));
        CHECK(order.batch == draw);
        CHECK(order.meshLod == render::ParticleAnyMeshLod);
        CHECK(order.range.count == 2);
        CHECK(order.sorted == (draw != 1));
        CHECK(order.IsIdentity() == (draw == 1));
        const Span<const uint32> indices = bench.table.OrderIndices(order);
        CHECK(draw == 1 ? indices.IsEmpty()
                        : indices.Size() == 2 && indices[0] == 1 && indices[1] == 0);
    }

    bench.table.SetRecordsOrder(false);
    CHECK(bench.table.Orders().Size() == 6);
    REQUIRE(bench.Build(particles));
    CHECK(bench.table.Orders().IsEmpty());
    CHECK(bench.Order(screens[0], 0).Size() == 2);
    CHECK(bench.table.Orders().IsEmpty());
}

// 기록할 메모리가 모자라도 그리기 색인은 그대로다. 그 프레임의 기록은 모두 비우고 Error를 한 번
// 남긴다.
TEST(ParticleDrawTable_OrderRecordSurvivesMemoryFailure) {
    Bench bench;
    const RenderInstanceAdd adds[] = {{Instance(0), ParticleObject()}};
    REQUIRE(bench.AddObjects(adds));
    const float values[6] = {10.0f, 20.0f, 0.0f, 0.0f, 0.0f, 0.0f};
    RenderParticleBatch batch = PositionBatch(2);
    batch.sort.mode = RenderParticleSortMode::ViewDepth;
    batch.sort.onlyWhenTranslucent = false;
    ParticleSortView screen;
    screen.view = render::ViewId{SlotHandle{3, 1}};
    const uint32 farFirst[2] = {1, 0};

    render::testing::CapturedLogs logs;
    LogInstallScope installed(logs.logs);
    test::NFailAllocator failing(bench.allocator);
    // 화면마다 기록 하나다. 기록 배열이 처음 자라는 자리와, 이미 기록이 있을 때 다시 자라는 자리를
    // 모두 지난다.
    constexpr uint32 ScreenCount = 40;
    uint32 lostFrames = 0;
    for (uint32 failAt = 0; failAt < ScreenCount; ++failAt) {
        // 표가 늘린 배열을 간직하므로 자리마다 새 표로 시험한다.
        ++bench.frame;
        ParticleDrawTable table(failing);
        table.SetRecordsOrder(true);
        REQUIRE(table.Build(FrameOf(values, batch), bench.settings, MaxElements, bench.meshes,
                            bench.materials, bench.scene, bench.frame));
        bool lost = false;
        for (uint32 index = 0; index < ScreenCount; ++index) {
            screen.view = render::ViewId{SlotHandle{index, 1}};
            table.BeginView(screen);
            const usize before = table.Orders().Size();
            if (index == failAt) {
                failing.FailFromAttempt(1);
            }

            const Result<ParticleIndexRange> range = table.Indices(0, bench.scene);
            failing.DisableFailure();
            if (!range) {
                // 색인 자리를 얻지 못한 그리기는 기록하지 않는다.
                CHECK(table.Orders().Size() == before);
                continue;
            }

            CHECK(range.Value().count == 2);
            CHECK(table.Words()[range.Value().start] == farFirst[0]);
            CHECK(table.Words()[range.Value().start + 1] == farFirst[1]);
            lost = lost || table.Orders().Size() != before + 1;
            CHECK(table.Orders().Size() == (lost ? 0 : before + 1));
        }

        lostFrames += lost ? 1 : 0;
        // 다음 프레임은 다시 기록한다.
        ++bench.frame;
        REQUIRE(table.Build(FrameOf(values, batch), bench.settings, MaxElements, bench.meshes,
                            bench.materials, bench.scene, bench.frame));
        table.BeginView(screen);
        CHECK(table.Indices(0, bench.scene).IsOk() && table.Orders().Size() == 1);
    }

    CHECK(lostFrames != 0);
    CHECK(logs.Count(LogLevel::Error, "The particle order of a frame could not be recorded because "
                                      "memory ran out (reported once)") == lostFrames);
}

// local 공간 입자는 물체 행렬을 거친 world 위치로 잰다: 물체가 뒤를 보면 순서가 뒤집힌다. world
// 공간 입자는 물체 행렬을 쓰지 않고 worldOrigin에 더한다.
TEST(ParticleDrawTable_SortUsesWorldPositions) {
    Bench bench;
    Mat4d mirrored = Mat4d::Scale(Vec3d(-1.0, 1.0, 1.0));
    const RenderInstanceAdd adds[] = {{Instance(0), ParticleObject(mirrored)}};
    REQUIRE(bench.AddObjects(adds));
    const float values[6] = {10.0f, 20.0f, 0.0f, 0.0f, 0.0f, 0.0f};
    RenderParticleBatch batch = PositionBatch(2);
    batch.sort.mode = RenderParticleSortMode::ViewDepth;
    batch.sort.onlyWhenTranslucent = false;
    batch.sprite.localSpace = true;
    REQUIRE(bench.Build(FrameOf(values, batch)));
    const uint32 localOrder[2] = {0, 1};
    CHECK(Same(bench.Order(ParticleSortView{}), localOrder));

    ++bench.frame;
    batch.sprite.localSpace = false;
    batch.sprite.worldOrigin = Vec3d(1.0e9, 0.0, 0.0);
    REQUIRE(bench.Build(FrameOf(values, batch)));
    ParticleSortView far;
    far.origin = Vec3d(1.0e9, 0.0, 0.0);
    const uint32 worldOrder[2] = {1, 0};
    CHECK(Same(bench.Order(far), worldOrder));
}

// tag·거리 컬링은 그림자 view에서도 하고, 남는 입자가 없으면 묶음을 만들지 않는다. half 속성도 같은
// 위치로 잰다.
TEST(ParticleDrawTable_CullsParticles) {
    Bench bench;
    const RenderInstanceAdd adds[] = {{Instance(0), ParticleObject()}};
    REQUIRE(bench.AddObjects(adds));
    uint16 half[9] = {};
    half[0] = platform::PlatformMath::FloatToHalf(10.0f);
    half[1] = platform::PlatformMath::FloatToHalf(50.0f);
    half[2] = platform::PlatformMath::FloatToHalf(90.0f);
    const int32 tags[3] = {1, 2, 1};
    RenderParticleBatch batch = PositionBatch(3);
    batch.floatStride = 0;
    batch.halfStride = 3;
    batch.intStride = 3;
    batch.attributes.Bind(RenderSpriteAttribute::Position, 0, true);
    batch.cull.visibilityTagAttribute = 0;
    batch.cull.visibilityTag = 1;
    RenderParticleFrame frame;
    frame.halfValues = half;
    frame.intValues = tags;
    frame.batches = Span<const RenderParticleBatch>(&batch, 1);
    REQUIRE(bench.Build(frame));
    ParticleSortView shadow;
    shadow.sort = false;
    const uint32 tagged[2] = {0, 2};
    CHECK(Same(bench.Order(shadow), tagged));

    ++bench.frame;
    batch.cull.distanceCulling = true;
    batch.cull.minDistance = 20.0f;
    batch.cull.maxDistance = 90.0f;
    REQUIRE(bench.Build(frame));
    const uint32 distant[1] = {2};
    CHECK(Same(bench.Order(shadow), distant));

    ++bench.frame;
    batch.cull.visibilityTag = 9;
    REQUIRE(bench.Build(frame));
    CHECK(bench.Order(shadow).IsEmpty());
    CHECK(bench.Batches(render::MeshPass::BasePass).IsEmpty());
}

// 투명 입자는 물체의 정렬 우선순위가 거리를 이기고, 같은 물체의 묶음은 sortOrderHint 순이다. 투명
// 묶음은 정렬 설정대로 정렬하고 base pass에 들지 않는다.
TEST(ParticleDrawTable_TranslucentOrder) {
    Bench bench;
    renderer_test::TestMaterialOptions options;
    options.blendMode = BlendMode::Translucent;
    const renderer_test::TestMaterial translucent(bench.allocator, options);
    REQUIRE(translucent.ready && bench.materials.table.Add(Material(1), translucent.Desc()));
    // 물체 0은 가깝지만 우선순위가 낮아(먼저 그림) 앞에 온다.
    RenderInstanceAdd adds[] = {
        {Instance(0), ParticleObject(Mat4d::Translation(Vec3d(100.0, 0.0, 0.0)))},
        {Instance(1), ParticleObject(Mat4d::Translation(Vec3d(900.0, 0.0, 0.0)))}};
    adds[0].desc.translucencySortPriority = -1;
    REQUIRE(bench.AddObjects(adds));
    const float values[6] = {10.0f, 20.0f, 0.0f, 0.0f, 0.0f, 0.0f};
    RenderParticleBatch batches[3] = {PositionBatch(2), PositionBatch(2), PositionBatch(2)};
    for (RenderParticleBatch& batch : batches) {
        batch.material = Material(1);
        batch.sort.mode = RenderParticleSortMode::ViewDepth;
    }

    batches[0].object = Instance(1);
    batches[1].sortOrderHint = 5;
    batches[2].sortOrderHint = -5;
    RenderParticleFrame frame;
    frame.values = values;
    frame.batches = batches;
    REQUIRE(bench.Build(frame));
    bench.table.BeginView(ParticleSortView{});
    const uint32 rows[] = {0, 1};
    Array<uint32> indices(bench.allocator);
    Array<render::InstanceBatch> drawn(bench.allocator);
    REQUIRE(render::AppendTranslucentBatches(
        bench.scene, bench.gpu, rows, render::MeshPass::Translucent, Vec3d(0.0, 0.0, 0.0), 1024,
        bench.allocator, indices, drawn, nullptr, 0, &bench.table));
    REQUIRE(drawn.Size() == 3);
    CHECK(drawn[0].particleDraw == 2 && drawn[1].particleDraw == 1 && drawn[2].particleDraw == 0);
    CHECK(drawn[0].offset != ParticleIdentityIndices);
    CHECK(bench.Batches(render::MeshPass::BasePass).IsEmpty());
    const uint32 depthOrder[2] = {1, 0};
    CHECK(Same(bench.Order(ParticleSortView{}), depthOrder));
}

// sprite는 순서가 색을 바꾸는 투명만 정렬한다. onlyWhenTranslucent를 끄면 모두 정렬한다.
TEST(ParticleDrawTable_SpritesSortOnlyOrderDependentBlends) {
    struct Case {
        BlendMode blendMode;
        bool sorted;
    };

    const Case cases[] = {
        {BlendMode::Translucent, true},  {BlendMode::Additive, false},
        {BlendMode::Modulate, false},    {BlendMode::AlphaComposite, true},
        {BlendMode::AlphaHoldout, true}, {BlendMode::TranslucentColoredTransmittance, true}};
    const float values[6] = {10.0f, 20.0f, 0.0f, 0.0f, 0.0f, 0.0f};
    const uint32 farToNear[2] = {1, 0};
    const uint32 plain[2] = {0, 1};
    for (const Case& entry : cases) {
        Bench bench;
        renderer_test::TestMaterialOptions options;
        options.blendMode = entry.blendMode;
        const renderer_test::TestMaterial material(bench.allocator, options);
        REQUIRE(material.ready && bench.materials.table.Add(Material(1), material.Desc()));
        const RenderInstanceAdd adds[] = {{Instance(0), ParticleObject()}};
        REQUIRE(bench.AddObjects(adds));
        RenderParticleBatch batch = PositionBatch(2);
        batch.material = Material(1);
        batch.sort.mode = RenderParticleSortMode::ViewDepth;
        REQUIRE(bench.Build(FrameOf(values, batch)));
        CHECK(bench.table.Draws().Size() == 1);
        CHECK(Same(bench.Order(ParticleSortView{}), entry.sorted ? farToNear : plain));

        ++bench.frame;
        batch.sort.onlyWhenTranslucent = false;
        REQUIRE(bench.Build(FrameOf(values, batch)));
        CHECK(Same(bench.Order(ParticleSortView{}), farToNear));
    }
}

// 묶음의 덮어쓰기 상수는 같은 값을 준 머티리얼의 상수와 같다. 목록이 같은 이웃 묶음은 한 벌을 같이
// 쓰고, 틀린 항목은 무시하며, 머티리얼 행은 바뀌지 않는다.
TEST(ParticleDrawTable_MaterialOverrides) {
    Bench bench;
    renderer_test::TestMaterialOptions options;
    options.usesParameter = true;
    renderer_test::TestMaterial source(bench.allocator, options);
    REQUIRE(source.ready && bench.materials.table.Add(Material(1), source.Desc()));
    for (float& value : options.constant) {
        value += 2.0f;
    }

    renderer_test::TestMaterial changed(bench.allocator, options);
    REQUIRE(changed.ready && bench.materials.table.Add(Material(2), changed.Desc()));
    const RenderInstanceAdd adds[] = {{Instance(0), ParticleObject()}};
    REQUIRE(bench.AddObjects(adds));

    RenderParticleMaterialOverride overrides[4];
    for (RenderParticleMaterialOverride& entry : overrides) {
        entry.value = Vec4(options.constant[0], options.constant[1], options.constant[2],
                           options.constant[3]);
    }

    overrides[1] = overrides[0];
    overrides[2].parameter = 9;
    overrides[3].value.x = platform::PlatformMath::QuietNaN<float>();
    const float values[6] = {};
    RenderParticleBatch batches[4] = {PositionBatch(2), PositionBatch(2), PositionBatch(2),
                                      PositionBatch(2)};
    for (RenderParticleBatch& batch : batches) {
        batch.material = Material(1);
    }

    batches[0].overrideCount = 1;
    batches[1].firstOverride = 1;
    batches[1].overrideCount = 1;
    batches[2].firstOverride = 2;
    batches[2].overrideCount = 2;
    RenderParticleFrame frame;
    frame.values = values;
    frame.materialOverrides = overrides;
    frame.batches = batches;
    REQUIRE(bench.Build(frame));
    REQUIRE(bench.table.Draws().Size() == 4);
    const render::ParticleMaterialOverrides& result = bench.table.MaterialOverrides();
    REQUIRE(result.Sets().Size() == 1);
    CHECK(bench.table.Draws()[0].materialSet == 0 && bench.table.Draws()[1].materialSet == 0);
    CHECK(bench.table.Draws()[2].materialSet == render::NoParticleMaterialSet);
    CHECK(bench.table.Draws()[3].materialSet == render::NoParticleMaterialSet);
    CHECK(result.IgnoredEntries() == 2);

    const Span<const float> constants = result.Constants(result.Sets()[0]);
    const Array<float>& expected = bench.materials.table.Find(Material(2))->constants;
    REQUIRE(constants.Size() == expected.Size());
    for (usize index = 0; index < expected.Size(); ++index) {
        CHECK(constants[index] == expected[index]);
    }

    CHECK(bench.materials.table.Find(Material(1))->constants[0] == 0.25f);
}

// 텍스처 덮어쓰기는 그 매개변수를 읽는 slot의 크기 상수도 바꾸고, 같은 매개변수가 둘이면 뒤가
// 이긴다.
TEST(ParticleDrawTable_TextureOverrides) {
    Bench bench;
    renderer_test::TestMaterialOptions options;
    options.usesTexture = true;
    options.textureSizeConstant = true;
    renderer_test::TestMaterial source(bench.allocator, options);
    REQUIRE(source.ready && source.parameters.TryEmplaceBack(bench.allocator).IsOk());
    source.parameters[0].type = material::MaterialParameterType::Texture;
    source.parameters[0].texture = 0;
    source.artifacts[0].textures[0].source = material::MaterialTextureSource::Parameter;
    source.artifacts[0].textures[0].parameter = 0;
    REQUIRE(source.artifacts[0].parameters.TryPushBack(0u));
    REQUIRE(bench.materials.table.Add(Material(1), source.Desc()));
    const RenderInstanceAdd adds[] = {{Instance(0), ParticleObject()}};
    REQUIRE(bench.AddObjects(adds));

    RenderParticleMaterialOverride overrides[2];
    overrides[0].texture = render::RenderTextureRef{SlotHandle{20, 1}};
    overrides[0].textureExtent = render::RenderTextureExtent{8, 8, 1};
    overrides[1].texture = render::RenderTextureRef{SlotHandle{21, 1}};
    overrides[1].textureExtent = render::RenderTextureExtent{64, 32, 1};
    const float values[6] = {};
    RenderParticleBatch batch = PositionBatch(2);
    batch.material = Material(1);
    batch.overrideCount = 2;
    RenderParticleFrame frame = FrameOf(values, batch);
    frame.materialOverrides = overrides;
    REQUIRE(bench.Build(frame));
    const render::ParticleMaterialOverrides& result = bench.table.MaterialOverrides();
    REQUIRE(result.Sets().Size() == 1);
    const Span<const render::RenderMaterialTextureOverride> textures =
        result.Textures(result.Sets()[0]);
    REQUIRE(textures.Size() == 1);
    CHECK(textures[0].parameter == 0 && textures[0].texture == overrides[1].texture);
    const Span<const float> constants = result.Constants(result.Sets()[0]);
    REQUIRE(constants.Size() >= 2);
    CHECK(constants[0] == 64.0f && constants[1] == 32.0f);

    // null 텍스처는 무시한다.
    ++bench.frame;
    overrides[0].texture = {};
    batch.overrideCount = 1;
    REQUIRE(bench.Build(frame));
    CHECK(bench.table.MaterialOverrides().Sets().IsEmpty());
    CHECK(bench.table.MaterialOverrides().IgnoredEntries() == 1);
}

// 정렬 키는 실수 순서를 지키고 유한하지 않은 값은 맨 뒤다. 비교 정렬과 기수 정렬의 결과가 같다.
TEST(ParticleSort_KeysAndRadixMatch) {
    const float rising[] = {-1.0e30f, -2.0f, -0.5f, 0.0f, 1.0e-20f, 0.5f, 3.0f, 1.0e30f};
    for (usize index = 1; index < sizeof(rising) / sizeof(rising[0]); ++index) {
        CHECK(render::MakeParticleSortKey(rising[index - 1], true) <
              render::MakeParticleSortKey(rising[index], true));
        CHECK(render::MakeParticleSortKey(rising[index - 1], false) >
              render::MakeParticleSortKey(rising[index], false));
    }

    const float bad = platform::PlatformMath::QuietNaN<float>();
    CHECK(render::MakeParticleSortKey(bad, true) == render::ParticleSortLastKey);
    CHECK(render::MakeParticleSortKey(bad, false) == render::ParticleSortLastKey);

    constexpr uint32 Count = 1000;
    SystemAllocator allocator;
    Array<render::ParticleSortEntry> compared(allocator);
    Array<render::ParticleSortEntry> radixed(allocator);
    Array<render::ParticleSortEntry> scratch(allocator);
    REQUIRE(compared.TryResize(Count) && radixed.TryResize(Count) && scratch.TryResize(Count));
    uint32 state = 12345;
    for (uint32 index = 0; index < Count; ++index) {
        state = state * 1664525u + 1013904223u;
        // 키를 줄여 같은 키가 자주 나오게 한다.
        const float value = static_cast<float>(state >> 25) - 64.0f;
        const render::ParticleSortEntry entry{render::MakeParticleSortKey(value, index % 2 == 0),
                                              index};
        compared[index] = entry;
        radixed[index] = entry;
    }

    render::SortParticles(compared.View(), {}, false);
    render::SortParticles(radixed.View(), scratch.View(), true);
    bool same = true;
    bool ordered = true;
    for (uint32 index = 0; index < Count; ++index) {
        same = same && compared[index].key == radixed[index].key &&
               compared[index].index == radixed[index].index;
        ordered = ordered && (index == 0 || compared[index - 1].key < compared[index].key ||
                              (compared[index - 1].key == compared[index].key &&
                               compared[index - 1].index < compared[index].index));
    }

    CHECK(same && ordered);
}
} // namespace particle_draw_table_tests_file
