#include "MaterialUnusedNodes.h"

#include "../Functions/MaterialFunctionOutputs.h"
#include "MaterialUsedNodes.h"

#include <Core/Text/NamePool.h>
#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/GraphReadView.h>
#include <NodeGraph/NodeTypeRegistry.h>

// 결과에 쓰이지 않는 노드 찾기다(Docs/Design/MaterialEditor 13.3절 MED62, 14.3절 MED88).
namespace rocks::editor {

namespace {

// 문서에 types 가운데 하나인 노드가 있는지다.
bool HasNodeOf(const nodegraph::GraphReadView& view, Span<const StringView> types) noexcept {
    for (const StringView& type : types) {
        // 등록되지 않은 이름의 노드는 없다.
        const auto name = view.Registry().Names().TryFind(type);
        if (!name) {
            continue;
        }

        for (const nodegraph::Graph& graph : view.Document().graphs) {
            for (const nodegraph::GraphNode& node : graph.nodes) {
                if (node.type == name.Value()) {
                    return true;
                }
            }
        }
    }

    return false;
}

// 조건이 스위치의 한쪽을 고르는지다.
bool ChoosesASide(const nodegraph::GraphReadView& view,
                  const MaterialGraphChoice& choice) noexcept {
    return choice.quality != material::MaterialQualityLevel::None ||
           choice.tier != MaterialPreviewTier::All ||
           (choice.followsStaticSwitches && HasNodeOf(view, MaterialStaticSwitchTypeNames()));
}

} // namespace

bool HasMaterialGraphResult(const nodegraph::GraphReadView& view) noexcept {
    return HasNodeOf(view, MaterialResultTypeNames());
}

Result<usize> BuildMaterialCleanUp(const nodegraph::GraphReadView& view,
                                   const material::MaterialNodeCatalog& catalog,
                                   Allocator& allocator,
                                   nodegraph::GraphCommandList& out) noexcept {
    using Out = Result<usize>;
    if (!HasMaterialGraphResult(view)) {
        return Out::Success(0);
    }

    MaterialUsedNodes used(view, catalog, allocator);
    if (auto walked = used.Walk(); !walked) {
        return Out::Failure(walked.Error());
    }

    const Array<nodegraph::Graph>& graphs = view.Document().graphs;
    // 함수의 입력은 부르는 쪽의 핀이다. 쓰이지 않아도 남긴다.
    for (usize graph = 0; graph < graphs.Size(); ++graph) {
        for (usize node = 0; node < graphs[graph].nodes.Size(); ++node) {
            if (IsMaterialFunctionInput(view.Registry().Names(), graphs[graph].nodes[node].type)) {
                used.Keep({graph, node});
            }
        }
    }

    usize removed = 0;
    Array<Guid> doomed(allocator);
    for (usize graph = 0; graph < graphs.Size(); ++graph) {
        // 접은 노드가 지워지면 그 안도 함께 지워진다.
        if (used.IsInner(graph)) {
            const Optional<MaterialNodeIndex> owner = used.OwnerOf(graph);
            if (!owner || used.UseOf(*owner) == MaterialNodeUse::Unused) {
                continue;
            }
        }

        doomed.Clear();
        for (usize node = 0; node < graphs[graph].nodes.Size(); ++node) {
            const nodegraph::GraphNode& candidate = graphs[graph].nodes[node];
            if (used.UseOf({graph, node}) != MaterialNodeUse::Unused ||
                view.Registry().IsBoundary(candidate.type)) {
                continue;
            }

            if (auto pushed = doomed.TryPushBack(candidate.id); !pushed) {
                return Out::Failure(pushed.Error());
            }
        }

        if (doomed.IsEmpty()) {
            continue;
        }

        if (auto added = out.RemoveNodes(graphs[graph].id, doomed.View()); !added) {
            return Out::Failure(added.Error());
        }

        removed += doomed.Size();
    }

    return Out::Success(removed);
}

Result<void> CollectUnusedMaterialNodes(const nodegraph::GraphReadView& view,
                                        const material::MaterialNodeCatalog& catalog,
                                        const MaterialGraphChoice& choice, Allocator& allocator,
                                        Array<Guid>& out) noexcept {
    out.Clear();
    if (!ChoosesASide(view, choice) || !HasMaterialGraphResult(view)) {
        return Result<void>::Success();
    }

    MaterialUsedNodes used(view, catalog, allocator);
    if (auto walked = used.Walk(choice); !walked) {
        return walked;
    }

    const Array<nodegraph::Graph>& graphs = view.Document().graphs;
    for (usize graph = 0; graph < graphs.Size(); ++graph) {
        for (usize node = 0; node < graphs[graph].nodes.Size(); ++node) {
            if (used.UseOf({graph, node}) != MaterialNodeUse::Unused) {
                continue;
            }

            if (auto pushed = out.TryPushBack(graphs[graph].nodes[node].id); !pushed) {
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor
