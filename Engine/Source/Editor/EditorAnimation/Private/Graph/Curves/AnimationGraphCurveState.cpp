#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphCurveState.h"

#include "../../AssetObject.h"
#include "../../EditorAnimationLog.h"
#include "../AnimationGraphAssetMatch.h"
#include "../Preview/AnimationGraphPreview.h"
#include "../Preview/AnimationGraphPreviewCurves.h"
#include "../Preview/AnimationGraphPreviewValues.h"
#include "../Watch/AnimationGraphPoseReader.h"
#include "../Watch/AnimationGraphPoseWatch.h"
#include "../Watch/AnimationGraphPoseWatches.h"
#include "../Watch/AnimationGraphPoseWatching.h"
#include "../Watch/AnimationGraphPoseWatchState.h"
#include "../Watch/AnimationGraphWatchedPose.h"

#include <Animation/Skeleton.generated.h>
#include <Animation/Skeleton.h>
#include <AnimationRuntime/CurveSet.h>
#include <AnimationRuntime/CurveValue.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Base/InitializerList.h>
#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/AssetEditing/ObjectValue.h>
#include <NodeGraph/GraphNameOrder.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>
#include <WorldIntegration/Components/SkeletalMeshPoseView.h>
#include <WorldIntegration/Components/SkinnedMeshShared.h>

namespace rocks::editor {

namespace animation_graph_curve_state {

bool HasCurve(Span<const CurveValue> curves, Name name) noexcept {
    for (const CurveValue& curve : curves) {
        if (curve.name == name) {
            return true;
        }
    }

    return false;
}

} // namespace animation_graph_curve_state

AnimationGraphCurveState::AnimationGraphCurveState(Allocator& allocator) noexcept
    : allocator_(allocator), skeleton_(allocator), mesh_(allocator), emitted_(allocator),
      poseEmitted_(allocator), readings_(allocator), curves_(allocator), indices_(allocator),
      serials_(allocator) {
}

AnimationGraphCurveState::~AnimationGraphCurveState() noexcept = default;

Result<void> AnimationGraphCurveState::Start(Args&& args) noexcept {
    if (isStarted_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!args.preview || !args.watching || args.assets == nullptr || args.object.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    args_ = Move(args);
    isStarted_ = true;
    return Result<void>::Success();
}

void AnimationGraphCurveState::Stop() noexcept {
    args_ = {};
    pose_ = {};
    skeleton_.Clear();
    mesh_.Clear();
    emitted_.Clear();
    poseEmitted_.Clear();
    readings_.Clear();
    curves_.Clear();
    indices_.Clear();
    ++listRevision_;
}

AnimationGraphCurveState::Seen AnimationGraphCurveState::Look() const noexcept {
    EditorPackageSet& packages = args_.assets->Packages();
    const AssetId skeleton = ReadAnimationGraphSkeleton(packages, args_.object);
    const EditorPackageInfo* const package = packages.Find(skeleton);
    return {.skeleton = skeleton,
            .skeletonGeneration = package != nullptr ? package->generation : 0,
            .advances = args_.preview->AdvanceCount(),
            .overrides = args_.preview->Curves().Revision(),
            .pose = pose_,
            .poseRevision = IsShowingPose() ? args_.watching->Poses().PoseRevision() : 0,
            .isFollowing = args_.preview->IsFollowing()};
}

bool AnimationGraphCurveState::NeedsUpdate() const noexcept {
    return args_.preview && (!isRead_ || !(Look() == seen_));
}

bool AnimationGraphCurveState::CanOverride() const noexcept {
    return CanRelease() && !IsShowingPose();
}

bool AnimationGraphCurveState::CanRelease() const noexcept {
    return args_.preview && !args_.preview->IsFollowing();
}

bool AnimationGraphCurveState::IsWatched(Guid node) const noexcept {
    const AnimationGraphPoseWatch* const watch =
        args_.watching ? args_.watching->Watches().Find(node) : nullptr;
    return watch != nullptr && watch->isPresent;
}

void AnimationGraphCurveState::ShowPose(Guid node) noexcept {
    if (pose_ == node || (!(node == Guid{}) && !IsWatched(node))) {
        return;
    }

    pose_ = node;
    poseEmitted_.Clear();
    for (AnimationGraphCurve& curve : curves_) {
        curve.isEmitted = false;
    }

    // 낸 적이 있는 커브가 달라져 줄도 달라진다.
    isStale_ = true;
}

void AnimationGraphCurveState::DropLostPose() noexcept {
    if (IsShowingPose() && !IsWatched(pose_)) {
        ShowPose({});
    }
}

const AnimationGraphCurve* AnimationGraphCurveState::Find(Name curve) const noexcept {
    const uint32* const index = indices_.Find(curve);
    return index != nullptr ? &curves_[*index] : nullptr;
}

void AnimationGraphCurveState::Update() noexcept {
    if (!args_.preview) {
        return;
    }

    DropLostPose();
    ReadSkeleton(Look());
    // 스켈레톤을 열었으면 세대가 달라졌다.
    seen_ = Look();
    isRead_ = true;
    ReadCharacter();
    const bool isComplete = ShowValues();
    if (isComplete && !isStale_) {
        return;
    }

    const Result<void> built = Rebuild();
    Warn(built, "be listed");
    if (built) {
        isStale_ = false;
        ++listRevision_;
        (void)ShowValues();
    }
}

void AnimationGraphCurveState::Warn(const Result<void>& result, StringView action) noexcept {
    if (result) {
        warned_ = ErrorCode::None;
    } else if (result.Error() != warned_) {
        warned_ = result.Error();
        Log::Warning(LogEditorAnimation,
                     "The curves of the preview character could not {Action} ({Error})", action,
                     ErrorCodeName(result.Error()));
    }
}

// --- 읽기 ---

void AnimationGraphCurveState::ReadSkeleton(const Seen& now) noexcept {
    if (isRead_ && now.skeleton == seen_.skeleton &&
        now.skeletonGeneration == seen_.skeletonGeneration) {
        return;
    }

    if (!(now.skeleton == seen_.skeleton)) {
        emitted_.Clear();
        poseEmitted_.Clear();
        for (AnimationGraphCurve& curve : curves_) {
            curve.isEmitted = false;
        }
    }

    isStale_ = true;
    skeleton_.Clear();
    if (now.skeleton.IsNull()) {
        return;
    }

    EditorPackageSet& packages = args_.assets->Packages();
    const auto object = OpenAssetObject(packages, now.skeleton);
    const Result<void> read =
        object
            ? ReadObject<Skeleton>(
                  packages.Registry(), packages.Access(), object.Value(),
                  [this](const Skeleton& skeleton) noexcept {
                      Result<void> added = skeleton_.TryReserve(skeleton.curves.Size());
                      for (const SkeletonCurveInfo& curve : skeleton.curves) {
                          if (added) {
                              added = skeleton_.TryPushBack({.name = curve.name,
                                                             .isMorphTarget = curve.isMorphTarget,
                                                             .isMaterial = curve.isMaterial});
                          }
                      }

                      return added;
                  })
            : Result<void>::Failure(object.Error());
    if (!read) {
        Log::Warning(LogEditorAnimation,
                     "The curves of the skeleton {Asset} could not be read ({Error})", now.skeleton,
                     ErrorCodeName(read.Error()));
    }
}

void AnimationGraphCurveState::ReadCharacter() noexcept {
    readings_.Clear();
    Result<void> read = Result<void>::Success();
    // 메시를 로드하는 동안에는 앞 메시의 커브를 둔다.
    args_.preview->VisitCharacter(AnimationGraphPreview::CharacterVisitor::CreateLambda(
        [this, &read](const SkeletalMeshComponent& mesh, NamePool& names) noexcept {
            NamePool* const documentNames = args_.assets->Packages().Registry().Names();
            const SkinnedMeshShared* const shared = mesh.LoadedSkinnedMesh();
            if (documentNames == nullptr || shared == nullptr) {
                return;
            }

            isOwnSkeleton_ = shared->skeleton == seen_.skeleton;

            if (shared->generation != meshGeneration_) {
                read = ReadMesh(*shared, names, *documentNames);
            }

            if (read && !IsShowingPose()) {
                read = ReadValues(mesh, names, *documentNames);
            }
        }));
    if (IsShowingPose()) {
        // 메시를 읽지 못했어도 pose는 보인다.
        Result<void> pose = ReadPose();
        read = read ? Move(pose) : Move(read);
    }

    // 뒤의 성공이 앞의 실패를 지우면 프레임마다 다시 경고한다.
    Warn(read, "be read");
}

Result<void> AnimationGraphCurveState::ReadPose() noexcept {
    const AnimationGraphWatchedPose* const pose = args_.watching->Poses().Find(pose_);
    if (pose == nullptr || pose->state != AnimationGraphPoseWatchState::Captured) {
        return Result<void>::Success();
    }

    // 이름은 이미 문서의 pool에 있다.
    for (const CurveValue& curve : pose->curves.Values()) {
        if (auto added = readings_.TryPushBack(
                {.name = curve.name, .value = curve.value, .isAnimated = true});
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> AnimationGraphCurveState::ReadMesh(const SkinnedMeshShared& shared, NamePool& names,
                                                NamePool& documentNames) noexcept {
    mesh_.Clear();
    isStale_ = true;
    const auto add = [&](Name name, bool isMorphTarget, bool isMaterial) noexcept {
        const auto moved = AnimationGraphPreviewValues::MoveName(names, documentNames, name);
        return moved ? mesh_.TryPushBack({.name = moved.Value(),
                                          .isMorphTarget = isMorphTarget,
                                          .isMaterial = isMaterial})
                     : Result<void>::Failure(moved.Error());
    };

    Result<void> added = Result<void>::Success();
    for (const Name name : shared.morphCurves) {
        added = added ? add(name, true, false) : Move(added);
    }

    for (const Name name : shared.materialCurves) {
        added = added ? add(name, false, true) : Move(added);
    }

    // 메시의 모든 LOD에 같은 morph가 있는 것은 아니다. 겹치는 이름은 모을 때 합친다.
    for (const SkinnedMeshLodInfo& lod : shared.lods) {
        for (const SkinnedMorphTarget& morph : lod.morphTargets) {
            added = added ? add(morph.name, false, false) : Move(added);
        }
    }

    if (added) {
        meshGeneration_ = shared.generation;
    }

    return added;
}

Result<void> AnimationGraphCurveState::ReadValues(const SkeletalMeshComponent& mesh,
                                                  NamePool& names,
                                                  NamePool& documentNames) noexcept {
    const Span<const CurveValue> animated = mesh.DebugAnimatedCurves();
    const SkeletalMeshPoseView view = mesh.PoseView();
    const auto add = [&](Name name, float value, bool isAnimated) noexcept {
        const auto moved = AnimationGraphPreviewValues::MoveName(names, documentNames, name);
        return moved ? readings_.TryPushBack(
                           {.name = moved.Value(), .value = value, .isAnimated = isAnimated})
                     : Result<void>::Failure(moved.Error());
    };

    for (const CurveValue& curve : animated) {
        const float shown =
            view.curves != nullptr ? view.curves->Get(curve.name, curve.value) : curve.value;
        if (auto added = add(curve.name, shown, true); !added) {
            return added;
        }
    }

    // 덮기만 한 커브다. 따라 하는 캐릭터에도 다른 창이 덮은 것이 있을 수 있다.
    if (view.curves == nullptr || view.curves->Size() == animated.Size()) {
        return Result<void>::Success();
    }

    for (const CurveValue& curve : view.curves->Values()) {
        if (animation_graph_curve_state::HasCurve(animated, curve.name)) {
            continue;
        }

        if (auto added = add(curve.name, curve.value, false); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// --- 모으기 ---

bool AnimationGraphCurveState::ShowValues() noexcept {
    const AnimationGraphPreviewCurves& overrides = args_.preview->Curves();
    const bool showsOverrides = !args_.preview->IsFollowing();
    const bool isPose = IsShowingPose();
    Array<Name>& emitted = isPose ? poseEmitted_ : emitted_;
    bool isComplete = true;
    for (AnimationGraphCurve& curve : curves_) {
        const Optional<float> given =
            showsOverrides ? overrides.Find(curve.name) : Optional<float>();
        curve.isActive = false;
        curve.isOverridden = given.HasValue();
        // 덮기는 재생이 끝난 커브의 것이다. 노드의 커브에는 노드의 값을 보인다.
        curve.value = isPose ? 0.0f : given.ValueOr(0.0f);
        isComplete = isComplete && (curve.isListed || curve.isOverridden);
    }

    if (showsOverrides) {
        for (const CurveValue& given : overrides.Values()) {
            isComplete = isComplete && indices_.Contains(given.name);
        }
    }

    for (const Reading& reading : readings_) {
        const uint32* const index = indices_.Find(reading.name);
        AnimationGraphCurve* const curve = index != nullptr ? &curves_[*index] : nullptr;
        // 덮은 값은 낸 것이 아니다.
        const bool isOwnOverride = showsOverrides && !reading.isAnimated;
        const bool isRemembered = isOwnSkeleton_ && !isOwnOverride;
        if (isRemembered && (curve == nullptr || !curve->isEmitted)) {
            if (!emitted.Contains(reading.name)) {
                Warn(emitted.TryPushBack(reading.name), "be remembered");
            }

            isComplete = isComplete && curve != nullptr && curve->isListed;
        }

        if (curve == nullptr) {
            continue;
        }

        curve->isActive = reading.isAnimated;
        curve->isEmitted = curve->isEmitted || isRemembered;
        if (isPose || (!curve->isOverridden && !isOwnOverride)) {
            curve->value = reading.value;
        }
    }

    for (AnimationGraphCurve& curve : curves_) {
        // 노드의 값은 끌 수 없으므로 범위도 넓히지 않는다.
        curve.low = isPose ? curve.low : math::Min(curve.low, curve.value);
        curve.high = isPose ? curve.high : math::Max(curve.high, curve.value);
    }

    return isComplete;
}

Result<void> AnimationGraphCurveState::Rebuild() noexcept {
    NamePool* const names = args_.assets->Packages().Registry().Names();
    if (names == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    Array<AnimationGraphCurve> next(allocator_);
    HashMap<Name, uint32> placed(allocator_);
    // 이름의 줄이다. 없으면 더한다. 오류: 할당 실패, NamePool의 오류.
    const auto require = [&](Name name) noexcept -> Result<AnimationGraphCurve*> {
        using Found = Result<AnimationGraphCurve*>;
        if (const uint32* const index = placed.Find(name)) {
            return Found::Success(&next[*index]);
        }

        const auto text = names->Acquire(name);
        const auto serial = serials_.FindOrAdd(name, static_cast<uint32>(serials_.Count()) + 1);
        if (!text || !serial) {
            return Found::Failure(!text ? text.Error() : serial.Error());
        }

        AnimationGraphCurve curve(allocator_);
        curve.name = name;
        curve.key = *serial.Value().value;
        if (const AnimationGraphCurve* const before = Find(name)) {
            curve.isEmitted = before->isEmitted;
            curve.low = before->low;
            curve.high = before->high;
        }

        Result<void> added = curve.text.TryAssign(text.Value().View());
        added = added ? next.TryPushBack(Move(curve)) : Move(added);
        if (added) {
            const auto inserted = placed.Insert(name, static_cast<uint32>(next.Size()) - 1);
            added = inserted ? Result<void>::Success() : Result<void>::Failure(inserted.Error());
        }

        return added ? Found::Success(&next[next.Size() - 1]) : Found::Failure(added.Error());
    };

    for (const Array<Source>* const sources : {&skeleton_, &mesh_}) {
        for (const Source& source : *sources) {
            // 스켈레톤에 이름이 빈 커브가 적혀 있을 수 있다.
            if (source.name.IsNone()) {
                continue;
            }

            const auto curve = require(source.name);
            if (!curve) {
                return Result<void>::Failure(curve.Error());
            }

            curve.Value()->isListed = true;
            curve.Value()->isMorphTarget = curve.Value()->isMorphTarget || source.isMorphTarget;
            curve.Value()->isMaterial = curve.Value()->isMaterial || source.isMaterial;
        }
    }

    for (const Name name : IsShowingPose() ? poseEmitted_ : emitted_) {
        const auto curve = require(name);
        if (!curve) {
            return Result<void>::Failure(curve.Error());
        }

        curve.Value()->isListed = true;
        curve.Value()->isEmitted = true;
    }

    if (!args_.preview->IsFollowing()) {
        for (const CurveValue& given : args_.preview->Curves().Values()) {
            if (const auto curve = require(given.name); !curve) {
                return Result<void>::Failure(curve.Error());
            }
        }
    }

    algo::Sort(next.View(),
               [](const AnimationGraphCurve& left, const AnimationGraphCurve& right) noexcept {
                   return nodegraph::CompareNameText(left.text.View(), right.text.View()) < 0;
               });
    for (usize index = 0; index < next.Size(); ++index) {
        *placed.Find(next[index].name) = static_cast<uint32>(index);
    }

    curves_ = Move(next);
    indices_ = Move(placed);
    return Result<void>::Success();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
