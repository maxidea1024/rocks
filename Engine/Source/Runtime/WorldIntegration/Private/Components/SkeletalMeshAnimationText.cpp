#include "SkeletalMeshAnimationText.h"

#include "SkeletalMeshAnimationCompositions.h"
#include "SkeletalMeshGraphPlayback.h"
#include "SkeletalMeshPostProcess.h"

#include <Animation/AnimationClip.generated.h>
#include <AnimationGraph/AnimationGraph.generated.h>
#include <AnimationGraph/AnimationGraphBinding.h>
#include <AnimationGraph/AnimationGraphData.h>
#include <AnimationGraph/AnimationGraphInstance.h>
#include <AnimationGraph/AnimationGraphProgram.h>
#include <AnimationGraph/AnimationPathName.h>
#include <AnimationGraph/AnimationPathTarget.h>
#include <AnimationRuntime/CurveSet.h>
#include <AssetRuntime/AssetManager.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/String.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <World/Component.generated.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <WorldIntegration/Components/AnimationMode.generated.h>
#include <WorldIntegration/Components/KinematicBonesUpdateToPhysics.generated.h>
#include <WorldIntegration/Components/MeshComponent.generated.h>
#include <WorldIntegration/Components/PhysicsTransformUpdateMode.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>
#include <WorldIntegration/Components/SkinCacheUsage.generated.h>
#include <WorldIntegration/Components/SkinnedMeshComponent.generated.h>
#include <WorldIntegration/Components/VisibilityBasedPoseTick.generated.h>

namespace rocks {

namespace skeletal_mesh_animation_text {

constexpr usize IndentWidth = 2;
// 이보다 깊은 노드는 더 들여 쓰지 않는다.
constexpr uint32 MaxIndentDepth = 32;

// 0–1의 비율을 백분율로 바꾼다.
constexpr float Percent(float share) noexcept {
    constexpr float Whole = 100.0f;
    return share * Whole;
}

// program이 읽는 kind의 에셋 가운데 index번째다. 재생 자료의 배열과 순서가 같다.
AssetId FindReference(const AnimationGraphProgram& program, AnimationReferenceKind kind,
                      uint32 index) noexcept {
    uint32 seen = 0;
    for (const AnimationReference& reference : program.References()) {
        if (reference.kind == kind && seen++ == index) {
            return AssetId{reference.asset};
        }
    }

    return AssetId{};
}

void AppendValue(StringBuilderBase& out, NamePool& names, AnimationValueType type,
                 const AnimationGraphValue& value) noexcept {
    switch (type) {
    case AnimationValueType::Bool:
        out.Append(value.boolValue ? "true" : "false");
        break;
    case AnimationValueType::Int:
        out.AppendFormat("{}", value.intValue);
        break;
    case AnimationValueType::Float:
        out.AppendFormat("{:.2f}", value.x);
        break;
    case AnimationValueType::Vec2:
        out.AppendFormat("({:.2f}, {:.2f})", value.x, value.y);
        break;
    case AnimationValueType::Vec3:
        out.AppendFormat("({:.2f}, {:.2f}, {:.2f})", value.x, value.y, value.z);
        break;
    case AnimationValueType::Name: {
        const auto text = names.Acquire(value.name);
        out.Append(text ? text.Value().View() : StringView("?"));
        break;
    }
    }
}

// "[a, b]"를 하나씩 쓴다. 하나도 없으면 아무것도 쓰지 않는다.
class Marks {
public:
    explicit Marks(StringBuilderBase& out) noexcept : out_(out) {
    }

    // 다음 글을 쓸 자리를 연다.
    StringBuilderBase& Next() noexcept {
        out_.Append(isOpen_ ? ", " : " [");
        isOpen_ = true;
        return out_;
    }

    void Close() noexcept {
        if (isOpen_) {
            out_.Append("]");
        }
    }

private:
    StringBuilderBase& out_;
    bool isOpen_ = false;
};

} // namespace skeletal_mesh_animation_text

// --- 공용 ---

void SkeletalMeshAnimationText::AppendAsset(AssetId asset) noexcept {
    if (assets_ != nullptr) {
        if (const auto path = assets_->PathOf(asset); path && !path.Value().IsEmpty()) {
            out_.Append(path.Value());
            return;
        }
    }

    out_.AppendFormat("{}", asset);
}

void SkeletalMeshAnimationText::AppendName(NamePool* names, Name name) noexcept {
    if (names != nullptr) {
        if (const auto text = names->Acquire(name); text) {
            out_.Append(text.Value().View());
            return;
        }
    }

    out_.Append("?");
}

const AnimationGraphProgram& SkeletalMeshAnimationText::ProgramOf(uint32 graph) const noexcept {
    return *trace_.graphs[graph].binding->Data().program;
}

uint32 SkeletalMeshAnimationText::FindCalled(uint32 graph, uint32 node) const noexcept {
    // 불린 그래프는 부른 그래프보다 뒤에 있다.
    for (uint32 index = graph + 1; index < trace_.graphs.Size(); ++index) {
        if (trace_.graphs[index].caller == graph && trace_.graphs[index].callerNode == node) {
            return index;
        }
    }

    return NoTracedAnimationGraph;
}

// --- 그래프 ---

Result<void>
SkeletalMeshAnimationText::AppendGraph(const GraphHeading& heading,
                                       const SkeletalMeshGraphPlayback* playback,
                                       Span<const AnimationGraphParameterValue> initial,
                                       const SkeletalMeshAnimationDescription& parts) noexcept {
    const bool isPlaying = playback != nullptr && playback->IsPlaying();
    trace_.Clear();
    if (isPlaying) {
        if (auto collected = playback->Instance().CollectTrace(trace_); !collected) {
            return collected;
        }
    }

    StringView status = heading.isLoading ? "loading" : "not playing";
    if (isPlaying) {
        status = trace_.updateFailed ? "update failed" : "playing";
    }

    out_.AppendFormat("{}: ", heading.title);
    AppendAsset(heading.asset);
    out_.AppendFormat(" ({})\n",
                      isPlaying && heading.isSkipped ? StringView("skipped at this LOD") : status);
    if (heading.isSkipped || playback == nullptr) {
        return out_.Status();
    }

    if (parts.states) {
        if (auto wrote = AppendParameters(*playback, initial, heading.root); !wrote) {
            return wrote;
        }

        AppendLayers(*playback);
        AppendMachines();
    }

    if (parts.playbacks) {
        AppendPlaybacks();
    }

    return parts.nodes ? AppendNodes() : out_.Status();
}

Result<void>
SkeletalMeshAnimationText::AppendParameters(const SkeletalMeshGraphPlayback& playback,
                                            Span<const AnimationGraphParameterValue> initial,
                                            StringView root) noexcept {
    bool isFirst = true;
    for (uint32 graph = 0; graph < trace_.graphs.Size(); ++graph) {
        if (auto wrote = AppendDeclared(playback, initial, ProgramOf(graph),
                                        trace_.graphs[graph].path, isFirst);
            !wrote) {
            return wrote;
        }
    }

    if (playback.IsPlaying() || !playback.Data()) {
        return out_.Status();
    }

    // 아직 재생하지 않으면 로드한 그래프가 선언한 것만 안다.
    const AnimationGraphProgram& program = *playback.Data()->program;
    Name path;
    if (!root.IsEmpty()) {
        auto interned = program.Names().TryIntern(root);
        if (!interned) {
            return Result<void>::Failure(interned.Error());
        }

        path = interned.Value();
    }

    return AppendDeclared(playback, initial, program, path, isFirst);
}

Result<void> SkeletalMeshAnimationText::AppendDeclared(
    const SkeletalMeshGraphPlayback& playback, Span<const AnimationGraphParameterValue> initial,
    const AnimationGraphProgram& program, Name path, bool& isFirst) noexcept {
    NamePool& names = program.Names();
    for (const AnimationProgramParameter& parameter : program.Parameters()) {
        auto name = JoinAnimationPath(names, allocator_, path, parameter.name);
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        out_.Append(isFirst ? "Parameters:\n  " : "  ");
        isFirst = false;
        AppendName(&names, name.Value());
        out_.Append(":");
        if (const auto value = playback.FindParameter(name.Value(), parameter.type, initial)) {
            out_.Append(" ");
            skeletal_mesh_animation_text::AppendValue(out_, names, parameter.type, *value);
        }

        if (playback.IsPlaying()) {
            const auto running = playback.Instance().Parameter(name.Value(), parameter.type);
            out_.Append(running && running.Value().isGivenByCaller ? " (given)" : "");
        }

        out_.Append("\n");
    }

    return out_.Status();
}

void SkeletalMeshAnimationText::AppendLayers(const SkeletalMeshGraphPlayback& playback) noexcept {
    bool isFirst = true;
    for (const AnimationTracedGraph& graph : trace_.graphs) {
        if (graph.caller == NoTracedAnimationGraph) {
            continue;
        }

        const AnimationGraphProgram& caller = ProgramOf(graph.caller);
        if (!caller.Calls()[caller.Poses()[graph.callerNode].boundary].settings->isLayer) {
            continue;
        }

        out_.Append(isFirst ? "Layers:\n  " : "  ");
        isFirst = false;
        AppendName(&caller.Names(), graph.path);
        out_.Append(": ");
        AppendAsset(graph.binding->Data().asset);
        if (graph.next != nullptr) {
            out_.Append(" (next ");
            AppendAsset(graph.next->Data().asset);
            out_.Append(")");
        }

        if (playback.IsLayerPending(graph.path)) {
            const AssetId chosen = playback.ChosenLayer(graph.path);
            if (chosen.IsNull()) {
                out_.Append(" (resetting)");
            } else {
                out_.Append(" (loading ");
                AppendAsset(chosen);
                out_.Append(")");
            }
        }

        out_.Append("\n");
    }
}

void SkeletalMeshAnimationText::AppendMachines() noexcept {
    using skeletal_mesh_animation_text::Percent;
    out_.Append(trace_.machines.IsEmpty() ? "" : "State machines:\n");
    // 상태는 상태 기계의 순서로 모여 있다.
    usize state = 0;
    for (uint32 index = 0; index < trace_.machines.Size(); ++index) {
        const AnimationTracedMachine& machine = trace_.machines[index];
        NamePool& names = ProgramOf(trace_.nodes[machine.node].graph).Names();
        out_.Append("  ");
        AppendName(&names, machine.path);
        out_.Append(": ");
        if (machine.state.IsNone()) {
            out_.Append("(junction)");
        } else {
            AppendName(&names, machine.state);
        }

        out_.AppendFormat(" {:.2f}s", machine.seconds);
        skeletal_mesh_animation_text::Marks marks(out_);
        for (; state < trace_.states.Size() && trace_.states[state].machine == index; ++state) {
            (void)marks.Next();
            AppendName(&names, trace_.states[state].name);
            out_.AppendFormat(" {:.0f}%", Percent(trace_.states[state].weight));
        }

        marks.Close();
        out_.Append("\n");
    }
}

void SkeletalMeshAnimationText::AppendPlaybacks() noexcept {
    using skeletal_mesh_animation_text::Percent;
    out_.Append(trace_.playbacks.IsEmpty() ? "" : "Playbacks:\n");
    for (const AnimationTracedPlayback& playback : trace_.playbacks) {
        const AnimationGraphProgram& program = ProgramOf(trace_.nodes[playback.node].graph);
        const bool isBlend = playback.kind == AnimationReferenceKind::Blend;
        out_.Append(isBlend ? "  Blend " : "  Clip ");
        AppendAsset(
            skeletal_mesh_animation_text::FindReference(program, playback.kind, playback.asset));
        out_.AppendFormat(" {:.0f}%", Percent(playback.weight));
        if (isBlend) {
            out_.AppendFormat(" at {:.2f}", playback.position);
        } else {
            out_.AppendFormat(" {:.2f}/{:.2f}s", playback.position, playback.length);
        }

        skeletal_mesh_animation_text::Marks marks(out_);
        if (!playback.syncGroup.IsNone()) {
            (void)marks.Next();
            AppendName(&program.Names(), playback.syncGroup);
            if (playback.leadsSync) {
                marks.Next().Append("leader");
            }

            if (playback.usesMarkers) {
                marks.Next().Append("markers");
            }
        }

        marks.Close();
        out_.Append("\n");
    }
}

// --- 노드 ---

Result<void> SkeletalMeshAnimationText::AppendNodes() noexcept {
    using namespace skeletal_mesh_animation_text;
    if (trace_.nodes.IsEmpty()) {
        return out_.Status();
    }

    Array<bool> shown(allocator_);
    Array<PendingNode> pending(allocator_);
    if (auto resized = shown.TryResize(trace_.nodes.Size()); !resized) {
        return resized;
    }

    for (bool& isShown : shown) {
        isShown = false;
    }

    // 주 그래프의 출력에서 시작한다.
    if (auto added = pending.TryPushBack(PendingNode{0, 0, 1}); !added) {
        return added;
    }

    out_.Append("Nodes:\n");
    // Try 함수는 앞의 실패를 보지 않는다. 잃은 글 뒤에 이어 쓰지 않게 한다.
    while (!pending.IsEmpty() && out_.Status()) {
        const PendingNode next = pending.Last();
        (void)pending.TryPopBack();
        const AnimationTracedNode* const traced = trace_.FindNode(next.graph, next.node);
        if (traced == nullptr) {
            continue;
        }

        if (auto indented =
                out_.TryAppendRepeated(' ', math::Min(next.depth, MaxIndentDepth) * IndentWidth);
            !indented) {
            return indented;
        }

        AppendNodeLabel(*traced);
        out_.AppendFormat(" {:.0f}%", Percent(traced->weight));
        bool& isShown = shown[static_cast<usize>(traced - trace_.nodes.Data())];
        if (isShown) {
            out_.Append(" (above)\n");
            continue;
        }

        isShown = true;
        out_.Append("\n");
        if (auto pushed = PushInputs(*traced, next.depth + 1, pending); !pushed) {
            return pushed;
        }
    }

    return out_.Status();
}

Result<void> SkeletalMeshAnimationText::PushInputs(const AnimationTracedNode& traced, uint32 depth,
                                                   Array<PendingNode>& pending) const noexcept {
    const AnimationPoseNode& pose = ProgramOf(traced.graph).Poses()[traced.node];
    if (pose.kind == AnimationNodeKind::CallGraph) {
        const uint32 called = FindCalled(traced.graph, traced.node);
        return called == NoTracedAnimationGraph
                   ? Result<void>::Success()
                   : pending.TryPushBack(PendingNode{called, 0, depth});
    }

    if (traced.callerInput != NoTracedCallerInput) {
        return pending.TryPushBack(
            PendingNode{trace_.graphs[traced.graph].caller, traced.callerInput, depth});
    }

    for (usize index = pose.poses.Size(); index-- > 0;) {
        if (auto added = pending.TryPushBack(PendingNode{traced.graph, pose.poses[index], depth});
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

void SkeletalMeshAnimationText::AppendNodeLabel(const AnimationTracedNode& traced) noexcept {
    const AnimationGraphProgram& program = ProgramOf(traced.graph);
    const AnimationPoseNode& pose = program.Poses()[traced.node];
    out_.Append(program.NodeTypes()[pose.nodeType].type.displayName);
    Name name;
    if (pose.kind == AnimationNodeKind::CallGraph) {
        name = program.Calls()[pose.boundary].settings->name;
    } else if (pose.kind == AnimationNodeKind::InputPose) {
        name = program.InputPoses()[pose.boundary].name;
    } else if (pose.kind == AnimationNodeKind::StateMachine) {
        for (const AnimationMachineNode& machine : program.Machines()) {
            if (machine.pose == traced.node) {
                name = machine.name;
            }
        }
    }

    if (!name.IsNone()) {
        out_.Append(" \"");
        AppendName(&program.Names(), name);
        out_.Append("\"");
    }
}

// --- 컴포지션과 커브 ---

Result<void> SkeletalMeshAnimationText::AppendCompositions(
    const SkeletalMeshAnimationCompositions& compositions) noexcept {
    using skeletal_mesh_animation_text::Percent;
    Array<AnimationCompositionHandle> handles(allocator_);
    if (auto collected = compositions.CollectHandles(handles); !collected) {
        return collected;
    }

    out_.Append(handles.IsEmpty() ? "" : "Compositions:\n");
    for (const AnimationCompositionHandle handle : handles) {
        const auto status = compositions.Find(handle);
        if (!status) {
            continue;
        }

        out_.Append("  ");
        AppendAsset(status->asset);
        if (status->loading) {
            out_.Append(" (loading)\n");
            continue;
        }

        if (!status->section.IsNone()) {
            out_.Append(" ");
            AppendName(names_, status->section);
        }

        out_.AppendFormat(" {:.2f}s {:.0f}%", status->position, Percent(status->weight));
        skeletal_mesh_animation_text::Marks marks(out_);
        if (status->paused) {
            marks.Next().Append("paused");
        }

        if (status->phase != AnimationCompositionBlendPhase::In) {
            marks.Next().Append("blending out");
        }

        if (status->reachedEnd) {
            marks.Next().Append("at end");
        }

        marks.Close();
        out_.Append("\n");
    }

    return out_.Status();
}

void SkeletalMeshAnimationText::AppendCurves(const CurveSet& curves) noexcept {
    out_.Append(curves.Size() == 0 ? "" : "Curves:\n");
    for (const CurveValue& curve : curves.Values()) {
        out_.Append("  ");
        AppendName(names_, curve.name);
        out_.AppendFormat(": {:.2f}\n", curve.value);
    }
}

// --- 컴포넌트 ---

void SkeletalMeshComponent::DescribeSingleAnimation(SkeletalMeshAnimationText& text,
                                                    StringBuilderBase& out) const noexcept {
    // 재생을 시작하기 전에는 재생할 것을 쓴다.
    const AssetId asset = singleNodeActive_ ? currentClip_.asset : animationToPlay_.asset;
    out.Append("Single animation: ");
    if (asset.IsNull()) {
        out.Append("none\n");
        return;
    }

    text.AppendAsset(asset);
    const Optional<float> length = AnimationLength();
    if (IsClipLoadPending()) {
        out.Append(" (loading)\n");
    } else if (!singleNodeActive_ || !hasClipBinding_ || !length) {
        out.Append(" (not playing)\n");
    } else if (LoadedAnimationBlend() != nullptr) {
        out.AppendFormat(" at {:.2f}\n", clipTime_);
    } else {
        out.AppendFormat(" {:.2f}/{:.2f}s\n", clipTime_, *length);
    }
}

Result<void> SkeletalMeshComponent::DescribePostProcess(
    SkeletalMeshAnimationText& text, const SkeletalMeshAnimationDescription& parts) const noexcept {
    const Optional<AssetId> chosen = ChosenPostProcessGraph();
    if (!AllowsPostProcess() || !chosen || chosen->IsNull()) {
        return Result<void>::Success();
    }

    SkeletalMeshAnimationText::GraphHeading heading;
    heading.title = "Post process graph";
    heading.asset = *chosen;
    heading.root = AnimationPostProcessPathName;
    heading.isLoading = IsPostProcessLoadPending();
    heading.isSkipped = IsPostProcessPlaying() && !AllowsPostProcessLod();
    return text.AppendGraph(heading, postProcess_ ? &postProcess_->playback : nullptr,
                            initialParameters_.View(), parts);
}

Result<void> SkeletalMeshComponent::DescribeAnimation(
    StringBuilderBase& out, const SkeletalMeshAnimationDescription& parts) const noexcept {
    if (const ObjectHandle leader = LeaderPoseComponent(); !leader.IsNull()) {
        out.Append("Follows: ");
        // 처리기 안에서 부르면 leader가 이미 사라졌을 수 있다.
        World* const world = HasWorld() ? &GetWorld() : nullptr;
        String path(clipLocal_.GetAllocator());
        if (world != nullptr) {
            const auto found = world->Objects().GetObjectPath(world->Access(), leader, path);
            if (!found && found.Error() == ErrorCode::OutOfMemory) {
                return Result<void>::Failure(found.Error());
            }
        }

        if (path.IsEmpty()) {
            out.AppendFormat("component #{}", leader.slot);
        } else {
            out.Append(path.View());
        }

        out.Append("\n");
        return out.Status();
    }

    const auto* const loader =
        HasWorld() ? GetWorld().GetSubsystem<ComponentAssetLoader>() : nullptr;
    SkeletalMeshAnimationText text(out, AnimationNames(),
                                   loader != nullptr ? loader->Manager() : nullptr,
                                   clipLocal_.GetAllocator());
    if (animationMode_ == rocks::AnimationMode::AnimationSingleNode) {
        DescribeSingleAnimation(text, out);
    } else if (animationMode_ == rocks::AnimationMode::AnimationCustomMode) {
        out.Append("Custom\n");
    } else if (animationGraph_.IsNull()) {
        out.Append("Animation graph: none\n");
    } else {
        SkeletalMeshAnimationText::GraphHeading heading;
        heading.title = "Animation graph";
        heading.asset = animationGraph_.asset;
        // 자료를 놓은 동안에도 고른 레이어는 기억하므로, 쥐고 있을 때만 본다.
        heading.isLoading =
            IsAnimationGraphLoadPending() || (holdsGraph_ && HasPendingAnimationLayers());
        if (auto wrote =
                text.AppendGraph(heading, graphPlayback_.Get(), initialParameters_.View(), parts);
            !wrote) {
            return wrote;
        }
    }

    if (parts.compositions && animationCompositions_) {
        if (auto wrote = text.AppendCompositions(*animationCompositions_); !wrote) {
            return wrote;
        }
    }

    if (auto wrote = DescribePostProcess(text, parts); !wrote) {
        return wrote;
    }

    if (parts.curves) {
        text.AppendCurves(clipCurves_);
    }

    return out.Status();
}

} // namespace rocks
