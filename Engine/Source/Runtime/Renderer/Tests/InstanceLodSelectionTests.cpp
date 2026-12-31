#include "InstanceLodBench.h"

#include <Base/InitializerList.h>
#include <Core/Math/RandomStream.h>
#include <Core/Math/Rotator.h>
#include <Renderer/InstanceLodRule.h>
#include <TestSupport/Test.h>

// 인스턴스 묶음의 LOD 선택 시험이다(Docs/Design/Renderer 55.8절 시험 9): 선택식, chunk를 먼저 보는
// 답과 인스턴스마다의 답, 고르지 않는 묶음, 값만 바꾸기, 바뀐 뒤 지난 프레임.
using namespace rocks;

namespace instance_lod_selection_tests_file {

using render::InstanceGroupLods;
using render::InstanceLodCamera;
using render::InstanceLodRule;
using render::RenderInstanceAdd;
using render::RenderInstanceLod;
using render::RenderInstanceLodSelection;
using render::SceneChangeList;
using render::SceneInstanceLod;
using renderer_test::GroupId;
using renderer_test::GroupLocal;
using renderer_test::GroupUpdate;
using renderer_test::InstanceLodBench;
using renderer_test::LodCameraAt;
using renderer_test::LodGroupValues;
using renderer_test::LodList;
using renderer_test::LodMeshIds;

namespace {

constexpr double Radius = 40.0;

// 화면 크기만 뜻이 있는 목록이다.
struct RuleLods {
    RuleLods(float first, float second, float third) noexcept {
        lods[0].screenSize = first;
        lods[1].screenSize = second;
        lods[2].screenSize = third;
    }

    SceneInstanceLod lods[3];
};

uint32 ChooseAt(const InstanceLodRule& rule, double distance) noexcept {
    return rule.Choose(Radius, distance * distance);
}

} // namespace

// 반지름 40이면 화면 반지름은 20 ÷ 거리다. 문턱의 절반(0.15, 0.05)보다 작아지는 거리는 133.3과
// 400이다.
TEST(InstanceLodRule_PicksTheCoarsestLodThatFits) {
    const RuleLods lods(1.0f, 0.3f, 0.1f);
    const InstanceLodRule rule(LodCameraAt(0.0), lods.lods, 1.0f);
    CHECK(ChooseAt(rule, 133.0) == 0 && ChooseAt(rule, 134.0) == 1);
    CHECK(ChooseAt(rule, 399.0) == 1 && ChooseAt(rule, 401.0) == 2);
    CHECK(rule.Choose(2.0 * Radius, 401.0 * 401.0) == 1);
    // 1 cm보다 가까우면 1 cm로 본다.
    const InstanceLodRule tiny(LodCameraAt(0.0), lods.lods, 1.0f);
    CHECK(tiny.Choose(0.09, 0.0) == 2 && tiny.Choose(0.11, 0.0) == 1);
    CHECK(tiny.Choose(0.09, 0.0) == tiny.Choose(0.09, 1.0));

    // 묶음의 배율과 view의 배율은 문턱에 곱한다.
    const InstanceLodRule doubled(LodCameraAt(0.0), lods.lods, 2.0f);
    CHECK(ChooseAt(doubled, 66.0) == 0 && ChooseAt(doubled, 67.0) == 1);
    InstanceLodCamera camera = LodCameraAt(0.0);
    camera.lodDistanceFactor = 2.0;
    const InstanceLodRule both(camera, lods.lods, 2.0f);
    CHECK(ChooseAt(both, 33.0) == 0 && ChooseAt(both, 34.0) == 1);
    const InstanceLodRule zero(LodCameraAt(0.0), lods.lods, 0.0f);
    CHECK(ChooseAt(zero, 1.0e9) == 0);
}

// 직교 투영은 거리를 보지 않는다. 문턱이 LOD 순으로 줄지 않으면 맞는 것 가운데 가장 거친 것이다.
TEST(InstanceLodRule_OrthographicAndUnorderedSizes) {
    const RuleLods lods(1.0f, 0.3f, 0.1f);
    InstanceLodCamera camera = LodCameraAt(0.0);
    camera.perspective = 0.0;
    camera.screenScale = 0.12 / Radius;
    const InstanceLodRule ortho(camera, lods.lods, 1.0f);
    CHECK(ChooseAt(ortho, 0.0) == 1 && ChooseAt(ortho, 1.0e6) == 1);

    const RuleLods unordered(1.0f, 0.1f, 0.3f);
    const InstanceLodRule skipping(LodCameraAt(0.0), unordered.lods, 1.0f);
    CHECK(ChooseAt(skipping, 133.0) == 0 && ChooseAt(skipping, 134.0) == 2);

    const InstanceLodRule single(LodCameraAt(0.0), Span<const SceneInstanceLod>(lods.lods, 1),
                                 1.0f);
    CHECK(ChooseAt(single, 1.0e6) == 0);
}

// 투영 행렬에서 배율과 원근 여부를 읽는다. 두 축 가운데 큰 배율이다.
TEST(InstanceLodCamera_ReadsTheProjection) {
    Mat4d projection = Mat4d::Identity();
    projection.At(0, 0) = 1.0;
    projection.At(1, 1) = 1.5;
    projection.At(2, 3) = 1.0;
    const InstanceLodCamera camera = InstanceLodCamera::Of(Vec3d(1.0, 2.0, 3.0), projection, 0.5);
    CHECK(camera.screenScale == 0.75 && camera.perspective == 1.0);
    CHECK(camera.lodDistanceFactor == 0.5 && camera.location == Vec3d(1.0, 2.0, 3.0));
    projection.At(2, 3) = 0.0;
    CHECK(InstanceLodCamera::Of(Vec3d(), projection, 1.0).perspective == 0.0);
}

// 같은 자리에 놓은 낱개 정적 메시마다 고른 답과 같다. chunk를 먼저 보는 길이 답을 바꾸지 않는다.
TEST(InstanceLodSelection_MatchesEachInstance) {
    constexpr uint32 SlotCount = 300;
    InstanceLodBench bench;
    REQUIRE(bench.ready);
    const Mat4d groupToWorld = Mat4d::Scale(Vec3d::Splat(2.0)) *
                               Rotator<double>(20.0, 35.0, -15.0).ToQuaternion().ToMatrix() *
                               Mat4d::Translation(Vec3d(1.0e6, -2.0e5, 300.0));
    RandomStream random(20261229);
    const auto between = [&random](double low, double high) noexcept {
        return low + (high - low) * random.NextDouble01();
    };
    GroupUpdate update(bench.allocator, GroupId(0), LodGroupValues(SlotCount));
    Array<RenderInstanceAdd> adds(bench.allocator);
    REQUIRE(adds.TryPushBack(RenderInstanceAdd{GroupId(0), bench.Desc(groupToWorld)}));
    Array<uint32> slots(bench.allocator);
    for (uint32 slot = 0; slot < SlotCount; ++slot) {
        // 빈 자리와 통째로 빈 chunk가 있다.
        if (random.NextUInt32Below(5) == 0 || slot / render::InstanceChunkSlots == 2) {
            continue;
        }

        Vec3d scale;
        scale.x = between(0.2, 3.0) * (random.NextUInt32Below(4) == 0 ? -1.0 : 1.0);
        scale.y = between(0.2, 3.0);
        scale.z = between(0.2, 3.0);
        Vec3d location;
        location.x = between(-3000.0, 3000.0);
        location.y = between(-3000.0, 3000.0);
        location.z = between(-300.0, 300.0);
        const Rotator<double> rotation(between(-90.0, 90.0), between(-180.0, 180.0),
                                       between(-180.0, 180.0));
        const Mat4d local =
            Mat4d::Scale(scale) * rotation.ToQuaternion().ToMatrix() * Mat4d::Translation(location);
        update.Spawn(slot, GroupLocal(local));
        REQUIRE(slots.TryPushBack(slot));
        REQUIRE(adds.TryPushBack(RenderInstanceAdd{
            GroupId(static_cast<uint32>(slots.Size())),
            bench.Desc(local * groupToWorld, render::RenderInstanceKind::StaticMesh)}));
    }

    SceneChangeList changes;
    changes.adds = adds.View();
    changes.instanceGroupUpdates = Span<const render::RenderInstanceGroupUpdate>(&update.View(), 1);
    REQUIRE(bench.Apply(changes) && bench.SendLods(GroupId(0), LodList().View()));
    REQUIRE(bench.scene.SelectsInstanceLods(0));

    const auto at = [](double x, double y, double z) noexcept {
        return LodCameraAt(1.0e6 + x, -2.0e5 + y, 300.0 + z);
    };
    InstanceLodCamera ortho = at(0.0, 0.0, 0.0);
    ortho.perspective = 0.0;
    ortho.screenScale = 0.1 / 80.0;
    InstanceLodCamera halved = at(100.0, -800.0, 0.0);
    halved.lodDistanceFactor = 0.5;
    // 상자 안, 먼 곳, 직교, 다섯 대다. 넷은 그림자의 거리 제한이 보는 view 수라 여기서는 뜻이 없다.
    const InstanceLodCamera cameras[] = {at(0.0, 0.0, 50.0),
                                         at(9000.0, 0.0, 0.0),
                                         ortho,
                                         halved,
                                         at(-5000.0, 5000.0, 200.0),
                                         at(5000.0, 5000.0, 200.0),
                                         at(5000.0, -5000.0, 200.0),
                                         at(-5000.0, -5000.0, 200.0)};
    const Span<const InstanceLodCamera> all(cameras);
    const Span<const InstanceLodCamera> sets[] = {all.Slice(0, 1), all.Slice(1, 1), all.Slice(2, 1),
                                                  all.Slice(3, 1), all.Slice(3, 5)};
    const render::RenderInstanceGroup& group = *bench.scene.InstanceGroup(0);
    uint32 used[3] = {};
    uint32 compared = 0;
    usize mixed = 0;
    for (const Span<const InstanceLodCamera>& set : sets) {
        REQUIRE(bench.Select(set));
        const InstanceGroupLods* const chosen = bench.selection.Find(0);
        REQUIRE(chosen != nullptr);
        mixed += bench.selection.MixedChunkCount();
        uint32 mask = 0;
        for (usize index = 0; index < slots.Size(); ++index) {
            const BoxSphereBounds<double>& alone =
                bench.scene.MeshBounds(static_cast<uint32>(index) + 1);
            CHECK(math::Abs(static_cast<double>(group.Sphere(slots[index]).w) -
                            alone.sphereRadius) < 1.0e-3 * alone.sphereRadius);
            const auto expected = [&](double scale) noexcept {
                uint32 order = 2;
                for (const InstanceLodCamera& camera : set) {
                    const InstanceLodRule rule(camera, bench.scene.InstanceLods().Lods(0), 1.0f);
                    order = math::Min(
                        order, rule.Choose(alone.sphereRadius * scale,
                                           (alone.origin - camera.location).LengthSquared()));
                }

                return order;
            };
            const uint32 order = bench.OrderOf(0, slots[index]);
            REQUIRE(order < 3);
            mask |= 1u << order;
            // 문턱에 붙은 인스턴스는 float로 담은 구의 오차로 갈릴 수 있다.
            if (expected(0.999) == expected(1.001)) {
                CHECK(order == expected(1.0));
                ++compared;
            }

            ++used[order];
        }

        CHECK(chosen->lodMask == mask);
    }

    CHECK(used[0] > 0 && used[1] > 0 && used[2] > 0 && mixed > 0);
    CHECK(compared > slots.Size() * 5 * 9 / 10);
}

// 축마다 배율이 다르고 회전도 있는 인스턴스가 LOD를 바꾸는 거리다. 반지름은 낱개 정적 메시와 같은
// 식(min(R × 최대 열 길이, |새 extent|))을 손으로 셈한 값이다. 메시는 extent가 (10, 20, 30)이고 R이
// 40이다. 묶음은 배율 2에 Yaw 45도다. R에 가장 큰 배율을 곱한 값(104, 160, 104, 104)을 쓰면 더 먼
// 거리에서 바뀐다.
TEST(InstanceLodSelection_SwitchesWhereTurnedMeshesDo) {
    struct Case {
        Vec3d scale;
        // 묶음의 회전을 되돌리는가다.
        bool isUpright = false;
        double radius = 0.0;
    };
    const Case cases[] = {
        // 열 길이의 제곱이 (1 + 1.3²) ÷ 2, 같은 값, 1.1²이다. |extent|는 97.7이라 자르지 않는다.
        {Vec3d(1.0, 1.3, 1.1), false, 80.0 * math::Sqrt(1.345)},
        // extent는 (40 ÷ √2, 40 ÷ √2, 30) × 2이고 구를 자른다.
        {Vec3d(2.0, 1.0, 1.0), false, 100.0},
        // 뒤집혀도 같다.
        {Vec3d(-1.0, 1.3, 1.1), false, 80.0 * math::Sqrt(1.345)},
        // 회전이 없으면 extent는 (10, 26, 33) × 2다.
        {Vec3d(1.0, 1.3, 1.1), true, 2.0 * math::Sqrt(1865.0)}};
    constexpr uint32 CaseCount = sizeof(cases) / sizeof(cases[0]);
    InstanceLodBench bench;
    REQUIRE(bench.ready);
    const Mat4d turn = Rotator<double>(0.0, 45.0, 0.0).ToQuaternion().ToMatrix();
    const Mat4d turnBack = Rotator<double>(0.0, -45.0, 0.0).ToQuaternion().ToMatrix();
    const Mat4d groupToWorld =
        Mat4d::Scale(Vec3d::Splat(2.0)) * turn * Mat4d::Translation(Vec3d(500.0, 0.0, 0.0));
    GroupUpdate update(bench.allocator, GroupId(0), LodGroupValues(CaseCount));
    Vec3d centers[CaseCount];
    for (uint32 slot = 0; slot < CaseCount; ++slot) {
        const Mat4d scale = Mat4d::Scale(cases[slot].scale);
        const Mat4d local = (cases[slot].isUpright ? scale * turnBack : scale) *
                            Mat4d::Translation(Vec3d(0.0, 400.0 * slot, 0.0));
        update.Spawn(slot, GroupLocal(local));
        // 메시 경계의 중심이다.
        centers[slot] = (local * groupToWorld).TransformPoint(Vec3d(1.0, 2.0, 3.0));
    }

    REQUIRE(bench.Add(GroupId(0), groupToWorld, update.View()));
    REQUIRE(bench.SendLods(GroupId(0), LodList().View()));
    const auto orderAt = [&](uint32 slot, double distance) noexcept {
        const Vec3d& center = centers[slot];
        return bench.SelectFrom(center.x - distance, center.y, center.z) ? bench.OrderOf(0, slot)
                                                                         : 99u;
    };
    for (uint32 slot = 0; slot < CaseCount; ++slot) {
        const double second = cases[slot].radius / 0.3;
        const double third = cases[slot].radius / 0.1;
        CHECK(orderAt(slot, second * 0.999) == 0 && orderAt(slot, second * 1.001) == 1);
        CHECK(orderAt(slot, third * 0.999) == 1 && orderAt(slot, third * 1.001) == 2);
    }
}

// 자리 순서가 공간 순서면 경계에 걸친 chunk만 자리마다 고른다. chunk 안이 모두 같으면 해시도 같다.
TEST(InstanceLodSelection_LooksIntoFewChunks) {
    InstanceLodBench bench;
    REQUIRE(bench.ready);
    const render::RenderInstanceGroupUpdate line =
        renderer_test::AllSlots(GroupId(0), LodGroupValues(1024),
                                renderer_test::MakeLinePayload(bench.allocator, 1024, 2.0));
    REQUIRE(bench.Add(GroupId(0), Mat4d::Identity(), line));
    REQUIRE(bench.SendLods(GroupId(0), LodList().View()));
    REQUIRE(bench.SelectFrom(0.0));
    CHECK(bench.selection.MixedChunkCount() >= 1 && bench.selection.MixedChunkCount() <= 4);
    CHECK(bench.OrderOf(0, 0) == 0 && bench.OrderOf(0, 100) == 1 && bench.OrderOf(0, 1023) == 2);
    REQUIRE(bench.selection.Find(0)->lodMask == 7);

    const uint64 hash = bench.selection.Find(0)->hash;
    REQUIRE(bench.SelectFrom(0.01));
    CHECK(bench.selection.Find(0)->hash == hash);
    REQUIRE(bench.SelectFrom(300.0));
    CHECK(bench.selection.Find(0)->hash != hash);
}

// 목록이 없거나, 첫 LOD가 행의 메시가 아니거나, 하나뿐이거나, 고정이거나, 섹션을 숨긴 묶음은 고르지
// 않는다. 카메라가 없으면 아무것도 고르지 않는다.
TEST(InstanceLodSelection_LeavesOtherGroupsAlone) {
    InstanceLodBench bench;
    REQUIRE(bench.ready && bench.Fill());
    REQUIRE(bench.SelectFrom(-50.0) && bench.selection.Groups().Size() == 1);
    CHECK(bench.selection.Find(1) == nullptr && bench.selection.Find(7) == nullptr);
    REQUIRE(bench.Select({}) && bench.selection.Groups().IsEmpty());

    const LodList list;
    REQUIRE(bench.SendLods(GroupId(0), list.View().Slice(1, 2)) && bench.SelectFrom(-50.0));
    CHECK(!bench.scene.SelectsInstanceLods(0) && bench.selection.Groups().IsEmpty());
    CHECK(bench.scene.DrawLodCount(0) == 1);
    REQUIRE(bench.SendLods(GroupId(0), list.View().Slice(0, 1)) && bench.SelectFrom(-50.0));
    CHECK(bench.selection.Groups().IsEmpty());
    REQUIRE(bench.SendLods(GroupId(0), {}) && bench.SelectFrom(-50.0));
    CHECK(bench.selection.Groups().IsEmpty());
    REQUIRE(bench.SendLods(GroupId(0), list.View()) && bench.SelectFrom(-50.0));
    CHECK(bench.selection.Groups().Size() == 1);

    const uint8 hidden[] = {render::RenderSectionHidden};
    const uint8 shown[] = {0};
    const auto setStates = [&bench](Span<const uint8> states) noexcept {
        const render::RenderInstanceSectionStates update{GroupId(0), states};
        SceneChangeList changes;
        changes.sectionStateUpdates = Span<const render::RenderInstanceSectionStates>(&update, 1);
        return bench.Apply(changes);
    };
    REQUIRE(setStates(hidden) && bench.SelectFrom(-50.0));
    CHECK(bench.selection.Groups().IsEmpty());
    REQUIRE(setStates(shown) && bench.SelectFrom(-50.0));
    CHECK(bench.selection.Groups().Size() == 1);
}

// 값만 다시 보내 고르는 방식을 바꾼다. Group은 묶음의 경계 하나로 모든 자리를 고른다.
TEST(InstanceLodSelection_FollowsTheGroupValues) {
    InstanceLodBench bench;
    REQUIRE(bench.ready && bench.Fill());
    const auto setValues = [&bench](RenderInstanceLodSelection selection, float scale) noexcept {
        render::RenderInstanceGroupValues values = LodGroupValues(70, selection);
        values.lodScreenScale = scale;
        GroupUpdate update(bench.allocator, GroupId(0), values);
        return bench.ApplyUpdate(update.View());
    };
    REQUIRE(bench.SelectFrom(-50.0));
    CHECK(bench.OrderOf(0, 0) == 0 && bench.OrderOf(0, 2) == 0);
    CHECK(bench.OrderOf(0, 3) == 1 && bench.OrderOf(0, 69) == 2);

    REQUIRE(setValues(RenderInstanceLodSelection::Fixed, 1.0f) && bench.SelectFrom(-50.0));
    CHECK(bench.selection.Groups().IsEmpty());
    REQUIRE(setValues(RenderInstanceLodSelection::Instance, 1.0f) && bench.SelectFrom(-50.0));
    CHECK(bench.OrderOf(0, 3) == 1 && bench.OrderOf(0, 69) == 2);
    // 배율 0이면 늘 첫 LOD다.
    REQUIRE(setValues(RenderInstanceLodSelection::Instance, 0.0f) && bench.SelectFrom(-50.0));
    CHECK(bench.selection.Find(0)->lodMask == 1);

    REQUIRE(setValues(RenderInstanceLodSelection::Group, 1.0f) && bench.SelectFrom(-50.0));
    CHECK(bench.selection.Find(0)->lodMask == 1 && bench.selection.MixedChunkCount() == 0);
    const double reach = bench.scene.MeshBounds(0).sphereRadius;
    REQUIRE(bench.SelectFrom(-reach / 0.3 * 1.5) && bench.OrderOf(0, 0) == 1);
    CHECK(bench.selection.Find(0)->lodMask == 2 && bench.OrderOf(0, 69) == 1);
    REQUIRE(bench.SelectFrom(-reach / 0.1 * 1.5));
    CHECK(bench.selection.Find(0)->lodMask == 4);
}

// LOD가 그대로인 프레임이 16번 지나야 정적으로 본다. 카메라 집합이 바뀌어도 방금 바뀐 것이다.
TEST(InstanceLodSelection_SettlesAfterEnoughFrames) {
    InstanceLodBench bench;
    REQUIRE(bench.ready && bench.Fill() && bench.SelectFrom(-50.0));
    const auto isSettled = [&bench]() noexcept {
        const InstanceGroupLods* const group = bench.selection.Find(0);
        return group != nullptr && bench.selection.IsSettled(*group);
    };
    const auto advance = [&bench](uint64 frames, double x) noexcept {
        bool done = true;
        for (uint64 index = 0; index < frames && done; ++index) {
            done = bench.Apply(SceneChangeList{}) && bench.SelectFrom(x);
        }

        return done;
    };
    CHECK(!isSettled());
    REQUIRE(advance(render::InstanceLodSettleFrames - 1, -50.0));
    CHECK(!isSettled());
    REQUIRE(advance(1, -50.0));
    CHECK(isSettled());
    // LOD를 바꾸지 않는 움직임은 세지 않는다.
    REQUIRE(advance(1, -50.5));
    CHECK(isSettled());
    REQUIRE(advance(1, -500.0));
    CHECK(!isSettled());
    REQUIRE(advance(render::InstanceLodSettleFrames, -500.0));
    CHECK(isSettled());

    const InstanceLodCamera camera = LodCameraAt(-500.0);
    REQUIRE(bench.Select(Span<const InstanceLodCamera>(&camera, 1), 2));
    CHECK(!isSettled());
}

} // namespace instance_lod_selection_tests_file
