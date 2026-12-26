#include "AnimationSyncGroups.h"

#include <AnimationGraph/AnimationGraphInstance.h>
#include <AnimationGraph/AnimationUpdateContext.h>
#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>

// 인스턴스의 수명과 갱신이다(Docs/Design/AnimationGraph 14.4·14.5절).
namespace rocks {

namespace animation_graph_instance {

// 재생 목록에서 pose 입력이 없는 노드마다 잡아 두는 자리다. 무작위 재생은 한 갱신에 둘을 부른다.
constexpr usize PlaybacksPerNode = 2;

usize CountPlaybacks(Span<const AnimationPoseNode> poses) noexcept {
    usize count = 0;
    for (const AnimationPoseNode& pose : poses) {
        if (HasAnimationPoseFunctions(pose.kind) && pose.poses.IsEmpty()) {
            count += PlaybacksPerNode;
        }
    }

    return count;
}

} // namespace animation_graph_instance

AnimationGraphInstance::AnimationGraphInstance(Allocator& allocator) noexcept
    : allocator_(allocator), states_(allocator), values_(allocator), records_(allocator),
      playbacks_(allocator), events_(allocator), stateChanges_(allocator),
      stateWarnings_(allocator), syncWarnings_(allocator), clipHits_(allocator),
      blendHits_(allocator), slotShares_(allocator), nextSlotShares_(allocator),
      inertialRequests_(allocator), buffers_(allocator), poseCurves_(allocator),
      component_(allocator), baseLocal_(allocator), workPose_(allocator), baseCurves_(allocator) {
}

AnimationGraphInstance::~AnimationGraphInstance() noexcept {
    while (createdNodes_ > 0) {
        --createdNodes_;
        const AnimationPoseNode& pose = Program().Poses()[createdNodes_];
        const AnimationPoseFunctions& functions = Program().PoseFunctions(pose);
        if (functions.destroy != nullptr) {
            functions.destroy(State(pose));
        }
    }
}

Result<void> AnimationGraphInstance::Initialize(SharedPtr<const AnimationGraphBinding> binding,
                                                uint64 randomSeed) noexcept {
    ROCKS_ASSERT(binding && !binding_);
    binding_ = Move(binding);
    randomSeed_ = randomSeed;
    if (auto ready = values_.Initialize(binding_->SharedData()); !ready) {
        return ready;
    }

    auto syncGroups = UniquePtr<AnimationSyncGroups>::TryMake(allocator_, allocator_);
    if (!syncGroups) {
        return Result<void>::Failure(syncGroups.Error());
    }

    syncGroups_ = Move(syncGroups.Value());
    const Span<const AnimationPoseNode> poses = Program().Poses();
    if (auto sized = records_.TryResize(poses.Size()); !sized) {
        return sized;
    }

    // 입력이 있는 노드가 재생까지 하면 처음 몇 갱신에 늘어난다.
    const usize playbacks = animation_graph_instance::CountPlaybacks(poses);
    if (auto reserved = playbacks_.TryReserve(playbacks); !reserved) {
        return reserved;
    }

    if (auto reserved = syncGroups_->Reserve(playbacks); !reserved) {
        return reserved;
    }

    if (auto allocated = states_.Allocate(Program().StateLayout()); !allocated) {
        return allocated;
    }

    for (const AnimationPoseNode& pose : poses) {
        const AnimationPoseFunctions& functions = Program().PoseFunctions(pose);
        if (functions.create != nullptr) {
            if (auto created = functions.create(*binding_, binding_->NodeData(createdNodes_),
                                                allocator_, State(pose));
                !created) {
                return created;
            }
        }

        ++createdNodes_;
    }

    return Result<void>::Success();
}

void AnimationGraphInstance::Reset() noexcept {
    const Span<const AnimationPoseNode> poses = Program().Poses();
    for (uint32 node = 0; node < poses.Size(); ++node) {
        ResetNode(node);
        records_[node] = AnimationPoseRecord();
    }

    ResetTransitionRequests();
    syncGroups_->Reset();
    values_.Reset();
    playbacks_.Clear();
    events_.Clear();
    stateChanges_.Clear();
    stateWarnings_.Clear();
    syncWarnings_.Clear();
    rootMotion_.Reset();
    slotShares_.Clear();
    inertialRequests_.Clear();
    hasCompositionInertia_ = false;
    poseCurves_.Clear();
    // 갱신 번호는 이어서 센다. 재생이 적어 둔 번호와 겹치지 않게 하기 위해서다.
    status_ = Status::NeverUpdated;
    hasSucceeded_ = false;
}

Result<void> AnimationGraphInstance::Update(const AnimationGraphStep& step) noexcept {
    ROCKS_ASSERT(binding_);
    ROCKS_ASSERT(math::IsFinite(step.deltaSeconds) && step.deltaSeconds >= 0.0);
    ROCKS_ASSERT(math::IsFinite(step.worldSeconds));
    ROCKS_ASSERT(math::IsFinite(step.worldDeltaSeconds) && step.worldDeltaSeconds >= 0.0);
    ROCKS_ASSERT(step.lockRoot || !step.extractRootMotion);
    step_ = step;
    ++update_;
    events_.Clear();
    // 실패한 갱신에서도 상태는 바뀌었을 수 있다. 그 기록을 잃지 않는다.
    if (status_ != Status::UpdateFailed) {
        stateChanges_.Clear();
        stateWarnings_.Clear();
        syncWarnings_.Clear();
    }

    status_ = Status::UpdateFailed;
    auto updated = UpdateGraph();
    if (updated) {
        updated = Advance();
    }

    // 부르는 쪽의 것이라 갱신이 끝나면 가리키지 않는다.
    step_.events = nullptr;
    step_.compositions = nullptr;
    if (updated) {
        succeeded_ = update_;
        hasSucceeded_ = true;
        status_ = Status::Ready;
        // 앞 배열의 메모리를 다음 갱신에서 다시 쓴다.
        Array<AnimationGraphSlotShare> previous = Move(slotShares_);
        slotShares_ = Move(nextSlotShares_);
        nextSlotShares_ = Move(previous);
        hasCompositionInertia_ = nextCompositionInertia_;
    } else {
        // 앞 갱신의 것이나 모으다 만 것을 읽지 않게 한다.
        events_.Clear();
        rootMotion_.Reset();
        // 일부 노드만 알렸을 수 있다. 앞의 것도 아직 끝나지 않았다고 본다.
        hasCompositionInertia_ = hasCompositionInertia_ || nextCompositionInertia_;
    }

    return updated;
}

bool AnimationGraphInstance::IsRestarted(uint32 node) const noexcept {
    // 앞 갱신이 실패했어도 끊긴 것으로 보지 않도록 마지막으로 성공한 갱신과 비교한다.
    const uint64 updated = records_[node].updated;
    return updated == 0 || updated < succeeded_;
}

Optional<Transform3f> AnimationGraphInstance::RootMotion() const noexcept {
    if (!rootMotion_.HasRootMotion()) {
        return Optional<Transform3f>();
    }

    // 움직이지 않은 재생의 몫은 움직임 없음이다.
    RootMotionAccumulator motion = rootMotion_;
    motion.MakeUpToFullWeight();
    return Optional<Transform3f>(motion.Transform());
}

Optional<AnimationSyncPoint> AnimationGraphInstance::SyncGroup(Name group) const noexcept {
    ROCKS_ASSERT(binding_);
    return syncGroups_->Find(group, succeeded_);
}

Result<void> AnimationGraphInstance::UpdateGraph() noexcept {
    playbacks_.Clear();
    nextSlotShares_.Clear();
    nextCompositionInertia_ = false;
    AnimationValueUpdate values;
    values.update = update_;
    values.lastUpdate = succeeded_;
    values.deltaSeconds = step_.deltaSeconds;
    values.poseCurves = &poseCurves_;
    values.instance = this;
    values_.BeginUpdate(values);

    AnimationPoseRecord& output = records_[0];
    output.requested = update_;
    output.weight = 1.0f;
    output.rootMotion = 1.0f;
    output.inactive = false;
    output.evaluate = true;
    output.sync = AnimationPoseSync();

    // 받는 노드가 앞에 있으므로 차례가 오면 그 노드를 읽는 쪽은 모두 끝나 있다.
    for (uint32 node = 0; node < records_.Size(); ++node) {
        if (records_[node].requested != update_) {
            continue;
        }

        if (auto updated = UpdateNode(node); !updated) {
            return updated;
        }
    }

    return Result<void>::Success();
}

Result<void> AnimationGraphInstance::UpdateNode(uint32 node) noexcept {
    const AnimationPoseNode& pose = Program().Poses()[node];
    AnimationPoseRecord& record = records_[node];
    if (record.reset || IsRestarted(node)) {
        // 아직 진행하지 않았다. 뒤에 있는 상태 기계가 지난번의 끝을 보지 않게 한다.
        record.remaining = AnimationRemainingTime();
    }

    if (record.reset) {
        record.reset = false;
        // 다른 곳에서 쓰고 있는 저장한 pose는 되돌리지 않는다.
        if (pose.kind != AnimationNodeKind::SavePose || IsRestarted(node)) {
            ResetNode(node);
            for (const uint32 input : pose.poses) {
                records_[input].reset = true;
            }
        }
    }

    if (!HasAnimationPoseFunctions(pose.kind)) {
        // 전이 그래프의 두 pose 노드에는 입력이 없다. 상태 기계가 그 상태를 갱신한다.
        if (!pose.poses.IsEmpty()) {
            RequestPose(node, pose.poses[0], 1.0f, AnimationPoseUpdate());
        }

        record.updated = update_;
        return Result<void>::Success();
    }

    values_.EvaluateInputs(pose);
    AnimationUpdateContext context(*this, node);
    auto updated =
        Program().PoseFunctions(pose).update(context, binding_->NodeData(node), State(pose));
    if (updated) {
        record.updated = update_;
    }

    return updated;
}

Result<void>
AnimationGraphInstance::RequestInertialBlend(uint32 from,
                                             const AnimationInertialRequest& request) noexcept {
    ROCKS_ASSERT(math::IsFinite(request.seconds) && request.seconds >= 0.0f);
    // 보이지 않는 노드의 변화로 보이는 자세를 섞지 않는다.
    if (!IsEvaluated(from)) {
        return Result<void>::Success();
    }

    const Span<const AnimationPoseNode> poses = Program().Poses();
    const auto readsRequest = [&](uint32 node) noexcept {
        for (const uint32 input : poses[node].poses) {
            if (records_[input].inertialRequest == inertialRequestCount_) {
                return true;
            }
        }

        return false;
    };

    ++inertialRequestCount_;
    records_[from].inertialRequest = inertialRequestCount_;
    // 읽는 노드는 모두 앞에 있고 이번 갱신을 마쳤다. 저장한 pose는 읽는 노드마다 갈라져 올라간다.
    for (uint32 next = from; next > 0; --next) {
        const uint32 node = next - 1;
        if (!IsEvaluated(node) || !readsRequest(node)) {
            continue;
        }

        const AnimationPoseFunctions& functions = Program().PoseFunctions(poses[node]);
        if (functions.requestInertialBlend == nullptr) {
            records_[node].inertialRequest = inertialRequestCount_;
            continue;
        }

        if (auto taken = functions.requestInertialBlend(request, State(poses[node])); !taken) {
            return taken;
        }

        nextCompositionInertia_ = nextCompositionInertia_ || request.fromComposition;
    }

    return records_[0].inertialRequest == inertialRequestCount_ ? AddInertialRequest(request)
                                                                : Result<void>::Success();
}

Result<void>
AnimationGraphInstance::AddInertialRequest(const AnimationInertialRequest& request) noexcept {
    for (AnimationInertialRequest& added : inertialRequests_) {
        if (added.boneProfile == request.boneProfile) {
            added.seconds = math::Min(added.seconds, request.seconds);
            added.fromComposition = added.fromComposition || request.fromComposition;
            return Result<void>::Success();
        }
    }

    return inertialRequests_.TryPushBack(request);
}

void AnimationGraphInstance::ResetNode(uint32 node) noexcept {
    const AnimationPoseNode& pose = Program().Poses()[node];
    const AnimationPoseFunctions& functions = Program().PoseFunctions(pose);
    if (functions.reset != nullptr) {
        functions.reset(binding_->NodeData(node), State(pose));
    }
}

void AnimationGraphInstance::RequestPose(uint32 from, uint32 node, float weight,
                                         const AnimationPoseUpdate& options) noexcept {
    const float rootMotionRatio = options.rootMotion ? *options.rootMotion : weight;
    ROCKS_ASSERT(math::IsFinite(weight) && weight >= 0.0f);
    ROCKS_ASSERT(math::IsFinite(rootMotionRatio) && rootMotionRatio >= 0.0f);
    const AnimationPoseRecord& source = records_[from];
    AnimationPoseRecord& target = records_[node];
    const float nodeWeight = source.weight * weight;
    const float rootMotion = source.rootMotion * rootMotionRatio;
    const bool inactive = source.inactive || options.inactive;
    const bool evaluate = source.evaluate && options.evaluate;
    const AnimationPoseSync sync = options.sync ? *options.sync : source.sync;
    if (target.requested != update_) {
        target.requested = update_;
        target.weight = nodeWeight;
        target.rootMotion = rootMotion;
        target.inactive = inactive;
        target.evaluate = evaluate;
        target.sync = sync;
        return;
    }

    // 저장한 pose만 여러 곳에서 부른다.
    ROCKS_ASSERT(Program().Poses()[node].kind == AnimationNodeKind::SavePose);
    if (nodeWeight > target.weight) {
        target.weight = nodeWeight;
        target.inactive = inactive;
        target.sync = sync;
    }

    // 같은 pose를 나눠 읽어 다시 섞으면 이동도 그 합만큼 나와야 한다.
    target.rootMotion = math::Min(target.rootMotion + rootMotion, 1.0f);
    target.evaluate = target.evaluate || evaluate;
}

} // namespace rocks
