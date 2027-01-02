#include "PosedSkeleton.h"

#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <IkRig/IkMath.h>
#include <PoseRetarget/RetargetPose.generated.h>
#include <PoseRetarget/RetargetSkeleton.h>
#include <PoseRetargetTools/RetargetMeshPoints.h>
#include <PoseRetargetTools/RetargetPoseAlign.h>

// 리타깃 pose를 상대에 맞추는 계산이다(Docs/Design/PoseRetarget 7.4절).
namespace rocks {

namespace {

using AlignIssue = RetargetAlignIssue::Kind;
using retarget_edit_detail::PosedSkeleton;

// 방향을 재는 두 자리의 비율의 차이다. UE와 같다.
constexpr double DirectionStep = 0.1;
// 이보다 짧으면 방향이 없다고 본다(cm).
constexpr double ShortestDirection = 1.0e-4;

// 맞출 본이 든 사슬의 짝과, 그 사슬에서의 번호다.
struct AlignPlace {
    const RetargetChain* align = nullptr;
    const RetargetChain* match = nullptr;
    uint32 link = 0;
};

// 사슬의 ratio에서의 자리다.
Vec3d PositionAt(const PosedSkeleton& skeleton, const RetargetChain& chain, double ratio) noexcept {
    const RetargetChainPoint point = chain.PointAt(ratio);
    const Span<const uint32> bones = chain.Bones();
    const Vec3d before = skeleton.Component(bones[point.link]).translation;
    return point.alpha <= 0.0
               ? before
               : Lerp(before, skeleton.Component(bones[point.link + 1]).translation, point.alpha);
}

bool IsDirection(const Vec3d& direction) noexcept {
    return direction.IsFinite() &&
           direction.LengthSquared() > ShortestDirection * ShortestDirection;
}

class PoseAligner {
public:
    PoseAligner(const RetargetAlignInput& input, NamePool& names, Array<RetargetAlignIssue>& issues,
                Allocator& allocator) noexcept
        : input_(input), names_(names), issues_(issues), align_(allocator), match_(allocator),
          places_(allocator), isWanted_(allocator) {
    }

    Result<RetargetPose> Run(RetargetAlignMethod method, Span<const Name> bones) noexcept {
        const bool isAll = bones.IsEmpty();
        // 모두 맞추기는 빈 pose에서 시작한다.
        const bool canRun = method != RetargetAlignMethod::Mesh ||
                            (HasPoints(input_.align) && HasPoints(input_.match));
        auto done = align_.Build(input_.align, isAll && canRun ? nullptr : input_.align.pose);
        done = done ? match_.Build(input_.match, input_.match.pose) : Move(done);
        if (done && canRun) {
            done = FindPlaces();
            done = done ? Want(bones) : Move(done);
            for (uint32 bone = 0; done && bone < isWanted_.Size(); ++bone) {
                if (isWanted_[bone] != 0) {
                    done = AlignBone(method, bone, !isAll);
                }
            }
        } else if (done) {
            done = AddMissingPoints();
        }

        RetargetPose made(places_.GetAllocator());
        done = done ? align_.Write(made) : Move(done);
        if (!done) {
            return Result<RetargetPose>::Failure(done.Error());
        }

        made.name = input_.align.pose != nullptr ? input_.align.pose->name : Name{};
        return Result<RetargetPose>::Success(Move(made));
    }

private:
    static bool HasPoints(const RetargetAlignSide& side) noexcept {
        return side.points != nullptr && !side.points->IsEmpty();
    }

    RetargetSide MatchSide() const noexcept {
        return input_.side == RetargetSide::Source ? RetargetSide::Target : RetargetSide::Source;
    }

    Result<void> AddIssue(AlignIssue kind, RetargetSide side, Name bone) noexcept {
        return issues_.TryPushBack(RetargetAlignIssue{kind, side, bone});
    }

    Result<void> AddMissingPoints() noexcept {
        auto done = HasPoints(input_.align)
                        ? Result<void>::Success()
                        : AddIssue(AlignIssue::NoMeshPoints, input_.side, Name{});
        return done && !HasPoints(input_.match)
                   ? AddIssue(AlignIssue::NoMeshPoints, MatchSide(), Name{})
                   : Move(done);
    }

    const RetargetChain& AlignChain(const RetargetChainPair& pair) const noexcept {
        const bool isSource = input_.side == RetargetSide::Source;
        return input_.align.skeleton->Chains()[isSource ? pair.source : pair.target];
    }

    const RetargetChain& MatchChain(const RetargetChainPair& pair) const noexcept {
        const bool isSource = input_.side == RetargetSide::Source;
        return input_.match.skeleton->Chains()[isSource ? pair.target : pair.source];
    }

    // 본마다 상대를 찾는다. 두 사슬에 들었으면 앞의 짝이다.
    Result<void> FindPlaces() noexcept {
        if (auto sized = places_.TryResize(align_.Bones().BoneCount()); !sized) {
            return sized;
        }

        for (const RetargetChainPair& pair : input_.pairs) {
            const RetargetChain& chain = AlignChain(pair);
            for (uint32 link = 0; link < chain.Bones().Size(); ++link) {
                AlignPlace& place = places_[chain.Bones()[link]];
                // 가상 본의 자세는 다른 본에서 나온다. 돌려도 쓰이지 않는다.
                if (place.align == nullptr && !align_.Bones().IsVirtual(chain.Bones()[link])) {
                    place = AlignPlace{&chain, &MatchChain(pair), link};
                }
            }
        }

        return Result<void>::Success();
    }

    Result<void> Want(Span<const Name> bones) noexcept {
        if (auto sized = isWanted_.TryResize(places_.Size()); !sized) {
            return sized;
        }

        for (uint32 bone = 0; bones.IsEmpty() && bone < places_.Size(); ++bone) {
            const bool isPelvis = static_cast<int32>(bone) == align_.Pelvis();
            isWanted_[bone] = isPelvis || places_[bone].align != nullptr ? 1 : 0;
        }

        for (const Name name : bones) {
            const int32 bone = align_.Bones().FindBone(name);
            if (bone >= 0) {
                isWanted_[static_cast<usize>(bone)] = 1;
            } else if (auto added = AddIssue(AlignIssue::MissingBone, input_.side, name); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    Result<void> AlignBone(RetargetAlignMethod method, uint32 bone, bool isChosen) noexcept {
        if (static_cast<int32>(bone) == align_.Pelvis()) {
            return AlignPelvis(bone);
        }

        const AlignPlace& place = places_[bone];
        const Name name = align_.Bones().BoneName(bone);
        if (place.align == nullptr) {
            return isChosen ? AddIssue(AlignIssue::UnmappedBone, input_.side, name)
                            : Result<void>::Success();
        }

        const uint32 other = place.match->Bones()[place.align->NearestIn(*place.match, place.link)];
        switch (method) {
        case RetargetAlignMethod::Direction:
            return AlignDirection(place, bone, isChosen);
        case RetargetAlignMethod::LocalAxes:
            SetRotation(bone, match_.LocalRotation(other));
            return Result<void>::Success();
        case RetargetAlignMethod::GlobalAxes:
            SetRotation(bone,
                        align_.ParentRotation(bone).Conjugate() * match_.Component(other).rotation);
            return Result<void>::Success();
        case RetargetAlignMethod::Mesh:
            return AlignMesh(bone, other);
        }

        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Result<void> AlignDirection(const AlignPlace& place, uint32 bone, bool isChosen) noexcept {
        const Name name = align_.Bones().BoneName(bone);
        if (place.link + 1 == place.align->Bones().Size()) {
            return isChosen ? AddIssue(AlignIssue::ChainEnd, input_.side, name)
                            : Result<void>::Success();
        }

        const double start = place.align->Ratios()[place.link];
        const double end = math::Min(start + DirectionStep, 1.0);
        return TurnToward(
            bone, PositionAt(align_, *place.align, end) - PositionAt(align_, *place.align, start),
            PositionAt(match_, *place.match, end) - PositionAt(match_, *place.match, start));
    }

    Result<void> AlignMesh(uint32 bone, uint32 other) noexcept {
        const Name name = align_.Bones().BoneName(bone);
        Vec3d from = Vec3d::Zero();
        Vec3d to = Vec3d::Zero();
        if (!CenterOf(align_, *input_.align.points, bone, from)) {
            return AddIssue(AlignIssue::NoVertices, input_.side, name);
        }

        if (!CenterOf(match_, *input_.match.points, other, to)) {
            return AddIssue(AlignIssue::NoVertices, MatchSide(), name);
        }

        return TurnToward(bone, from - align_.Component(bone).translation,
                          to - match_.Component(other).translation);
    }

    // bone과 그 자손에 가장 많이 묶인 정점들의, 지금 pose에서의 무게중심이다. 없으면 거짓이다.
    static bool CenterOf(const PosedSkeleton& skeleton, const RetargetMeshPoints& points,
                         uint32 bone, Vec3d& center) noexcept {
        Vec3d sum = Vec3d::Zero();
        double weight = 0.0;
        for (const RetargetMeshPoints::Part& part : points.Parts()) {
            // 정점의 가중치를 모두 더하면 1이므로, 몫의 합이 정점의 수다.
            if (!skeleton.Bones().IsAncestorOrSelf(bone, part.dominant)) {
                continue;
            }

            auto local = skeleton.ReferenceComponent(part.bone).TryInverseTransformPoint(
                part.weightedPosition * (1.0 / part.weight));
            if (local) {
                sum += skeleton.Component(part.bone).TransformPoint(local.Value()) * part.weight;
                weight += part.weight;
            }
        }

        if (weight > 0.0) {
            center = sum * (1.0 / weight);
        }

        return weight > 0.0;
    }

    Result<void> AlignPelvis(uint32 bone) noexcept {
        for (const RetargetChainPair& pair : input_.pairs) {
            const RetargetChain& chain = AlignChain(pair);
            const RetargetChain& other = MatchChain(pair);
            if (IsSpine(chain, other)) {
                return TurnToward(bone,
                                  PositionAt(align_, chain, 1.0) - PositionAt(align_, chain, 0.0),
                                  PositionAt(match_, other, 1.0) - PositionAt(match_, other, 0.0));
            }
        }

        return AddIssue(AlignIssue::NoSpine, input_.side, align_.Bones().BoneName(bone));
    }

    // 두 쪽 모두 골반에서 시작하거나 그 아래에서 시작하고, 어느 쪽이든 이름이 척추인지다.
    bool IsSpine(const RetargetChain& chain, const RetargetChain& other) const noexcept {
        const int32 pelvis = align_.Pelvis();
        const int32 otherPelvis = match_.Pelvis();
        return pelvis >= 0 && otherPelvis >= 0 &&
               align_.Bones().IsAncestorOrSelf(static_cast<uint32>(pelvis), chain.Bones()[0]) &&
               match_.Bones().IsAncestorOrSelf(static_cast<uint32>(otherPelvis),
                                               other.Bones()[0]) &&
               (HasSpineName(chain.ChainName()) || HasSpineName(other.ChainName()));
    }

    bool HasSpineName(Name name) const noexcept {
        auto text = names_.Acquire(name);
        return text && text.Value().View().Contains("spine");
    }

    // from을 to로 가장 짧게 돌리는 회전을 지금의 회전에 더한다.
    Result<void> TurnToward(uint32 bone, const Vec3d& from, const Vec3d& to) noexcept {
        if (!IsDirection(from) || !IsDirection(to)) {
            return AddIssue(AlignIssue::NoDirection, IsDirection(from) ? MatchSide() : input_.side,
                            align_.Bones().BoneName(bone));
        }

        const Quatd parent = align_.ParentRotation(bone);
        SetRotation(bone, parent.Conjugate() * ik_math::RotationBetween(from, to) * parent *
                              align_.LocalRotation(bone));
        return Result<void>::Success();
    }

    void SetRotation(uint32 bone, const Quatd& rotation) noexcept {
        if (auto unit = rotation.TryNormalize()) {
            align_.SetLocalRotation(bone, unit.Value());
        }
    }

    const RetargetAlignInput& input_;
    NamePool& names_;
    Array<RetargetAlignIssue>& issues_;
    PosedSkeleton align_;
    PosedSkeleton match_;
    // 본마다 하나다. 상대가 없으면 align이 null이다.
    Array<AlignPlace> places_;
    Array<uint8> isWanted_;
};

// 짝지은 본 가운데 골반의 아래에 있고 가장 낮은 것이다. 없으면 −1이다.
int32 LowestBone(const RetargetAlignInput& input, const PosedSkeleton& skeleton) noexcept {
    int32 lowest = -1;
    for (const RetargetChainPair& pair : input.pairs) {
        const uint32 number = input.side == RetargetSide::Source ? pair.source : pair.target;
        for (const uint32 bone : input.align.skeleton->Chains()[number].Bones()) {
            const bool isCarried =
                skeleton.Bones().IsAncestorOrSelf(static_cast<uint32>(skeleton.Pelvis()), bone);
            if (isCarried && !skeleton.Bones().IsVirtual(bone) &&
                (lowest < 0 || skeleton.Component(bone).translation.z <
                                   skeleton.Component(static_cast<uint32>(lowest)).translation.z)) {
                lowest = static_cast<int32>(bone);
            }
        }
    }

    return lowest;
}

} // namespace

Result<RetargetPose> AlignRetargetPose(const RetargetAlignInput& input, RetargetAlignMethod method,
                                       Span<const Name> bones, NamePool& names,
                                       Array<RetargetAlignIssue>& issues,
                                       Allocator& allocator) noexcept {
    return PoseAligner(input, names, issues, allocator).Run(method, bones);
}

Result<Vec3> SnapRetargetPoseToGround(const RetargetAlignInput& input, Name bone,
                                      Array<RetargetAlignIssue>& issues,
                                      Allocator& allocator) noexcept {
    PosedSkeleton skeleton(allocator);
    if (auto built = skeleton.Build(input.align, input.align.pose); !built) {
        return Result<Vec3>::Failure(built.Error());
    }

    const Vec3 offset = input.align.pose != nullptr ? input.align.pose->pelvisOffset : Vec3::Zero();
    const auto skip = [&](AlignIssue kind, Name name) noexcept {
        auto added = issues.TryPushBack(RetargetAlignIssue{kind, input.side, name});
        return added ? Result<Vec3>::Success(offset) : Result<Vec3>::Failure(added.Error());
    };
    if (skeleton.Pelvis() < 0) {
        return skip(AlignIssue::MissingPelvis, input.align.skeleton->PelvisBone());
    }

    const int32 chosen =
        bone.IsNone() ? LowestBone(input, skeleton) : skeleton.Bones().FindBone(bone);
    if (chosen < 0) {
        return skip(bone.IsNone() ? AlignIssue::UnmappedBone : AlignIssue::MissingBone, bone);
    }

    const uint32 index = static_cast<uint32>(chosen);
    if (!skeleton.Bones().IsAncestorOrSelf(static_cast<uint32>(skeleton.Pelvis()), index)) {
        return skip(AlignIssue::NotUnderPelvis, bone);
    }

    const double rise =
        skeleton.ReferenceComponent(index).translation.z - skeleton.Component(index).translation.z;
    return Result<Vec3>::Success(
        Vec3(offset.x, offset.y, static_cast<float>(static_cast<double>(offset.z) + rise)));
}

Result<double> RetargetPelvisHeight(const RetargetAlignSide& side, Allocator& allocator) noexcept {
    PosedSkeleton skeleton(allocator);
    if (auto built = skeleton.Build(side, side.pose); !built) {
        return Result<double>::Failure(built.Error());
    }

    if (skeleton.Pelvis() < 0) {
        return Result<double>::Failure(ErrorCode::NotFound);
    }

    const RetargetPoseScale& scale = side.skeleton->PoseScale();
    const Vec3d position = skeleton.Component(static_cast<uint32>(skeleton.Pelvis())).translation;
    return Result<double>::Success(scale.Scale(position, scale.restPivot).z);
}

Vec3 LiftRetargetPelvis(const Vec3& pelvisOffset, double lowestPoint) noexcept {
    return Vec3(pelvisOffset.x, pelvisOffset.y, static_cast<float>(math::Abs(lowestPoint)));
}

} // namespace rocks
