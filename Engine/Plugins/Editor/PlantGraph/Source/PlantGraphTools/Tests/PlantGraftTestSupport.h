// 접붙이기 시험이 함께 쓰는 것이다(Docs/Design/Foliage 17.20절).
#pragma once

#include "../Private/Distribution/PlantGraftAttaching.h"
#include "../Private/Distribution/PlantGraftJoining.h"
#include "../Private/Edits/PlantMeasures.h"
#include "PlantSiteTestSupport.h"

#include <Base/InitializerList.h>
#include <PlantGraphTools/Distribution/PlantGraftPlacing.h>

namespace rocks::test::plant_graft {

using namespace plant_site;

// 눈과 가지에 서로 다른 값을 준다. base가 다르면 키도 다르다.
inline void FillGrowth(PlantSkeleton& skeleton, uint64 base, int32 age) noexcept {
    plant_body::AddGrowth(skeleton);
    for (usize at = 0; at < skeleton.growth.Size(); ++at) {
        PlantBudGrowth& bud = skeleton.growth[at];
        bud.key = base + at;
        bud.development.budAge = age;
        bud.development.ageSenescence = 2;
        bud.development.lightSenescence = 3;
        bud.meristem.daVinci = 1.0f;
        bud.meristem.parentDot = 0.25f;
        bud.meristem.degradation = 0.125f;
        bud.status.isDormant = true;
    }

    for (usize at = 0; at < skeleton.branches.Size(); ++at) {
        PlantBranch& branch = skeleton.branches[at];
        branch.key = base + 1000 + at;
        branch.plantAge = branch.IsTrunk() ? static_cast<uint32>(age) : 0;
    }
}

// 뿌리가 (10, 0, 5)이고 +Z로 200cm 선 나무다. 줄기 첫 점에서 +X로, 둘째 점에서 +Y로 가지가 하나씩
// 난다.
inline void BuildTwig(PlantSkeleton& skeleton) noexcept {
    const uint32 base = static_cast<uint32>(skeleton.points.Size());
    const uint32 number = skeleton.nextBranchNumber;
    AddPoint(skeleton, Vec3(10.0f, 0.0f, 5.0f), 2.0f, 7.0f);
    AddPoint(skeleton, Vec3(10.0f, 0.0f, 105.0f), 1.0f, 107.0f);
    AddPoint(skeleton, Vec3(10.0f, 0.0f, 205.0f), 0.5f, 207.0f);
    AddPoint(skeleton, Vec3(60.0f, 0.0f, 5.0f), 1.0f, 57.0f);
    AddPoint(skeleton, Vec3(10.0f, 40.0f, 105.0f), 0.5f, 147.0f);
    const uint32 trunk[] = {base, base + 1, base + 2};
    const uint32 low[] = {base, base + 3};
    const uint32 high[] = {base + 1, base + 4};
    AddBranch(skeleton, number, 0, number, 1, trunk);
    AddBranch(skeleton, number + 1, number, number, 2, low);
    AddBranch(skeleton, number + 2, number, number, 2, high);
}

// 나무 하나와 그 관계다.
struct GraftPlant {
    GraftPlant() noexcept : skeleton(TestAllocator()), tree(TestAllocator()) {
    }

    void Finish() noexcept {
        PlantSkeletonFault fault = PlantSkeletonFault::None;
        CHECK(tree.Build(skeleton, fault));
    }

    PlantGraftSource Source() const noexcept {
        PlantGraftSource source;
        source.skeleton = &skeleton;
        source.tree = &tree;
        return source;
    }

    PlantSkeleton skeleton;
    PlantSkeletonTree tree;
};

// 나무와 붙일 나무를 준비하고, 손으로 정한 자리에 붙인다.
struct GraftBed {
    explicit GraftBed(bool isGrown = true) noexcept : result(TestAllocator()) {
        BuildSmallPlant(host.skeleton);
        BuildTwig(twig.skeleton);
        if (isGrown) {
            FillGrowth(host.skeleton, 1, 4);
            FillGrowth(twig.skeleton, 5000, 3);
        }

        Finish();
    }

    void Finish() noexcept {
        host.Finish();
        twig.Finish();
    }

    Result<void> Join(Array<PlantGraft>& grafts, float radiusMatch = 1.0f) noexcept {
        PlantGraftStock stock(TestAllocator());
        const PlantGraftSource source = twig.Source();
        CHECK(stock.Build(Span<const PlantGraftSource>(&source, 1)));
        Array<float> radii(TestAllocator());
        for (uint32 at = 0; at < host.skeleton.branches.Size(); ++at) {
            const PlantBranch& branch = host.skeleton.branches[at];
            CHECK(radii.TryPushBack(
                branch.IsTrunk()
                    ? float{host.skeleton.points[host.skeleton.PointsOf(branch)[0]].radius}
                    : BranchBaseRadius(host.skeleton, host.tree, at)));
        }

        PlantSkeleton copy(TestAllocator());
        CHECK(copy.CopyFrom(host.skeleton));
        auto done =
            AttachPlantGrafts(radii.View(), Span<PlantGraft>(grafts.Data(), grafts.Size()), copy);
        if (done) {
            done = JoinPlantGrafts(stock, grafts.View(), host.tree, radii.View(), radiusMatch, copy,
                                   CancelToken());
        }

        result = Move(copy);
        return done;
    }

    // 붙인 결과가 규칙을 지키는지까지 본다.
    bool Joins(Span<const PlantGraft> wanted, float radiusMatch = 1.0f) noexcept {
        placed = Array<PlantGraft>(TestAllocator());
        CHECK(placed.TryAppend(wanted));
        return Join(placed, radiusMatch) && plant_body::IsValidSkeleton(result);
    }

    const PlantPoint& PointOf(usize branch, usize at) const noexcept {
        return result.points[result.PointsOf(result.branches[branch])[at]];
    }

    const PlantBudGrowth& BudOf(usize branch, usize at) const noexcept {
        return result.growth[result.PointsOf(result.branches[branch])[at]];
    }

    GraftPlant host;
    GraftPlant twig;
    PlantSkeleton result;
    Array<PlantGraft> placed{TestAllocator()};
};

inline PlantGraft GraftAt(uint32 branch, uint32 segment, float fraction, float scale = 1.0f,
                          const Quat& rotation = Quat::Identity()) noexcept {
    PlantGraft graft;
    graft.branch = branch;
    graft.segment = segment;
    graft.fraction = fraction;
    graft.scale = scale;
    graft.rotation = rotation;
    return graft;
}

// 키가 모두 다른지다. 0은 보지 않는다.
inline bool HasDistinctKeys(const PlantSkeleton& skeleton) noexcept {
    HashMap<uint64, uint32> seen(TestAllocator());
    for (const PlantBudGrowth& bud : skeleton.growth) {
        auto added = seen.Insert(uint64{bud.key}, 0u);
        if (bud.key == 0 || !added || added.Value() != InsertOutcome::Inserted) {
            return false;
        }
    }

    HashMap<uint64, uint32> branches(TestAllocator());
    for (const PlantBranch& branch : skeleton.branches) {
        auto added = branches.Insert(uint64{branch.key}, 0u);
        if (branch.key == 0 || !added || added.Value() != InsertOutcome::Inserted) {
            return false;
        }
    }

    return true;
}

inline bool IsSameGraftedPlant(const PlantSkeleton& left, const PlantSkeleton& right) noexcept {
    return left.points == right.points && left.growth == right.growth &&
           left.branches == right.branches && left.branchPoints == right.branchPoints &&
           left.nextBudNumber == right.nextBudNumber &&
           left.nextBranchNumber == right.nextBranchNumber;
}

} // namespace rocks::test::plant_graft
