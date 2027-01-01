// 자라는 동안의 잎(Docs/Design/Foliage 16.5절의 차례 14).
#include "PlantLeafing.h"

#include "PlantPhyllotaxy.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/VectorUtility.h>

namespace rocks::plant {

namespace {

// 마디의 두 끝의 isTriggered를 섞은 값이 이보다 크면 잎이 없다.
constexpr float MostTriggered = 0.8f;
// 이보다 작은 잎은 놓지 않는다.
constexpr float SmallestLeaf = 1.0e-6f;
// developmentTime이 1일 때 잎이 다 자라는 해다.
constexpr float LongestDevelopment = 100.0f;

// 잎을 놓을 자리다. 눈의 값이거나 두 눈의 사이다.
struct LeafSpot {
    PlantBudFrame frame;
    Vec3 position;
    float ethylene = 0.0f;
    float scale = 0.0f;
    float triggered = 0.0f;
};

LeafSpot MixSpots(const LeafSpot& start, const LeafSpot& end, float amount) noexcept {
    const auto mixed = [amount](const Vec3& from, const Vec3& to) noexcept {
        return Lerp(from, to, amount).NormalizedOr(to);
    };
    LeafSpot spot;
    spot.frame.apical = mixed(start.frame.apical, end.frame.apical);
    spot.frame.axillary = mixed(start.frame.axillary, end.frame.axillary);
    spot.frame.up = mixed(start.frame.up, end.frame.up);
    spot.position = Lerp(start.position, end.position, amount);
    spot.ethylene = math::Lerp(start.ethylene, end.ethylene, amount);
    spot.scale = math::Lerp(start.scale, end.scale, amount);
    spot.triggered = math::Lerp(start.triggered, end.triggered, amount);
    return spot;
}

// 잎의 앞이 forward, 위가 up 쪽인 회전이다.
Quat LeafRotation(const Vec3& forward, const Vec3& up) noexcept {
    Vec3 first;
    Vec3 second;
    math::FindBestAxisVectors(forward, first, second);
    const Vec3 side = Cross(up, forward).NormalizedOr(first);
    const Vec3 top = Cross(forward, side);
    auto rotation = Quat::TryFromRotationMatrix(Mat4::FromRows(
        Vec4(forward.x, forward.y, forward.z, 0.0f), Vec4(side.x, side.y, side.z, 0.0f),
        Vec4(top.x, top.y, top.z, 0.0f), Vec4(0.0f, 0.0f, 0.0f, 1.0f)));
    return rotation ? rotation.Value() : Quat::Identity();
}

class BranchLeaves {
public:
    BranchLeaves(const PlantGrowthStep& step, const PlantMesh& mesh, Array<PlantShadowMesh>& leaves,
                 usize maxLeaves) noexcept
        : foliage_(step.settings.foliage), place_(step.settings.PhyllotaxyOfLeaves()),
          random_(step.random), state_(step.state), mesh_(mesh), leaves_(leaves),
          maxLeaves_(maxLeaves), spots_(step.state.buds.GetAllocator()) {
    }

    Result<void> Place(const GrowingBranch& branch) noexcept {
        const uint32 age = state_.branches[branch.trunk].plantAge;
        const float grown = age > 0 ? static_cast<float>(age - 1) : 0.0f;
        maturity_ =
            math::Clamp(grown / (LongestDevelopment * foliage_.developmentTime + 1.0f), 0.0f, 1.0f);
        if (maturity_ <= 0.0f || foliage_.density <= 0) {
            return Result<void>::Success();
        }

        key_ = branch.key;
        number_ = branch.number;
        positionCount_ = 0;
        leafCount_ = 0;
        if (auto gathered = Gather(branch); !gathered) {
            return gathered;
        }

        // Gather는 끝에서부터 담는다.
        for (usize index = spots_.Size(); index-- > 1;) {
            for (int32 step = 1; step <= foliage_.density; ++step) {
                const float amount =
                    static_cast<float>(step) / static_cast<float>(foliage_.density);
                const LeafSpot spot = MixSpots(spots_[index], spots_[index - 1], amount);
                if (spot.ethylene > foliage_.ethyleneThreshold || spot.triggered > MostTriggered) {
                    continue;
                }

                if (auto placed = PlaceWhorl(spot); !placed) {
                    return placed;
                }
            }
        }

        return Result<void>::Success();
    }

private:
    // 끝에서 뿌리로 가며 잎이 모두 진 마디의 앞까지 담는다.
    Result<void> Gather(const GrowingBranch& branch) noexcept {
        spots_.Clear();
        uint32 at = branch.last;
        while (at != NoPlantIndex) {
            LeafSpot spot = SpotAt(at);
            const bool isAttach = at == branch.attach;
            if (isAttach) {
                // 부모의 방향이 아니라 이 가지가 나온 방향이다.
                spot.frame = spots_[spots_.Size() - 1].frame;
            }

            const float threshold = foliage_.ethyleneThreshold;
            if (!spots_.IsEmpty() && spot.ethylene > threshold &&
                spots_[spots_.Size() - 1].ethylene > threshold) {
                break;
            }

            if (auto added = spots_.TryPushBack(spot); !added) {
                return added;
            }

            at = isAttach ? NoPlantIndex : state_.buds[at].previous;
        }

        return Result<void>::Success();
    }

    LeafSpot SpotAt(uint32 index) const noexcept {
        const GrowingBud& bud = state_.buds[index];
        const PlantBudHormones& hormones = bud.growth.hormones;
        const PlantBudDirections& ways = bud.growth.directions;
        const float kept = math::Lerp(hormones.ethylene, 0.0f, hormones.apical);
        LeafSpot spot;
        spot.frame = {ways.apical, ways.axillary, ways.up};
        spot.position = bud.point.position;
        spot.ethylene = math::Lerp(hormones.ethylene, kept, foliage_.auxinRetention);
        const float aged = foliage_.ethyleneThreshold > 0.0f
                               ? math::Clamp(spot.ethylene / foliage_.ethyleneThreshold, 0.0f, 1.0f)
                               : 1.0f;
        spot.scale = math::Lerp(foliage_.startScale, foliage_.endScale, aged) * maturity_;
        spot.triggered = bud.growth.status.isTriggered ? 1.0f : 0.0f;
        return spot;
    }

    Result<void> PlaceWhorl(const LeafSpot& spot) noexcept {
        const Vec3 apical = spot.frame.apical;
        if (positionCount_ == 0) {
            firstApical_ = apical;
            firstAxillary_ = place_.isReset
                                 ? Cross(apical, spot.frame.up).NormalizedOr(spot.frame.axillary)
                                 : spot.frame.axillary;
            firstAxillary_ = TurnAbout(apical, math::DegreesToRadians(place_.offset))
                                 .RotateVector(firstAxillary_);
        }

        const uint32 position = positionCount_++;
        const Quat around =
            TurnAbout(firstApical_, PhyllotaxyTurn(place_) * static_cast<float>(position));
        const Vec3 axillary =
            TurnBetween(firstApical_, apical).RotateVector(around.RotateVector(firstAxillary_));
        const int32 count =
            PhyllotaxyCount(place_, random_, key_, PlantRandomUse::LeafCount, position);
        for (int32 index = 0; index < count; ++index) {
            const bool isMissing = random_.Value(key_, PlantRandomUse::LeafFall, 0, leafCount_++) <
                                   foliage_.abscisicAcid;
            if (isMissing || spot.scale <= SmallestLeaf) {
                continue;
            }

            const float turn =
                2.0f * math::Pi<float> * static_cast<float>(index) / static_cast<float>(count);
            if (auto placed = PlaceLeaf(spot, TurnAbout(apical, turn).RotateVector(axillary));
                !placed) {
                return placed;
            }
        }

        return Result<void>::Success();
    }

    Result<void> PlaceLeaf(const LeafSpot& spot, const Vec3& side) noexcept {
        if (leaves_.Size() >= maxLeaves_) {
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        const Vec3& apical = spot.frame.apical;
        const Vec3 hinge = Cross(side, apical);
        const Vec3 forward =
            TurnAbout(hinge, -math::DegreesToRadians(place_.axilAngle)).RotateVector(apical);
        const Vec3 up = place_.flatten > 0.0f ? spot.frame.up : Cross(hinge, forward);
        const Quat flatten = FlattenTurn(place_, apical, spot.frame.up, side);
        PlantShadowMesh leaf;
        leaf.mesh = &mesh_;
        leaf.branch = number_;
        leaf.placement.translation = Vec3d(spot.position);
        leaf.placement.rotation =
            Quatd(LeafRotation(flatten.RotateVector(forward), flatten.RotateVector(up)));
        const double scale = spot.scale;
        leaf.placement.scale = Vec3d(scale, scale, scale);
        return leaves_.TryPushBack(leaf);
    }

    const PlantFoliageSettings& foliage_;
    const PlantPhyllotaxySettings& place_;
    const PlantRandom& random_;
    const PlantGrowthState& state_;
    const PlantMesh& mesh_;
    Array<PlantShadowMesh>& leaves_;
    const usize maxLeaves_;
    Array<LeafSpot> spots_;
    Vec3 firstApical_;
    Vec3 firstAxillary_;
    uint64 key_ = 0;
    uint32 number_ = 0;
    uint32 positionCount_ = 0;
    uint32 leafCount_ = 0;
    float maturity_ = 0.0f;
};

} // namespace

Result<void> PlacePlantLeaves(const PlantGrowthStep& step, const PlantMesh& mesh,
                              Array<PlantShadowMesh>& leaves, const CancelToken& cancel,
                              usize maxLeaves) noexcept {
    BranchLeaves placing(step, mesh, leaves, maxLeaves);
    for (const GrowingBranch& branch : step.state.branches) {
        if (auto checked = cancel.CheckCancelled(); !checked) {
            return checked;
        }

        if (auto placed = placing.Place(branch); !placed) {
            return placed;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::plant
