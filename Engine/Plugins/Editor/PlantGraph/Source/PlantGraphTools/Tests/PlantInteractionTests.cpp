// Object Interaction 계산의 시험이다(Docs/Design/Foliage 16.9절, 16.11절): 비켜 가기와 자르기.
#include "PlantGrowingTestSupport.h"
#include "PlantNodeTestSupport.h"

#include <Base/InitializerList.h>
#include <PlantGraph/Nodes/PlantInteractionSettings.generated.h>
#include <PlantGraphTools/Edits/PlantInteraction.h>

namespace rocks::test::plant_interaction_file {

namespace {

using namespace rocks::plant;
using namespace plant_skeleton;
using plant_growing::IsSamePlant;
using plant_growing::KeepsRules;
using plant_growing::NearlyEqual;

// 한 변이 100 cm이고 가운데가 원점인 상자다. 앞면은 바깥이다.
struct BoxShape {
    // turn은 메시 안에서 상자를 돌린다. 면이 메시의 축과 나란하지 않게 할 때 쓴다.
    explicit BoxShape(const Quat& turn = Quat()) noexcept : turn(turn), mesh(TestAllocator()) {
        Vec3 corners[8];
        for (uint32 at = 0; at < 8; ++at) {
            corners[at] = Vec3((at & 1) != 0 ? 50.0f : -50.0f, (at & 2) != 0 ? 50.0f : -50.0f,
                               (at & 4) != 0 ? 50.0f : -50.0f);
            corners[at] = turn.RotateVector(corners[at]);
        }

        constexpr uint32 Sides[6][4] = {{0, 2, 3, 1}, {4, 5, 7, 6}, {0, 1, 5, 4},
                                        {2, 6, 7, 3}, {0, 4, 6, 2}, {1, 3, 7, 5}};
        Array<uint32> indices(TestAllocator());
        for (const auto& side : Sides) {
            // 앞면이 Cross(c - a, b - a) 쪽이라 바깥에서 보아 시계 방향으로 넣는다.
            const Vec3 facing =
                Cross(corners[side[2]] - corners[side[0]], corners[side[1]] - corners[side[0]]);
            const bool isOutward = Dot(facing, corners[side[0]]) > 0.0f;
            const uint32 second = isOutward ? side[1] : side[2];
            const uint32 third = isOutward ? side[2] : side[1];
            const uint32 triangles[] = {side[0],
                                        second,
                                        third,
                                        side[0],
                                        isOutward ? side[2] : side[3],
                                        isOutward ? side[3] : side[2]};
            CHECK(indices.TryAppend(Span<const uint32>(triangles)));
        }

        CHECK(mesh.Build(Span<const Vec3>(corners), indices.View()));
        for (uint32 triangle = 0; triangle < mesh.Tree().TriangleCount(); ++triangle) {
            CHECK(Dot(mesh.FacingOf(triangle),
                      Vec3d(mesh.Positions()[mesh.Indices()[triangle * 3]])) > 0.0);
        }
    }

    PlantCollider At(const Vec3d& place, PlantColliderMode mode) const noexcept {
        PlantCollider collider;
        collider.mesh = &mesh;
        collider.placement.translation = place;
        collider.mode = mode;
        return collider;
    }

    // 월드의 점이 놓은 상자의 안인지다.
    bool Holds(const PlantCollider& collider, const Vec3& place) const noexcept {
        auto local = collider.placement.TryInverseTransformPoint(Vec3d(place));
        CHECK(local);
        const Vec3 inside = turn.UnrotateVector(Vec3(local.Value()));
        return math::Abs(inside.x) < 50.0f && math::Abs(inside.y) < 50.0f &&
               math::Abs(inside.z) < 50.0f;
    }

    Quat turn;
    PlantMesh mesh;
};

// 점들을 잇는 줄기 하나다.
void BuildStem(Span<const Vec3> places, PlantSkeleton& skeleton) noexcept {
    Array<uint32> points(TestAllocator());
    float length = 0.0f;
    for (usize at = 0; at < places.Size(); ++at) {
        length += at == 0 ? 0.0f : (places[at] - places[at - 1]).Length();
        CHECK(points.TryPushBack(AddPoint(skeleton, places[at], 1.0f, length)));
    }

    AddBranch(skeleton, 1, 0, 1, 1, points.View());
}

bool Interact(const PlantCollider& collider, PlantSkeleton& skeleton) noexcept {
    const bool isDone =
        InteractWithColliders(Span<const PlantCollider>(&collider, 1), skeleton).IsOk();
    return isDone && KeepsRules(skeleton);
}

// 성장 자료가 없는 뼈대의 비교다.
bool IsSameShape(const PlantSkeleton& a, const PlantSkeleton& b) noexcept {
    bool isSame = a.points.Size() == b.points.Size() && a.branches.Size() == b.branches.Size() &&
                  a.branchPoints.Size() == b.branchPoints.Size();
    for (usize at = 0; isSame && at < a.points.Size(); ++at) {
        isSame = a.points[at] == b.points[at];
    }

    return isSame;
}

const PlantBranch* FindBranch(const PlantSkeleton& skeleton, uint32 number) noexcept {
    for (const PlantBranch& branch : skeleton.branches) {
        if (branch.number == number) {
            return &branch;
        }
    }

    return nullptr;
}

} // namespace

// 상자 안만 남긴다. 나가는 자리에서 자르고 그 뒤에 붙은 가지를 뺀다.
TEST(PlantInteraction_TrimOutsideCutsWhereBranchesLeave) {
    BoxShape box;
    PlantSkeleton skeleton(TestAllocator());
    BuildSmallPlant(skeleton);
    // 상자는 높이 −25에서 175, x와 y는 −70에서 70이다.
    PlantCollider collider = box.At(Vec3d(0.0, 0.0, 75.0), PlantColliderMode::TrimOutside);
    collider.placement.scale = Vec3d(1.4, 1.4, 2.0);
    REQUIRE(Interact(collider, skeleton));
    const PlantBranch* const trunk = FindBranch(skeleton, 1);
    const PlantBranch* const low = FindBranch(skeleton, 2);
    REQUIRE(trunk != nullptr && low != nullptr);
    const Span<const uint32> trunkPoints = skeleton.PointsOf(*trunk);
    REQUIRE(trunkPoints.Size() == 3);
    const PlantPoint& top = skeleton.points[trunkPoints[2]];
    CHECK(NearlyEqual(top.position, Vec3(0.0f, 0.0f, 175.0f), 0.001f));
    CHECK(NearlyEqual(top.lengthFromRoot, 175.0f, 0.001f));
    const Span<const uint32> lowPoints = skeleton.PointsOf(*low);
    REQUIRE(lowPoints.Size() == 3);
    CHECK(NearlyEqual(skeleton.points[lowPoints[2]].position, Vec3(70.0f, 0.0f, 100.0f), 0.001f));
    // 높이 200에 붙은 가지는 없어지고, 상자 안의 잔가지는 그대로다.
    CHECK(FindBranch(skeleton, 3) == nullptr && FindBranch(skeleton, 4) != nullptr);
}

// 상자로 들어가는 자리에서 자른다. 마디 하나가 상자를 지나쳐도 놓치지 않는다.
TEST(PlantInteraction_TrimInsideCutsWhereBranchesEnter) {
    BoxShape box;
    PlantSkeleton skeleton(TestAllocator());
    const Vec3 places[] = {Vec3(), Vec3(0.0f, 0.0f, 100.0f), Vec3(0.0f, 0.0f, 500.0f)};
    BuildStem(places, skeleton);
    REQUIRE(Interact(box.At(Vec3d(0.0, 0.0, 300.0), PlantColliderMode::TrimInside), skeleton));
    REQUIRE(skeleton.points.Size() == 3);
    CHECK(NearlyEqual(skeleton.points[2].position, Vec3(0.0f, 0.0f, 250.0f), 0.001f));
    CHECK(NearlyEqual(skeleton.points[2].lengthFromRoot, 250.0f, 0.001f));
}

// 들어가는 것과 나가는 것 가운데 방식이 보는 쪽만 자른다. 한 마디 안의 둘째 만남도 본다.
TEST(PlantInteraction_TrimLooksAtEveryCrossingOfASegment) {
    BoxShape box;
    PlantSkeleton skeleton(TestAllocator());
    const Vec3 places[] = {Vec3(), Vec3(0.0f, 0.0f, 500.0f)};
    BuildStem(places, skeleton);
    REQUIRE(Interact(box.At(Vec3d(0.0, 0.0, 300.0), PlantColliderMode::TrimOutside), skeleton));
    REQUIRE(skeleton.points.Size() == 2);
    CHECK(NearlyEqual(skeleton.points[1].position, Vec3(0.0f, 0.0f, 350.0f), 0.001f));

    // 안에서 시작하면 들어가는 자리가 없다.
    PlantSkeleton inside(TestAllocator());
    PlantSkeleton same(TestAllocator());
    BuildStem(places, inside);
    REQUIRE(same.CopyFrom(inside));
    REQUIRE(Interact(box.At(Vec3d(), PlantColliderMode::TrimInside), inside));
    CHECK(IsSameShape(inside, same));
    // 한 번도 닿지 않은 것은 남는다.
    REQUIRE(Interact(box.At(Vec3d(1000.0, 0.0, 0.0), PlantColliderMode::TrimOutside), inside));
    CHECK(IsSameShape(inside, same));
}

// 좌우를 뒤집은 배율에서도 안과 밖이 바뀌지 않는다.
TEST(PlantInteraction_MirroredCollidersKeepTheirInside) {
    BoxShape box;
    PlantSkeleton skeleton(TestAllocator());
    const Vec3 places[] = {Vec3(), Vec3(0.0f, 0.0f, 500.0f)};
    BuildStem(places, skeleton);
    PlantCollider collider = box.At(Vec3d(0.0, 0.0, 300.0), PlantColliderMode::TrimInside);
    collider.placement.scale = Vec3d(-1.0, 1.0, 1.0);
    REQUIRE(Interact(collider, skeleton));
    CHECK(NearlyEqual(skeleton.points[1].position, Vec3(0.0f, 0.0f, 250.0f), 0.001f));
}

// 가지의 첫 점에서 바로 잘리면 그 가지만 빠지고 부모는 그대로다.
TEST(PlantInteraction_BranchCutAtItsBaseLeavesTheParent) {
    BoxShape box;
    PlantSkeleton skeleton(TestAllocator());
    BuildSmallPlant(skeleton);
    // 상자의 옆면이 줄기를 지난다. 줄기는 면과 나란해 맞지 않는다.
    PlantCollider collider = box.At(Vec3d(50.0, 0.0, 100.0), PlantColliderMode::TrimInside);
    collider.placement.scale = Vec3d(1.0, 4.0, 10.0);
    REQUIRE(Interact(collider, skeleton));
    const PlantBranch* const trunk = FindBranch(skeleton, 1);
    REQUIRE(trunk != nullptr);
    CHECK(skeleton.PointsOf(*trunk).Size() == 4);
    CHECK(FindBranch(skeleton, 2) == nullptr && FindBranch(skeleton, 4) == nullptr);
    CHECK(FindBranch(skeleton, 3) != nullptr);
}

// 첫 만남을 손으로 셈한 자리로 옮기고, 마디의 길이를 지킨다.
TEST(PlantInteraction_AvoidSlidesAlongTheFace) {
    BoxShape box;
    PlantSkeleton skeleton(TestAllocator());
    // 위쪽 면을 비스듬히 내려다보며 만난다.
    const Vec3 places[] = {Vec3(0.0f, 0.0f, 100.0f), Vec3(30.0f, 0.0f, 60.0f),
                           Vec3(60.0f, 0.0f, 20.0f), Vec3(90.0f, 0.0f, -20.0f)};
    BuildStem(places, skeleton);
    PlantCollider collider = box.At(Vec3d(), PlantColliderMode::Avoid);
    collider.placement.scale = Vec3d(10.0, 10.0, 1.0);
    REQUIRE(Interact(collider, skeleton));
    CHECK(skeleton.points[1].position == places[1]);
    // 마디 (30, 0, 60)→(60, 0, 20)은 비율 0.25에서 (37.5, 0, 50)을 만난다. 법선은 +Z,
    // 면을 따라가는 방향은 +X, 남은 길이는 37.5, 법선과 이루는 값은 0.8이다.
    const Vec3d wanted(37.5 + 37.5 * 1.8, 0.0, 51.0);
    const Vec3d from(30.0, 0.0, 60.0);
    const Vec3d moved = from + (wanted - from) * (50.0 / (wanted - from).Length());
    CHECK(NearlyEqual(skeleton.points[2].position, Vec3(moved), 0.001f));
    CHECK(skeleton.points[3].position.z > 50.0f);
    for (usize at = 1; at < 4; ++at) {
        const float length =
            (skeleton.points[at].position - skeleton.points[at - 1].position).Length();
        CHECK(NearlyEqual(length, 50.0f, 0.001f));
        CHECK(
            NearlyEqual(skeleton.points[at].lengthFromRoot, 50.0f * static_cast<float>(at), 0.01f));
    }
}

// 앞쪽 점은 정한 수만큼, 멀수록 덜 휜다. 자식 가지는 붙은 점을 따라간다.
TEST(PlantInteraction_SmoothnessBendsThePointsBefore) {
    BoxShape box;
    PlantSkeleton skeleton(TestAllocator());
    BuildSmallPlant(skeleton);
    PlantSkeleton old(TestAllocator());
    REQUIRE(old.CopyFrom(skeleton));
    // 줄기의 높이 200과 300 사이를 막는다.
    PlantCollider collider = box.At(Vec3d(10.0, 5.0, 300.0), PlantColliderMode::Avoid);
    collider.smoothness = 1;
    collider.smoothnessStrength = 0.5f;
    REQUIRE(Interact(collider, skeleton));
    const auto moved = [&](uint32 point) noexcept {
        return skeleton.points[point].position - old.points[point].position;
    };
    const Vec3 offset = moved(3);
    CHECK(offset.Length() > 10.0f);
    CHECK(NearlyEqual(moved(2), offset / 1.6f, 0.001f));
    CHECK(moved(1) == Vec3());
    // 점 2에 붙은 가지의 점 6은 같은 만큼 옮겨 가고, 점 1의 가지는 그대로다.
    CHECK(NearlyEqual(moved(6), moved(2), 0.001f));
    CHECK(moved(4) == Vec3() && moved(7) == Vec3());
    const float first = (skeleton.points[2].position - skeleton.points[1].position).Length();
    CHECK(NearlyEqual(skeleton.points[2].lengthFromRoot, 100.0f + first, 0.01f));
    CHECK(NearlyEqual(skeleton.points[6].lengthFromRoot - skeleton.points[2].lengthFromRoot, 50.0f,
                      0.01f));
}

// 면에 곧장 부딪친 줄기는 물체의 가운데에서 먼 쪽으로 돌아간다. 꼭 가운데여도 뚫지 않는다.
TEST(PlantInteraction_AvoidTurnsAsideFromAHeadOnFace) {
    BoxShape box;
    for (const double center : {20.0, -20.0, 0.0}) {
        PlantSkeleton skeleton(TestAllocator());
        const Vec3 places[] = {Vec3(), Vec3(0.0f, 0.0f, 90.0f), Vec3(0.0f, 0.0f, 180.0f)};
        BuildStem(places, skeleton);
        REQUIRE(Interact(box.At(Vec3d(center, 0.0, 150.0), PlantColliderMode::Avoid), skeleton));
        const Vec3& tip = skeleton.points[2].position;
        CHECK(tip.z < 100.0f && skeleton.points[1].position == places[1]);
        CHECK(center == 0.0 ? tip.x != 0.0f : (tip.x > 0.0f) == (center < 0.0));
    }
}

// 마디의 어디에서 부딪쳐도, 줄기가 아무리 가늘어도 물체 안으로 들어가지 않는다. 물체는 돌아 있거나
// 고르지 않게 늘어나 있을 수 있다.
TEST(PlantInteraction_AvoidNeverEndsInside) {
    const Quat tilt = Quat::TryFromAxisAngle(Vec3(0.0f, 1.0f, 0.0f), 0.5f).Value();
    const BoxShape plain;
    const BoxShape tilted(tilt);
    uint32 bent = 0;
    for (const float radius : {0.0f, 1.0f, 5.0f}) {
        for (uint32 kind = 0; kind < 4; ++kind) {
            for (uint32 step = 0; step < 50; ++step) {
                const BoxShape& box = kind == 3 ? tilted : plain;
                PlantCollider collider =
                    box.At(Vec3d(kind == 1 ? 0.0 : 20.0, 0.0, 240.0 + step * 2.0),
                           PlantColliderMode::Avoid);
                collider.placement.scale = Vec3d(3.0, 1.0, kind == 3 ? 0.7 : 2.0);
                if (kind == 2) {
                    collider.placement.rotation =
                        Quatd::TryFromAxisAngle(Vec3d(0.0, 1.0, 0.0), 0.3).Value();
                }

                PlantSkeleton skeleton(TestAllocator());
                Vec3 places[12];
                for (uint32 at = 0; at < 12; ++at) {
                    places[at] = Vec3(0.0f, 0.0f, 100.0f * static_cast<float>(at));
                }

                BuildStem(places, skeleton);
                for (PlantPoint& point : skeleton.points) {
                    point.radius = radius;
                }

                REQUIRE(Interact(collider, skeleton));
                bool isOutside = true;
                for (usize at = 0; at < 12; ++at) {
                    isOutside &= !box.Holds(collider, skeleton.points[at].position);
                    const Vec3 segment =
                        at == 0 ? Vec3(0.0f, 0.0f, 100.0f)
                                : skeleton.points[at].position - skeleton.points[at - 1].position;
                    CHECK(NearlyEqual(segment.Length(), 100.0f, 0.01f));
                }

                CHECK(isOutside);
                bent += skeleton.points[11].position == places[11] ? 0 : 1;
            }
        }
    }

    CHECK(bent == 600);
}

// 앞뒤로 겹친 판은 어느 쪽에서 지나도 들어가고 나간다.
TEST(PlantInteraction_TwoSidedSheetsCutFromBothSides) {
    const Vec3 corners[] = {Vec3(-50.0f, -50.0f, 0.0f), Vec3(50.0f, -50.0f, 0.0f),
                            Vec3(0.0f, 80.0f, 0.0f)};
    constexpr uint32 Orders[2][6] = {{0, 1, 2, 0, 2, 1}, {0, 2, 1, 0, 1, 2}};
    for (const auto& order : Orders) {
        PlantMesh sheet(TestAllocator());
        REQUIRE(sheet.Build(Span<const Vec3>(corners), Span<const uint32>(order)));
        for (const float side : {1.0f, -1.0f}) {
            for (const PlantColliderMode mode :
                 {PlantColliderMode::TrimInside, PlantColliderMode::TrimOutside}) {
                PlantCollider collider;
                collider.mesh = &sheet;
                collider.mode = mode;
                PlantSkeleton skeleton(TestAllocator());
                const Vec3 places[] = {Vec3(0.0f, 0.0f, 100.0f * side),
                                       Vec3(0.0f, 0.0f, -100.0f * side)};
                BuildStem(places, skeleton);
                REQUIRE(Interact(collider, skeleton) && skeleton.points.Size() == 2);
                CHECK(NearlyEqual(skeleton.points[1].position, Vec3(), 0.001f));
            }
        }
    }
}

// 잘려 가늘어진 가지에 남은 가지도 같은 비율로 가늘어진다.
TEST(PlantInteraction_TrimmedParentsThinTheirBranches) {
    BoxShape box;
    PlantSkeleton skeleton(TestAllocator());
    BuildSmallPlant(skeleton);
    PlantSkeleton old(TestAllocator());
    REQUIRE(old.CopyFrom(skeleton));
    // 줄기의 높이 250에서만 자른다.
    PlantCollider collider = box.At(Vec3d(0.0, 0.0, 300.0), PlantColliderMode::TrimInside);
    collider.placement.scale = Vec3d(0.2, 0.2, 1.0);
    REQUIRE(Interact(collider, skeleton));
    const PlantBranch* const low = FindBranch(skeleton, 2);
    const PlantBranch* const oldLow = FindBranch(old, 2);
    REQUIRE(low != nullptr && oldLow != nullptr && low->pointCount == oldLow->pointCount);
    // 점 넷 가운데 셋 반이 남았다.
    for (usize at = 1; at < low->pointCount; ++at) {
        CHECK(NearlyEqual(skeleton.points[skeleton.PointsOf(*low)[at]].radius,
                          old.points[old.PointsOf(*oldLow)[at]].radius * 3.5f / 4.0f, 0.001f));
    }
}

// 안에서 시작한 가지는 밖으로 나온다.
TEST(PlantInteraction_AvoidPushesOutFromInside) {
    BoxShape box;
    PlantSkeleton skeleton(TestAllocator());
    const Vec3 places[] = {Vec3(), Vec3(0.0f, 0.0f, 80.0f), Vec3(0.0f, 0.0f, 160.0f)};
    BuildStem(places, skeleton);
    REQUIRE(Interact(box.At(Vec3d(), PlantColliderMode::Avoid), skeleton));
    CHECK(skeleton.points[1].position.z > 50.0f);
    CHECK(NearlyEqual(skeleton.points[2].position.z, 160.0f, 0.001f));
}

// 물체는 목록의 차례로 한다. 앞에서 잘린 것을 뒤의 것이 다시 본다.
TEST(PlantInteraction_CollidersRunInOrder) {
    BoxShape box;
    const Vec3 places[] = {Vec3(), Vec3(0.0f, 0.0f, 500.0f)};
    PlantCollider colliders[] = {box.At(Vec3d(0.0, 0.0, 300.0), PlantColliderMode::TrimInside),
                                 box.At(Vec3d(0.0, 0.0, 150.0), PlantColliderMode::TrimInside)};
    PlantSkeleton skeleton(TestAllocator());
    BuildStem(places, skeleton);
    REQUIRE(InteractWithColliders(Span<const PlantCollider>(colliders), skeleton));
    CHECK(NearlyEqual(skeleton.points[1].position.z, 100.0f, 0.001f));

    // 모두 잘려도 뒤의 물체에서 멈추지 않는다.
    PlantSkeleton gone(TestAllocator());
    BuildStem(places, gone);
    colliders[0] = box.At(Vec3d(0.0, 0.0, -50.0), PlantColliderMode::TrimOutside);
    REQUIRE(InteractWithColliders(Span<const PlantCollider>(colliders), gone));
    CHECK(gone.points.IsEmpty() && gone.branches.IsEmpty());
}

// 눈의 방향은 휜 마디만큼 돈다. 실패와 취소는 식물을 그대로 둔다.
TEST(PlantInteraction_KeepsTheRestOfThePlant) {
    BoxShape box;
    PlantSkeleton skeleton(TestAllocator());
    plant_growing::PlantSeed(skeleton);
    PlantGrowerSettings settings = plant_growing::PlainSettings();
    settings.growthCycles = 8;
    plant_growing::Grow(settings, skeleton);
    PlantSkeleton old(TestAllocator());
    REQUIRE(old.CopyFrom(skeleton) && skeleton.points.Size() > 4);
    PlantCollider collider = box.At(Vec3d(20.0, 0.0, 120.0), PlantColliderMode::Avoid);

    auto source = CancelSource::Create(TestAllocator());
    REQUIRE(source);
    source.Value().Cancel();
    auto cancelled = InteractWithColliders(Span<const PlantCollider>(&collider, 1), skeleton,
                                           source.Value().Token());
    CHECK(!cancelled && cancelled.Error() == ErrorCode::Cancelled && IsSamePlant(old, skeleton));
    PlantCollider broken = collider;
    broken.placement.scale.x = 0.0;
    CHECK(!InteractWithColliders(Span<const PlantCollider>(&broken, 1), skeleton));
    broken = collider;
    broken.mesh = nullptr;
    CHECK(!InteractWithColliders(Span<const PlantCollider>(&broken, 1), skeleton));
    CHECK(IsSamePlant(old, skeleton));

    REQUIRE(Interact(collider, skeleton));
    bool hasTurned = false;
    for (usize at = 0; at < skeleton.growth.Size(); ++at) {
        const Vec3& before = old.growth[at].directions.apical;
        const Vec3& after = skeleton.growth[at].directions.apical;
        hasTurned |= !(before == after);
        CHECK(NearlyEqual(before.Length(), after.Length(), 0.001f));
    }

    CHECK(hasTurned);
}

// 노드는 메시를 고르지 않은 줄을 건너뛰고, 메시의 내용이 바뀌면 다시 계산한다.
TEST(PlantInteractionNode_CutsWithItsMeshes) {
    using namespace plant_graph_tools;
    PlantToolsEnv env;
    REQUIRE(env.isReady);
    PlantTestDocument document(env);
    SquareMeshes meshes;
    document.meshes = &meshes;
    const Guid grower = document.Add("Plant.Grower");
    const Guid node = document.AddAfter(grower, "Plant.ObjectInteraction");
    const auto setMode = [&](PlantColliderMode mode) noexcept {
        SetPlantSettings<PlantInteractionSettings>(
            document, node, [&](PlantInteractionSettings& settings) noexcept {
                for (const uint64 side : {uint64{0}, uint64{2000}}) {
                    PlantColliderSettings collider(settings.colliders.GetAllocator());
                    collider.placement.translation = Vec3d(0.0, 0.0, 10.0);
                    collider.mode = mode;
                    CHECK(side == 0 || collider.mesh.TryAssign(SquareOf(side), StringView()));
                    CHECK(settings.colliders.TryPushBack(Move(collider)));
                }
            });
    };
    PlantGraphRunner runner(env.allocator);
    PlantGraphRunner::Output output(env.allocator);
    const auto top = [&]() noexcept {
        float highest = 0.0f;
        const bool isRun =
            document.Build(node).IsOk() && runner.Run(document.plan, CancelToken(), output).IsOk();
        CHECK(isRun && output.values.Size() == 1);
        for (usize at = 0; isRun && at < output.values[0].Skeleton().points.Size(); ++at) {
            highest = math::Max(highest, output.values[0].Skeleton().points[at].position.z);
        }

        return highest;
    };
    const float whole = top();
    CHECK(whole > 10.5f && meshes.finds == 0);
    // 네모의 앞면은 한쪽이라, 올라가는 줄기는 둘 가운데 하나에서만 잘린다.
    setMode(PlantColliderMode::TrimInside);
    const float entering = top();
    setMode(PlantColliderMode::TrimOutside);
    const float leaving = top();
    CHECK(NearlyEqual(math::Min(entering, leaving), 10.0f, 0.01f));
    CHECK(math::Max(entering, leaving) == whole && meshes.finds == 2);
    (void)top();
    CHECK(output.computedSteps == 0);
    meshes.extraSide = 1.0f;
    (void)top();
    CHECK(output.computedSteps == 1);
    meshes.failure = ErrorCode::NotReady;
    CHECK(document.FailsWith(node, PlantGraphProblemKind::MeshLoading, node));
}

// 쓸 수 없는 값의 설정은 거절한다.
TEST(PlantInteractionSettings_RefusesBadValues) {
    PlantInteractionSettings settings(TestAllocator());
    REQUIRE(settings.colliders.TryPushBack(PlantColliderSettings(TestAllocator())));
    CHECK(PlantInteractionSettings::Validate(settings));
    PlantColliderSettings& collider = settings.colliders[0];
    collider.placement.scale = Vec3d(1.0, 0.0, 1.0);
    CHECK(!PlantInteractionSettings::Validate(settings));
    collider.placement.scale = Vec3d(1.0, -1.0, 1.0);
    CHECK(PlantInteractionSettings::Validate(settings));
    collider.smoothness = -1;
    CHECK(!PlantInteractionSettings::Validate(settings));
    collider.smoothness = 3;
    collider.smoothnessStrength = 1.5f;
    CHECK(!PlantInteractionSettings::Validate(settings));
    collider.smoothnessStrength = 0.5f;
    PlantInteractionSettings copy(TestAllocator());
    REQUIRE(copy.TryCopyFrom(settings) && copy.colliders.Size() == 1);
    CHECK(copy.colliders[0].smoothness == 3 && copy.colliders[0].smoothnessStrength == 0.5f);
    CHECK(copy.colliders[0].placement.scale.y == -1.0);
}

} // namespace rocks::test::plant_interaction_file
