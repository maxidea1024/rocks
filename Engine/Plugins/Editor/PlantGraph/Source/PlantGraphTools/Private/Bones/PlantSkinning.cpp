// 줄기의 가중치와 잎이 따르는 본(Docs/Design/Foliage 18.3, 18.4절 — UE RemoveUnwantedSkinWeights,
// AssignBoneIDsToFoliage).
#include "../Body/PlantBodyWork.h"
#include "PlantBoneLookup.h"

#include <PlantGraphTools/Bones/PlantSkinning.h>

namespace rocks::plant {

namespace {

// 이만큼의 가지마다 취소를 본다.
constexpr usize BranchesPerWeighing = 16;

// 제 본의 몫이 1일 때, distance만큼 떨어진 본의 몫이다.
float ShareAt(float radius, float distance) noexcept {
    // 아주 가는 가지에서 제곱이 0이 되지 않게 비율로 셈한다.
    const float ratio = radius > 0.0f ? distance / radius : 0.0f;
    return radius > 0.0f ? 1.0f / (1.0f + ratio * ratio) : 0.0f;
}

// 내린다. 반반일 때 이웃이 제 본보다 커지지 않게 나머지를 제 본이 갖는다.
uint16 PackShare(float share, float sum) noexcept {
    return static_cast<uint16>(share / sum * static_cast<float>(PlantBoneWeights::Total));
}

// 가지 하나의 고리마다 가중치를 정한다. 고리는 가지의 점과 차례가 같다.
class BranchWeigher {
public:
    BranchWeigher(const PlantBody& body, const PlantBones& bones, usize branch) noexcept
        : body_(body), bones_(bones),
          points_(body.skeleton.PointsOf(body.skeleton.branches[branch])),
          chain_(bones.chains[branch]), baseRadius_(body.baseRadii[branch]),
          own_(chain_.firstBone) {
    }

    void Run(Span<const PlantTrunkVertex> vertices, Span<PlantBoneWeights> weights) noexcept {
        PlantBoneWeights ring;
        for (usize index = 0; index < vertices.Size(); ++index) {
            if (index == 0 || vertices[index].point != vertices[index - 1].point) {
                MoveTo(vertices[index].point);
                ring = Weigh();
            }

            weights[index] = ring;
        }
    }

private:
    void MoveTo(uint32 point) noexcept {
        while (points_[at_] != point) {
            ++at_;
            along_ += Distance(PositionOf(at_ - 1), PositionOf(at_));
        }

        const uint32 last = chain_.firstBone + chain_.boneCount - 1;
        while (own_ < last && bones_.bones[own_ + 1].pointInBranch <= at_) {
            ++own_;
        }
    }

    const Vec3& PositionOf(usize at) const noexcept {
        return body_.skeleton.points[points_[at]].position;
    }

    PlantBoneWeights Weigh() const noexcept {
        const PlantBone& own = bones_.bones[own_];
        const float radius = at_ == 0 ? baseRadius_ : body_.skeleton.points[points_[at_]].radius;
        const float before = ShareAt(radius, along_ - own.along);
        const bool hasNext = own_ + 1 < chain_.firstBone + chain_.boneCount;
        const float after = hasNext ? ShareAt(radius, bones_.bones[own_ + 1].along - along_) : 0.0f;
        const float sum = 1.0f + before + after;
        PlantBoneWeights out;
        out.bones[0] = static_cast<uint16>(own_);
        out.weights[1] = PackShare(before, sum);
        out.bones[1] = out.weights[1] > 0 ? static_cast<uint16>(own.parent) : uint16{0};
        out.weights[2] = PackShare(after, sum);
        out.bones[2] = out.weights[2] > 0 ? static_cast<uint16>(own_ + 1) : uint16{0};
        out.weights[0] =
            static_cast<uint16>(PlantBoneWeights::Total - out.weights[1] - out.weights[2]);
        return out;
    }

    const PlantBody& body_;
    const PlantBones& bones_;
    Span<const uint32> points_;
    const PlantBoneChain& chain_;
    float baseRadius_;
    // 지금 점과 그 점의 제 본이다.
    usize at_ = 0;
    float along_ = 0.0f;
    uint32 own_;
};

} // namespace

Result<void> WeighPlantTrunk(const PlantBody& body, const PlantBones& bones,
                             WorkerScheduler* scheduler, Array<PlantBoneWeights>& weights,
                             const CancelToken& cancel) noexcept {
    if (auto sized = weights.TryResize(body.mesh.vertices.Size()); !sized) {
        return sized;
    }

    const PlantBodyWork work{weights.GetAllocator(), scheduler, cancel};
    return work.ForEach(
        body.mesh.parts.Size(), BranchesPerWeighing,
        [&](usize begin, usize end) noexcept -> ErrorCode {
            for (usize branch = begin; branch < end; ++branch) {
                const PlantTrunkPart& part = body.mesh.parts[branch];
                BranchWeigher(body, bones, branch)
                    .Run(body.mesh.vertices.View().Slice(part.firstVertex, part.vertexCount),
                         weights.View().Slice(part.firstVertex, part.vertexCount));
            }

            return ErrorCode::None;
        });
}

uint32 BoneOfPlantLeaf(const PlantBones& bones, const PlantLeaf& leaf) noexcept {
    // 비율은 가지의 끝에서만 1이다.
    return LastBoneAt(bones, leaf.branch, leaf.segment + (leaf.fraction >= 1.0f ? 1u : 0u));
}

} // namespace rocks::plant
