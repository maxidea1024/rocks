#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphPoseWatchNames.h"

#include "AnimationGraphPoseWatches.h"

#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <GraphView/GraphDisplayName.h>
#include <GraphView/GraphViewRead.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/GraphReadView.h>

#include <Base/InitializerList.h>

namespace rocks::editor {

namespace animation_graph_pose_watch_names {

struct FoundNode {
    const nodegraph::Graph* graph = nullptr;
    const nodegraph::GraphNode* node = nullptr;
};

FoundNode FindInDocument(const nodegraph::GraphReadView& view, Guid node) noexcept {
    for (const nodegraph::Graph& graph : view.Document().graphs) {
        if (const nodegraph::GraphNode* const found = view.FindNode(graph, node)) {
            return {.graph = &graph, .node = found};
        }
    }

    return {};
}

Result<void> ReadNames(const GraphViewRead& read, const FoundNode& found,
                       const GraphPinPresenter* presenter, StringView assetName,
                       Allocator& allocator, AnimationGraphPoseWatchName& out) noexcept {
    const nodegraph::GraphReadView view = read.View();
    out.node = found.node->id;
    out.graph = found.graph->id;
    if (auto named = ReadGraphNodeDisplayName(view, *found.node, presenter, allocator, out.name);
        !named) {
        return named;
    }

    if (found.graph->role == nodegraph::GraphRole::Main) {
        return out.graphName.TryAssign(assetName);
    }

    return ReadGraphDisplayName(view, read.Layout(), *found.graph, presenter, allocator,
                                out.graphName);
}

bool HasSameNames(const Array<AnimationGraphPoseWatchName>& left,
                  const Array<AnimationGraphPoseWatchName>& right) noexcept {
    bool isSame = left.Size() == right.Size();
    for (usize index = 0; isSame && index < left.Size(); ++index) {
        isSame = left[index].node == right[index].node && left[index].graph == right[index].graph &&
                 left[index].name.View() == right[index].name.View() &&
                 left[index].graphName.View() == right[index].graphName.View();
    }

    return isSame;
}

// 앞의 것과 이름이 같은 것에 번호를 붙인다.
Result<void> NumberSameNames(Allocator& allocator,
                             Array<AnimationGraphPoseWatchName>& names) noexcept {
    Array<uint32> numbers(allocator);
    for (usize index = 0; index < names.Size(); ++index) {
        uint32 number = 1;
        for (usize before = 0; before < index; ++before) {
            number += names[before].name.View() == names[index].name.View() ? 1 : 0;
        }

        if (auto added = numbers.TryPushBack(number); !added) {
            return added;
        }
    }

    for (usize index = 0; index < names.Size(); ++index) {
        if (numbers[index] == 1) {
            continue;
        }

        StringBuilder<> numbered(allocator);
        Result<void> made =
            numbered.TryAppendFormat("{} ({})", names[index].name.View(), numbers[index]);
        made = made ? names[index].name.TryAssign(numbered.View()) : Move(made);
        if (!made) {
            return made;
        }
    }

    return Result<void>::Success();
}

} // namespace animation_graph_pose_watch_names

const AnimationGraphPoseWatchName* AnimationGraphPoseWatchNames::Find(Guid node) const noexcept {
    for (const AnimationGraphPoseWatchName& name : names_) {
        if (name.node == node) {
            return &name;
        }
    }

    return nullptr;
}

void AnimationGraphPoseWatchNames::Clear() noexcept {
    if (!names_.IsEmpty()) {
        names_.Clear();
        ++revision_;
    }
}

Result<void> AnimationGraphPoseWatchNames::Read(const GraphViewRead& read,
                                                const GraphPinPresenter* presenter,
                                                StringView assetName,
                                                AnimationGraphPoseWatches& watches) noexcept {
    using namespace animation_graph_pose_watch_names;
    const nodegraph::GraphReadView view = read.View();
    Array<AnimationGraphPoseWatchName> next(allocator_);
    // 임시인 것이 생겼다 사라져도 남는 것의 번호가 그대로이게 남는 것부터 센다.
    for (const bool isTemporary : {false, true}) {
        for (const AnimationGraphPoseWatch& watch : watches.Items()) {
            const FoundNode found = FindInDocument(view, watch.node);
            if (watch.isTemporary != isTemporary || found.node == nullptr) {
                continue;
            }

            AnimationGraphPoseWatchName name(allocator_);
            Result<void> added = ReadNames(read, found, presenter, assetName, allocator_, name);
            added = added ? next.TryPushBack(Move(name)) : Move(added);
            if (!added) {
                return added;
            }
        }
    }

    if (auto numbered = NumberSameNames(allocator_, next); !numbered) {
        return numbered;
    }

    if (!HasSameNames(names_, next)) {
        names_ = Move(next);
        ++revision_;
    }

    // 있는지를 적으면 목록의 번호만 바뀌고 차례는 그대로다.
    for (usize index = 0; index < watches.Items().Size(); ++index) {
        const Guid node = watches.Items()[index].node;
        watches.SetPresent(node, Find(node) != nullptr);
    }

    return Result<void>::Success();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
