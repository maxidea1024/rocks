#include "ChainCurveFit.h"
#include "ChainRetargetStep.h"

#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <IkRig/IkMath.h>
#include <PoseRetarget/RetargetChainSettings.generated.h>
#include <PoseRetarget/RetargetDrivenCopy.h>

namespace rocks {

namespace {

// 리타깃 pose에서 뼈가 이보다 짧으면 늘어난 비율을 재지 않는다(cm).
constexpr double MinimumStretchLength = 1.0e-4;
// 뼈가 이보다 짧으면 비율 대신 원본이 벗어난 거리를 더한다(cm).
constexpr double MinimumOrientLength = 0.1;
// 이보다 짧은 벡터는 방향이 없다(cm).
constexpr double MinimumDirectionLength = 1.0e-8;
// 원본의 선에 맞추려면 두 사슬 모두 본이 이만큼 있어야 한다.
constexpr usize MinimumFitBones = 3;

using ChainDriven = RetargetDrivenCopy<RetargetNoSettings, RetargetChainSettings>;

// 세기는 1을 넘거나 음수여도 된다.
bool IsUsableChain(const RetargetChainSettings& settings) noexcept {
    return math::IsFinite(settings.rotationAlpha) && math::IsFinite(settings.translationAlpha);
}

bool PrepareChain(RetargetChainSettings& settings) noexcept {
    return IsUsableChain(settings);
}

// 크기를 빼고 회전의 길이를 1로 맞춘다. 기준 pose는 float라 길이가 조금씩 어긋나 있고, 곱할수록
// 쌓여 뼈의 길이까지 바꾼다.
Transform3d WithoutScale(const Transform3d& transform) noexcept {
    return Transform3d(ik_math::Renormalize(transform.rotation), transform.translation,
                       Vec3d::One());
}

// bone의 component 변환이다. 본이 없으면(−1) 메시의 축이다.
Transform3d ReferenceOf(const RetargetSkeleton& skeleton, int32 bone) noexcept {
    return bone < 0 ? Transform3d::Identity()
                    : WithoutScale(skeleton.PoseComponent(static_cast<uint32>(bone)));
}

double StretchOf(double length, double reference) noexcept {
    return reference < MinimumStretchLength ? 1.0 : length / reference;
}

bool FitsToLine(RetargetRotationMode mode) noexcept {
    return mode == RetargetRotationMode::MatchChain ||
           mode == RetargetRotationMode::MatchScaledChain;
}

// 사슬 하나를 옮기는 동안 본마다 보는 값이다.
struct ChainPass {
    const RetargetChainSettings& settings;
    const RetargetChain& chain;
    // 원본의 본마다의 component 변환과, 대상의 부모에 옮겨 붙인 원본 사슬과 그 부모다. 옮겨 붙인
    // 것의 자리는 그 부모에서 잰다.
    Span<const Transform3d> source;
    Span<const Transform3d> moved;
    const Transform3d& movedParent;
    // 원본 사슬 전체가 늘어난 비율이다.
    double stretch;
    // 골반 step이 정한 비율이다.
    const Vec3d& scale;

    const Transform3d& MovedParentOf(uint32 link) const noexcept {
        return link == 0 ? movedParent : moved[link - 1];
    }

    // 옮겨 붙이지 않은 원본의 자리다.
    Vec3d SourcePosition(const RetargetChainPoint& point) const noexcept {
        const Vec3d position = source[chain.Bones()[point.link]].translation;
        return point.alpha <= 0.0
                   ? position
                   : Lerp(position, source[chain.Bones()[point.link + 1]].translation, point.alpha);
    }

    double BoneLength(uint32 link) const noexcept {
        return Distance(source[chain.Bones()[link - 1]].translation,
                        source[chain.Bones()[link]].translation);
    }
};

double CurrentLength(const RetargetChain& chain, Span<const Transform3d> source) noexcept {
    double length = 0.0;
    for (usize link = 1; link < chain.Bones().Size(); ++link) {
        length += Distance(source[chain.Bones()[link - 1]].translation,
                           source[chain.Bones()[link]].translation);
    }

    return length;
}

// following은 리타깃 pose의 모양으로 부모를 따라간 변환이다.
Quatd MakeChainRotation(const ChainPass& pass, const ChainRetargetLink& link,
                        const Transform3d& parent, const Transform3d& following) noexcept {
    if (!link.followsSource || pass.settings.rotationMode == RetargetRotationMode::None) {
        return following.rotation;
    }

    if (pass.settings.rotationMode == RetargetRotationMode::CopyLocal) {
        const Quatd local = pass.MovedParentOf(link.point.link).rotation.Conjugate() *
                            pass.moved[link.point.link].rotation;
        return parent.rotation * local * link.toTarget;
    }

    return link.point.Sample(pass.moved).rotation * link.toTarget;
}

// 원본 뼈의 방향과 늘어난 정도를 따르는, 부모에서 본까지의 벡터다.
Vec3d MakeOrientedOffset(const ChainPass& pass, const ChainRetargetLink& link,
                         const Transform3d& parent) noexcept {
    const Transform3d& bone = pass.moved[link.orientLink];
    const Transform3d& boneParent = pass.MovedParentOf(link.orientLink);
    const Vec3d offset = bone.translation - boneParent.translation;
    if (link.sourceLength <= MinimumOrientLength || link.targetLength <= MinimumOrientLength) {
        const Vec3d direction = offset.NormalizedOr(Vec3d::Zero(), MinimumDirectionLength);
        return parent.TransformVector(link.rest.translation) +
               direction * (offset.Length() - link.sourceLength);
    }

    // 뼈의 방향은 부모의 회전이 정한다. 그 회전만큼 보정도 돌린다.
    const Quatd turned = boneParent.rotation * link.orientParent.Conjugate();
    const Vec3d oriented =
        turned.RotateVector(link.orient.RotateVector(turned.UnrotateVector(offset)));
    return oriented * (link.targetLength / link.sourceLength);
}

// isStart는 사슬의 시작 본인지다. 시작 본의 뼈는 사슬에 들지 않아 늘이지 않는다.
Vec3d MakeChainPosition(const ChainPass& pass, const ChainRetargetLink& link, bool isStart,
                        const Transform3d& parent, const Transform3d& following) noexcept {
    switch (pass.settings.translationMode) {
    case RetargetTranslationMode::None:
        break;
    case RetargetTranslationMode::GloballyScaled:
        if (link.followsSource) {
            return pass.SourcePosition(link.point) * pass.scale;
        }

        break;
    case RetargetTranslationMode::Absolute:
        if (link.followsSource) {
            return pass.SourcePosition(link.point);
        }

        break;
    case RetargetTranslationMode::StretchUniformly:
        if (!isStart) {
            return parent.TransformPoint(link.rest.translation * pass.stretch);
        }

        break;
    case RetargetTranslationMode::StretchNonUniformly:
        if (link.stretchLink > 0) {
            return parent.TransformPoint(
                link.rest.translation *
                StretchOf(pass.BoneLength(link.stretchLink), link.stretchReference));
        }

        break;
    case RetargetTranslationMode::OrientAndScale:
        return parent.translation + MakeOrientedOffset(pass, link, parent);
    }

    return following.translation;
}

// 사슬의 local을 리타깃 pose와 섞는다. component에서 섞으면 뼈의 길이가 달라진다.
void BlendWithRest(const RetargetChainSettings& settings, const Transform3d& parent,
                   Span<const ChainRetargetLink> links, Span<Transform3d> made) noexcept {
    const double rotationAlpha = static_cast<double>(settings.rotationAlpha);
    const double translationAlpha = static_cast<double>(settings.translationAlpha);
    if (rotationAlpha == 1.0 && translationAlpha == 1.0) {
        return;
    }

    Transform3d oldParent = parent;
    Transform3d newParent = parent;
    for (usize index = 0; index < made.Size(); ++index) {
        const Transform3d& rest = links[index].rest;
        Transform3d local = made[index].RelativeToDiscardShear(oldParent);
        oldParent = made[index];
        local.translation = Lerp(rest.translation, local.translation, translationAlpha);
        local.rotation = ik_math::BlendRotation(rest.rotation, local.rotation, rotationAlpha);
        made[index] = Transform3d::MultiplyDiscardShear(local, newParent);
        newParent = made[index];
    }
}

} // namespace

Result<UniquePtr<RetargetStep>> ChainRetargetStep::Make(Span<const RetargetChainSettings> settings,
                                                        Allocator& allocator) noexcept {
    using Made = Result<UniquePtr<RetargetStep>>;
    auto made = UniquePtr<ChainRetargetStep>::TryMake(allocator, allocator);
    if (!made) {
        return Made::Failure(made.Error());
    }

    if (auto copied = made.Value()->settings_.TryAppend(settings); !copied) {
        return Made::Failure(copied.Error());
    }

    return Made::Success(Move(made.Value()));
}

Result<UniquePtr<RetargetStep>>
ChainRetargetStep::CloneUnbound(Allocator& allocator) const noexcept {
    return Make(settings_.View(), allocator);
}

Result<bool> ChainRetargetStep::Bind(RetargetBindContext& context) noexcept {
    const auto findSettings = [&](Name chain) noexcept -> const RetargetChainSettings* {
        for (const RetargetChainSettings& settings : settings_) {
            if (settings.chain == chain) {
                return &settings;
            }
        }

        return nullptr;
    };

    // 메시에서 풀리지 않은 사슬은 뼈대를 풀 때 이미 알렸으므로, 메시마다 다시 알리지 않도록 값만
    // 검사한다.
    for (const RetargetChainSettings& settings : settings_) {
        if (!IsUsableChain(settings)) {
            context.Report(RetargetBindIssue::Kind::InvalidSetting, settings.chain);
        }
    }

    for (const RetargetChainPair& chains : context.ChainPairs()) {
        Pair pair(pairs_.GetAllocator());
        pair.source = &context.Source().Chains()[chains.source];
        pair.target = &context.Target().Chains()[chains.target];
        if (const RetargetChainSettings* const settings = findSettings(pair.target->ChainName());
            settings != nullptr) {
            pair.settings = *settings;
        }

        if (!IsUsableChain(pair.settings)) {
            continue;
        }

        if (auto bound = BindPair(context, pair); !bound) {
            return Result<bool>::Failure(bound.Error());
        }

        if (auto added = pairs_.TryPushBack(Move(pair)); !added) {
            return Result<bool>::Failure(added.Error());
        }
    }

    if (context.ChainPairs().IsEmpty()) {
        context.Report(RetargetBindIssue::Kind::NoChains);
    }

    return Result<bool>::Success(!pairs_.IsEmpty());
}

Result<void> ChainRetargetStep::BindPair(const RetargetBindContext& context, Pair& pair) noexcept {
    const RetargetChain& source = *pair.source;
    const RetargetChain& target = *pair.target;
    const Span<const uint32> sourceBones = source.Bones();
    const Span<const uint32> targetBones = target.Bones();
    const Transform3d sourceParent = ReferenceOf(context.Source(), source.ParentBone());
    const Transform3d targetParent = ReferenceOf(context.Target(), target.ParentBone());
    pair.parentOffset = targetParent.rotation.Conjugate() * sourceParent.rotation;
    if (context.PlacedPelvis().HasValue()) {
        const uint32 pelvis = context.PlacedPelvis().Value();
        bool isCarried = context.Target().Hierarchy().IsAncestorOrSelf(targetBones[0], pelvis);
        for (const uint32 bone : targetBones) {
            isCarried = isCarried && bone != pelvis;
        }

        pair.heldPelvis = isCarried ? static_cast<int32>(pelvis) : -1;
    }

    const auto sourceAt = [&](uint32 link) noexcept {
        return WithoutScale(context.Source().PoseComponent(sourceBones[link]));
    };
    const auto sourceParentOf = [&](uint32 link) noexcept {
        return link == 0 ? sourceParent : sourceAt(link - 1);
    };

    const uint32 sourceCount = static_cast<uint32>(sourceBones.Size());
    const uint32 targetCount = static_cast<uint32>(targetBones.Size());
    // 끝에서 맞출 때 대상에 남는 앞쪽 본의 수다.
    const uint32 leading = targetCount > sourceCount ? targetCount - sourceCount : 0;
    if (auto sized = pair.links.TryResize(targetCount); !sized) {
        return sized;
    }

    for (uint32 index = 0; index < targetCount; ++index) {
        ChainRetargetLink& link = pair.links[index];
        const uint32 nearest = target.NearestIn(source, index);
        const Transform3d reference =
            WithoutScale(context.Target().PoseComponent(targetBones[index]));
        link.rest = context.Target().PoseLocal()[targetBones[index]].ToTransform3d();
        link.rest.rotation = ik_math::Renormalize(link.rest.rotation);

        switch (pair.settings.rotationMode) {
        case RetargetRotationMode::Interpolated:
        case RetargetRotationMode::MatchChain:
        case RetargetRotationMode::MatchScaledChain:
        case RetargetRotationMode::None:
            link.point = target.PointIn(source, index);
            break;
        case RetargetRotationMode::OneToOne:
            link.point = {math::Min(index, sourceCount - 1), 0.0};
            break;
        case RetargetRotationMode::OneToOneReversed:
            link.followsSource = index >= leading;
            link.point = {link.followsSource ? index + sourceCount - targetCount : 0, 0.0};
            break;
        case RetargetRotationMode::CopyLocal:
            link.point = {nearest, 0.0};
            break;
        }

        if (pair.settings.rotationMode == RetargetRotationMode::CopyLocal) {
            const Quatd local =
                sourceParentOf(nearest).rotation.Conjugate() * sourceAt(nearest).rotation;
            link.toTarget = local.Conjugate() * link.rest.rotation;
        } else {
            Quatd seen = sourceAt(link.point.link).rotation;
            if (link.point.alpha > 0.0) {
                seen = ik_math::BlendRotation(seen, sourceAt(link.point.link + 1).rotation,
                                              link.point.alpha);
            }

            link.toTarget = seen.Conjugate() * reference.rotation;
        }

        if (index > 0 && sourceCount > 1) {
            link.stretchLink = math::Max(nearest, 1u);
            link.stretchReference = Distance(sourceAt(link.stretchLink).translation,
                                             sourceAt(link.stretchLink - 1).translation);
        }

        link.orientLink = sourceCount == targetCount ? index : nearest;
        const Transform3d boneParent = sourceParentOf(link.orientLink);
        const Vec3d sourceOffset = sourceAt(link.orientLink).translation - boneParent.translation;
        const Vec3d targetOffset =
            reference.translation -
            (index == 0 ? targetParent.translation
                        : context.Target().PoseComponent(targetBones[index - 1]).translation);
        link.orient = ik_math::RotationBetween(sourceOffset, targetOffset);
        link.orientParent = boneParent.rotation;
        link.sourceLength = sourceOffset.Length();
        link.targetLength = targetOffset.Length();
    }

    return Result<void>::Success();
}

Result<UniquePtr<RetargetStepWork>>
ChainRetargetStep::CreateWork(Allocator& allocator) const noexcept {
    using Made = Result<UniquePtr<RetargetStepWork>>;
    usize sourceCount = 0;
    usize targetCount = 0;
    for (const Pair& pair : pairs_) {
        sourceCount = math::Max(sourceCount, pair.source->Bones().Size());
        targetCount = math::Max(targetCount, pair.target->Bones().Size());
    }

    auto made = UniquePtr<ChainRetargetWork>::TryMake(allocator, allocator);
    if (!made) {
        return Made::Failure(made.Error());
    }

    ChainRetargetWork& work = *made.Value();
    if (auto sized = work.moved.TryResize(sourceCount); !sized) {
        return Made::Failure(sized.Error());
    }

    if (auto sized = work.line.TryResize(sourceCount); !sized) {
        return Made::Failure(sized.Error());
    }

    if (auto sized = work.made.TryResize(targetCount); !sized) {
        return Made::Failure(sized.Error());
    }

    if (auto sized = work.positions.TryResize(targetCount); !sized) {
        return Made::Failure(sized.Error());
    }

    if (auto sized = work.rotations.TryResize(targetCount); !sized) {
        return Made::Failure(sized.Error());
    }

    return Made::Success(Move(made.Value()));
}

Result<UniquePtr<RetargetDrivenSettings>>
ChainRetargetStep::CreateDrivenSettings(Allocator& allocator) const noexcept {
    return ChainDriven::Make({}, nullptr, pairs_, PrepareChain, allocator);
}

bool ChainRetargetStep::Run(RetargetFrame& frame, RetargetStepWork& work) const noexcept {
    bool isMoved = true;
    for (usize index = 0; index < pairs_.Size(); ++index) {
        const Pair& pair = pairs_[index];
        isMoved = RunPair(pair, ChainDriven::RowOf(work, index, pair.settings), frame,
                          static_cast<ChainRetargetWork&>(work)) &&
                  isMoved;
    }

    return isMoved;
}

bool ChainRetargetStep::RunPair(const Pair& pair, const RetargetChainSettings& settings,
                                RetargetFrame& frame, ChainRetargetWork& work) noexcept {
    const Span<const uint32> sourceBones = pair.source->Bones();
    const Span<const uint32> targetBones = pair.target->Bones();
    IkPose& pose = frame.target;
    if (!pose.IsEvaluated(targetBones[0])) {
        return true;
    }

    // 원본 사슬을 대상 사슬의 부모에 옮겨 붙인다. 부모를 덜 돌렸거나 옮기지 않았을 때도 사슬은
    // 부모에서 본 모양을 지킨다.
    const int32 parentBone = pair.target->ParentBone();
    const Transform3d parent =
        parentBone < 0 ? Transform3d::Identity() : pose.Component(static_cast<uint32>(parentBone));
    const Transform3d movedParent(ik_math::Renormalize(parent.rotation) * pair.parentOffset,
                                  Vec3d::Zero(), Vec3d::One());
    const Transform3d sourceParent =
        pair.source->ParentBone() < 0 ? Transform3d::Identity()
                                      : frame.source[static_cast<usize>(pair.source->ParentBone())];
    const Quatd turn = movedParent.rotation * sourceParent.rotation.Conjugate();
    const Span<Transform3d> moved = work.moved.View().Left(sourceBones.Size());
    for (usize link = 0; link < sourceBones.Size(); ++link) {
        const Transform3d& bone = frame.source[sourceBones[link]];
        moved[link] = Transform3d(turn * bone.rotation,
                                  turn.RotateVector(bone.translation - sourceParent.translation),
                                  Vec3d::One());
    }

    const double sourceLength = CurrentLength(*pair.source, frame.source);
    const ChainPass pass{settings,          *pair.source,
                         frame.source,      moved,
                         movedParent,       StretchOf(sourceLength, pair.source->Length()),
                         frame.pelvis.scale};
    // LOD로 빠진 끝 본도 계산한다. 그래야 LOD가 바뀌어도 남은 본의 결과가 같다.
    const Span<Transform3d> made = work.made.View().Left(targetBones.Size());
    const Transform3d* madeParent = &parent;
    for (usize index = 0; index < targetBones.Size(); ++index) {
        const ChainRetargetLink& link = pair.links[index];
        Transform3d bone = Transform3d::MultiplyDiscardShear(link.rest, *madeParent);
        if (settings.isEnabled) {
            const Quatd rotation = MakeChainRotation(pass, link, *madeParent, bone);
            bone.translation = MakeChainPosition(pass, link, index == 0, *madeParent, bone);
            bone.rotation = ik_math::Renormalize(rotation);
        }

        made[index] = bone;
        madeParent = &made[index];
    }

    if (settings.isEnabled) {
        if (FitsToLine(settings.rotationMode) && sourceBones.Size() >= MinimumFitBones &&
            targetBones.Size() >= MinimumFitBones) {
            double scale = 1.0;
            if (settings.rotationMode == RetargetRotationMode::MatchScaledChain) {
                double targetLength = 0.0;
                for (usize index = 1; index < made.Size(); ++index) {
                    targetLength += Distance(made[index - 1].translation, made[index].translation);
                }

                scale = StretchOf(targetLength, sourceLength);
            }

            const Span<Vec3d> line = work.line.View().Left(sourceBones.Size());
            for (usize link = 0; link < sourceBones.Size(); ++link) {
                line[link] =
                    made[0].translation + (moved[link].translation - moved[0].translation) * scale;
            }

            retarget_detail::FitChainToLine(line, made);
        }

        BlendWithRest(settings, parent, pair.links.View(), made);
    }

    usize count = 0;
    while (count < targetBones.Size() && pose.IsEvaluated(targetBones[count])) {
        work.positions[count] = made[count].translation;
        work.rotations[count] = made[count].rotation;
        ++count;
    }

    const auto moveChain = [&]() noexcept {
        return pose.MoveBones(targetBones.Left(count), work.positions.View().Left(count),
                              work.rotations.View().Left(count));
    };
    if (pair.heldPelvis < 0 || !pose.IsEvaluated(static_cast<uint32>(pair.heldPelvis))) {
        return moveChain();
    }

    const uint32 pelvis = static_cast<uint32>(pair.heldPelvis);
    const Transform3d placed = pose.Component(pelvis);
    return moveChain() && pose.MoveBone(pelvis, placed);
}

} // namespace rocks
