#include "InstanceGroupBench.h"
#include "RadiaTestScene.h"
#include "RendererTestInstances.h"

#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/MatrixFactory.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>
#include <RenderData/RenderMeshCards.h>
#include <Renderer/RadiaScene.h>
#include <Renderer/RenderInstanceGroup.h>
#include <Renderer/SceneInstance.h>
#include <TestSupport/Test.h>

// 인스턴스 묶음의 Radia 카드 시험이다(Docs/Design/Renderer 55.5절 RSI3b). 인스턴스마다 카드
// 묶음 하나이고, 같은 곳에 낱개로 놓은 메시와 같은 카드를 갖는다.
using namespace rocks;
using namespace rocks::render;

namespace radia_instance_tests_file {

using renderer_test::GroupAddOf;
using renderer_test::GroupChanges;
using renderer_test::GroupId;
using renderer_test::GroupLocal;
using renderer_test::GroupLocalAt;
using renderer_test::GroupUpdate;
using renderer_test::GroupValues;
using renderer_test::InstanceAddOf;
using renderer_test::InstanceId;
using renderer_test::PlainInstanceFlags;
using renderer_test::RadiaBench;
using renderer_test::TranslationOf;

template <typename Vector>
bool AreNear(const Vector& left, const Vector& right, double tolerance) noexcept {
    const Vector difference = left - right;
    return math::Abs(static_cast<double>(difference.x)) <= tolerance &&
           math::Abs(static_cast<double>(difference.y)) <= tolerance &&
           math::Abs(static_cast<double>(difference.z)) <= tolerance;
}

// 두 인스턴스의 카드가 같은가다(번호는 보지 않는다).
bool HasSameCards(RadiaBench& left, uint32 leftIndex, RadiaBench& right,
                  uint32 rightIndex) noexcept {
    const RadiaMeshCards& a = left.radia.MeshCards(leftIndex);
    const RadiaMeshCards& b = right.radia.MeshCards(rightIndex);
    if (a.meshIndex != b.meshIndex || a.mirrored != b.mirrored || a.cardCount != b.cardCount ||
        a.emissive != b.emissive || !AreNear(a.origin, b.origin, 1.0e-3) ||
        !AreNear(a.scale, b.scale, 1.0e-4)) {
        return false;
    }

    for (uint32 axis = 0; axis < 3; ++axis) {
        if (!AreNear(a.axes[axis], b.axes[axis], 1.0e-5)) {
            return false;
        }
    }

    for (uint32 number = 0; number < a.cardCount; ++number) {
        const RadiaCard& cardA = left.radia.Card(a.firstCard + number);
        const RadiaCard& cardB = right.radia.Card(b.firstCard + number);
        if (cardA.sourceCard != cardB.sourceCard || cardA.direction != cardB.direction ||
            !AreNear(cardA.origin, cardB.origin, 1.0e-2) ||
            !AreNear(cardA.halfExtent, cardB.halfExtent, 1.0e-2) ||
            !AreNear(cardA.axisX, cardB.axisX, 1.0e-4) ||
            !AreNear(cardA.axisZ, cardB.axisZ, 1.0e-4) ||
            left.radia.SurfaceCache().BaseLevel(a.firstCard + number) !=
                right.radia.SurfaceCache().BaseLevel(b.firstCard + number)) {
            return false;
        }
    }

    return true;
}

// 모든 인스턴스를 같은 행렬의 낱개로 놓은 새 장면과 견준다. 두 장면 모두 Settle한 뒤다.
bool MatchesSingles(RadiaBench& bench) noexcept {
    Array<RenderInstanceAdd> adds(bench.allocator);
    Array<SceneInstance> instances(bench.allocator);
    for (uint32 row = 0; row < bench.scene.RowCount(); ++row) {
        const RenderInstanceGroup* group =
            bench.scene.IsRowAlive(row) ? bench.scene.InstanceGroup(row) : nullptr;
        for (uint32 slot = 0; group != nullptr && slot < group->SlotCount(); ++slot) {
            if (!group->IsOccupied(slot)) {
                if (bench.radia.MeshCardsOf(row, slot) != NoRadiaMeshCards) {
                    return false;
                }

                continue;
            }

            const SceneInstance instance{row, slot};
            GroupUpdate::Push(adds, InstanceAddOf(static_cast<uint32>(adds.Size()),
                                                  SceneInstanceToWorld(bench.scene, instance)));
            GroupUpdate::Push(instances, instance);
        }
    }

    RadiaBench singles;
    if (!singles.ready || !singles.Add(adds.View()) || !singles.Settle() ||
        singles.radia.CandidateCount() != bench.radia.CandidateCount() ||
        singles.radia.PlacedCount() != bench.radia.PlacedCount()) {
        return false;
    }

    for (uint32 index = 0; index < instances.Size(); ++index) {
        const uint32 placed = bench.radia.MeshCardsOf(instances[index].row, instances[index].slot);
        const uint32 expected = singles.radia.MeshCardsOf(index);
        if ((placed == NoRadiaMeshCards) != (expected == NoRadiaMeshCards)) {
            return false;
        }

        if (placed != NoRadiaMeshCards &&
            (!(bench.radia.MeshCards(placed).instance == instances[index]) ||
             !HasSameCards(bench, placed, singles, expected))) {
            return false;
        }
    }

    return true;
}

// 이번에 찍는 페이지가 모두 instance의 카드인가다.
bool CapturesOnly(RadiaBench& bench, const SceneInstance& instance) noexcept {
    for (const RadiaCapture& capture : bench.radia.SurfaceCache().Captures()) {
        const RadiaCard& card = bench.radia.Card(capture.card);
        if (!(bench.radia.MeshCards(card.meshCards).instance == instance)) {
            return false;
        }
    }

    return !bench.radia.SurfaceCache().Captures().IsEmpty();
}

// 자리 count개가 X로 300 cm 간격인 묶음이다. customDataCount개의 값은 0이다.
bool AddLine(RadiaBench& bench, uint32 count, uint32 customDataCount = 0) noexcept {
    const float zeros[4] = {};
    GroupUpdate update(bench.allocator, GroupId(0), GroupValues(count, customDataCount));
    for (uint32 slot = 0; slot < count; ++slot) {
        update.Spawn(slot, GroupLocalAt(300.0 * slot, 0.0, 0.0));
        if (customDataCount != 0) {
            update.Custom(slot, Span<const float>(zeros, customDataCount));
        }
    }

    const RenderInstanceAdd add = GroupAddOf(0, TranslationOf(0.0));
    return bench.Apply(GroupChanges(update.View(), &add)) && bench.Settle();
}

// 회전, 거울상, 비균일 배율, 너무 작은 인스턴스, 기울어진 변환, 빈 자리가 섞인 묶음이다. 인스턴스의
// 축은 GPU Scene에 올릴 때 직각이 되므로(InstanceWorldMatrix) 기울어진 자리도 카드를 갖는다.
TEST(RadiaInstances_MatchSingleMeshes) {
    RadiaBench bench;
    REQUIRE(bench.ready);
    const Quatd turn = Quatd::FromUnitAxisAngle(Vec3d(0.6, 0.0, 0.8), 0.7);
    GroupUpdate update(bench.allocator, GroupId(0), GroupValues(7));
    update.Spawn(0, GroupLocalAt(0.0, 0.0, 0.0));
    update.Spawn(1, GroupLocal(Mat4d::Scale(Vec3d(3.0, 1.0, 2.0)) * MakeRotation(turn) *
                               Mat4d::Translation(Vec3d(500.0, 0.0, 0.0))));
    update.Spawn(2, GroupLocal(Mat4d::Scale(Vec3d(-1.0, 1.0, 1.0)) *
                               Mat4d::Translation(Vec3d(0.0, 600.0, 0.0))));
    update.Spawn(4, GroupLocal(Mat4d::Scale(Vec3d::Splat(0.001))));
    update.Spawn(5, GroupLocal(MakeRotation(turn) * Mat4d::Scale(Vec3d(1.0, 3.0, 1.0)) *
                               Mat4d::Translation(Vec3d(0.0, 0.0, 900.0))));
    update.Spawn(6, GroupLocalAt(-700.0, 10.0, 20.0));
    // 부모는 직각을 지키는 배율이다.
    const Mat4d root = Mat4d::Scale(Vec3d::Splat(1.5)) * MakeRotation(turn) *
                       Mat4d::Translation(Vec3d(300.0, 200.0, -300.0));
    const RenderInstanceAdd add = GroupAddOf(0, root);
    REQUIRE(bench.Apply(GroupChanges(update.View(), &add)) && bench.Settle());
    CHECK(bench.radia.CandidateCount() == 5 && bench.radia.PlacedCount() == 5);
    CHECK(bench.radia.MeshCardsOf(0, 5) != NoRadiaMeshCards);
    CHECK(bench.radia.MeshCardsOf(0, 4) == NoRadiaMeshCards);
    CHECK(MatchesSingles(bench));

    // 묶음이 움직이면 모든 카드가 따라가고, 놓은 카드의 번호는 그대로다.
    const uint32 kept = bench.radia.MeshCardsOf(0, 6);
    REQUIRE(bench.Move(0, root * TranslationOf(0.0, 40.0)) && bench.Settle());
    CHECK(bench.radia.MeshCardsOf(0, 6) == kept);
    CHECK(MatchesSingles(bench));
}

// view에서 먼 chunk의 인스턴스는 후보로만 남고, 가까워지면 놓는다.
TEST(RadiaInstances_DistanceDecidesPerInstance) {
    constexpr double Far = 1.0e6;
    RadiaBench bench;
    REQUIRE(bench.ready);
    GroupUpdate update(bench.allocator, GroupId(0), GroupValues(68));
    for (uint32 slot = 0; slot < 4; ++slot) {
        update.Spawn(slot, GroupLocalAt(200.0 * slot, 0.0, 0.0));
        update.Spawn(64 + slot, GroupLocalAt(Far + 200.0 * slot, 0.0, 0.0));
    }

    // 가까운 chunk 안의 먼 인스턴스다.
    update.Spawn(4, GroupLocalAt(0.0, -Far, 0.0));
    const RenderInstanceAdd add = GroupAddOf(0, TranslationOf(0.0));
    REQUIRE(bench.Apply(GroupChanges(update.View(), &add)) && bench.Settle());
    CHECK(bench.radia.CandidateCount() == 9 && bench.radia.PlacedCount() == 4);
    CHECK(bench.radia.MeshCardsOf(0, 3) != NoRadiaMeshCards &&
          bench.radia.MeshCardsOf(0, 4) == NoRadiaMeshCards &&
          bench.radia.MeshCardsOf(0, 64) == NoRadiaMeshCards);
    CHECK(MatchesSingles(bench));

    // view가 먼 chunk로 옮기면 바뀐다(장면은 그대로다).
    bench.view.origin = Vec3d(Far, 0.0, 0.0);
    REQUIRE(bench.Settle());
    CHECK(bench.radia.CandidateCount() == 9 && bench.radia.PlacedCount() == 4);
    for (uint32 slot = 0; slot < 4; ++slot) {
        CHECK(bench.radia.MeshCardsOf(0, slot) == NoRadiaMeshCards &&
              bench.radia.MeshCardsOf(0, 64 + slot) != NoRadiaMeshCards);
    }

    // 묶음 전체가 멀면 아무것도 놓지 않는다.
    bench.view.origin = Vec3d(0.0, 0.0, Far);
    REQUIRE(bench.Settle());
    CHECK(bench.radia.PlacedCount() == 0 && bench.radia.CandidateCount() == 9);
}

// 머티리얼 입력이 바뀐 인스턴스의 카드만 다시 찍는다.
TEST(RadiaInstances_RecaptureTheChangedInstance) {
    RadiaBench bench;
    REQUIRE(bench.ready && AddLine(bench, 3, 1));
    REQUIRE(bench.radia.PlacedCount() == 3);
    const uint32 placed = bench.radia.MeshCardsOf(0, 1);

    // custom data다.
    const float value = 0.5f;
    GroupUpdate custom(bench.allocator, GroupId(0), GroupValues(3, 1));
    custom.Custom(1, Span<const float>(&value, 1));
    REQUIRE(bench.Apply(GroupChanges(custom.View())));
    CHECK(CapturesOnly(bench, SceneInstance{0, 1}));
    CHECK(bench.radia.MeshCardsOf(0, 1) == placed);
    REQUIRE(bench.Settle());

    // 움직이기만 하면 다시 찍지 않는다.
    GroupUpdate move(bench.allocator, GroupId(0), GroupValues(3, 1));
    move.Place(1, GroupLocalAt(300.5, 0.0, 0.0));
    REQUIRE(bench.Apply(GroupChanges(move.View())));
    CHECK(bench.radia.SurfaceCache().Captures().IsEmpty() &&
          bench.radia.MeshCardsOf(0, 1) == placed);
    REQUIRE(bench.Settle());

    // 같은 곳에 새 인스턴스가 들어왔다(random은 같고 세대만 다르다).
    GroupUpdate spawn(bench.allocator, GroupId(0), GroupValues(3, 1));
    spawn.Spawn(2, GroupLocalAt(600.0, 0.0, 0.0), 0.0f, 2);
    REQUIRE(bench.Apply(GroupChanges(spawn.View())));
    CHECK(CapturesOnly(bench, SceneInstance{0, 2}));
    REQUIRE(bench.Settle());
    CHECK(MatchesSingles(bench));
}

// 비운 자리의 카드만 놓고, 다시 찬 자리에 새로 놓는다. 행을 지우면 모두 없어진다.
TEST(RadiaInstances_FollowTheSlotsAndTheRow) {
    RadiaBench bench;
    REQUIRE(bench.ready && AddLine(bench, 4));
    const uint32 kept = bench.radia.MeshCardsOf(0, 3);
    GroupUpdate empty(bench.allocator, GroupId(0), GroupValues(4));
    GroupUpdate::Push(empty.emptied, 0u);
    REQUIRE(bench.Apply(GroupChanges(empty.View())));
    CHECK(bench.radia.CandidateCount() == 3 && bench.radia.PlacedCount() == 3);
    CHECK(bench.radia.MeshCardsOf(0, 0) == NoRadiaMeshCards &&
          bench.radia.MeshCardsOf(0, 3) == kept);
    CHECK(MatchesSingles(bench));

    // 자리를 늘리며 다시 채운다.
    GroupUpdate grow(bench.allocator, GroupId(0), GroupValues(70));
    grow.Spawn(0, GroupLocalAt(0.0, 400.0, 0.0), 0.0f, 2);
    grow.Spawn(69, GroupLocalAt(0.0, 800.0, 0.0));
    REQUIRE(bench.Apply(GroupChanges(grow.View())) && bench.Settle());
    CHECK(bench.radia.PlacedCount() == 5 && bench.radia.MeshCardsOf(0, 3) == kept);
    CHECK(MatchesSingles(bench));

    // 간접 조명에서 뺐다가 되돌리면 모든 자리가 돌아온다.
    REQUIRE(bench.SetFlags(0, PlainInstanceFlags | RenderInstanceNoDynamicIndirect));
    CHECK(bench.radia.CandidateCount() == 0 && bench.radia.PlacedCount() == 0);
    REQUIRE(bench.SetFlags(0, PlainInstanceFlags) && bench.Settle());
    CHECK(bench.radia.PlacedCount() == 5 && MatchesSingles(bench));

    // 같은 적용에 행을 지우고 다시 쓴다.
    const RenderInstanceId removed = InstanceId(0);
    const RenderInstanceAdd add = GroupAddOf(0, TranslationOf(100.0), PlainInstanceFlags, 2);
    GroupUpdate reuse(bench.allocator, InstanceId(0, 2), GroupValues(2));
    reuse.Spawn(1, GroupLocalAt(0.0, 0.0, 0.0));
    SceneChangeList changes = GroupChanges(reuse.View(), &add);
    changes.removes = Span<const RenderInstanceId>(&removed, 1);
    REQUIRE(bench.Apply(changes) && bench.Settle());
    CHECK(bench.radia.CandidateCount() == 1 && MatchesSingles(bench));

    const RenderInstanceId last = InstanceId(0, 2);
    SceneChangeList removal;
    removal.removes = Span<const RenderInstanceId>(&last, 1);
    REQUIRE(bench.Apply(removal));
    CHECK(bench.radia.CandidateCount() == 0 && bench.radia.PlacedCount() == 0);
}

} // namespace radia_instance_tests_file
