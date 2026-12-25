// 원 패치 병합의 배치 시험이다(Docs/Design/Terrain 15.5절, 15.6절 — 에디터 데이터 빌드): 패치 layer
// 둘의 순서, 패치와 지형의 scale과 회전, component 하나씩의 병합, 빈 칸이 있는 지형.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Base/InitializerList.h>
#include <Core/Math/Rotator.h>
#include <Terrain/Patches/TerrainCircleHeightPatch.generated.h>
#include <TerrainTools/World/TerrainComponentOps.h>
#include <TestSupport/Test.h>
#include <World/SceneComponent.generated.h>

#include "TerrainComponentOpsTestSupport.h"
#include "TerrainPatchTestSupport.h"

namespace rocks::test::terrain_edit_layer_ops::patch_merge_shape_tests_file {

namespace {

// 빈 칸 시험의 지형이다: 두 칸 × 두 칸에서 오른쪽 아래 칸을 지운다.
constexpr int32 GapCount = 2;
constexpr IntVec2 GapKey{1, 1};
constexpr usize GapComponents = 3;

struct GapScene {
    TerrainTestLogs logs;
    TerrainTestWorld fixture{WorldKind::Editor, true, true};
    bool ready = fixture.Ready();
};

// component 하나의 병합 결과다.
struct MergedCell {
    Array<uint16> heights{TerrainAllocator()};
    Array<uint8> normalX{TerrainAllocator()};
    Array<uint8> normalY{TerrainAllocator()};
};

void ReadCell(PatchPlacer& patches, ObjectHandle component, MergedCell& out) noexcept {
    CHECK(
        patches.GetWorld().With<TerrainComponent>(component, [&](TerrainComponent& value) noexcept {
            REQUIRE(value.EditData() != nullptr);
            const TerrainMergedData& merged = value.EditData()->merged;
            REQUIRE(out.heights.TryAppend(merged.heights.View()));
            REQUIRE(out.normalX.TryAppend(merged.normalX.View()));
            REQUIRE(out.normalY.TryAppend(merged.normalY.View()));
        }));
}

bool SameCell(const MergedCell& left, const MergedCell& right) noexcept {
    return terrain_component_ops::PartsSameArray(left.heights, right.heights) &&
           terrain_component_ops::PartsSameArray(left.normalX, right.normalX) &&
           terrain_component_ops::PartsSameArray(left.normalY, right.normalY);
}

} // namespace

// 패치 layer가 둘이면 layer 순서가 먼저다. 아래 layer의 패치는 우선순위가 높아도 먼저 섞는다.
TEST(TerrainTools_CirclePatchTwoLayers) {
    PatchScene patches;
    REQUIRE(patches.ready);
    Array<uint16> base(TerrainAllocator());
    Array<uint16> merged(TerrainAllocator());
    Array<uint8> holes(TerrainAllocator());
    PatchPlan below;
    below.height = PatchLow;
    below.priority = 2000.0;
    REQUIRE(!patches.Add(below).IsNull());
    const Guid lower = patches.layer;
    patches.layer = patches.CreateLayer();
    REQUIRE(patches.layer != Guid{} && patches.layer != lower);
    PatchPlan above;
    above.center = Vec2d(24.0, 20.0);
    above.priority = 1.0;
    REQUIRE(!patches.Add(above).IsNull());
    const auto setAlpha = [&](const Guid& layer, float alpha) noexcept {
        CHECK(patches.GetWorld().With<TerrainEditLayer>(
            OpsFindLayer(patches.GetWorld(), patches.scene.owner, layer),
            [&](TerrainEditLayer& value) noexcept { value.heightAlpha = alpha; }));
    };

    setAlpha(lower, 0.0f);
    setAlpha(patches.layer, 0.0f);
    patches.Merge(base, holes);
    setAlpha(lower, 1.0f);
    setAlpha(patches.layer, 1.0f);
    patches.Merge(merged, holes);
    const PatchPlan ordered[] = {below, above};
    CHECK(PatchMismatches(base, merged, Span<const PatchPlan>(ordered), 1.0f) == 0);

    // 아래 layer만 끄면 위 layer의 패치만 남는다.
    setAlpha(lower, 0.0f);
    patches.Merge(merged, holes);
    CHECK(PatchMismatches(base, merged, Span<const PatchPlan>(&above, 1), 1.0f) == 0);
    CHECK(patches.scene.logs.ToolErrors() == 0);
}

// 원의 크기에는 scale X의 크기만 든다. 부호, 다른 축의 scale, 회전은 원을 바꾸지 않는다.
TEST(TerrainTools_CirclePatchScaleAndRotation) {
    PatchScene patches;
    REQUIRE(patches.ready);
    Array<uint16> base(TerrainAllocator());
    Array<uint16> merged(TerrainAllocator());
    Array<uint8> holes(TerrainAllocator());
    patches.Merge(base, holes);
    PatchPlan plan;
    plan.center = Vec2d(OpsQuads - 4.0, 24.0);
    plan.radius = 4.0;
    plan.falloff = 3.0;
    const ObjectHandle patch = patches.Add(plan);
    REQUIRE(!patch.IsNull());
    PatchPlan doubled = plan;
    doubled.radius *= 2.0;
    doubled.falloff *= 2.0;
    for (const Vec3d& scale :
         {Vec3d(2.0, 5.0, 0.5), Vec3d(-2.0, 1.0, 1.0), Vec3d(2.0, -3.0, 7.0)}) {
        for (const double yaw : {0.0, 75.0}) {
            CHECK(patches.GetWorld().With<TerrainCircleHeightPatch>(
                patch, [&](TerrainCircleHeightPatch& value) noexcept {
                    Transform relative = value.RelativeTransform();
                    relative.scale = scale;
                    relative.rotation = Rotator<double>(20.0, yaw, 10.0).ToQuaternion();
                    CHECK(value.SetRelativeTransform(relative));
                }));
            patches.Merge(merged, holes);
            CHECK(PatchMismatches(base, merged, Span<const PatchPlan>(&doubled, 1), 1.0f) == 0);
        }
    }

    CHECK(patches.scene.logs.ToolErrors() == 0);
}

// 도는 지형, 축마다 scale이 다른 지형, scale이 음수인 지형에서도 지형 정점 공간의 같은 자리에
// 같은 원이 놓인다. 길이는 지형의 scale X로 잰다.
TEST(TerrainTools_CirclePatchOnTransformedTerrain) {
    struct Placement {
        Vec3d scale;
        double yaw;
    };

    for (const Placement& placement :
         {Placement{Vec3d(100.0, 100.0, 100.0), 37.0}, Placement{Vec3d(200.0, 50.0, 25.0), -120.0},
          Placement{Vec3d(-100.0, 100.0, 100.0), 0.0}}) {
        PatchScene patches;
        REQUIRE(patches.ready);
        World& world = patches.GetWorld();
        auto root = world.With<Actor>(patches.scene.owner,
                                      [](Actor& actor) noexcept { return actor.RootComponent(); });
        REQUIRE(root);
        CHECK(world.With<SceneComponent>(root.Value(), [&](SceneComponent& value) noexcept {
            Transform relative = value.RelativeTransform();
            relative.scale = placement.scale;
            relative.rotation = Rotator<double>(0.0, placement.yaw, 0.0).ToQuaternion();
            CHECK(value.SetRelativeTransform(relative));
        }));
        auto frame = patches.scene.Subsystem().TerrainToWorld(OpsTerrainGuid());
        REQUIRE(frame);
        patches.frame = *frame;
        Array<uint16> base(TerrainAllocator());
        Array<uint16> merged(TerrainAllocator());
        Array<uint8> holes(TerrainAllocator());
        patches.Merge(base, holes);
        PatchPlan plan;
        plan.center = Vec2d(OpsQuads + 2.5, 30.0);
        PatchPlan placed = plan;
        // Add는 부호가 있는 scale을 곱한다. 원의 길이는 양수여야 한다.
        placed.radius = placement.scale.x < 0.0 ? -plan.radius : plan.radius;
        placed.falloff = placement.scale.x < 0.0 ? -plan.falloff : plan.falloff;
        REQUIRE(!patches.Add(placed).IsNull());
        patches.Merge(merged, holes);
        CHECK(PatchMismatches(base, merged, Span<const PatchPlan>(&plan, 1), 1.0f) == 0);
        CHECK(patches.scene.logs.ToolErrors() == 0);
    }
}

// 두 칸에 걸친 패치를 옮긴 뒤 한 칸씩 병합해도 한 번에 모두 병합한 것과 같다(높이와 법선, 행).
TEST(TerrainTools_CirclePatchMergesOneComponentAtATime) {
    PatchScene patches;
    REQUIRE(patches.ready);
    World& world = patches.GetWorld();
    PatchPlan plan;
    plan.center = Vec2d(OpsQuads + 0.25, 20.5);
    const ObjectHandle patch = patches.Add(plan);
    REQUIRE(!patch.IsNull());
    patches.Process(TerrainMergeKind::Heightmap | TerrainMergeKind::Weightmap);
    CHECK(
        world.With<TerrainCircleHeightPatch>(patch, [&](TerrainCircleHeightPatch& value) noexcept {
            Vec3d moved = value.RelativeTransform().translation;
            moved.y += 12.0 * patches.frame.scale.y;
            CHECK(value.SetRelativeLocation(moved));
        }));
    const ObjectHandle cells[] = {patches.scene.component, patches.scene.regionComponent};
    for (const ObjectHandle cell : cells) {
        REQUIRE(patches.scene.Subsystem().RequestMerge(OpsTerrainGuid(), cell,
                                                       TerrainMergeKind::Heightmap));
        OpsNoPaintLayers paint;
        REQUIRE(TerrainWorldMerge::Process(world, OpsTerrainGuid(), paint, TerrainTestCollision(),
                                           world.Access()));
        CHECK(!patches.scene.HasMerge());
    }

    MergedCell stepped[2];
    Array<TerrainAppliedPatch> steppedRows[2] = {PatchRowsOf(patches, cells[0]),
                                                 PatchRowsOf(patches, cells[1])};
    for (usize index = 0; index < 2; ++index) {
        ReadCell(patches, cells[index], stepped[index]);
    }

    patches.Process(TerrainMergeKind::Heightmap | TerrainMergeKind::Weightmap);
    for (usize index = 0; index < 2; ++index) {
        MergedCell whole;
        ReadCell(patches, cells[index], whole);
        CHECK(!whole.heights.IsEmpty() && SameCell(stepped[index], whole));
        const Array<TerrainAppliedPatch> rows = PatchRowsOf(patches, cells[index]);
        REQUIRE(rows.Size() == 1 && steppedRows[index].Size() == 1);
        CHECK(rows[0].key == steppedRows[index][0].key);
        CHECK(rows[0].heightState == steppedRows[index][0].heightState);
    }

    CHECK(patches.scene.logs.ToolErrors() == 0);
}

// 칸 하나가 빈 지형이다. 빈 칸에 걸친 패치는 남은 세 칸에만 섞이고, 빈 칸 안에 든 패치는 아무것도
// 바꾸지 않는다.
TEST(TerrainTools_CirclePatchOverMissingComponent) {
    using namespace terrain_component_ops;
    GapScene scene;
    REQUIRE(scene.ready);
    World& world = *scene.fixture.world;
    const Guid guid = PartsCreatePattern(world, GapCount, GapCount);
    REQUIRE(guid != Guid{});
    TerrainDiscardChangeSink sink;
    const ObjectHandle removed[] = {PartsComponent(world, guid, GapKey)};
    REQUIRE(RemoveTerrainComponents(world, guid, removed, sink));
    const ObjectHandle owner = PartsInfo(world, guid)->Owner();
    const TerrainSettings settings(TerrainAllocator());
    auto layer = CreateTerrainEditLayer(world, owner, ObjectTypeIdOf<TerrainPatchLayer>(), Name{},
                                        settings, sink);
    REQUIRE(layer);
    REQUIRE(PartsMerge(world, guid));
    Array<PartsValues> base(TerrainAllocator());
    REQUIRE(PartsRead(world, guid, base));
    REQUIRE(base.Size() == GapComponents);

    auto actor = world.SpawnActor<Actor>();
    REQUIRE(actor);
    auto added = world.AddComponent<TerrainCircleHeightPatch>(actor.Value());
    REQUIRE(added);
    auto ownerRef = world.MakeEntityRef(TerrainAllocator(), owner);
    auto frame = scene.fixture.Subsystem()->TerrainToWorld(guid);
    REQUIRE(ownerRef && frame);
    CHECK(world.With<TerrainCircleHeightPatch>(added.Value(),
                                               [&](TerrainCircleHeightPatch& patch) noexcept {
                                                   CHECK(patch.SetTerrain(ownerRef.Value()));
                                                   CHECK(patch.SetEditLayer(layer.Value()));
                                                   CHECK(patch.SetRadiusExclusive(true));
                                               }));

    // 네 칸이 만나는 정점에 놓으면 모든 칸에 닿고, 빈 칸의 한가운데면 어느 칸에도 닿지 않는다.
    PatchPlan corner;
    corner.center = Vec2d(PartsQuads, PartsQuads);
    corner.radius = 2.0;
    corner.falloff = 2.0;
    PatchPlan inside = corner;
    inside.center = Vec2d(PartsQuads * 1.5, PartsQuads * 1.5);
    inside.radius = 1.0;
    inside.falloff = 1.0;
    for (const bool isCorner : {true, false}) {
        const PatchPlan& plan = isCorner ? corner : inside;
        CHECK(world.With<TerrainCircleHeightPatch>(
            added.Value(), [&](TerrainCircleHeightPatch& patch) noexcept {
                CHECK(patch.SetRelativeLocation(
                    frame->TransformPoint(Vec3d(plan.center.x, plan.center.y,
                                                TerrainHeightCodec::ToLocalHeight(plan.height)))));
                CHECK(patch.SetRadius(static_cast<float>(plan.radius * frame->scale.x)));
                CHECK(patch.SetFalloff(static_cast<float>(plan.falloff * frame->scale.x)));
            }));
        REQUIRE(scene.fixture.Subsystem()->RequestFullMerge(guid, PartsAllKinds));
        REQUIRE(PartsMerge(world, guid));
        Array<PartsValues> merged(TerrainAllocator());
        REQUIRE(PartsRead(world, guid, merged));
        REQUIRE(merged.Size() == GapComponents);
        usize wrong = 0;
        for (usize index = 0; index < merged.Size(); ++index) {
            const PartsValues& cell = merged[index];
            REQUIRE(cell.key == base[index].key);
            bool isChanged = false;
            for (usize vertex = 0; vertex < cell.heights.Size(); ++vertex) {
                const int32 x = cell.key.x * PartsQuads + static_cast<int32>(vertex % PartsVerts);
                const int32 y = cell.key.y * PartsQuads + static_cast<int32>(vertex / PartsVerts);
                const uint16 before = base[index].heights[vertex];
                wrong += PatchNear(cell.heights[vertex], PatchExpected(plan, before, x, y, 1.0f))
                             ? 0
                             : 1;
                isChanged = isChanged || cell.heights[vertex] != before;
            }

            CHECK(isChanged == isCorner);
        }

        CHECK(wrong == 0);
    }

    CHECK(scene.logs.ToolErrors() == 0);
}

} // namespace rocks::test::terrain_edit_layer_ops::patch_merge_shape_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
