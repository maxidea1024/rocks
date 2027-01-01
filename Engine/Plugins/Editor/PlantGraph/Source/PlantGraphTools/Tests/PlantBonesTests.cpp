// 본을 놓는 곳과 회전, 줄기의 가중치, 잎의 본, 바람 묶음의 시험이다(Docs/Design/Foliage 18.8절).
#include "PlantBodyTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/CancelSource.h>
#include <Core/Math/MathUtility.h>
#include <PlantGraphTools/Bones/PlantBoneBuilding.h>
#include <PlantGraphTools/Bones/PlantSkinning.h>
#include <Task/WorkerScheduler.h>

namespace rocks::test::plant_bones {

namespace {

using namespace rocks::plant;
using namespace plant_body;

// 점을 더하지도 빼지도 않고 메시도 없는 몸과 그 본이다.
struct BoneBench {
    explicit BoneBench(const PlantSkeleton& skeleton) noexcept
        : body(TestAllocator()), tree(TestAllocator()), bones(TestAllocator()) {
        CHECK(body.skeleton.CopyFrom(skeleton));
        for (uint32 point = 0; point < skeleton.points.Size(); ++point) {
            CHECK(body.origins.TryPushBack({.point = point}));
        }

        for (const PlantBranch& branch : skeleton.branches) {
            const Span<const uint32> points = skeleton.PointsOf(branch);
            const usize own = branch.IsTrunk() || points.Size() < 2 ? 0 : 1;
            CHECK(body.baseRadii.TryPushBack(skeleton.points[points[own]].radius));
        }

        CHECK(body.mesh.parts.TryResize(skeleton.branches.Size()));
    }

    explicit BoneBench(const PlantMeshBuilderSettings& settings,
                       const PlantSkeleton& skeleton) noexcept
        : body(TestAllocator()), tree(TestAllocator()), bones(TestAllocator()) {
        CHECK(BuildPlantBody(settings, skeleton, nullptr, body));
    }

    Result<void> TryPlace(float strength) noexcept {
        PlantSkeletonFault fault = PlantSkeletonFault::None;
        CHECK(tree.Build(body.skeleton, fault));
        PlantBoneReductionSettings settings;
        settings.strength = strength;
        return BuildPlantBones(settings, body, tree, bones);
    }

    void Place(float strength) noexcept {
        CHECK(TryPlace(strength));
        CHECK(HasGoodOrder());
    }

    Span<const PlantBone> Of(uint32 branch) const noexcept {
        const PlantBoneChain& chain = bones.chains[branch];
        return bones.bones.View().Slice(chain.firstBone, chain.boneCount);
    }

    // 가지의 본이 놓인 점들이 expected와 같은지다.
    bool IsAt(uint32 branch, Span<const uint32> expected) const noexcept {
        const Span<const PlantBone> placed = Of(branch);
        bool isSame = placed.Size() == expected.Size();
        for (usize at = 0; isSame && at < expected.Size(); ++at) {
            isSame = placed[at].pointInBranch == expected[at];
        }

        return isSame;
    }

    Array<PlantBoneWeights> Weigh() const noexcept {
        Array<PlantBoneWeights> weights(TestAllocator());
        CHECK(WeighPlantTrunk(body, bones, nullptr, weights));
        CHECK(weights.Size() == body.mesh.vertices.Size());
        return weights;
    }

    // 가지의 pointInBranch번째 점에 있는 첫 정점의 가중치다.
    PlantBoneWeights WeightsAt(const Array<PlantBoneWeights>& weights, uint32 branch,
                               uint32 pointInBranch) const noexcept {
        const uint32 point = body.skeleton.PointsOf(body.skeleton.branches[branch])[pointInBranch];
        const PlantTrunkPart& part = body.mesh.parts[branch];
        for (usize at = part.firstVertex; at < part.firstVertex + part.vertexCount; ++at) {
            if (body.mesh.vertices[at].point == point) {
                return weights[at];
            }
        }

        CHECK(false);
        return {};
    }

    PlantBody body;
    PlantSkeletonTree tree;
    PlantBones bones;

private:
    // 모든 나무가 지키는 규칙이다.
    bool HasGoodOrder() const noexcept {
        if (bones.chains.Size() != body.skeleton.branches.Size() || bones.bones.IsEmpty() ||
            bones.bones[0] != PlantBone()) {
            return false;
        }

        usize count = 1;
        for (uint32 branch = 0; branch < bones.chains.Size(); ++branch) {
            const Span<const PlantBone> chain = Of(branch);
            count += chain.Size();
            if (chain.IsEmpty() || chain[0].pointInBranch != 0) {
                return false;
            }

            for (usize at = 0; at < chain.Size(); ++at) {
                const uint32 index = bones.chains[branch].firstBone + static_cast<uint32>(at);
                const PlantBone& bone = chain[at];
                const Span<const uint32> points =
                    body.skeleton.PointsOf(body.skeleton.branches[branch]);
                if (bone.branch != branch || bone.parent >= index ||
                    (at > 0 && (bone.parent != index - 1 ||
                                bone.pointInBranch <= chain[at - 1].pointInBranch)) ||
                    bone.position != body.skeleton.points[points[bone.pointInBranch]].position ||
                    !bone.rotation.IsNormalized(1.0e-4f)) {
                    return false;
                }
            }
        }

        return count == bones.bones.Size();
    }
};

bool IsFacing(const PlantBone& bone, const Vec3& direction) noexcept {
    return Distance(bone.rotation.GetAxisX(), direction) < 1.0e-3f;
}

float ShareOf(const PlantBoneWeights& weights, usize at) noexcept {
    return static_cast<float>(weights.weights[at]) / static_cast<float>(PlantBoneWeights::Total);
}

bool IsSplit(const PlantBoneWeights& weights, float own, float before, float after) noexcept {
    return math::IsNearlyEqual(ShareOf(weights, 0), own, 1.0e-3f) &&
           math::IsNearlyEqual(ShareOf(weights, 1), before, 1.0e-3f) &&
           math::IsNearlyEqual(ShareOf(weights, 2), after, 1.0e-3f);
}

} // namespace

// 밑동의 본은 부모 가지에서 같은 자리에 있는 본의 자식이다.
TEST(PlantBones_BranchesHangFromTheBoneTheyGrowFrom) {
    PlantSkeleton skeleton(TestAllocator());
    BuildSmallPlant(skeleton);
    BoneBench bench(skeleton);
    bench.Place(0.0f);
    CHECK(bench.bones.bones.Size() == 12);
    CHECK(bench.IsAt(0, Span<const uint32>({0, 1, 2, 3})));
    CHECK(bench.IsAt(1, Span<const uint32>({0, 1, 2})));
    CHECK(bench.Of(0)[0].parent == 0);
    for (uint32 branch = 1; branch < 4; ++branch) {
        const PlantBone& base = bench.Of(branch)[0];
        const PlantBone& parent = bench.bones.bones[base.parent];
        CHECK(parent.branch == bench.tree.Parent(branch));
        CHECK(parent.pointInBranch == bench.tree.AttachIndex(branch));
        CHECK(parent.position == base.position);
    }

    CHECK(bench.bones.chains[0].length == 300.0f && bench.bones.chains[1].length == 100.0f);
    CHECK(bench.Of(1)[1].along == 50.0f);

    // 가지의 밑동과 자식이 나는 점만 남는다.
    bench.Place(1.0f);
    CHECK(bench.IsAt(0, Span<const uint32>({0, 1, 2})));
    CHECK(bench.IsAt(1, Span<const uint32>({0, 1})));
    CHECK(bench.Of(2).Size() == 1 && bench.Of(3).Size() == 1);
    CHECK(bench.bones.chains[2].length > 0.0f);
}

TEST(PlantBones_ChildrenAtTheEndsOfABranch) {
    PlantSkeleton skeleton(TestAllocator());
    BuildPole(skeleton, 3);
    const uint32 low[] = {0, AddPoint(skeleton, Vec3(50.0f, 0.0f, 0.0f))};
    const uint32 left[] = {2, AddPoint(skeleton, Vec3(50.0f, 0.0f, 250.0f))};
    const uint32 right[] = {2, AddPoint(skeleton, Vec3(-50.0f, 0.0f, 250.0f))};
    const uint32 bare[] = {2};
    AddBranch(skeleton, 2, 1, 1, 2, low);
    AddBranch(skeleton, 3, 1, 1, 2, left);
    AddBranch(skeleton, 4, 1, 1, 2, right);
    AddBranch(skeleton, 5, 1, 1, 2, bare);
    BoneBench bench(skeleton);
    for (const float strength : {0.0f, 1.0f}) {
        bench.Place(strength);
        const Span<const PlantBone> trunk = bench.Of(0);
        CHECK(trunk[trunk.Size() - 1].pointInBranch == 2);
        CHECK(bench.bones.bones[bench.Of(1)[0].parent] == trunk[0]);
        for (uint32 branch = 2; branch < 5; ++branch) {
            CHECK(bench.bones.bones[bench.Of(branch)[0].parent] == trunk[trunk.Size() - 1]);
        }

        CHECK(bench.Of(4).Size() == 1);
    }
}

TEST(PlantBones_StrengthKeepsEvenSpacing) {
    PlantSkeleton skeleton(TestAllocator());
    BuildPole(skeleton, 11);
    BoneBench pole(skeleton);
    pole.Place(0.0f);
    CHECK(pole.Of(0).Size() == 11);
    pole.Place(0.5f);
    CHECK(pole.IsAt(0, Span<const uint32>({0, 2, 4, 6, 8, 10})));
    // 0.9 × 10은 9다.
    pole.Place(0.9f);
    CHECK(pole.IsAt(0, Span<const uint32>({0, 10})));
    pole.Place(1.0f);
    CHECK(pole.IsAt(0, Span<const uint32>({0})));

    // 자식이 나는 점 10의 앞과 뒤를 따로 줄인다.
    PlantSkeleton forked(TestAllocator());
    BuildPole(forked, 13);
    const uint32 side[] = {10, AddPoint(forked, Vec3(50.0f, 0.0f, 1000.0f))};
    AddBranch(forked, 2, 1, 1, 2, side);
    BoneBench bench(forked);
    bench.Place(0.5f);
    CHECK(bench.IsAt(0, Span<const uint32>({0, 2, 4, 5, 7, 9, 10, 12})));
    bench.Place(0.67f);
    CHECK(bench.IsAt(0, Span<const uint32>({0, 3, 5, 8, 10, 12})));
}

TEST(PlantBones_ManyPlantsAndNone) {
    PlantSkeleton skeleton(TestAllocator());
    BuildPole(skeleton, 2);
    const uint32 alone[] = {AddPoint(skeleton, Vec3(500.0f, 0.0f, 0.0f))};
    AddBranch(skeleton, 2, 0, 2, 1, alone);
    BoneBench bench(skeleton);
    bench.Place(0.0f);
    CHECK(bench.bones.bones.Size() == 4);
    CHECK(bench.Of(0)[0].parent == 0 && bench.Of(1)[0].parent == 0);
    CHECK(bench.bones.chains[1].length == 0.0f);

    BoneBench empty{PlantSkeleton(TestAllocator())};
    empty.Place(0.0f);
    CHECK(empty.bones.bones.Size() == 1);
    CHECK(empty.Weigh().IsEmpty());
}

// 메시를 위해 더한 점에는 놓지 않는다.
TEST(PlantBones_SkipPointsAddedForTheMesh) {
    PlantSkeleton skeleton(TestAllocator());
    BuildPole(skeleton, 5);
    PlantMeshBuilderSettings settings(TestAllocator());
    settings.details.skeletonResolution = 20;
    BoneBench bench(settings, skeleton);
    REQUIRE(bench.body.skeleton.points.Size() > 5);
    bench.Place(0.0f);
    CHECK(bench.Of(0).Size() == 5);
    for (const PlantBone& bone : bench.Of(0)) {
        const Span<const uint32> points =
            bench.body.skeleton.PointsOf(bench.body.skeleton.branches[0]);
        CHECK(bench.body.origins[points[bone.pointInBranch]].fraction == 0.0f);
    }
}

// 줄여서 고리가 없어진 점에는 놓지 않는다. 메시가 없는 가지에는 모두 놓는다.
TEST(PlantBones_SkipPointsWithoutARing) {
    PlantSkeleton skeleton(TestAllocator());
    BuildPole(skeleton, 11);
    const uint32 thin[] = {AddPoint(skeleton, Vec3(), 0.0f),
                           AddPoint(skeleton, Vec3(0.0f, 0.0f, 50.0f), 0.0f),
                           AddPoint(skeleton, Vec3(0.0f, 0.0f, 1.0e6f), 0.0f)};
    AddBranch(skeleton, 2, 0, 2, 1, thin);
    PlantMeshBuilderSettings settings = PlainSettings();
    settings.details.segmentReduction = 0.5f;
    BoneBench bench(settings, skeleton);
    bench.Place(0.0f);
    const PlantTrunkPart& part = bench.body.mesh.parts[0];
    REQUIRE(part.vertexCount > 0 && bench.body.mesh.parts[1].vertexCount == 0);
    const Span<const PlantBone> trunk = bench.Of(0);
    CHECK(trunk.Size() > 1 && trunk.Size() < 11);
    const Span<const uint32> points = bench.body.skeleton.PointsOf(bench.body.skeleton.branches[0]);
    for (const PlantBone& bone : trunk) {
        bool hasRing = false;
        for (const PlantTrunkVertex& vertex : bench.body.mesh.vertices) {
            hasRing = hasRing || vertex.point == points[bone.pointInBranch];
        }

        CHECK(hasRing);
    }

    CHECK(bench.Of(1).Size() == 3);
}

TEST(PlantBones_FaceAlongTheBranch) {
    PlantSkeleton skeleton(TestAllocator());
    BuildSmallPlant(skeleton);
    BoneBench bench(skeleton);
    for (const float strength : {0.0f, 1.0f}) {
        bench.Place(strength);
        for (const PlantBone& bone : bench.Of(0)) {
            CHECK(IsFacing(bone, Vec3(0.0f, 0.0f, 1.0f)));
        }

        for (const PlantBone& bone : bench.Of(1)) {
            CHECK(IsFacing(bone, Vec3(1.0f, 0.0f, 0.0f)));
        }

        for (const PlantBone& bone : bench.Of(2)) {
            CHECK(IsFacing(bone, Vec3(0.0f, 1.0f, 0.0f)));
        }
    }
}

// 다음 본이 같은 자리거나 없어도, 꼭 뒤로 꺾여도 방향이 있다.
TEST(PlantBones_FaceSomewhereWhenPointsRepeat) {
    PlantSkeleton skeleton(TestAllocator());
    BuildPole(skeleton, 3);
    const Vec3 attach(0.0f, 0.0f, 100.0f);
    const uint32 repeated[] = {1, AddPoint(skeleton, attach),
                               AddPoint(skeleton, attach + Vec3(0.0f, 40.0f, 0.0f)),
                               AddPoint(skeleton, attach + Vec3(0.0f, 40.0f, 0.0f))};
    const uint32 down[] = {2, AddPoint(skeleton, Vec3(0.0f, 0.0f, 120.0f))};
    const uint32 alone[] = {AddPoint(skeleton, Vec3(300.0f, 0.0f, 0.0f))};
    AddBranch(skeleton, 2, 1, 1, 2, repeated);
    AddBranch(skeleton, 3, 1, 1, 2, down);
    AddBranch(skeleton, 4, 0, 2, 1, alone);
    BoneBench bench(skeleton);
    bench.Place(0.0f);
    REQUIRE(bench.Of(1).Size() == 4);
    for (const PlantBone& bone : bench.Of(1)) {
        CHECK(IsFacing(bone, Vec3(0.0f, 1.0f, 0.0f)));
    }

    const PlantBone& turned = bench.Of(2)[0];
    CHECK(IsFacing(turned, Vec3(0.0f, 0.0f, -1.0f)));
    const PlantBone& parent = bench.bones.bones[turned.parent];
    CHECK(Distance(turned.rotation.GetAxisZ(), parent.rotation.GetAxisZ()) < 1.0e-3f);
    // 뿌리 본에서 떨어진 쪽이 아니라 위를 본다.
    CHECK(IsFacing(bench.Of(3)[0], Vec3(0.0f, 0.0f, 1.0f)));

    REQUIRE(bench.body.skeleton.growth.TryResize(bench.body.skeleton.points.Size()));
    bench.body.skeleton.growth[alone[0]].directions.apical = Vec3(0.0f, -1.0f, 0.0f);
    bench.Place(0.0f);
    CHECK(IsFacing(bench.Of(3)[0], Vec3(0.0f, -1.0f, 0.0f)));
}

TEST(PlantBones_WindGroupsFollowTheThickness) {
    PlantSkeleton skeleton(TestAllocator());
    BuildSmallPlant(skeleton);
    BoneBench bench(skeleton);
    const auto groups = [&](Span<const float> radii, Span<const uint32> expected) noexcept {
        for (usize branch = 0; branch < radii.Size(); ++branch) {
            bench.body.baseRadii[branch] = radii[branch];
        }

        bench.Place(0.0f);
        bool isSame = true;
        for (usize branch = 0; branch < radii.Size(); ++branch) {
            isSame = isSame && bench.bones.chains[branch].windGroup == expected[branch];
        }

        return isSame;
    };
    CHECK(groups(Span<const float>({4.0f, 3.0f, 1.0f, 1.0f}), Span<const uint32>({0, 1, 2, 2})));
    // 손자가 가장 굵으면 그 위가 모두 0이다.
    CHECK(groups(Span<const float>({2.0f, 1.0f, 1.0f, 4.0f}), Span<const uint32>({0, 0, 2, 0})));
    CHECK(groups(Span<const float>({2.0f, 2.0f, 2.0f, 2.0f}), Span<const uint32>({0, 0, 0, 0})));

    PlantSkeleton pole(TestAllocator());
    BuildPole(pole, 3);
    BoneBench alone(pole);
    alone.Place(0.0f);
    CHECK(alone.bones.chains[0].windGroup == 0);
}

// 뿌리 본까지 65,535개까지다. 넘으면 앞의 본이 그대로다.
TEST(PlantBones_StopAtTheLimit) {
    PlantSkeleton skeleton(TestAllocator());
    BuildPole(skeleton, PlantBones::MaxBones - 1);
    BoneBench most(skeleton);
    most.Place(0.0f);
    CHECK(most.bones.bones.Size() == PlantBones::MaxBones);

    const uint32 side[] = {0};
    AddBranch(skeleton, 2, 1, 1, 2, side);
    BoneBench over(skeleton);
    CHECK(over.TryPlace(0.0f).Error() == ErrorCode::CapacityExceeded);
    CHECK(over.bones.bones.IsEmpty());
    over.Place(0.5f);
    CHECK(over.TryPlace(1.5f).Error() == ErrorCode::InvalidArgument);
    CHECK(!over.bones.bones.IsEmpty());
}

TEST(PlantSkinning_WeightsFollowTheRadius) {
    PlantSkeleton skeleton(TestAllocator());
    BuildPole(skeleton, 11, 2.0f);
    skeleton.points[10].radius = 0.0f;
    KeepSectionsWhole(skeleton);
    BoneBench thin(PlainSettings(), skeleton);
    REQUIRE(thin.body.skeleton.branches[0].pointCount == 11);
    thin.Place(0.0f);
    const Array<PlantBoneWeights> thinWeights = thin.Weigh();
    // 다음 본이 멀면 앞 본과 반씩이다.
    const PlantBoneWeights middle = thin.WeightsAt(thinWeights, 0, 5);
    CHECK(IsSplit(middle, 0.5f, 0.5f, 0.0f));
    const uint32 first = thin.bones.chains[0].firstBone;
    CHECK(middle.bones[0] == first + 5 && middle.bones[1] == first + 4);
    // 밑동은 뿌리 본을 함께 따르고, 굵기가 0인 끝은 제 본만 따른다.
    CHECK(thin.WeightsAt(thinWeights, 0, 0).bones[1] == 0);
    CHECK(IsSplit(thin.WeightsAt(thinWeights, 0, 0), 0.5f, 0.5f, 0.0f));
    const PlantBoneWeights tip = thin.WeightsAt(thinWeights, 0, 10);
    CHECK(tip.bones[0] == first + 10 && tip.weights[0] == PlantBoneWeights::Total);

    PlantSkeleton wide(TestAllocator());
    BuildPole(wide, 11, 100.0f);
    KeepSectionsWhole(wide);
    BoneBench thick(PlainSettings(), wide);
    thick.Place(0.0f);
    CHECK(IsSplit(thick.WeightsAt(thick.Weigh(), 0, 5), 0.4f, 0.4f, 0.2f));
    // 본이 밑동뿐이면, 굵기만큼 떨어진 곳에서 2 대 1이다.
    thick.Place(1.0f);
    CHECK(IsSplit(thick.WeightsAt(thick.Weigh(), 0, 1), 2.0f / 3.0f, 1.0f / 3.0f, 0.0f));
}

// 고리 하나는 가중치가 같고, 합은 꼭 전체다. 뼈대에 적힌 길이는 쓰지 않는다.
TEST(PlantSkinning_RingsStayWhole) {
    PlantSkeleton skeleton(TestAllocator());
    BuildSmallPlant(skeleton);
    PlantMeshBuilderSettings settings(TestAllocator());
    settings.details.addEndCaps = true;
    BoneBench bench(settings, skeleton);
    for (const float strength : {0.0f, 0.5f, 1.0f}) {
        bench.Place(strength);
        const Array<PlantBoneWeights> weights = bench.Weigh();
        for (usize branch = 0; branch < bench.body.mesh.parts.Size(); ++branch) {
            const PlantTrunkPart& part = bench.body.mesh.parts[branch];
            REQUIRE(part.vertexCount > 0);
            const PlantBoneChain& chain = bench.bones.chains[branch];
            for (usize at = part.firstVertex; at < part.firstVertex + part.vertexCount; ++at) {
                const PlantBoneWeights& vertex = weights[at];
                CHECK(vertex.weights[0] + vertex.weights[1] + vertex.weights[2] ==
                      PlantBoneWeights::Total);
                CHECK(vertex.weights[0] >= vertex.weights[1] &&
                      vertex.weights[0] >= vertex.weights[2]);
                CHECK(vertex.bones[0] >= chain.firstBone &&
                      vertex.bones[0] < chain.firstBone + chain.boneCount);
                CHECK(vertex.weights[1] == 0 ||
                      vertex.bones[1] == bench.bones.bones[vertex.bones[0]].parent);
                CHECK(vertex.weights[2] == 0 || vertex.bones[2] == vertex.bones[0] + 1);
                if (at > part.firstVertex &&
                    bench.body.mesh.vertices[at].point == bench.body.mesh.vertices[at - 1].point) {
                    CHECK(vertex == weights[at - 1]);
                }
            }
        }

        for (PlantPoint& point : bench.body.skeleton.points) {
            point.lengthFromRoot = 0.0f;
        }

        CHECK(bench.Weigh() == weights);
    }
}

TEST(PlantSkinning_LeavesFollowTheBoneBefore) {
    PlantSkeleton skeleton(TestAllocator());
    BuildPole(skeleton, 11);
    BoneBench bench(skeleton);
    bench.Place(0.5f);
    const auto boneAt = [&](uint32 segment, float fraction) noexcept {
        PlantLeaf leaf;
        leaf.segment = segment;
        leaf.fraction = fraction;
        return bench.bones.bones[BoneOfPlantLeaf(bench.bones, leaf)].pointInBranch;
    };
    CHECK(boneAt(0, 0.0f) == 0);
    CHECK(boneAt(1, 0.5f) == 0);
    CHECK(boneAt(2, 0.0f) == 2);
    CHECK(boneAt(3, 0.9f) == 2);
    CHECK(boneAt(9, 0.9f) == 8);
    // 가지의 끝이다.
    CHECK(boneAt(9, 1.0f) == 10);
}

// 본 하나를 돌리면 그 앞 구간까지만 움직이고, 잎은 줄기에서 떨어지지 않는다.
TEST(PlantSkinning_BendingKeepsLeavesOnTheTrunk) {
    constexpr float Angle = 0.2f;
    constexpr float Radius = 5.0f;
    PlantSkeleton skeleton(TestAllocator());
    BuildPole(skeleton, 11, Radius);
    KeepSectionsWhole(skeleton);
    BoneBench bench(PlainSettings(), skeleton);
    bench.Place(0.5f);
    const Array<PlantBoneWeights> weights = bench.Weigh();
    const PlantBoneChain& chain = bench.bones.chains[0];
    const uint32 turned = chain.firstBone + 2;
    const PlantBone& pivot = bench.bones.bones[turned];
    REQUIRE(pivot.pointInBranch == 4);
    const Quat turn = Quat::FromUnitAxisAngle(Vec3(0.0f, 1.0f, 0.0f), Angle);
    const auto moved = [&](uint32 bone, const Vec3& position) noexcept {
        const bool isBelow = bone >= turned && bone < chain.firstBone + chain.boneCount;
        return isBelow ? pivot.position + turn.RotateVector(position - pivot.position) : position;
    };
    for (uint32 at = 0; at < 11; ++at) {
        const PlantBoneWeights ring = bench.WeightsAt(weights, 0, at);
        const Vec3 center(0.0f, 0.0f, 100.0f * static_cast<float>(at));
        Vec3 skinned;
        Vec3 side;
        for (usize index = 0; index < PlantBoneWeights::Count; ++index) {
            skinned += moved(ring.bones[index], center) * ShareOf(ring, index);
            side +=
                moved(ring.bones[index], center + Vec3(Radius, 0.0f, 0.0f)) * ShareOf(ring, index);
        }

        const bool isStill = Distance(side, center + Vec3(Radius, 0.0f, 0.0f)) < 1.0e-3f;
        CHECK(at >= 2 || isStill);
        CHECK(at < 4 || !isStill);
        PlantLeaf leaf;
        leaf.segment = at;
        const Vec3 held = moved(BoneOfPlantLeaf(bench.bones, leaf), center);
        CHECK(Distance(held, skinned) < 0.5f * Radius * Angle);
    }
}

TEST(PlantSkinning_WorkersAndCancel) {
    PlantSkeleton skeleton(TestAllocator());
    for (uint32 plant = 1; plant <= 100; ++plant) {
        const float x = 100.0f * static_cast<float>(plant);
        const uint32 points[] = {
            AddPoint(skeleton, Vec3(x, 0.0f, 0.0f), 3.0f, 0.0f),
            AddPoint(skeleton, Vec3(x, 10.0f, 50.0f), 2.0f, 51.0f),
            AddPoint(skeleton, Vec3(x, 0.0f, 100.0f + x * 0.1f), 1.0f, 100.0f + x * 0.1f)};
        AddBranch(skeleton, plant, 0, plant, 1, points);
    }

    BoneBench bench(PlantMeshBuilderSettings(TestAllocator()), skeleton);
    bench.Place(0.5f);
    WorkerScheduler scheduler(TestAllocator());
    WorkerSchedulerConfig config;
    config.workerCount = 3;
    REQUIRE(scheduler.Start(config));
    Array<PlantBoneWeights> shared(TestAllocator());
    CHECK(WeighPlantTrunk(bench.body, bench.bones, &scheduler, shared));
    CHECK(shared == bench.Weigh());

    auto cancel = CancelSource::Create(TestAllocator());
    REQUIRE(cancel);
    cancel.Value().Cancel();
    for (WorkerScheduler* const workers : {static_cast<WorkerScheduler*>(nullptr), &scheduler}) {
        CHECK(WeighPlantTrunk(bench.body, bench.bones, workers, shared, cancel.Value().Token())
                  .Error() == ErrorCode::Cancelled);
    }
}

} // namespace rocks::test::plant_bones
