#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphLiveValues.h"

#include "AnimationGraphLiveFrame.h"
#include "AnimationGraphLiveNames.h"
#include "AnimationGraphLivePlan.h"

#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <GraphView/GraphNodeActivityKind.h>

namespace rocks::editor {

namespace animation_graph_live_values {

using Kind = GraphNodeActivityKind;
using CaptionKind = AnimationGraphLiveCaption::Kind;
using NodeKind = AnimationGraphLivePlan::NodeKind;

int64 PercentOf(double ratio) noexcept {
    constexpr int64 Whole = 100;
    return math::Min(RoundAnimationGraphLiveNumber(ratio, 100.0), Whole);
}

} // namespace animation_graph_live_values

Result<bool> AnimationGraphLiveValues::Update(const AnimationGraphLiveFrame& frame) noexcept {
    const usize count = plan_.Nodes().Size();
    next_.Clear();
    if (auto sized = next_.TryResize(count); !sized) {
        return Result<bool>::Failure(sized.Error());
    }

    if (auto sized = shown_.TryResize(count); !sized) {
        return Result<bool>::Failure(sized.Error());
    }

    ReadPoses(frame);
    ReadRelays();
    ReadStates(frame);
    ReadTransitions(frame);
    return Result<bool>::Success(Show());
}

bool AnimationGraphLiveValues::Clear() noexcept {
    const bool hadValues = !shown_.IsEmpty();
    shown_.Clear();
    return hadValues;
}

void AnimationGraphLiveValues::ReadPoses(const AnimationGraphLiveFrame& frame) noexcept {
    using namespace animation_graph_live_values;
    const Span<const AnimationGraphLivePlan::Node> nodes = plan_.Nodes();
    for (usize index = 0; index < nodes.Size(); ++index) {
        if (nodes[index].kind != NodeKind::Pose || nodes[index].index >= frame.poses.Size()) {
            continue;
        }

        const AnimationGraphLiveFrame::Pose& pose = frame.poses[nodes[index].index];
        next_[index].activity = {
            .kind = pose.hasRun ? Kind::Running : Kind::Idle, .level = pose.weight, .progress = {}};
        if (pose.hasRun) {
            next_[index].caption = PoseCaption(frame, static_cast<uint32>(index));
        }
    }
}

AnimationGraphLiveCaption
AnimationGraphLiveValues::PoseCaption(const AnimationGraphLiveFrame& frame,
                                      uint32 node) const noexcept {
    using namespace animation_graph_live_values;
    const AnimationGraphLivePlan::Node& entry = plan_.Nodes()[node];
    const AnimationGraphLiveFrame::Pose& pose = frame.poses[entry.index];
    AnimationGraphLiveCaption caption{.kind = CaptionKind::Weight,
                                      .percent = PercentOf(pose.weight)};
    if (pose.playback != NoAnimationGraphLiveIndex) {
        const AnimationGraphLiveFrame::Playback& playback = frame.playbacks[pose.playback];
        if (playback.kind == AnimationReferenceKind::Clip) {
            constexpr double Hundredths = 100.0;
            caption.kind = CaptionKind::Clip;
            caption.time = RoundAnimationGraphLiveNumber(playback.position, Hundredths);
            caption.length = RoundAnimationGraphLiveNumber(playback.length, Hundredths);
        } else {
            caption.kind = CaptionKind::Blend;
            caption.time = PercentOf(playback.position);
        }

        if (playback.syncGroup != NoAnimationGraphLiveIndex) {
            caption.group = playback.syncGroup + 1;
            caption.leadsSync = playback.leadsSync;
        }

        return caption;
    }

    // 이름의 수가 다르면 핀과 입력의 짝을 모르는 것이다.
    if (entry.nameCount != 0 && entry.nameCount == pose.inputCount &&
        pose.topInput != NoAnimationGraphLiveIndex && pose.weight > 0.0f) {
        caption.kind = CaptionKind::TopInput;
        caption.input = pose.topInput;
        caption.time = PercentOf(static_cast<double>(pose.topInputWeight) / pose.weight);
    }

    return caption;
}

void AnimationGraphLiveValues::ReadRelays() noexcept {
    using namespace animation_graph_live_values;
    const Span<const AnimationGraphLivePlan::Node> nodes = plan_.Nodes();
    const Span<const AnimationGraphLivePlan::Source> sources = plan_.Sources();
    for (usize index = 0; index < nodes.Size(); ++index) {
        const bool isResult = nodes[index].kind == NodeKind::Result;
        if (nodes[index].kind != NodeKind::Relay && !isResult) {
            continue;
        }

        // 도는 것이 하나라도 있으면 그 최댓값이고, 없으면 모르는 것이 있을 때는 말하지 않는다.
        Kind kind = Kind::None;
        float level = 0.0f;
        bool isUnknown = false;
        for (uint32 at = nodes[index].firstSource; at != AnimationGraphLivePlan::NoIndex;
             at = sources[at].next) {
            const uint32 from = sources[at].node;
            const GraphNodeActivity source = from != AnimationGraphLivePlan::NoIndex
                                                 ? next_[from].activity
                                                 : GraphNodeActivity{};
            isUnknown = isUnknown || source.kind == Kind::None;
            if (source.kind == Kind::Running) {
                level = kind == Kind::Running ? math::Max(level, source.level) : source.level;
                kind = Kind::Running;
            } else if (source.kind == Kind::Idle && kind == Kind::None) {
                kind = Kind::Idle;
            }
        }

        if (kind == Kind::Idle && isUnknown) {
            kind = Kind::None;
        }

        next_[index].activity = {.kind = kind, .level = level, .progress = {}};
        if (isResult && kind == Kind::Running) {
            next_[index].caption = {.kind = CaptionKind::Weight, .percent = PercentOf(level)};
        }
    }
}

void AnimationGraphLiveValues::ReadStates(const AnimationGraphLiveFrame& frame) noexcept {
    using namespace animation_graph_live_values;
    const auto hasRun = [&frame](uint32 machine) noexcept {
        for (const AnimationGraphLiveFrame::Machine& each : frame.machines) {
            if (each.machine == machine) {
                return true;
            }
        }

        return false;
    };
    const Span<const AnimationGraphLivePlan::Node> nodes = plan_.Nodes();
    for (usize index = 0; index < nodes.Size(); ++index) {
        const bool isState =
            nodes[index].kind == NodeKind::State || nodes[index].kind == NodeKind::Junction;
        if (isState && !hasRun(nodes[index].index)) {
            next_[index].activity.kind = Kind::Idle;
        }
    }

    for (const AnimationGraphLiveFrame::State& state : frame.states) {
        const uint32 node = plan_.FindState(state.machine, state.state);
        if (node != AnimationGraphLivePlan::NoIndex) {
            next_[node].activity = {.kind = Kind::Running, .level = state.weight, .progress = {}};
            next_[node].caption = {.kind = CaptionKind::Weight, .percent = PercentOf(state.weight)};
        }
    }

    for (const AnimationGraphLiveFrame::Machine& machine : frame.machines) {
        const uint32 node = plan_.FindState(machine.machine, machine.state);
        if (node == AnimationGraphLivePlan::NoIndex) {
            continue;
        }

        // 막 들어온 상태는 아직 비율이 없을 수 있다. 앞에서 적은 것이 있으면 그 비율을 둔다.
        constexpr double Tenths = 10.0;
        Value& value = next_[node];
        value.activity.kind = Kind::Running;
        value.caption.kind = CaptionKind::CurrentState;
        value.caption.time = RoundAnimationGraphLiveNumber(machine.seconds, Tenths);
        if (nodes[node].kind == NodeKind::Junction) {
            value.activity.level = 1.0f;
            value.caption.kind = CaptionKind::Junction;
            value.caption.percent = 0;
        }
    }
}

void AnimationGraphLiveValues::ReadTransitions(const AnimationGraphLiveFrame& frame) noexcept {
    for (const AnimationGraphLiveFrame::Transition& transition : frame.transitions) {
        const uint32 node = plan_.FindTransition(transition.machine, transition.transition);
        if (node != AnimationGraphLivePlan::NoIndex) {
            next_[node].activity = {.kind = GraphNodeActivityKind::Running,
                                    .level = transition.level,
                                    .progress = transition.progress};
        }
    }
}

bool AnimationGraphLiveValues::Show() noexcept {
    bool isChanged = false;
    for (usize index = 0; index < next_.Size(); ++index) {
        Value& next = next_[index];
        const Value& shown = shown_[index];
        if (next.caption.kind != AnimationGraphLiveCaption::Kind::None) {
            next.activity.caption =
                next.caption == shown.caption ? shown.activity.caption : NextCaption();
        }

        isChanged = isChanged || !(next.activity == shown.activity);
    }

    Array<Value> before(Move(shown_));
    shown_ = Move(next_);
    next_ = Move(before);
    return isChanged;
}

uint32 AnimationGraphLiveValues::NextCaption() noexcept {
    ++lastCaption_;
    // 0은 글이 없다는 뜻이다.
    lastCaption_ = lastCaption_ == 0 ? 1 : lastCaption_;
    return lastCaption_;
}

GraphNodeActivity AnimationGraphLiveValues::Activity(Guid node) const noexcept {
    const uint32 found = shown_.IsEmpty() ? AnimationGraphLivePlan::NoIndex : plan_.Find(node);
    return found != AnimationGraphLivePlan::NoIndex ? shown_[found].activity : GraphNodeActivity{};
}

GraphWireActivity
AnimationGraphLiveValues::WireActivity(const nodegraph::GraphEdge& edge) const noexcept {
    using namespace animation_graph_live_values;
    uint32 node = shown_.IsEmpty() ? AnimationGraphLivePlan::NoIndex : plan_.Find(edge.fromNode);
    if (node == AnimationGraphLivePlan::NoIndex) {
        return {};
    }

    if (plan_.Nodes()[node].kind == NodeKind::Relay) {
        const AnimationGraphLivePlan::Source* const source = plan_.FindSource(node, edge.fromPin);
        node = source != nullptr ? source->node : AnimationGraphLivePlan::NoIndex;
    }

    if (node == AnimationGraphLivePlan::NoIndex || plan_.Nodes()[node].kind != NodeKind::Pose) {
        return {};
    }

    const GraphNodeActivity& activity = shown_[node].activity;
    switch (activity.kind) {
    case Kind::Running:
        return {.kind = GraphWireActivityKind::Weight, .level = activity.level, .history = {}};
    case Kind::Idle:
        return {.kind = GraphWireActivityKind::Idle, .level = 0.0f, .history = {}};
    default:
        return {};
    }
}

Result<Text> AnimationGraphLiveValues::Caption(Guid node) const noexcept {
    const uint32 found = shown_.IsEmpty() ? AnimationGraphLivePlan::NoIndex : plan_.Find(node);
    if (found == AnimationGraphLivePlan::NoIndex ||
        shown_[found].caption.kind == AnimationGraphLiveCaption::Kind::None) {
        return Result<Text>::Failure(ErrorCode::NotFound);
    }

    const AnimationGraphLiveCaption& caption = shown_[found].caption;
    return Result<Text>::Success(MakeAnimationGraphLiveCaption(
        caption, plan_.InputName(found, caption.input),
        caption.group != 0 ? names_.View(caption.group - 1) : StringView(), allocator_));
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
