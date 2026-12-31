#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphPoseReader.h"

#include "../../EditorAnimationLog.h"
#include "../Live/AnimationGraphMaps.h"
#include "../Preview/AnimationGraphPreviewValues.h"

#include <AnimationGraph/Trace/AnimationCapturedPose.h>
#include <AnimationGraph/Trace/AnimationPoseCaptureState.h>
#include <AnimationGraphTools/AnimationGraphSourceMap.h>
#include <AnimationRuntime/CurveValue.h>
#include <Core/Containers/Span.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/Transform.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>
#include <WorldIntegration/Components/SkinnedMeshShared.h>

namespace rocks::editor {

using WatchState = AnimationGraphPoseWatchState;

AnimationGraphWatchedPose* AnimationGraphPoseReader::FindPose(Guid node) noexcept {
    for (AnimationGraphWatchedPose& pose : poses_) {
        if (pose.node == node) {
            return &pose;
        }
    }

    return nullptr;
}

const AnimationGraphWatchedPose* AnimationGraphPoseReader::Find(Guid node) const noexcept {
    for (const AnimationGraphWatchedPose& pose : poses_) {
        if (pose.node == node) {
            return &pose;
        }
    }

    return nullptr;
}

void AnimationGraphPoseReader::SetState(AnimationGraphWatchedPose& pose,
                                        WatchState state) noexcept {
    if (pose.state == state) {
        return;
    }

    poseRevision_ += pose.state == WatchState::Captured || state == WatchState::Captured ? 1 : 0;
    pose.state = state;
    ++stateRevision_;
}

void AnimationGraphPoseReader::SetAllStates(WatchState state) noexcept {
    for (AnimationGraphWatchedPose& pose : poses_) {
        SetState(pose, state);
    }
}

void AnimationGraphPoseReader::Note(const Result<void>& result) noexcept {
    // 그 사이에 멈춘 그래프는 흔하다.
    const ErrorCode error = result ? ErrorCode::None : result.Error();
    if (error != error_ && error != ErrorCode::None && error != ErrorCode::NotReady) {
        Log::Warning(LogEditorAnimation, "The watched poses could not be read ({Error})",
                     ErrorCodeName(error));
    }

    error_ = error;
}

void AnimationGraphPoseReader::Sync(Span<const AnimationGraphPoseWatch> watches) noexcept {
    for (usize index = poses_.Size(); index > 0; --index) {
        bool isWatched = false;
        for (const AnimationGraphPoseWatch& watch : watches) {
            isWatched = isWatched || watch.node == poses_[index - 1].node;
        }

        if (!isWatched) {
            poseRevision_ += poses_[index - 1].state == WatchState::Captured ? 1 : 0;
            (void)poses_.TryRemoveAt(index - 1);
            ++stateRevision_;
        }
    }

    for (const AnimationGraphPoseWatch& watch : watches) {
        if (Find(watch.node) != nullptr) {
            continue;
        }

        AnimationGraphWatchedPose added(allocator_);
        added.node = watch.node;
        added.state = hasTarget_ ? WatchState::Waiting : WatchState::NoTarget;
        if (auto pushed = poses_.TryPushBack(Move(added)); !pushed) {
            Note(pushed);
            return;
        }

        ++stateRevision_;
    }
}

void AnimationGraphPoseReader::ChangeTarget(bool hasTarget) noexcept {
    hasTarget_ = hasTarget;
    isRunning_ = false;
    path_ = {};
    program_ = {};
    names_.Clear();
    namesFrom_ = nullptr;
    SetAllStates(hasTarget ? WatchState::Waiting : WatchState::NoTarget);
}

Optional<AnimationPoseCaptureKey>
AnimationGraphPoseReader::KeyOf(const AnimationGraphSourceMap& map, Guid node) const noexcept {
    for (usize index = 0; index < map.poses.Size(); ++index) {
        if (map.poses[index].node == node) {
            return Optional<AnimationPoseCaptureKey>(AnimationPoseCaptureKey{
                .graph = path_, .program = program_, .node = static_cast<uint32>(index)});
        }
    }

    return {};
}

bool AnimationGraphPoseReader::Request(SkeletalMeshComponent& mesh, SkeletalMeshGraphRole role,
                                       const AnimationGraphSourceMap& map,
                                       Span<const AnimationGraphPoseWatch> watches) noexcept {
    keys_.Clear();
    for (const AnimationGraphPoseWatch& watch : watches) {
        const Optional<AnimationPoseCaptureKey> key =
            watch.isPresent ? KeyOf(map, watch.node) : Optional<AnimationPoseCaptureKey>();
        if (!key) {
            continue;
        }

        if (auto added = keys_.TryPushBack(*key); !added) {
            Note(added);
            return false;
        }
    }

    if (keys_.IsEmpty()) {
        return false;
    }

    const auto asked = mesh.DebugCapturePoses(role, keys_.View());
    if (!asked) {
        Note(Result<void>::Failure(asked.Error()));
        return false;
    }

    return asked.Value();
}

bool AnimationGraphPoseReader::Read(SkeletalMeshComponent& mesh, SkeletalMeshGraphRole role,
                                    const AnimationGraphLiveTaken& taken,
                                    const AnimationGraphMaps& maps,
                                    Span<const AnimationGraphPoseWatch> watches) noexcept {
    if (!hasTarget_) {
        return false;
    }

    isRunning_ = taken.isRunning;
    path_ = taken.path;
    program_ = taken.program;
    if (poses_.IsEmpty()) {
        return false;
    }

    const AnimationGraphMaps::Known* const known =
        taken.isRunning ? maps.Find(taken.program) : nullptr;
    if (known == nullptr || taken.names == nullptr) {
        SetAllStates(WatchState::OtherVersion);
        return false;
    }

    Result<void> read = Result<void>::Success();
    for (AnimationGraphWatchedPose& pose : poses_) {
        const Optional<AnimationPoseCaptureKey> key = KeyOf(known->map, pose.node);
        const AnimationCapturedPose* const captured =
            key ? mesh.DebugCapturedPose(role, *key) : nullptr;
        if (!key) {
            SetState(pose, WatchState::NotEvaluated);
        } else if (captured == nullptr || captured->state == AnimationPoseCaptureState::Waiting) {
            SetState(pose, WatchState::Waiting);
        } else if (captured->state == AnimationPoseCaptureState::NotEvaluated) {
            SetState(pose, WatchState::NotEvaluated);
        } else {
            const Result<void> copied = Copy(mesh, *captured, *taken.names, pose);
            SetState(pose, copied ? WatchState::Captured : WatchState::NotEvaluated);
            read = read && !copied ? Result<void>::Failure(copied.Error()) : Move(read);
        }
    }

    Note(read);
    return Request(mesh, role, known->map, watches);
}

bool AnimationGraphPoseReader::Ask(SkeletalMeshComponent& mesh, SkeletalMeshGraphRole role,
                                   const AnimationGraphMaps& maps,
                                   Span<const AnimationGraphPoseWatch> watches) noexcept {
    const AnimationGraphMaps::Known* const known =
        hasTarget_ && isRunning_ ? maps.Find(program_) : nullptr;
    return known != nullptr && Request(mesh, role, known->map, watches);
}

Result<Name> AnimationGraphPoseReader::NameInDocument(NamePool& names, Name name) noexcept {
    if (namesFrom_ != &names) {
        names_.Clear();
        namesFrom_ = &names;
    }

    if (const Name* const known = names_.Find(name)) {
        return Result<Name>::Success(*known);
    }

    auto moved = AnimationGraphPreviewValues::MoveName(names, *documentNames_, name);
    if (!moved) {
        return moved;
    }

    if (auto kept = names_.Insert(Name(name), Name(moved.Value())); !kept) {
        return Result<Name>::Failure(kept.Error());
    }

    return moved;
}

bool AnimationGraphPoseReader::IsSame(const AnimationCapturedPose& captured, NamePool& names,
                                      const AnimationGraphWatchedPose& out) noexcept {
    const Span<const CurveValue> curves = captured.curves.Values();
    if (out.bones != captured.bones || out.component.Size() != captured.component.Size() ||
        out.curves.Size() != curves.Size()) {
        return false;
    }

    for (const uint16 bone : captured.bones) {
        const Transform3f& before = out.component[bone];
        const Transform3f& now = captured.component[bone];
        if (before.translation != now.translation || before.rotation != now.rotation ||
            before.scale != now.scale) {
            return false;
        }
    }

    for (const CurveValue& curve : curves) {
        const auto name = NameInDocument(names, curve.name);
        if (!name || !out.curves.Contains(name.Value()) ||
            out.curves.Get(name.Value()) != curve.value) {
            return false;
        }
    }

    return true;
}

Result<void> AnimationGraphPoseReader::Copy(const SkeletalMeshComponent& mesh,
                                            const AnimationCapturedPose& captured, NamePool& names,
                                            AnimationGraphWatchedPose& out) noexcept {
    const SkinnedMeshShared* const shared = mesh.LoadedSkinnedMesh();
    if (shared == nullptr || documentNames_ == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const AssetId asset = mesh.GetSkinnedAsset().asset;
    // 그래프를 다시 시작하면 번호도 처음부터이지만, 부탁이 사라져 그 사이에 기다리는 상태가 된다.
    if (out.state == WatchState::Captured && out.key == captured.key &&
        out.evaluation == captured.evaluation && out.mesh == asset &&
        out.meshGeneration == shared->generation) {
        return Result<void>::Success();
    }

    if (out.state == WatchState::Captured && out.mesh == asset &&
        out.meshGeneration == shared->generation && IsSame(captured, names, out)) {
        out.key = captured.key;
        out.evaluation = captured.evaluation;
        return Result<void>::Success();
    }

    out.bones.Clear();
    out.component.Clear();
    out.curves.Clear();
    Result<void> copied = out.bones.TryAppend(captured.bones.View());
    copied = copied ? out.component.TryAppend(captured.component.View()) : Move(copied);
    const Span<const CurveValue> curves = captured.curves.Values();
    copied = copied ? out.curves.TryReserve(static_cast<uint32>(curves.Size())) : Move(copied);
    for (const CurveValue& curve : curves) {
        if (!copied) {
            return copied;
        }

        const auto name = NameInDocument(names, curve.name);
        copied = name ? out.curves.TrySet(name.Value(), curve.value)
                      : Result<void>::Failure(name.Error());
    }

    if (copied) {
        out.key = captured.key;
        out.evaluation = captured.evaluation;
        out.mesh = asset;
        out.meshGeneration = shared->generation;
        ++poseRevision_;
    }

    return copied;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
