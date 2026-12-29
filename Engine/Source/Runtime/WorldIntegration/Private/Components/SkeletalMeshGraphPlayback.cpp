#include "SkeletalMeshGraphPlayback.h"

#include "SkinnedMeshNameText.h"

#include <AnimationGraph/AnimationGraphMesh.h>
#include <AnimationGraph/AnimationGraphProgram.h>
#include <AnimationGraph/AnimationGraphWarning.h>
#include <AnimationGraph/AnimationPathName.h>
#include <AnimationGraph/AnimationProgramLimits.h>
#include <AnimationGraph/AnimationStateWarning.h>
#include <AnimationGraph/AnimationSyncWarning.h>
#include <AnimationRuntime/PoseChannels.h>
#include <AnimationRuntime/RequiredBones.h>
#include <Core/Assert.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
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
    case AnimationGraphWarningKind::NodeProblem:
        break;
    }

    ROCKS_ASSERT(false);
    return "";
}

void ReportNodeProblem(AssetId graph, const SkinnedMeshShared& mesh,
                       const AnimationGraphWarning& warning) noexcept {
    const auto name = MeshNameText(mesh, warning.name);
    if (warning.item == AnimationGraphWarning::NoItem) {
        Log::Warning(LogSkeletalMeshGraphPlayback,
                     "Animation graph {Asset}: {Problem} ({Name}, pose node {Node})", graph,
                     warning.problem, name.View(), warning.index);
        return;
    }

    Log::Warning(LogSkeletalMeshGraphPlayback,
                 "Animation graph {Asset}: {Problem} ({Name}, item {Item}, pose node {Node})",
                 graph, warning.problem, name.View(), warning.item, warning.index);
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
        case AnimationGraphWarningKind::NodeProblem:
            ReportNodeProblem(graph, mesh, warning);
            break;
        }
    }
}

// 번호 둘과 글자, 보통 길이의 경로가 들어간다. 넘치면 잘린다.
constexpr usize SyncClipTextBytes = 256;

StringView DescribeSyncClip(const SkinnedMeshShared& mesh, const AnimationSyncClip& clip,
                            Span<char> storage) noexcept {
    FixedStringBuilder text{storage};
    if (clip.blend == NoAnimationSyncBlend) {
        text.AppendFormat("clip {}", clip.clip);
    } else {
        text.AppendFormat("clip {} of blend {}", clip.clip, clip.blend);
    }

    if (!clip.path.IsNone()) {
        text.AppendFormat(" of {}", MeshNameText(mesh, clip.path).View());
    }

    return text.View();
}

} // namespace skeletal_mesh_graph_playback

SkeletalMeshGraphPlayback::SkeletalMeshGraphPlayback(Allocator& allocator,
                                                     SkeletalMeshGraphRole role) noexcept
    : allocator_(allocator), role_(role), given_(allocator), startValues_(allocator),
      values_(allocator), reportedPaths_(allocator), layers_(allocator),
      waitingRequests_(allocator), startEvents_(allocator), events_(allocator),
      startChanges_(allocator), changes_(allocator), pose_(allocator) {
}

// --- 자료 ---

void SkeletalMeshGraphPlayback::SetData(AssetId asset,
                                        SharedPtr<const AnimationGraphShared> data) noexcept {
    ROCKS_ASSERT(!IsPlaying());
    // 새 판이 오면 바로 이어서 시작한다. 로드하고 있는 레이어를 기다리면 자세가 비게 된다.
    hasPlayed_ = hasPlayed_ && asset == asset_;
    asset_ = asset;
    data_ = Move(data);
    failedMesh_ = 0;
    startError_ = ErrorCode::None;
    reportsInitialParameters_ = true;
    invalidValueReported_ = false;
    droppedRequestReported_ = false;
    reportedPaths_.Clear();
}

void SkeletalMeshGraphPlayback::Release() noexcept {
    Stop();
    layerClips_ = nullptr;
    SetData(AssetId{}, {});
}

SkeletalMeshAnimationSource SkeletalMeshGraphPlayback::Source() const noexcept {
    SkeletalMeshAnimationSource source;
    source.asset = asset_;
    source.graph = data_;
    source.layers = layerClips_;
    return source;
}

StringView SkeletalMeshGraphPlayback::PathRoot() const noexcept {
    return role_ == SkeletalMeshGraphRole::PostProcess ? AnimationPostProcessPathName
                                                       : StringView();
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

Result<SharedPtr<const AnimationGraphBinding>>
SkeletalMeshGraphPlayback::FindBinding(const SharedPtr<const AnimationGraphShared>& data,
                                       const SharedPtr<const SkinnedMeshShared>& mesh) noexcept {
    using Found = Result<SharedPtr<const AnimationGraphBinding>>;
    if (auto shared = data->bindings.Find(mesh->generation)) {
        return Found::Success(Move(shared));
    }

    AnimationGraphMesh target;
    // 본 표를 쥐면 메시 사본도 함께 살아 있다. 메시를 바꾼 뒤에도 연결을 쓸 수 있다.
    target.bones = SharedPtr<const PoseSkeleton>(mesh, &mesh->bones);
    target.skeletonBones = SharedPtr<const SkeletonBoneTable>(mesh, &mesh->skeletonBones);
    target.skeleton = mesh->skeleton;
    target.boneCurves = mesh->linkedCurves.View();
    target.masks = mesh->boneMasks.View();
    target.slotGroups = mesh->slotGroups.View();
    target.curveNames = mesh->curveNames.View();
    auto bound = BindAnimationGraph(data, target, allocator_);
    if (!bound) {
        return bound;
    }

    if (auto added = data->bindings.Add(mesh->generation, bound.Value()); !added) {
        return Found::Failure(added.Error());
    }

    if (role_ == SkeletalMeshGraphRole::Main && data == data_ &&
        !data->program->InputPoses().IsEmpty()) {
        Log::Warning(skeletal_mesh_graph_playback::LogSkeletalMeshGraphPlayback,
                     "Animation graph {Asset} has input poses that only a graph calling it can "
                     "give; they show the reference pose",
                     asset_);
    }

    // 알리지 못해도 재생에는 지장이 없다.
    Array<const AnimationGraphBinding*> graphs(allocator_);
    (void)bound.Value()->CollectGraphs(graphs);
    for (const AnimationGraphBinding* graph : graphs) {
        skeletal_mesh_graph_playback::ReportWarnings(graph->Data().asset, *mesh, graph->Warnings());
    }

    return bound;
}

Result<void> SkeletalMeshGraphPlayback::Start(const SharedPtr<const SkinnedMeshShared>& mesh,
                                              Span<const AnimationGraphParameterValue> initial,
                                              uint64 randomSeed) noexcept {
    ROCKS_ASSERT(mesh && CanStart(*mesh));
    startError_ = ErrorCode::None;
    auto found = FindBinding(data_, mesh);
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    binding_ = Move(found.Value());

    if (auto reset = pose_.Reset(mesh->bones); !reset) {
        return reset;
    }

    if (auto filled = FillParameters(*mesh, initial); !filled) {
        return filled;
    }

    Name path;
    if (!PathRoot().IsEmpty()) {
        auto root = data_->program->Names().TryIntern(PathRoot());
        if (!root) {
            return Result<void>::Failure(root.Error());
        }

        path = root.Value();
    }

    auto made = UniquePtr<AnimationGraphInstance>::TryMake(allocator_, allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    if (auto ready = made.Value()->Initialize(binding_, randomSeed, path); !ready) {
        return ready;
    }

    instance_ = Move(made.Value());
    hasPlayed_ = true;
    // 이 메시로 바꾸기 전에 쓰던 것을 먼저 넣는다. 기다리던 것이 거부되면 그것이 남는다.
    ReapplyLayers(mesh);
    PlaceWaitingLayers(mesh);
    ApplyPathParameters(*mesh);
    return Result<void>::Success();
}

void SkeletalMeshGraphPlayback::Fail(const SkinnedMeshShared& mesh, ErrorCode error) noexcept {
    Stop();
    startError_ = error;
    failedMesh_ = mesh.generation;
}

void SkeletalMeshGraphPlayback::Stop() noexcept {
    instance_.Reset();
    binding_.Reset();
    layers_.ReleaseBindings();
    layersWaiting_ = false;
    layersPlaced_ = false;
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
    if (updated && layersWaiting_) {
        layersWaiting_ = false;
        layersPlaced_ = true;
    }

    if (updated && instance.TakeInvalidValue() && !invalidValueReported_) {
        invalidValueReported_ = true;
        Log::Warning(skeletal_mesh_graph_playback::LogSkeletalMeshGraphPlayback,
                     "Animation graph {Asset} computed an invalid value, such as a division by "
                     "zero, and did not use it",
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
        Log::Warning(
            skeletal_mesh_graph_playback::LogSkeletalMeshGraphPlayback,
            "Animation graph {Asset} sync group {Group}: the sync markers of {Follower} "
            "are not in the same order as those of {Leader}; it follows by the fraction "
            "of its length",
            asset_, MeshNameText(mesh, warning.group).View(),
            skeletal_mesh_graph_playback::DescribeSyncClip(mesh, warning.follower, follower),
            skeletal_mesh_graph_playback::DescribeSyncClip(mesh, warning.leader, leader));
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
                                                 PoseChannels& channels) noexcept {
    if (auto evaluated = Instance().Evaluate(required, pose_, channels, options); !evaluated) {
        return evaluated;
    }

    const Span<const Transform3f> pose = pose_.Local();
    for (const uint16 bone : required.Evaluate()) {
        local[bone] = pose[bone];
    }

    return Result<void>::Success();
}

} // namespace rocks
