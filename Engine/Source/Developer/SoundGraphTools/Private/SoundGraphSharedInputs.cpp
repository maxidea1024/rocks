#include "SoundGraphSharedInputs.h"

#include "SoundGraphMemberNames.h"

#include <Core/Algorithms.h>
#include <Core/Containers/Array.h>
#include <Core/Move.h>
#include <NodeGraph/GraphClone.h>
#include <SoundGraphTools/SoundDocumentNodeType.h>

namespace rocks::soundgraph {

namespace {

const SharedInput* FindRemoved(const Array<SharedInput>& shared, Guid node) noexcept {
    for (const SharedInput& each : shared) {
        if (each.removed == node) {
            return &each;
        }
    }

    return nullptr;
}

} // namespace

Result<bool> MergeSharedInputs(const nodegraph::Graph& graph, bool flat,
                               const SoundGraphCatalog& catalog, Allocator& allocator,
                               nodegraph::Graph& merged,
                               Array<SharedInput>* sharedInputs) noexcept {
    if (sharedInputs != nullptr) {
        sharedInputs->Clear();
    }

    // 평탄화한 그래프는 id 순이 아니다. 가장 작은 id가 남도록 정렬해 본다.
    Array<const nodegraph::GraphNode*> inputs(allocator);
    for (const nodegraph::GraphNode& node : graph.nodes) {
        const SoundDocumentNodeType* type = catalog.Find(node.type);
        if (type == nullptr || type->role != SoundDocumentRole::Input) {
            continue;
        }

        if (!inputs.TryPushBack(&node)) {
            return Result<bool>::Failure(ErrorCode::OutOfMemory);
        }
    }

    algo::Sort(inputs.View(),
               [](const nodegraph::GraphNode* left, const nodegraph::GraphNode* right) noexcept {
                   return GuidLess(left->id, right->id);
               });
    Array<SharedInput> shared(allocator);
    for (usize index = 1; index < inputs.Size(); ++index) {
        const nodegraph::GraphNode& node = *inputs[index];
        const SoundDocumentNodeType& type = *catalog.Find(node.type);
        // 남는 노드는 앞의 같은 노드 가운데 첫째다.
        const nodegraph::GraphNode* same = nullptr;
        for (usize earlier = 0; earlier < index && same == nullptr; ++earlier) {
            const nodegraph::GraphNode& other = *inputs[earlier];
            same =
                IsSameSoundMember(other, *catalog.Find(other.type), node, type) ? &other : nullptr;
        }

        if (same == nullptr) {
            continue;
        }

        // 이름이 없거나 읽을 수 없는 입력은 저마다 진단하도록 둔다.
        auto name = ReadSoundMemberName(node, type, allocator);
        if (!name && name.Error() == ErrorCode::OutOfMemory) {
            return Result<bool>::Failure(name.Error());
        }

        if (!name || name.Value().IsEmpty()) {
            continue;
        }

        if (!shared.TryPushBack(SharedInput{node.id, same->id})) {
            return Result<bool>::Failure(ErrorCode::OutOfMemory);
        }
    }

    if (shared.IsEmpty()) {
        return Result<bool>::Success(flat);
    }

    if (!flat) {
        if (auto cloned = nodegraph::CloneGraph(graph, merged); !cloned) {
            return Result<bool>::Failure(cloned.Error());
        }
    }

    for (nodegraph::GraphEdge& edge : merged.edges) {
        if (const SharedInput* removed = FindRemoved(shared, edge.fromNode)) {
            edge.fromNode = removed->kept;
        }
    }

    Array<nodegraph::GraphNode> kept(merged.nodes.GetAllocator());
    if (!kept.TryReserve(merged.nodes.Size() - shared.Size())) {
        return Result<bool>::Failure(ErrorCode::OutOfMemory);
    }

    for (nodegraph::GraphNode& node : merged.nodes) {
        if (FindRemoved(shared, node.id) == nullptr) {
            (void)kept.TryPushBack(Move(node));
        }
    }

    merged.nodes = Move(kept);
    if (sharedInputs != nullptr) {
        if (auto appended = sharedInputs->TryAppend(shared.View()); !appended) {
            return Result<bool>::Failure(appended.Error());
        }
    }

    return Result<bool>::Success(true);
}

} // namespace rocks::soundgraph
