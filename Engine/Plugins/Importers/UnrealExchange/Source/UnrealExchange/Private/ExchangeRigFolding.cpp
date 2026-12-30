#include "ExchangeRigFolding.h"

#include <ContentHashing/ContentHasher.h>
#include <Core/Algorithms.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/GraphFold.h>
#include <NodeGraph/GraphIdSource.h>
#include <NodeGraph/GraphMutator.h>

#include "ExchangeContentGuid.h"
#include "ExchangeRigContext.h"
#include "ExchangeRigNodeTraits.h"

namespace rocks::exchange_detail {

namespace exchange_rig_folding {

// 접는 비용은 노드 수의 제곱이다. 이보다 큰 것은 펼친 채로 둔다.
constexpr usize MaxNodes = 8192;

// 접으면서 생기는 그래프와 노드의 id다. 같은 rig를 다시 임포트하면 같다.
class FoldIds final : public nodegraph::GraphIdSource {
public:
    FoldIds(StringView asset, StringView graph) noexcept : asset_(asset), graph_(graph) {
    }

    Result<Guid> Next() noexcept override {
        const char digit = static_cast<char>('a' + count_++);
        const StringView parts[] = {asset_, "graph:rig-fold", graph_, StringView(&digit, 1)};
        return Result<Guid>::Success(HashGuid<ContentHasher>(parts));
    }

private:
    StringView asset_;
    StringView graph_;
    uint32 count_ = 0;
};

} // namespace exchange_rig_folding

uint32 ExchangeRigFolding::DepthOf(uint32 graph) const noexcept {
    uint32 depth = 0;
    while (input_.source.Graphs()[graph].role == ExchangeRigGraphRole::Collapse) {
        graph = ParentOf(graph);
        ++depth;
    }

    return depth;
}

bool ExchangeRigFolding::HasEvent(uint32 graph) const noexcept {
    for (const ExchangeRigSourceNode& node : input_.source.NodesOf(input_.source.Graphs()[graph])) {
        if (IsExchangeRigEvent(node)) {
            return true;
        }
    }

    return false;
}

Result<void> ExchangeRigFolding::FindMembers() noexcept {
    for (usize graph = 0; graph < input_.source.Graphs().Size(); ++graph) {
        if (auto added = members_.TryPushBack(Array<Guid>(allocator_)); !added) {
            return added;
        }
    }

    for (uint32 node = 0; node < input_.draft.NodeCount(); ++node) {
        const uint32 graph = input_.source.Nodes()[input_.draft.OwnerOf(node)].graph;
        if (auto added = members_[graph].TryPushBack(input_.draft.IdOf(node)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<bool> ExchangeRigFolding::Run(nodegraph::GraphDocument& document,
                                     nodegraph::GraphDocumentLayout& layout,
                                     Span<Guid> places) noexcept {
    using namespace exchange_rig_folding;

    struct Item {
        uint32 graph = 0;
        uint32 depth = 0;
    };

    const Span<const ExchangeRigSourceGraph> graphs = input_.source.Graphs();
    Array<Item> items(allocator_);
    for (uint32 graph = 0; graph < graphs.Size(); ++graph) {
        if (graphs[graph].role != ExchangeRigGraphRole::Collapse ||
            graphs[graph].root == ExchangeRigNone) {
            continue;
        }

        if (auto added = items.TryPushBack(Item{graph, DepthOf(graph)}); !added) {
            return Result<bool>::Failure(added.Error());
        }
    }

    if (items.IsEmpty()) {
        return Result<bool>::Success(false);
    }

    // 안쪽부터다.
    algo::Sort(items.View(), [](const Item& left, const Item& right) noexcept {
        return left.depth != right.depth ? left.depth > right.depth : left.graph < right.graph;
    });

    nodegraph::RandomGraphIdSource unused;
    nodegraph::GraphMutator mutator(document, layout, input_.registry, unused);
    auto done = FindMembers();
    done = done ? mutator.Initialize() : Move(done);
    if (!done) {
        return Result<bool>::Failure(done.Error());
    }

    Array<Guid> folded(allocator_);
    if (auto sized = folded.TryResize(graphs.Size()); !sized) {
        return Result<bool>::Failure(sized.Error());
    }

    bool hasFolded = false;
    for (const Item& item : items) {
        const ExchangeRigSourceGraph& graph = graphs[item.graph];
        Array<Guid>& members = members_[item.graph];
        Array<Guid>& outer = members_[ParentOf(item.graph)];
        // 아직 접지 않은 바깥의 노드는 모두 뿌리의 그래프에 있다.
        const Guid place = places[graph.root];
        FoldIds ids(input_.asset, graph.path);
        nodegraph::GraphCommandList commands(allocator_);
        nodegraph::GraphCommandFailure why;
        auto built = members.IsEmpty() || members.Size() > MaxNodes || HasEvent(item.graph)
                         ? Result<void>::Failure(ErrorCode::Unsupported)
                         : nodegraph::BuildCollapseCommands(mutator.View(), &layout, place,
                                                            members.View(), ids, commands);
        if (built) {
            const auto applied = mutator.Execute(0, mutator.Revision(), commands, &why);
            built = applied ? Move(built) : Result<void>::Failure(applied.Error());
        }

        if (!built) {
            if (built.Error() == ErrorCode::OutOfMemory) {
                return Result<bool>::Failure(built.Error());
            }

            Log::Info(LogUnrealExchangeControlRig,
                      "Unreal Control Rig {Asset}: the collapsed graph {Graph} stays expanded "
                      "({Error} at the command {Command}: {Reason})",
                      input_.asset, graph.path, ErrorCodeName(built.Error()), why.command,
                      nodegraph::GraphCommandReasonName(why.reason));

            if (auto kept = outer.TryAppend(members.View()); !kept) {
                return Result<bool>::Failure(kept.Error());
            }

            continue;
        }

        // 만든 id의 차례는 하위 그래프, 접힌 노드다.
        FoldIds made(input_.asset, graph.path);
        folded[item.graph] = made.Next().Value();
        const Guid node = made.Next().Value();
        if (auto kept = outer.TryPushBack(node); !kept) {
            return Result<bool>::Failure(kept.Error());
        }

        const ExchangeRigSourceNode& owner = input_.source.Nodes()[graph.owner];
        for (nodegraph::GraphLayout& placed : layout.graphs) {
            if (placed.graph == folded[item.graph]) {
                if (auto named = placed.title.TryAssign(owner.name); !named) {
                    return Result<bool>::Failure(named.Error());
                }
            }

            for (nodegraph::NodeLayout& position : placed.nodes) {
                if (position.node == node) {
                    position.position = owner.position + input_.offsets[owner.graph];
                }
            }
        }

        hasFolded = true;
    }

    // 접지 못한 그래프의 노드는 담은 그래프에 있다. 바깥부터 정한다.
    for (usize left = items.Size(); left > 0; --left) {
        const uint32 graph = items[left - 1].graph;
        places[graph] = folded[graph] != Guid{} ? folded[graph] : places[ParentOf(graph)];
    }

    return Result<bool>::Success(bool(hasFolded));
}

} // namespace rocks::exchange_detail
