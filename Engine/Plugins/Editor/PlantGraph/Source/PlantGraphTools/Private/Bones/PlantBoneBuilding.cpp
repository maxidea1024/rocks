// 본을 놓는 곳, 회전, 바람 묶음(Docs/Design/Foliage 18.2, 18.5절 — UE FBoneFacade::CreateBoneData,
// ApplyBoneReduction).
#include "PlantBoneLookup.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/VectorUtility.h>
#include <Core/Move.h>
#include <PlantGraphTools/Bones/PlantBoneBuilding.h>

namespace rocks::plant {

namespace {

// 수를 줄일 때 반올림 오차로 하나가 더 남지 않게 한다.
constexpr float CountTolerance = 1.0e-4f;
// 두 방향의 내적이 이보다 작으면 꼭 반대쪽으로 본다.
constexpr float OppositeDot = -0.99999f;

class BoneBuilder {
public:
    BoneBuilder(float strength, const PlantBody& body, const PlantSkeletonTree& tree,
                PlantBones& bones) noexcept
        : strength_(strength), body_(body), tree_(tree), bones_(bones),
          hasRing_(bones.bones.GetAllocator()), candidates_(bones.bones.GetAllocator()) {
    }

    Result<void> Run() noexcept {
        auto done = FindRings();
        if (done) {
            done = bones_.chains.TryResize(body_.skeleton.branches.Size());
        }

        if (done) {
            done = bones_.bones.TryPushBack(PlantBone());
        }

        for (const uint32 branch : tree_.Order()) {
            if (done) {
                done = PlaceBranch(branch);
            }

            if (done) {
                TurnBranch(branch);
            }
        }

        if (done) {
            ChooseWindGroups();
        }

        return done;
    }

private:
    // 줄이면서 고리가 빠진 점을 가린다.
    Result<void> FindRings() noexcept {
        auto sized = hasRing_.TryResize(body_.skeleton.points.Size());
        if (sized) {
            for (const PlantTrunkVertex& vertex : body_.mesh.vertices) {
                hasRing_[vertex.point] = true;
            }
        }

        return sized;
    }

    const Vec3& PositionOf(uint32 point) const noexcept {
        return body_.skeleton.points[point].position;
    }

    Result<void> PlaceBranch(uint32 branch) noexcept {
        const Span<const uint32> points = PointsOf(branch);
        const Span<const uint32> children = tree_.Children(branch);
        const bool hasMesh = body_.mesh.parts[branch].vertexCount > 0;
        PlantBoneChain& chain = bones_.chains[branch];
        chain.firstBone = static_cast<uint32>(bones_.bones.Size());
        parent_ = 0;
        if (tree_.Parent(branch) != PlantSkeletonTree::NoBranch) {
            parent_ = LastBoneAt(bones_, tree_.Parent(branch), tree_.AttachIndex(branch));
        }

        float along = 0.0f;
        usize child = 0;
        candidates_.Clear();
        auto placed = AddBone(branch, {.pointInBranch = 0, .along = 0.0f});
        for (uint32 at = 0; placed && at < points.Size(); ++at) {
            along += at > 0 ? Distance(PositionOf(points[at - 1]), PositionOf(points[at])) : 0.0f;
            bool isFork = false;
            for (; child < children.Size() && tree_.AttachIndex(children[child]) == at; ++child) {
                isFork = true;
            }

            if (at == 0) {
                continue;
            }

            if (isFork) {
                placed = AddCandidates(branch, true);
                if (placed) {
                    placed = AddBone(branch, {.pointInBranch = at, .along = along});
                }
            } else if (body_.origins[points[at]].fraction == 0.0f &&
                       (!hasMesh || hasRing_[points[at]])) {
                placed = candidates_.TryPushBack({.pointInBranch = at, .along = along});
            }
        }

        if (placed) {
            placed = AddCandidates(branch, false);
        }

        chain.boneCount = static_cast<uint32>(bones_.bones.Size()) - chain.firstBone;
        chain.length = along;
        return placed;
    }

    // 본을 놓을 수 있는 점이다.
    struct Candidate {
        uint32 pointInBranch = 0;
        float along = 0.0f;
    };

    // 모은 후보에서 고르게 골라 놓고 비운다. isClosed는 바로 뒤에 놓기로 정한 본이 있는지다.
    Result<void> AddCandidates(uint32 branch, bool isClosed) noexcept {
        const usize count = candidates_.Size();
        const auto fewer =
            static_cast<usize>(strength_ * static_cast<float>(count) + CountTolerance);
        const usize kept = count - math::Min(fewer, count);
        // 뒤의 본까지 한 칸으로 센다.
        const usize extra = isClosed ? 1 : 0;
        for (usize index = 1; index <= kept; ++index) {
            const usize steps = kept + extra;
            const usize chosen = (index * (count + extra) + steps - 1) / steps;
            if (auto added = AddBone(branch, candidates_[chosen - 1]); !added) {
                return added;
            }
        }

        candidates_.Clear();
        return Result<void>::Success();
    }

    Result<void> AddBone(uint32 branch, const Candidate& place) noexcept {
        const auto index = static_cast<uint32>(bones_.bones.Size());
        if (index >= PlantBones::MaxBones) {
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        PlantBone bone;
        bone.parent = parent_;
        bone.branch = branch;
        bone.pointInBranch = place.pointInBranch;
        bone.along = place.along;
        bone.position = PositionOf(PointsOf(branch)[place.pointInBranch]);
        parent_ = index;
        return bones_.bones.TryPushBack(bone);
    }

    Span<const uint32> PointsOf(uint32 branch) const noexcept {
        return body_.skeleton.PointsOf(body_.skeleton.branches[branch]);
    }

    void TurnBranch(uint32 branch) noexcept {
        const PlantBoneChain& chain = bones_.chains[branch];
        const Span<const uint32> points = PointsOf(branch);
        const uint32 end = chain.firstBone + chain.boneCount;
        for (uint32 index = chain.firstBone; index < end; ++index) {
            PlantBone& bone = bones_.bones[index];
            const Vec3 target = index + 1 < end ? bones_.bones[index + 1].position
                                                : PositionOf(points[points.Size() - 1]);
            const Vec3 forward =
                (target - bone.position).NormalizedOr(DirectionAround(points, bone));
            bone.rotation = TurnedTo(bones_.bones[bone.parent].rotation, forward);
        }
    }

    // 다음 본이 같은 자리일 때의 방향이다.
    Vec3 DirectionAround(Span<const uint32> points, const PlantBone& bone) const noexcept {
        for (usize at = bone.pointInBranch + 1; at < points.Size(); ++at) {
            if (PositionOf(points[at]) != bone.position) {
                return (PositionOf(points[at]) - bone.position).NormalizedOr(Vec3::Up());
            }
        }

        for (usize at = bone.pointInBranch; at > 0; --at) {
            if (PositionOf(points[at - 1]) != bone.position) {
                return (bone.position - PositionOf(points[at - 1])).NormalizedOr(Vec3::Up());
            }
        }

        return body_.skeleton.HasGrowth() ? body_.skeleton.growth[points[points.Size() - 1]]
                                                .directions.apical.NormalizedOr(Vec3::Up())
                                          : Vec3::Up();
    }

    // from을 가장 짧게 돌려 +X가 forward를 보게 한다.
    static Quat TurnedTo(const Quat& from, const Vec3& forward) noexcept {
        const Vec3 old = from.GetAxisX();
        const Quat turn = Dot(old, forward) < OppositeDot
                              ? Quat::FromUnitAxisAngle(from.GetAxisZ(), math::Pi<float>)
                              : Quat::Identity();
        // 반 바퀴를 돌린 뒤에는 남은 각이 아주 작다.
        const Quat turned = turn * from;
        const Quat rest = math::FindBetweenNormals(turned.GetAxisX(), forward);
        const Quat whole = rest * turned;
        // 깊은 나무에서 오차가 쌓이지 않게 한다.
        auto unit = whole.TryNormalize();
        return unit ? unit.Value() : whole;
    }

    void ChooseWindGroups() noexcept {
        const Span<const float> radii = body_.baseRadii.View();
        if (radii.IsEmpty()) {
            return;
        }

        float thinnest = radii[0];
        float thickest = radii[0];
        for (const float radius : radii) {
            thinnest = math::Min(thinnest, radius);
            thickest = math::Max(thickest, radius);
        }

        const float range = thickest - thinnest;
        for (usize branch = 0; branch < radii.Size(); ++branch) {
            const float thinness = range > 0.0f ? (thickest - radii[branch]) / range : 0.0f;
            bones_.chains[branch].windGroup = static_cast<uint32>(
                thinness * static_cast<float>(PlantBones::WindGroups - 1) + 0.5f);
        }

        // 부모는 자식보다 가는 묶음에 들지 않는다. 반올림은 차례를 바꾸지 않으므로 묶음끼리 견준다.
        const Span<const uint32> order = tree_.Order();
        for (usize at = order.Size(); at > 0; --at) {
            const uint32 parent = tree_.Parent(order[at - 1]);
            if (parent != PlantSkeletonTree::NoBranch) {
                uint32& group = bones_.chains[parent].windGroup;
                group = math::Min(group, bones_.chains[order[at - 1]].windGroup);
            }
        }
    }

    float strength_;
    const PlantBody& body_;
    const PlantSkeletonTree& tree_;
    PlantBones& bones_;
    Array<bool> hasRing_;
    // 마지막으로 정한 본 뒤의 점들이다.
    Array<Candidate> candidates_;
    uint32 parent_ = 0;
};

} // namespace

Result<void> BuildPlantBones(const PlantBoneReductionSettings& settings, const PlantBody& body,
                             const PlantSkeletonTree& tree, PlantBones& bones) noexcept {
    if (auto valid = PlantBoneReductionSettings::Validate(settings); !valid) {
        return valid;
    }

    PlantBones built(bones.bones.GetAllocator());
    auto done = BoneBuilder(settings.strength, body, tree, built).Run();
    if (done) {
        bones = Move(built);
    }

    return done;
}

} // namespace rocks::plant
