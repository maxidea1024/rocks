#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphPresenter.h"

#include "../EditorAnimationLog.h"
#include "AnimationGraphNodeIcons.h"

#include <AnimationGraph/AnimationNodeRegistry.h>
#include <AnimationGraph/Nodes/AnimationStateTransitionProperties.h>
#include <AnimationGraphTools/AnimationGraphCatalog.h>
#include <AnimationGraphTools/AnimationStateAlias.h>
#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <NodeGraph/NodePropertyReader.h>

namespace rocks::editor {

bool AnimationGraphPresenter::Update(const nodegraph::GraphReadView& view, Guid graph) noexcept {
    graph_ = graph;
    if (auto read = ReadTransitions(view); !read) {
        // 다음에 바뀔 때 다시 읽는다. 읽지 못한 전이는 보통 화살표로 보인다.
        Log::Warning(LogEditorAnimation,
                     "The transitions of the animation graph {Graph} could not be read ({Error})",
                     graph, ErrorCodeName(read.Error()));
    }

    const auto same = [this]() noexcept {
        if (scratch_.Size() != transitions_.Size()) {
            return false;
        }

        for (usize index = 0; index < scratch_.Size(); ++index) {
            if (!(scratch_[index] == transitions_[index])) {
                return false;
            }
        }

        return true;
    };
    if (same()) {
        return false;
    }

    Array<Transition> old = Move(transitions_);
    transitions_ = Move(scratch_);
    scratch_ = Move(old);
    return true;
}

void AnimationGraphPresenter::Present(const GraphPinPresentationQuery& query,
                                      GraphPinPresentation& out) const noexcept {
    (void)query;
    (void)out;
}

void AnimationGraphPresenter::PresentNode(const nodegraph::GraphReadView& view,
                                          const nodegraph::GraphNode& node,
                                          GraphNodePresentation& out) const noexcept {
    (void)view;
    const Transition* const transition = FindTransition(node.id);
    if (transition == nullptr) {
        return;
    }

    out.translucent = transition->disabled;
    out.order = transition->priority;
    // 앞의 것이 이긴다.
    if (transition->mode == static_cast<int64>(AnimationTransitionMode::Custom)) {
        out.badge = icons::AnimationTransitionGraphBadge;
    } else if (transition->automatic) {
        out.badge = icons::AnimationTransitionAutomaticBadge;
    } else if (transition->mode == static_cast<int64>(AnimationTransitionMode::Inertial)) {
        out.icon = icons::AnimationTransitionInertial;
    }
}

Result<void> AnimationGraphPresenter::CollectRelatedNodes(const nodegraph::GraphReadView& view,
                                                          const nodegraph::GraphNode& node,
                                                          Array<Guid>& out) const noexcept {
    const AnimationNodeType* const type = catalog_.Find(node.type);
    if (type == nullptr || type->kind != AnimationNodeKind::StateAlias) {
        return Result<void>::Success();
    }

    auto collected = CollectAliasedAnimationStates(view, catalog_, graph_, node, out);
    // 읽을 수 없는 속성은 컴파일이 알린다.
    return collected || collected.Error() == ErrorCode::OutOfMemory ? Move(collected)
                                                                    : Result<void>::Success();
}

Result<void>
AnimationGraphPresenter::ReadTransitions(const nodegraph::GraphReadView& view) noexcept {
    scratch_.Clear();
    const nodegraph::Graph* const graph = view.FindGraph(graph_);
    if (graph == nullptr) {
        return Result<void>::Success();
    }

    for (const nodegraph::GraphNode& node : graph->nodes) {
        const AnimationNodeType* const type = catalog_.Find(node.type);
        if (type == nullptr || type->kind != AnimationNodeKind::StateTransition) {
            continue;
        }

        const auto transition = ReadTransition(node);
        if (!transition) {
            if (transition.Error() == ErrorCode::OutOfMemory) {
                return Result<void>::Failure(transition.Error());
            }

            continue;
        }

        if (auto added = scratch_.TryPushBack(transition.Value()); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<AnimationGraphPresenter::Transition>
AnimationGraphPresenter::ReadTransition(const nodegraph::GraphNode& node) const noexcept {
    using Read = Result<Transition>;
    const AnimationStateTransitionProperties defaults;
    auto reader = OpenAnimationNodeProperties(
        *catalog_.Find(node.type), node.properties.bytes.View(), transitions_.GetAllocator());
    if (!reader) {
        return Read::Failure(reader.Error());
    }

    const auto priority = reader.Value().ReadInteger("priority", defaults.priority);
    const auto mode = reader.Value().ReadInteger("mode", static_cast<int64>(defaults.mode));
    const auto automatic = reader.Value().ReadBool("automatic", defaults.automatic);
    const auto disabled = reader.Value().ReadBool("disabled", defaults.disabled);
    if (!priority || !mode) {
        return Read::Failure(!priority ? priority.Error() : mode.Error());
    }

    if (!automatic || !disabled) {
        return Read::Failure(!automatic ? automatic.Error() : disabled.Error());
    }

    return Read::Success(Transition{.node = node.id,
                                    .priority = priority.Value(),
                                    .mode = mode.Value(),
                                    .automatic = automatic.Value(),
                                    .disabled = disabled.Value()});
}

const AnimationGraphPresenter::Transition*
AnimationGraphPresenter::FindTransition(Guid node) const noexcept {
    const auto before = [](const Transition& transition, const Guid& id) noexcept {
        return GuidLess(transition.node, id);
    };
    const usize at = algo::LowerBound(transitions_.View(), node, before);
    return at < transitions_.Size() && transitions_[at].node == node ? &transitions_[at] : nullptr;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
