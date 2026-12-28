#include "AnimationGraphUnit.h"

#include <AnimationGraph/AnimationGraphInstance.h>
#include <AnimationGraph/AnimationUpdateContext.h>
#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>

// 실행 단위의 수명과 갱신이다(Docs/Design/AnimationGraph 14.5, 19.5절).
namespace rocks {

namespace animation_graph_unit {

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

} // namespace animation_graph_unit

AnimationGraphUnit::AnimationGraphUnit(Allocator& allocator,
                                       AnimationGraphInstance& instance) noexcept
    : allocator_(allocator), instance_(instance), states_(allocator), values_(allocator),
      records_(allocator), outerInputs_(allocator), outerParameters_(allocator),
      machinePaths_(allocator), calls_(allocator) {
}

AnimationGraphUnit::~AnimationGraphUnit() noexcept {
    while (createdNodes_ > 0) {
        --createdNodes_;
        const AnimationPoseNode& pose = Program().Poses()[createdNodes_];
        const AnimationPoseFunctions& functions = Program().PoseFunctions(pose);
        if (functions.destroy != nullptr) {
            functions.destroy(State(pose));
        }
    }
}

Result<void> AnimationGraphUnit::Initialize(SharedPtr<const AnimationGraphBinding> binding,
                                            uint64 randomSeed) noexcept {
    ROCKS_ASSERT(binding && !binding_);
    binding_ = Move(binding);
    randomSeed_ = randomSeed;
    if (auto ready = values_.Initialize(binding_->SharedData()); !ready) {
        return ready;
    }

    const Span<const AnimationPoseNode> poses = Program().Poses();
    if (auto sized = records_.TryResize(poses.Size()); !sized) {
        return sized;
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

    if (auto ready = InitializePaths(); !ready) {
        return ready;
    }

    return InitializeCalls();
}

void AnimationGraphUnit::Reset() noexcept {
    const Span<const AnimationPoseNode> poses = Program().Poses();
    for (uint32 node = 0; node < poses.Size(); ++node) {
        ResetNode(node);
        records_[node] = AnimationPoseRecord();
    }

    ResetTransitionRequests();
    EndContinuedLayers();
    values_.Reset();
}

usize AnimationGraphUnit::CountPlaybacks() const noexcept {
    return animation_graph_unit::CountPlaybacks(Program().Poses());
}

Result<void> AnimationGraphUnit::Update(const AnimationPoseRecord& source) noexcept {
    AnimationValueUpdate values;
    values.update = instance_.update_;
    values.lastUpdate = instance_.succeeded_;
    values.deltaSeconds = instance_.step_.deltaSeconds;
    values.poseCurves = &instance_.poseCurves_;
    values.unit = this;
    values_.BeginUpdate(values);

    AnimationPoseRecord& output = records_[0];
    output.requested = instance_.update_;
    output.weight = source.weight;
    output.rootMotion = source.rootMotion;
    output.inactive = source.inactive;
    output.evaluate = source.evaluate;
    output.sync = source.sync;

    // 받는 노드가 앞에 있으므로 차례가 오면 그 노드를 읽는 쪽은 모두 끝나 있다.
    for (uint32 node = 0; node < records_.Size(); ++node) {
        if (records_[node].requested != instance_.update_) {
            continue;
        }

        if (auto updated = UpdateNode(node); !updated) {
            return updated;
        }
    }

    return Result<void>::Success();
}

bool AnimationGraphUnit::IsRestarted(uint32 node) const noexcept {
    // 앞 갱신이 실패했어도 끊긴 것으로 보지 않도록 마지막으로 성공한 갱신과 비교한다.
    const uint64 updated = records_[node].updated;
    return updated == 0 || updated < instance_.succeeded_;
}

Result<void> AnimationGraphUnit::UpdateNode(uint32 node) noexcept {
    const AnimationPoseNode& pose = Program().Poses()[node];
    AnimationPoseRecord& record = records_[node];
    if (record.reset || IsRestarted(node)) {
        // 아직 진행하지 않았다. 뒤에 있는 상태 기계가 지난번의 끝을 보지 않게 한다.
        record.remaining = AnimationRemainingTime();
        record.remainingWeight = 0.0f;
    }

    if (record.reset) {
        record.reset = false;
        // 다른 곳에서 쓰고 있는 저장한 pose는 되돌리지 않는다.
        if (pose.kind != AnimationNodeKind::SavePose || IsRestarted(node)) {
            if (pose.kind == AnimationNodeKind::CallGraph) {
                // 처음부터 시작하므로 앞의 자세와 잇지 않는다.
                CallOf(node).continues = false;
            }

            ResetNode(node);
            PassReset(node);
        }
    }

    if (pose.kind == AnimationNodeKind::CallGraph) {
        auto updated = UpdateCall(node);
        if (updated) {
            record.updated = instance_.update_;
        }

        return updated;
    }

    if (pose.kind == AnimationNodeKind::InputPose && outer_ != nullptr) {
        outer_->RequestPose(record, outerInputs_[pose.boundary], 1.0f, AnimationPoseUpdate());
        record.updated = instance_.update_;
        return Result<void>::Success();
    }

    if (!HasAnimationPoseFunctions(pose.kind)) {
        // 전이 그래프의 두 pose 노드에는 입력이 없다. 상태 기계가 그 상태를 갱신한다.
        if (!pose.poses.IsEmpty()) {
            RequestPose(record, pose.poses[0], 1.0f, AnimationPoseUpdate());
        }

        record.updated = instance_.update_;
        return Result<void>::Success();
    }

    values_.EvaluateInputs(pose);
    AnimationUpdateContext context(*this, node);
    auto updated =
        Program().PoseFunctions(pose).update(context, binding_->NodeData(node), State(pose));
    if (updated) {
        record.updated = instance_.update_;
    }

    return updated;
}

Result<void>
AnimationGraphUnit::RaiseInertialRequest(uint32 from,
                                         const AnimationInertialRequest& request) noexcept {
    ROCKS_ASSERT(math::IsFinite(request.seconds) && request.seconds >= 0.0f);
    const Span<const AnimationPoseNode> poses = Program().Poses();
    const auto readsRequest = [&](uint32 node) noexcept {
        for (const uint32 input : poses[node].poses) {
            if (records_[input].inertialRequest == instance_.inertialRequestCount_) {
                return true;
            }
        }

        return false;
    };

    // 읽는 노드는 모두 앞에 있고 이번 갱신을 마쳤다. 저장한 pose는 읽는 노드마다 갈라져 올라간다.
    for (uint32 next = from; next > 0; --next) {
        const uint32 node = next - 1;
        if (!IsEvaluated(node) || !readsRequest(node)) {
            continue;
        }

        if (poses[node].kind == AnimationNodeKind::CallGraph) {
            auto passed = RaiseThroughCall(node, request);
            if (!passed) {
                return Result<void>::Failure(passed.Error());
            }

            if (passed.Value()) {
                records_[node].inertialRequest = instance_.inertialRequestCount_;
            }

            continue;
        }

        const AnimationPoseFunctions& functions = Program().PoseFunctions(poses[node]);
        if (functions.requestInertialBlend == nullptr) {
            records_[node].inertialRequest = instance_.inertialRequestCount_;
            continue;
        }

        if (auto taken = functions.requestInertialBlend(request, State(poses[node])); !taken) {
            return taken;
        }

        instance_.nextCompositionInertia_ =
            instance_.nextCompositionInertia_ || request.fromComposition;
    }

    return Result<void>::Success();
}

void AnimationGraphUnit::ResetNode(uint32 node) noexcept {
    const AnimationPoseNode& pose = Program().Poses()[node];
    const AnimationPoseFunctions& functions = Program().PoseFunctions(pose);
    if (functions.reset != nullptr) {
        functions.reset(binding_->NodeData(node), State(pose));
    }
}

void AnimationGraphUnit::RequestPose(const AnimationPoseRecord& source, uint32 node, float weight,
                                     const AnimationPoseUpdate& options) noexcept {
    const float rootMotionRatio = options.rootMotion ? *options.rootMotion : weight;
    ROCKS_ASSERT(math::IsFinite(weight) && weight >= 0.0f);
    ROCKS_ASSERT(math::IsFinite(rootMotionRatio) && rootMotionRatio >= 0.0f);
    AnimationPoseRecord& target = records_[node];
    const float nodeWeight = source.weight * weight;
    const float rootMotion = source.rootMotion * rootMotionRatio;
    const bool inactive = source.inactive || options.inactive;
    const bool evaluate = source.evaluate && options.evaluate;
    const AnimationPoseSync sync = options.sync ? *options.sync : source.sync;
    if (target.requested != instance_.update_) {
        target.requested = instance_.update_;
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
