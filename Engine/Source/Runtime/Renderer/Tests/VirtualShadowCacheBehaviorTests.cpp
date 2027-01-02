#include "InstanceGroupBench.h"
#include "PolyteSceneBench.h"
#include "RendererTestInstances.h"
#include "RendererTestMaterials.h"
#include "SplineMeshBench.h"
#include "VirtualShadowStateBench.h"

#include <Core/Math/MathUtility.h>
#include <RenderData/RenderInstanceLods.h>
#include <RenderData/RenderSkinBone.h>
#include <Renderer/VirtualShadowSceneState.h>
#include <TestSupport/Test.h>

// 물체가 고른 가상 그림자의 캐시 방식 시험이다(Docs/Design/VirtualShadows 13.3절).
namespace rocks::virtual_shadow_scene_state_test {

using Behavior = RenderShadowCacheBehavior;

constexpr Behavior StillBehaviors[] = {Behavior::Rigid, Behavior::Static};

// 물체의 처음 자리다(AddWith).
Vec3d PlaceOf(uint32 row) noexcept {
    return Vec3d(0.0, 1000.0 * row, 0.0);
}

bool CoversPlace(const VirtualShadowChange& change, const Vec3d& center) noexcept {
    return Covers(change, center - Vec3d::Splat(50.0), center + Vec3d::Splat(50.0));
}

// 늘 흔들리는 머티리얼도 Rigid와 Static이면 처음부터 정적이고, WPO를 끄는 거리가 달라져도 다시
// 그리지 않는다. Auto는 그렇지 않다.
TEST(VirtualShadowCacheBehavior_IgnoresVertexMotion) {
    StateBench bench;
    REQUIRE(bench.scene.ready);
    const RenderMaterialId waving = PolyteSceneBench::WorldOffsetId;
    REQUIRE(bench.AddWith(0, Behavior::Auto, waving, PlainInstanceFlags, 2000.0));
    for (uint32 index = 0; index < 2; ++index) {
        REQUIRE(
            bench.AddWith(1 + index, StillBehaviors[index], waving, PlainInstanceFlags, 2000.0));
        REQUIRE(bench.AddWith(3 + index, StillBehaviors[index], waving));
    }

    REQUIRE(bench.Update() && bench.state.Changes().Size() == 5);
    CHECK(bench.state.IsStatic(0) && bench.state.Deforms(0) && bench.state.IsOffsetByDistance(0));
    for (uint32 row = 1; row < 5; ++row) {
        CHECK(bench.state.IsStatic(row) && !bench.state.Deforms(row));
        CHECK(!bench.state.IsOffsetByDistance(row));
        CHECK(bench.state.Changes()[row].touchesStatic && bench.state.Changes()[row].unbounded);
    }

    REQUIRE(bench.Rest(1) && bench.state.Changes().IsEmpty());
    bench.scene.scene.SetViewDistanceScale(0.5);
    REQUIRE(bench.Rest(1) && bench.state.Changes().Size() == 1);
    CHECK(CoversPlace(bench.state.Changes()[0], PlaceOf(0)));
    for (uint32 row = 1; row < 3; ++row) {
        CHECK(bench.scene.scene.ShapeFrame(row) == bench.scene.scene.LastFrame());
        CHECK(bench.scene.scene.ShadowShapeFrame(row) != bench.scene.scene.LastFrame());
        CHECK(bench.state.IsStatic(row));
    }
}

// 스킨 메시의 자세도 정점의 움직임이다. 메시의 섹션을 숨기는 것 같은 다른 변화는 그대로 본다.
TEST(VirtualShadowCacheBehavior_IgnoresSkinPoses) {
    StateBench bench;
    renderer_test::SkinnedBoxMesh mesh(50.0, 1);
    const RenderMeshId skinned = renderer_test::BoxMeshId(7);
    REQUIRE(bench.scene.ready && bench.scene.meshes.Add(skinned, mesh.desc));
    constexpr Behavior Kinds[] = {Behavior::Auto, Behavior::Always, Behavior::Rigid,
                                  Behavior::Static};
    for (uint32 row = 0; row < 4; ++row) {
        RenderInstanceAdd add = renderer_test::InstanceAddOf(row, Mat4d::Translation(PlaceOf(row)),
                                                             PlainInstanceFlags, skinned);
        add.desc.kind = RenderInstanceKind::SkinnedMesh;
        add.desc.shadowCacheBehavior = Kinds[row];
        SceneChangeList changes;
        changes.adds = Span<const RenderInstanceAdd>(&add, 1);
        REQUIRE(bench.scene.Apply(changes));
    }

    REQUIRE(bench.Update());
    const auto pose = [&bench](float x) noexcept {
        RenderSkinBone bone;
        bone.columns[0][3] = x;
        RenderSkinPose poses[4];
        for (uint32 row = 0; row < 4; ++row) {
            poses[row].id = renderer_test::InstanceId(row);
            poses[row].bones = Span<const RenderSkinBone>(&bone, 1);
        }

        SceneChangeList changes;
        changes.skinPoses = poses;
        return bench.scene.Apply(changes) && bench.Update();
    };
    for (uint32 step = 0; step < 3; ++step) {
        REQUIRE(pose(static_cast<float>(step)));
        // 늘 변하는 물체는 덮는 페이지가 늘 낡은 것이라 상자를 내지 않는다.
        CHECK(bench.state.Changes().IsEmpty());
        for (uint32 row = 0; row < 4; ++row) {
            CHECK(bench.scene.scene.ShapeFrame(row) == bench.scene.scene.LastFrame());
            const bool isStill = row >= 2;
            CHECK((bench.scene.scene.ShadowShapeFrame(row) == bench.scene.scene.LastFrame()) !=
                  isStill);
            CHECK(bench.state.IsStatic(row) == isStill && bench.state.Deforms(row) != isStill);
        }
    }

    const uint8 hidden = RenderSectionHidden;
    const RenderInstanceSectionStates states{renderer_test::InstanceId(3),
                                             Span<const uint8>(&hidden, 1)};
    SceneChangeList changes;
    changes.sectionStateUpdates = Span<const RenderInstanceSectionStates>(&states, 1);
    REQUIRE(bench.scene.Apply(changes) && bench.Update());
    CHECK(bench.HasChanges(1, true) && CoversPlace(bench.state.Changes()[0], PlaceOf(3)));
}

// Always는 흔들리지 않는 물체도 늘 동적 층에 두고 덮는 페이지를 프레임마다 다시 그린다. WPO가
// 멀리서 꺼지는 물체도 단계로 나누지 않는다.
TEST(VirtualShadowCacheBehavior_AlwaysStaysDynamic) {
    StateBench bench;
    REQUIRE(bench.scene.ready && bench.AddWith(0, Behavior::Always, DrawMaterialId));
    REQUIRE(bench.AddWith(1, Behavior::Always, PolyteSceneBench::WorldOffsetId, PlainInstanceFlags,
                          2000.0));
    REQUIRE(bench.Update() && bench.HasChanges(2, false));
    REQUIRE(bench.Rest(VirtualShadowStillUpdates + 2) && bench.state.Changes().IsEmpty());
    for (uint32 row = 0; row < 2; ++row) {
        CHECK(!bench.state.IsStatic(row) && bench.state.Deforms(row));
        CHECK(!bench.state.IsOffsetByDistance(row));
    }

    REQUIRE(bench.Move(0, renderer_test::TranslationOf(300.0)) && bench.Update());
    CHECK(bench.HasChanges(2, false));
    // 덮는 페이지가 늘 낡으므로 제자리의 변화는 알리지 않는다.
    REQUIRE(bench.scene.Assign(0, PolyteSceneBench::MaskedId) && bench.Update());
    CHECK(bench.state.Changes().IsEmpty());
}

// Rigid는 변환을 본다. 움직이면 동적 층으로 갔다가 100번 쉬면 돌아온다.
TEST(VirtualShadowCacheBehavior_RigidFollowsTransforms) {
    StateBench bench;
    REQUIRE(bench.scene.ready &&
            bench.AddWith(0, Behavior::Rigid, PolyteSceneBench::WorldOffsetId));
    REQUIRE(bench.AddWith(1, Behavior::Rigid, PolyteSceneBench::WorldOffsetId,
                          PlainInstanceFlags | RenderInstanceMovable));
    REQUIRE(bench.Update() && bench.state.IsStatic(0) && !bench.state.IsStatic(1));
    REQUIRE(bench.Move(0, renderer_test::TranslationOf(300.0)) && bench.Update());
    REQUIRE(bench.HasChanges(2, true));
    CHECK(CoversPlace(bench.state.Changes()[0], PlaceOf(0)));
    CHECK(CoversPlace(bench.state.Changes()[1], Vec3d(300.0, 0.0, 0.0)));
    CHECK(!bench.state.IsStatic(0));
    // 새 상자는 옛 자리까지 넓어지지 않는다.
    CHECK(bench.state.Changes()[1].extent.x < 51.0f);
    REQUIRE(bench.Rest(VirtualShadowStillUpdates) && bench.state.IsStatic(0));
    CHECK(bench.state.IsStatic(1));
}

// Static은 옮겨도 다시 그리지 않고, 움직일 수 있는 물체나 막 다시 나타난 물체도 바로 정적이다. 다른
// 까닭으로 다시 그릴 때는 지나온 자리를 모두 덮고, 그 뒤에는 지금 자리만 덮는다.
TEST(VirtualShadowCacheBehavior_StaticRemembersWhereItWas) {
    StateBench bench;
    REQUIRE(bench.scene.ready && bench.AddWith(0, Behavior::Static, DrawMaterialId,
                                               PlainInstanceFlags | RenderInstanceMovable));
    REQUIRE(bench.Update() && bench.HasChanges(1, true) && bench.state.IsStatic(0));
    const Vec3d places[] = {Vec3d(700.0, 0.0, 0.0), Vec3d(-400.0, 300.0, 0.0),
                            Vec3d(100.0, 100.0, 900.0)};
    const auto wander = [&]() noexcept {
        bool quiet = true;
        for (const Vec3d& place : places) {
            quiet = quiet && bench.Move(0, Mat4d::Translation(place)) && bench.Update() &&
                    bench.state.Changes().IsEmpty() && bench.state.IsStatic(0);
        }

        return quiet;
    };
    REQUIRE(wander());
    CHECK(bench.scene.scene.ShadowShapeFrame(0) < bench.scene.scene.ShapeFrame(0));

    REQUIRE(bench.scene.Assign(0, PolyteSceneBench::MaskedId) && bench.Update());
    REQUIRE(bench.HasChanges(2, true) && bench.state.IsStatic(0));
    CHECK(CoversPlace(bench.state.Changes()[0], PlaceOf(0)));
    for (const Vec3d& place : places) {
        CHECK(CoversPlace(bench.state.Changes()[0], place));
    }

    CHECK(CoversPlace(bench.state.Changes()[1], places[2]));
    CHECK(bench.state.Changes()[1].extent.x < 51.0f);
    // 기억을 지금 자리에서 다시 시작했다.
    REQUIRE(bench.SetFlags(0, PlainInstanceFlags) && bench.Update());
    REQUIRE(bench.HasChanges(1, true));
    CHECK(bench.state.Changes()[0].extent.x < 51.0f);

    // 지울 때도 지나온 자리를 모두 덮는다. 곧 다시 보여도 정적 층에 바로 둔다.
    REQUIRE(wander());
    REQUIRE(bench.SetFlags(0, RenderInstanceVisible) && bench.Update());
    REQUIRE(bench.HasChanges(1, true));
    for (const Vec3d& place : places) {
        CHECK(CoversPlace(bench.state.Changes()[0], place));
    }

    REQUIRE(bench.SetFlags(0, PlainInstanceFlags) && bench.Update());
    CHECK(bench.HasChanges(1, true) && bench.state.IsStatic(0));
    CHECK(bench.state.Changes()[0].extent.x < 51.0f);
}

// 머티리얼의 값만 달라졌을 때도 지나온 자리를 모두 덮는다. 자주 달라지면 Rigid는 동적 층으로 가고
// Static은 남는다.
TEST(VirtualShadowCacheBehavior_MaterialValuesCoverEveryPlace) {
    StateBench bench;
    REQUIRE(bench.scene.ready && bench.AddWith(0, Behavior::Static, PolyteSceneBench::MaskedId));
    REQUIRE(bench.AddWith(1, Behavior::Rigid, PolyteSceneBench::MaskedId) && bench.Update());
    REQUIRE(bench.Move(0, renderer_test::TranslationOf(600.0)) && bench.Update());
    REQUIRE(bench.state.Changes().IsEmpty());
    PolyteSceneBench::Options options;
    options.blendMode = BlendMode::Masked;
    options.usesOpacityMask = true;
    options.shaderSet = 0x70;
    renderer_test::TestMaterial first(bench.scene.allocator, options);
    options.shaderSet = 0x71;
    renderer_test::TestMaterial second(bench.scene.allocator, options);
    REQUIRE(first.ready && second.ready);
    for (uint32 step = 1; step <= VirtualShadowStaticChangeLimit + 1; ++step) {
        RenderMaterialTable& table = bench.scene.materials.table;
        REQUIRE(table.Replace(PolyteSceneBench::MaskedId,
                              step % 2 == 0 ? first.Desc() : second.Desc()));
        bench.scene.scene.ApplyMaterialChanges(table, false);
        table.ClearChanged();
        REQUIRE(bench.scene.Apply() && bench.Update() && bench.state.Changes().Size() == 2);
        const VirtualShadowChange& change = bench.state.Changes()[0];
        CHECK(change.touchesStatic && CoversPlace(change, Vec3d(600.0, 0.0, 0.0)));
        // 첫 번에 옛 자리까지 다시 그렸다.
        CHECK(CoversPlace(change, PlaceOf(0)) == (step == 1));
        CHECK(bench.state.IsStatic(0));
        CHECK(bench.state.IsStatic(1) == (step < VirtualShadowStaticChangeLimit));
    }

    bench.scene.scene.Clear(bench.scene.meshes, bench.scene.materials);
}

// 정점의 움직임과 변환이 아닌 변화는 Rigid와 Static도 모두 본다.
TEST(VirtualShadowCacheBehavior_SeesEveryOtherChange) {
    for (const Behavior behavior : StillBehaviors) {
        StateBench bench;
        REQUIRE(bench.scene.ready && bench.AddWith(0, behavior, DrawMaterialId));
        RenderInstanceAdd curve = renderer_test::SplineAddOf(
            1, renderer_test::TranslationOf(0.0, 1000.0), renderer_test::BentSpline(100.0f));
        curve.desc.shadowCacheBehavior = behavior;
        SceneChangeList adds;
        adds.adds = Span<const RenderInstanceAdd>(&curve, 1);
        REQUIRE(bench.scene.Apply(adds) && bench.Update());
        REQUIRE(bench.Rest(1) && bench.state.Changes().IsEmpty());

        // 플래그다.
        REQUIRE(bench.SetFlags(0, PlainInstanceFlags | RenderInstanceNoReflectionCapture));
        REQUIRE(bench.Update() && bench.HasChanges(1, true));
        CHECK(bench.state.IsStatic(0) == (behavior == Behavior::Static));
        REQUIRE(bench.Rest(VirtualShadowStillUpdates) && bench.state.IsStatic(0));

        // 그리는 메시다. Polyte가 없는 메시로 바꾼다.
        const RenderMaterialId material = DrawMaterialId;
        RenderInstanceMeshUpdate swap;
        swap.id = renderer_test::InstanceId(0);
        swap.mesh = renderer_test::BoxMeshId(1);
        swap.sectionMaterials = Span<const RenderMaterialId>(&material, 1);
        swap.flags = PlainInstanceFlags;
        SceneChangeList swaps;
        swaps.meshUpdates = Span<const RenderInstanceMeshUpdate>(&swap, 1);
        REQUIRE(bench.scene.Apply(swaps) && bench.Update());
        CHECK(bench.HasChanges(1, true));

        // 스플라인의 곡선이다. 옛 상자와 새 상자가 나온다.
        const RenderSplineMeshUpdate bend =
            renderer_test::SplineUpdateOf(1, renderer_test::BentSpline(400.0f));
        SceneChangeList bends;
        bends.splineMeshUpdates = Span<const RenderSplineMeshUpdate>(&bend, 1);
        REQUIRE(bench.scene.Apply(bends) && bench.Update());
        REQUIRE(bench.HasChanges(2, true));
        CHECK(
            Covers(bench.state.Changes()[1], Vec3d(0.0, 978.0, -33.0), Vec3d(400.0, 1022.0, 57.0)));

        // 그리지 못한 것이다.
        bench.state.ReportUndrawn(0);
        REQUIRE(bench.Rest(1) && bench.state.Changes().Size() == 1);
        CHECK(CoversPlace(bench.state.Changes()[0], PlaceOf(0)));

        REQUIRE(bench.scene.Remove(0) && bench.Update());
        // Rigid는 방금 메시가 바뀌어 아직 동적 층에 있다.
        CHECK(bench.HasChanges(1, behavior == Behavior::Static));
    }
}

// Static 묶음은 자리를 옮긴 것을 보지 않고, 더하거나 지우거나 다른 인스턴스로 바꾼 자리만 다시
// 그린다. 대부분을 옮겨도 그렇다. Rigid 묶음은 옮긴 자리도 본다.
TEST(VirtualShadowCacheBehavior_GroupSlots) {
    constexpr uint32 Slots = 100;
    StateBench bench;
    const RenderInstanceGroupValues values = renderer_test::GroupValues(Slots);
    REQUIRE(bench.scene.ready && bench.AddGroupWith(0, Behavior::Static, values));
    REQUIRE(bench.AddGroupWith(1, Behavior::Rigid, values) && bench.Update());
    REQUIRE(bench.state.IsStatic(0) && bench.state.IsStatic(1));
    REQUIRE(bench.Rest(1) && bench.state.Changes().IsEmpty());
    const auto apply = [&](renderer_test::GroupUpdate& update) noexcept {
        return bench.scene.Apply(renderer_test::GroupChanges(update.View())) && bench.Update();
    };
    const auto update = [&](uint32 row) noexcept {
        return renderer_test::GroupUpdate(bench.scene.allocator, renderer_test::GroupId(row),
                                          values);
    };

    renderer_test::GroupUpdate moved = update(0);
    moved.Place(9, renderer_test::GroupLocalAt(-900.0, 0.0, 0.0));
    REQUIRE(apply(moved) && bench.state.Changes().IsEmpty());
    renderer_test::GroupUpdate rigid = update(1);
    rigid.Place(9, renderer_test::GroupLocalAt(-900.0, 0.0, 0.0));
    REQUIRE(apply(rigid) && bench.HasChanges(2, true));
    CHECK(CoversPlace(bench.state.Changes()[0], Vec3d(9.0 * 500.0, 1000.0, 0.0)));
    CHECK(CoversPlace(bench.state.Changes()[1], Vec3d(-900.0, 1000.0, 0.0)));

    // 절반 넘게 옮긴 프레임과, 멈춰서 속도만 바뀌는 다음 프레임이다.
    renderer_test::GroupUpdate most = update(0);
    for (uint32 slot = 10; slot < 90; ++slot) {
        most.Place(slot, renderer_test::GroupLocalAt(500.0 * slot, 0.0, 300.0));
    }

    REQUIRE(apply(most) && bench.state.Changes().IsEmpty() && bench.state.IsStatic(0));
    REQUIRE(bench.Rest(2) && bench.state.Changes().IsEmpty());

    // 옮긴 것, 지운 것, 새로 바뀐 것이 한 갱신에 있다. 옮긴 것의 상자는 나오지 않는다.
    renderer_test::GroupUpdate mixed = update(0);
    mixed.Place(0, renderer_test::GroupLocalAt(0.0, 0.0, 700.0));
    mixed.Spawn(1, renderer_test::GroupLocalAt(500.0, 0.0, 700.0), 0.0f, 2);
    renderer_test::GroupUpdate::Push(mixed.emptied, 2u);
    // 새로 바뀐 자리는 random도 받으므로 상자가 한 번 더 나온다.
    REQUIRE(apply(mixed) && bench.HasChanges(4, true) && bench.state.IsStatic(0));
    CHECK(CoversPlace(bench.state.Changes()[0], Vec3d(1000.0, 0.0, 0.0)));
    CHECK(CoversPlace(bench.state.Changes()[1], Vec3d(500.0, 0.0, 0.0)));
    CHECK(CoversPlace(bench.state.Changes()[2], Vec3d(500.0, 0.0, 700.0)));
    CHECK(CoversPlace(bench.state.Changes()[3], Vec3d(500.0, 0.0, 700.0)));
    for (const VirtualShadowChange& change : bench.state.Changes()) {
        CHECK(change.extent.x < 51.0f);
    }

    // 빈 자리에 더한 것이다.
    renderer_test::GroupUpdate filled = update(0);
    filled.Spawn(2, renderer_test::GroupLocalAt(1000.0, 0.0, 200.0));
    REQUIRE(apply(filled) && bench.HasChanges(2, true));
    CHECK(CoversPlace(bench.state.Changes()[0], Vec3d(1000.0, 0.0, 200.0)));

    // 자리를 모두 새로 받으면 묶음 전체다. 지나온 자리도 덮는다.
    const RenderInstanceGroupUpdate all = renderer_test::AllSlots(
        renderer_test::InstanceId(0), values,
        renderer_test::MakeLinePayload(bench.scene.allocator, Slots, 100.0));
    REQUIRE(bench.scene.Apply(renderer_test::GroupChanges(all)) && bench.Update());
    REQUIRE(bench.HasChanges(2, true) && bench.state.IsStatic(0));
    CHECK(CoversPlace(bench.state.Changes()[0], Vec3d(-900.0, 0.0, 0.0)));
    CHECK(CoversPlace(bench.state.Changes()[0], Vec3d(99.0 * 500.0, 0.0, 0.0)));
    CHECK(bench.state.Changes()[1].extent.x < 5100.0f);
}

// 거리로 자리를 자르는 묶음도 정적 층에 둔다. 카메라가 경계를 지나는 것은 알리지 않고(UE와 같다),
// 거리나 그 배율을 바꾸면 묶음을 다시 그린다.
TEST(VirtualShadowCacheBehavior_GroupsCutByDistanceAreCached) {
    StateBench bench;
    constexpr Behavior Kinds[] = {Behavior::Auto, Behavior::Rigid, Behavior::Static};
    constexpr uint32 KindCount = 3;
    RenderInstanceGroupValues values = renderer_test::GroupValues(4);
    values.fadeEndDistance = 1200.0f;
    REQUIRE(bench.scene.ready && bench.AddScreen(0.0) && bench.readers.TryPushBack(0u));
    for (uint32 row = 0; row < KindCount; ++row) {
        REQUIRE(bench.AddGroupWith(row, Kinds[row], values));
    }

    // 자르지 않는 묶음과 늘 다시 그리는 묶음이다.
    REQUIRE(bench.AddGroupWith(KindCount, Behavior::Auto, renderer_test::GroupValues(4)));
    REQUIRE(bench.AddGroupWith(KindCount + 1, Behavior::Always, values) && bench.Update());
    const auto isCached = [&bench]() noexcept {
        bool cached = !bench.state.IsStatic(KindCount + 1) && bench.state.Deforms(KindCount + 1);
        for (uint32 row = 0; row <= KindCount; ++row) {
            cached = cached && bench.state.IsStatic(row) && !bench.state.Deforms(row);
        }

        return cached;
    };
    const auto coversGroup = [](const VirtualShadowChange& change, uint32 row) noexcept {
        return change.touchesStatic && change.localLights &&
               Covers(change, Vec3d(-50.0, 1000.0 * row - 50.0, -50.0),
                      Vec3d(1550.0, 1000.0 * row + 50.0, 50.0));
    };
    CHECK(isCached());
    REQUIRE(bench.Rest(1) && bench.state.Changes().IsEmpty());

    // 처음에는 x가 0–1000인 자리가, 옮긴 뒤에는 500–1500인 자리가 거리 안이다.
    bench.screens[0].view.cameraLocation = Vec3d(1500.0, 0.0, 0.0);
    REQUIRE(bench.Rest(1));
    CHECK(bench.state.Changes().IsEmpty() && isCached());

    values.fadeEndDistance = 1300.0f;
    for (uint32 row = 0; row < KindCount; ++row) {
        renderer_test::GroupUpdate update(bench.scene.allocator, renderer_test::InstanceId(row),
                                          values);
        REQUIRE(bench.scene.Apply(renderer_test::GroupChanges(update.View())) && bench.Update());
        REQUIRE(bench.state.Changes().Size() == 1);
        CHECK(coversGroup(bench.state.Changes()[0], row) && isCached());
        REQUIRE(bench.Rest(1) && bench.state.Changes().IsEmpty());
    }

    // 자르지 않는 묶음은 배율을 보지 않는다.
    bench.scene.scene.SetViewDistanceScale(0.5);
    REQUIRE(bench.Rest(1) && bench.state.Changes().Size() == KindCount);
    for (uint32 row = 0; row < KindCount; ++row) {
        CHECK(coversGroup(bench.state.Changes()[row], row));
    }

    CHECK(isCached());
    REQUIRE(bench.Rest(1) && bench.state.Changes().IsEmpty());
}

// 거리로 자르는 묶음의 층도 다른 물체처럼 WPO가 정한다. 거리로 꺼지면 단계마다 나뉘고, 꺼지지
// 않으면 늘 동적이다.
TEST(VirtualShadowCacheBehavior_CutGroupsFollowTheirWorldOffsets) {
    StateBench bench;
    const RenderMaterialId waving = PolyteSceneBench::WorldOffsetId;
    RenderInstanceGroupValues values = renderer_test::GroupValues(4);
    values.fadeEndDistance = 3000.0f;
    REQUIRE(bench.scene.ready);
    REQUIRE(bench.AddGroupWith(0, Behavior::Auto, values, &waving, 2000.0));
    REQUIRE(bench.AddGroupWith(1, Behavior::Auto, values, &waving));
    REQUIRE(bench.AddGroupWith(2, Behavior::Rigid, values, &waving) && bench.Update());
    CHECK(bench.state.IsStatic(0) && bench.state.Deforms(0) && bench.state.IsOffsetByDistance(0));
    CHECK(!bench.state.IsStatic(1) && bench.state.Deforms(1) && !bench.state.IsOffsetByDistance(1));
    CHECK(bench.state.IsStatic(2) && !bench.state.Deforms(2) && !bench.state.IsOffsetByDistance(2));
    REQUIRE(bench.Rest(VirtualShadowStillUpdates + 1));
    CHECK(bench.state.IsStatic(0) && !bench.state.IsStatic(1) && bench.state.IsStatic(2));
}

// 그리는 거리는 넓힌 상자가 아니라 지금 자리로 잰다.
TEST(VirtualShadowCacheBehavior_DrawDistanceUsesTheCurrentPlace) {
    StateBench bench;
    REQUIRE(bench.scene.ready && bench.AddScreen(0.0) && bench.readers.TryPushBack(0u));
    RenderInstanceAdd add = renderer_test::InstanceAddOf(0, renderer_test::TranslationOf(900.0));
    add.desc.shadowCacheBehavior = Behavior::Static;
    add.desc.maxDrawDistance = 1000.0;
    SceneChangeList changes;
    changes.adds = Span<const RenderInstanceAdd>(&add, 1);
    REQUIRE(bench.scene.Apply(changes) && bench.Update());
    REQUIRE(bench.Move(0, renderer_test::TranslationOf(950.0)) && bench.Update());
    REQUIRE(bench.state.Changes().IsEmpty());
    // 거리 밖으로 나가면 그 화면의 페이지에서 지운다. 지나온 자리를 모두 덮는다.
    REQUIRE(bench.Move(0, renderer_test::TranslationOf(1100.0)) && bench.Update());
    REQUIRE(bench.state.Changes().Size() == 1);
    const VirtualShadowChange& change = bench.state.Changes()[0];
    CHECK(change.localLights && change.views == 1u << bench.state.SlotOf(StateBench::KeyOf(0)));
    CHECK(CoversPlace(change, Vec3d(900.0, 0.0, 0.0)));
    CHECK(CoversPlace(change, Vec3d(1100.0, 0.0, 0.0)));
}

// 묶음이 그릴 LOD 목록이 바뀌면 묶음 전체를 다시 그린다. 방식과 상관없다.
TEST(VirtualShadowCacheBehavior_GroupLodListsRedraw) {
    StateBench bench;
    constexpr Behavior Kinds[] = {Behavior::Auto, Behavior::Rigid, Behavior::Static};
    REQUIRE(bench.scene.ready);
    for (uint32 row = 0; row < 3; ++row) {
        REQUIRE(bench.AddGroupWith(row, Kinds[row], renderer_test::GroupValues(4)));
    }

    REQUIRE(bench.Update() && bench.Rest(1) && bench.state.Changes().IsEmpty());
    const RenderMaterialId material = DrawMaterialId;
    const Span<const RenderMaterialId> materials(&material, 1);
    const RenderInstanceLod lods[] = {{0, renderer_test::BoxMeshId(0), materials, 1.0f},
                                      {1, renderer_test::BoxMeshId(1), materials, 0.3f}};
    for (uint32 row = 0; row < 3; ++row) {
        const RenderInstanceLods update{renderer_test::InstanceId(row), lods};
        SceneChangeList changes;
        changes.instanceLods = Span<const RenderInstanceLods>(&update, 1);
        REQUIRE(bench.scene.Apply(changes) && bench.Update());
        REQUIRE(bench.state.Changes().Size() >= 1);
        CHECK(Covers(bench.state.Changes()[0], Vec3d(-50.0, 1000.0 * row - 50.0, -50.0),
                     Vec3d(1550.0, 1000.0 * row + 50.0, 50.0)));
        CHECK(bench.state.Changes()[0].touchesStatic);
        REQUIRE(bench.Rest(1) && bench.state.Changes().IsEmpty());
    }

    bench.scene.scene.Clear(bench.scene.meshes, bench.scene.materials);
}

// 입자는 늘 달라지므로 방식을 보지 않는다. 행을 다시 쓰면 앞 물체의 방식이 남지 않는다.
TEST(VirtualShadowCacheBehavior_ParticlesAndReusedRows) {
    StateBench bench;
    RenderInstanceAdd add;
    add.id = renderer_test::InstanceId(0);
    add.desc.kind = RenderInstanceKind::Particles;
    add.desc.localToWorld = Mat4d::Identity();
    add.desc.localBounds = renderer_test::BentBounds(100.0f);
    add.desc.flags = PlainInstanceFlags;
    add.desc.shadowCacheBehavior = Behavior::Static;
    SceneChangeList changes;
    changes.adds = Span<const RenderInstanceAdd>(&add, 1);
    REQUIRE(bench.scene.ready && bench.scene.Apply(changes));
    CHECK(bench.scene.scene.ShadowCacheBehavior(0) == Behavior::Auto);

    REQUIRE(bench.AddWith(1, Behavior::Static, DrawMaterialId));
    CHECK(bench.scene.scene.ShadowCacheBehavior(1) == Behavior::Static);
    REQUIRE(bench.scene.Remove(1));
    REQUIRE(bench.scene.Add(1, DrawMaterialId, PlainInstanceFlags, 0, 2));
    CHECK(bench.scene.scene.ShadowCacheBehavior(1) == Behavior::Auto);
}

} // namespace rocks::virtual_shadow_scene_state_test
