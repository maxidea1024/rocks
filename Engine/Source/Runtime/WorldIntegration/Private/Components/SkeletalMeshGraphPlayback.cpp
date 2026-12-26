#include "SkeletalMeshGraphPlayback.h"

#include "SkinnedMeshNameText.h"

#include <AnimationGraph/AnimationGraphMesh.h>
#include <AnimationGraph/AnimationGraphProgram.h>
#include <AnimationGraph/AnimationGraphWarning.h>
#include <AnimationGraph/AnimationProgramLimits.h>
#include <AnimationGraph/AnimationStateWarning.h>
#include <AnimationGraph/AnimationSyncWarning.h>
#include <AnimationRuntime/CurveSet.h>
#include <AnimationRuntime/RequiredBones.h>
#include <Core/Assert.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <WorldIntegration/Components/SkinnedMeshShared.h>

namespace rocks {

namespace skeletal_mesh_graph_playback {

constexpr LogCategory LogSkeletalMeshGraphPlayback{"WorldIntegration.SkeletalMeshGraphPlayback"};

// 재생을 기다리는 동안 적어 두는 전이 요청의 수다.
constexpr usize MaxWaitingRequests = 64;

const char* MissingName(AnimationGraphWarningKind kind) noexcept {
    switch (kind) {
    case AnimationGraphWarningKind::MissingBone:
        return "bone";
    case AnimationGraphWarningKind::MissingMask:
        return "blend mask";
    case AnimationGraphWarningKind::MissingSlot:
        return "animation slot";
    case AnimationGraphWarningKind::MissingBlendProfile:
        return "bone blend profile";
    case AnimationGraphWarningKind::Clip:
    case AnimationGraphWarningKind::BlendClip:
        break;
    }

    ROCKS_ASSERT(false);
    return "";
}

void ReportWarnings(AssetId graph, const SkinnedMeshShared& mesh,
                    Span<const AnimationGraphWarning> warnings) noexcept {
    for (const AnimationGraphWarning& warning : warnings) {
        switch (warning.kind) {
        case AnimationGraphWarningKind::Clip:
            Log::Warning(LogSkeletalMeshGraphPlayback,
                         "Animation graph {Asset} clip {Clip} binding: {Warning} (bone {Bone})",
                         graph, warning.clip.clip,
                         ClipBindingWarningName(warning.clip.warning.kind),
                         warning.clip.warning.index);
            break;
        case AnimationGraphWarningKind::BlendClip:
            Log::Warning(LogSkeletalMeshGraphPlayback,
                         "Animation graph {Asset} blend {Blend} clip {Clip} binding: {Warning} "
                         "(bone {Bone})",
                         graph, warning.index, warning.clip.clip,
                         ClipBindingWarningName(warning.clip.warning.kind),
                         warning.clip.warning.index);
            break;
        case AnimationGraphWarningKind::MissingBone:
        case AnimationGraphWarningKind::MissingMask:
        case AnimationGraphWarningKind::MissingSlot:
        case AnimationGraphWarningKind::MissingBlendProfile:
            Log::Warning(LogSkeletalMeshGraphPlayback,
                         "Animation graph {Asset} uses {Kind} {Name}, which the skinned mesh or "
                         "its skeleton does not have (pose node {Node})",
                         graph, MissingName(warning.kind), MeshNameText(mesh, warning.name).View(),
                         warning.index);
            break;
        }
    }
}

void ReportUnusedParameter(AssetId graph, const SkinnedMeshShared& mesh, Name name,
                           ErrorCode reason) noexcept {
    Log::Warning(LogSkeletalMeshGraphPlayback,
                 "Animation graph {Asset} does not use the value given to parameter {Name}: "
                 "{Error}",
                 graph, MeshNameText(mesh, name).View(), ErrorCodeName(reason));
}

const AnimationGraphParameterValue* Find(Span<const AnimationGraphParameterValue> values,
                                         Name name) noexcept {
    for (const AnimationGraphParameterValue& value : values) {
        if (value.name == name) {
            return &value;
        }
    }

    return nullptr;
}

// 번호 둘과 글자가 넉넉히 들어간다.
constexpr usize SyncClipTextBytes = 64;

StringView DescribeSyncClip(const AnimationSyncClip& clip, Span<char> storage) noexcept {
    FixedStringBuilder text{storage};
    if (clip.blend == NoAnimationSyncBlend) {
        text.AppendFormat("clip {}", clip.clip);
    } else {
        text.AppendFormat("clip {} of blend {}", clip.clip, clip.blend);
    }

    return text.View();
}

// 이름과 타입이 맞는 선언의 번호다. 오류: 없는 이름 NotFound, 다른 타입 TypeMismatch.
Result<uint32> FindDeclared(const AnimationGraphData& data, Name name,
                            AnimationValueType type) noexcept {
    const Span<const AnimationProgramParameter> declared = data.program->Parameters();
    const uint32 index = data.program->FindParameter(name);
    if (index == declared.Size()) {
        return Result<uint32>::Failure(ErrorCode::NotFound);
    }

    return declared[index].type == type ? Result<uint32>::Success(index)
                                        : Result<uint32>::Failure(ErrorCode::TypeMismatch);
}

} // namespace skeletal_mesh_graph_playback

SkeletalMeshGraphPlayback::SkeletalMeshGraphPlayback(Allocator& allocator) noexcept
    : allocator_(allocator), given_(allocator), values_(allocator), waitingRequests_(allocator),
      startEvents_(allocator), events_(allocator), startChanges_(allocator), changes_(allocator),
      pose_(allocator) {
}

// --- 자료 ---

void SkeletalMeshGraphPlayback::SetData(AssetId asset,
                                        SharedPtr<const AnimationGraphShared> data) noexcept {
    ROCKS_ASSERT(!IsPlaying());
    asset_ = asset;
    data_ = Move(data);
    failedMesh_ = 0;
    reportsInitialParameters_ = true;
    invalidValueReported_ = false;
    droppedRequestReported_ = false;
}

void SkeletalMeshGraphPlayback::Release() noexcept {
    Stop();
    SetData(AssetId{}, {});
}

// --- 파라미터 ---

Result<void>
SkeletalMeshGraphPlayback::SetParameter(const AnimationGraphParameterValue& value) noexcept {
    uint32 declared = 0;
    if (data_) {
        auto found = skeletal_mesh_graph_playback::FindDeclared(*data_, value.name, value.type);
        if (!found) {
            return Result<void>::Failure(found.Error());
        }

        declared = found.Value();
    }

    bool isReplaced = false;
    for (AnimationGraphParameterValue& given : given_) {
        if (given.name == value.name) {
            given = value;
            isReplaced = true;
        }
    }

    if (!isReplaced) {
        if (auto added = given_.TryPushBack(value); !added) {
            return added;
        }
    }

    if (IsPlaying()) {
        values_[declared] = MakeAnimationValueSlot(value.type, value.value);
    }

    return Result<void>::Success();
}

Optional<AnimationGraphValue> SkeletalMeshGraphPlayback::FindParameter(
    Name name, AnimationValueType type,
    Span<const AnimationGraphParameterValue> initial) const noexcept {
    const AnimationGraphParameterValue* given =
        skeletal_mesh_graph_playback::Find(given_.View(), name);
    const AnimationGraphParameterValue* started = skeletal_mesh_graph_playback::Find(initial, name);
    if (!data_) {
        const AnimationGraphParameterValue* found = given != nullptr ? given : started;
        return found != nullptr && found->type == type ? Optional<AnimationGraphValue>(found->value)
                                                       : NullOpt;
    }

    const auto declared = skeletal_mesh_graph_playback::FindDeclared(*data_, name, type);
    if (!declared) {
        return NullOpt;
    }

    // 선언과 타입이 다른 값은 쓰이지 않는다.
    const AnimationGraphParameterValue* const candidates[] = {given, started};
    for (const AnimationGraphParameterValue* found : candidates) {
        if (found != nullptr && found->type == type) {
            return Optional<AnimationGraphValue>(found->value);
        }
    }

    return Optional<AnimationGraphValue>(
        data_->program->Parameters()[declared.Value()].defaultValue);
}

void SkeletalMeshGraphPlayback::ForgetParameters() noexcept {
    given_.Clear();
}

Result<void> SkeletalMeshGraphPlayback::FillParameters(
    const SkinnedMeshShared& mesh, Span<const AnimationGraphParameterValue> initial) noexcept {
    values_.Clear();
    if (auto filled = values_.TryAppend(data_->program->ParameterDefaults()); !filled) {
        return filled;
    }

    for (const AnimationGraphParameterValue& value : initial) {
        const auto declared =
            skeletal_mesh_graph_playback::FindDeclared(*data_, value.name, value.type);
        if (declared) {
            values_[declared.Value()] = MakeAnimationValueSlot(value.type, value.value);
        } else if (reportsInitialParameters_) {
            skeletal_mesh_graph_playback::ReportUnusedParameter(asset_, mesh, value.name,
                                                                declared.Error());
        }
    }

    reportsInitialParameters_ = false;
    for (usize index = given_.Size(); index-- > 0;) {
        const AnimationGraphParameterValue& value = given_[index];
        const auto declared =
            skeletal_mesh_graph_playback::FindDeclared(*data_, value.name, value.type);
        if (declared) {
            values_[declared.Value()] = MakeAnimationValueSlot(value.type, value.value);
            continue;
        }

        // 로드하기 전에 준 값이거나, 에셋의 앞 판에만 있던 것이다.
        skeletal_mesh_graph_playback::ReportUnusedParameter(asset_, mesh, value.name,
                                                            declared.Error());
        (void)given_.TryRemoveAtSwap(index);
    }

    return Result<void>::Success();
}

// --- 전이 요청 ---

Result<void> SkeletalMeshGraphPlayback::RequestTransition(
    Name name, const AnimationTransitionRequestOptions& options, double worldSeconds) noexcept {
    ROCKS_ASSERT(!name.IsNone() && options.IsValid());
    if (IsPlaying()) {
        return Instance().RequestTransition(name, options, worldSeconds);
    }

    if (waitingRequests_.Size() == skeletal_mesh_graph_playback::MaxWaitingRequests) {
        (void)waitingRequests_.TryRemoveAt(0);
        if (!droppedRequestReported_) {
            droppedRequestReported_ = true;
            Log::Warning(skeletal_mesh_graph_playback::LogSkeletalMeshGraphPlayback,
                         "More than {Limit} animation transition requests wait for a graph to "
                         "start; the oldest ones are dropped",
                         skeletal_mesh_graph_playback::MaxWaitingRequests);
        }
    }

    return waitingRequests_.TryPushBack(WaitingRequest{name, options});
}

void SkeletalMeshGraphPlayback::ClearTransitionRequests(Name name) noexcept {
    for (usize index = waitingRequests_.Size(); index-- > 0;) {
        if (name.IsNone() || waitingRequests_[index].name == name) {
            (void)waitingRequests_.TryRemoveAt(index);
        }
    }

    if (IsPlaying()) {
        Instance().ClearTransitionRequests(name);
    }
}

// --- 재생 ---

bool SkeletalMeshGraphPlayback::CanStart(const SkinnedMeshShared& mesh) const noexcept {
    return data_ && !IsPlaying() && (failedMesh_ == 0 || failedMesh_ != mesh.generation);
}

Result<void>
SkeletalMeshGraphPlayback::FindBinding(const SharedPtr<const SkinnedMeshShared>& mesh) noexcept {
    binding_ = data_->bindings.Find(mesh->generation);
    if (binding_) {
        return Result<void>::Success();
    }

    AnimationGraphMesh target;
    // 본 표를 쥐면 메시 사본도 함께 살아 있다. 메시를 바꾼 뒤에도 연결을 쓸 수 있다.
    target.bones = SharedPtr<const PoseSkeleton>(mesh, &mesh->bones);
    target.skeletonBones = SharedPtr<const SkeletonBoneTable>(mesh, &mesh->skeletonBones);
    target.skeleton = mesh->skeleton;
    target.boneCurves = mesh->linkedCurves.View();
    target.masks = mesh->boneMasks.View();
    target.slotGroups = mesh->slotGroups.View();
    auto bound = BindAnimationGraph(data_, target, allocator_);
    if (!bound) {
        return Result<void>::Failure(bound.Error());
    }

    if (auto added = data_->bindings.Add(mesh->generation, bound.Value()); !added) {
        return added;
    }

    binding_ = Move(bound.Value());
    skeletal_mesh_graph_playback::ReportWarnings(asset_, *mesh, binding_->Warnings());
    return Result<void>::Success();
}

Result<void> SkeletalMeshGraphPlayback::Start(const SharedPtr<const SkinnedMeshShared>& mesh,
                                              Span<const AnimationGraphParameterValue> initial,
                                              uint64 randomSeed) noexcept {
    ROCKS_ASSERT(mesh && CanStart(*mesh));
    if (auto found = FindBinding(mesh); !found) {
        return found;
    }

    if (auto reset = pose_.Reset(mesh->bones); !reset) {
        return reset;
    }

    if (auto filled = FillParameters(*mesh, initial); !filled) {
        return filled;
    }

    auto made = UniquePtr<AnimationGraphInstance>::TryMake(allocator_, allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    if (auto ready = made.Value()->Initialize(binding_, randomSeed); !ready) {
        return ready;
    }

    instance_ = Move(made.Value());
    return Result<void>::Success();
}

void SkeletalMeshGraphPlayback::Fail(const SkinnedMeshShared& mesh) noexcept {
    Stop();
    failedMesh_ = mesh.generation;
}

void SkeletalMeshGraphPlayback::Stop() noexcept {
    instance_.Reset();
    binding_.Reset();
    startEvents_.Clear();
    startChanges_.Clear();
    ClearEvents();
}

AnimationGraphInstance& SkeletalMeshGraphPlayback::Instance() noexcept {
    ROCKS_ASSERT(IsPlaying());
    return *instance_;
}

const AnimationGraphInstance& SkeletalMeshGraphPlayback::Instance() const noexcept {
    ROCKS_ASSERT(IsPlaying());
    return *instance_;
}

const AnimationGraphBinding& SkeletalMeshGraphPlayback::Binding() const noexcept {
    ROCKS_ASSERT(IsPlaying());
    return *binding_;
}

Result<void> SkeletalMeshGraphPlayback::Update(const AnimationGraphStep& step) noexcept {
    AnimationGraphInstance& instance = Instance();
    if (auto set = instance.SetParameters(values_.View()); !set) {
        return set;
    }

    // 유지 시간은 재생을 시작한 지금부터 잰다.
    for (const WaitingRequest& request : waitingRequests_) {
        (void)instance.RequestTransition(request.name, request.options, step.worldSeconds);
    }

    waitingRequests_.Clear();

    auto updated = instance.Update(step);
    if (updated && instance.TakeInvalidValue() && !invalidValueReported_) {
        invalidValueReported_ = true;
        Log::Warning(skeletal_mesh_graph_playback::LogSkeletalMeshGraphPlayback,
                     "Animation graph {Asset} computed an invalid value, such as a division by "
                     "zero; it uses 0 instead",
                     asset_);
    }

    return updated;
}

void SkeletalMeshGraphPlayback::ReportUpdateWarnings(const SkinnedMeshShared& mesh) const noexcept {
    for (const AnimationStateWarning& warning : Instance().StateWarnings()) {
        const NameLease machine = MeshNameText(mesh, warning.machine);
        switch (warning.kind) {
        case AnimationStateWarningKind::EntryBlocked:
            Log::Warning(skeletal_mesh_graph_playback::LogSkeletalMeshGraphPlayback,
                         "Animation graph {Asset} state machine {Machine} cannot leave the "
                         "junction it starts at; it shows the reference pose until a transition "
                         "is allowed",
                         asset_, machine.View());
            break;
        case AnimationStateWarningKind::TooManyTransitions:
            Log::Warning(skeletal_mesh_graph_playback::LogSkeletalMeshGraphPlayback,
                         "Animation graph {Asset} state machine {Machine} blends more than {Limit} "
                         "transitions at once; the oldest one ended early",
                         asset_, machine.View(), AnimationMaxActiveTransitions);
            break;
        case AnimationStateWarningKind::TooManyRequests:
            Log::Warning(skeletal_mesh_graph_playback::LogSkeletalMeshGraphPlayback,
                         "Animation graph {Asset} state machine {Machine} received more transition "
                         "requests than its Max Transition Requests; the oldest one was dropped",
                         asset_, machine.View());
            break;
        }
    }

    for (const AnimationSyncWarning& warning : Instance().SyncWarnings()) {
        char leader[skeletal_mesh_graph_playback::SyncClipTextBytes];
        char follower[skeletal_mesh_graph_playback::SyncClipTextBytes];
        Log::Warning(skeletal_mesh_graph_playback::LogSkeletalMeshGraphPlayback,
                     "Animation graph {Asset} sync group {Group}: the sync markers of {Follower} "
                     "are not in the same order as those of {Leader}; it follows by the fraction "
                     "of its length",
                     asset_, MeshNameText(mesh, warning.group).View(),
                     skeletal_mesh_graph_playback::DescribeSyncClip(warning.follower, follower),
                     skeletal_mesh_graph_playback::DescribeSyncClip(warning.leader, leader));
    }
}

// --- 이벤트 ---

Result<void> SkeletalMeshGraphPlayback::KeepStartEvents() noexcept {
    startEvents_.Clear();
    startChanges_.Clear();
    if (auto kept = startEvents_.TryAppend(Instance().Events()); !kept) {
        return kept;
    }

    auto kept = startChanges_.TryAppend(Instance().StateChanges());
    if (!kept) {
        startEvents_.Clear();
    }

    return kept;
}

Result<void> SkeletalMeshGraphPlayback::KeepEvents() noexcept {
    const Span<const QueuedClipEvent> updated = Instance().Events();
    const Span<const AnimationStateChange> changed = Instance().StateChanges();
    events_.Clear();
    hasEvents_ = false;
    auto reserved = events_.TryReserve(startEvents_.Size() + updated.Size());
    if (reserved) {
        // 아직 내지 않은 앞 갱신의 기록 뒤에 붙인다.
        reserved = changes_.TryReserve(changes_.Size() + startChanges_.Size() + changed.Size());
    }

    if (!reserved) {
        startEvents_.Clear();
        startChanges_.Clear();
        return reserved;
    }

    (void)changes_.TryAppend(startChanges_.View());
    (void)changes_.TryAppend(changed);
    startChanges_.Clear();
    (void)events_.TryAppend(startEvents_.View());
    const usize startCount = startEvents_.Size();
    startEvents_.Clear();
    for (const QueuedClipEvent& event : updated) {
        QueuedClipEvent* started = nullptr;
        for (usize index = 0; event.isState && index < startCount; ++index) {
            if (events_[index].source == event.source &&
                events_[index].eventIndex == event.eventIndex) {
                started = &events_[index];
            }
        }

        if (started == nullptr) {
            (void)events_.TryPushBack(event);
            continue;
        }

        // 두 갱신에 걸친 구간 이벤트는 하나다. 끝에 닿았는지는 뒤의 갱신이 안다.
        started->reachedEnd = event.reachedEnd;
        started->fromInactive = started->fromInactive && event.fromInactive;
    }

    hasEvents_ = true;
    return Result<void>::Success();
}

Array<AnimationStateChange> SkeletalMeshGraphPlayback::TakeStateChanges() noexcept {
    // 비어 있으면 잡아 둔 메모리를 그대로 둔다.
    return changes_.IsEmpty() ? Array<AnimationStateChange>(allocator_) : Move(changes_);
}

void SkeletalMeshGraphPlayback::ReuseStateChanges(Array<AnimationStateChange>&& used) noexcept {
    if (changes_.IsEmpty() && changes_.Capacity() < used.Capacity()) {
        used.Clear();
        changes_ = Move(used);
    }
}

// --- 평가 ---

Result<void> SkeletalMeshGraphPlayback::Evaluate(const RequiredBones& required,
                                                 const AnimationGraphEvaluation& options,
                                                 Span<Transform3f> local,
                                                 CurveSet& curves) noexcept {
    if (auto evaluated = Instance().Evaluate(required, pose_, curves, options); !evaluated) {
        return evaluated;
    }

    const Span<const Transform3f> pose = pose_.Local();
    for (const uint16 bone : required.Evaluate()) {
        local[bone] = pose[bone];
    }

    return Result<void>::Success();
}

} // namespace rocks
