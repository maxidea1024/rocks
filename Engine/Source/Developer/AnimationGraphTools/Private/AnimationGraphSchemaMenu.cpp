#include "AnimationAimOffsetNodes.h"

#include <AnimationGraph/AnimationNodeKeys.h>
#include <AnimationGraphTools/AnimationGraphCatalog.h>
#include <AnimationGraphTools/AnimationGraphSchema.h>
#include <NodeGraph/GraphMenu.h>
#include <NodeGraph/GraphOwnership.h>
#include <NodeGraph/GraphReadView.h>
#include <NodeGraphTools/GraphActions.h>

// 노드 종류가 아닌 메뉴 항목이다(Docs/Design/AnimationGraph 27.2.4절).
namespace rocks {

namespace animation_graph_schema_menu {

constexpr uint32 AimOffsetAction = 1;

} // namespace animation_graph_schema_menu

Result<void>
AnimationGraphSchema::CollectMenuActions(const nodegraph::GraphMenuQuery& query,
                                         nodegraph::GraphMenuSink& sink) const noexcept {
    const nodegraph::GraphReadView& view = *query.view;
    const nodegraph::Graph* const graph = view.FindGraph(query.graph);
    const nodegraph::Graph* const owner =
        graph != nullptr ? nodegraph::FindContextGraph(view.Document(), *graph) : nullptr;
    const nodegraph::RegisteredNodeType* const apply = view.Registry().FindNodeType(
        view.Document().domain, catalog_.FindName(AnimationApplyAdditiveNodeKey));
    if (owner == nullptr || apply == nullptr || !CanPlaceNode(*owner, apply->descriptor)) {
        return Result<void>::Success();
    }

    // Apply Additive를 이을 수 있는 핀에서만 보인다.
    nodegraph::GraphActionEntry entry;
    entry.nodeType = apply->descriptor.type;
    const auto blocked = nodegraph::CheckGraphAction(query, entry, scratch_);
    if (!blocked) {
        return Result<void>::Failure(blocked.Error());
    }

    if (blocked.Value() != nodegraph::GraphActionBlock::None) {
        return Result<void>::Success();
    }

    return sink.Add({.displayName = "Aim Offset",
                     .category = apply->descriptor.menu.category,
                     .keywords = "additive blend aim look mesh space",
                     .tooltip = "Applies a mesh space additive blend to a pose. Adds an Apply "
                                "Additive node and a Play Blend node.",
                     .action = animation_graph_schema_menu::AimOffsetAction});
}

Result<void>
AnimationGraphSchema::BuildMenuActionCommands(const nodegraph::GraphMenuQuery& query, uint32 action,
                                              nodegraph::GraphIdSource& ids,
                                              nodegraph::GraphCommandList& out) const noexcept {
    if (action != animation_graph_schema_menu::AimOffsetAction) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    auto made = BuildAnimationAimOffsetNodes(query, catalog_, {}, ids, scratch_, out);
    return made ? Result<void>::Success() : Result<void>::Failure(made.Error());
}

} // namespace rocks
