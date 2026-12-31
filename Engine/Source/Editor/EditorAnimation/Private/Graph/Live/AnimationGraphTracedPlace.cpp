#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphTracedPlace.h"

#include "AnimationGraphLiveFrame.h"

#include <AnimationGraph/AnimationGraphBinding.h>
#include <AnimationGraph/AnimationGraphData.h>
#include <AnimationGraph/AnimationGraphProgram.h>
#include <AnimationGraph/Trace/AnimationGraphTrace.h>
#include <Core/Text/NamePool.h>

namespace rocks::editor {

namespace animation_graph_traced_place {

bool HasPath(const AnimationTracedGraph& graph, StringView path) noexcept {
    if (graph.path.IsNone() || path.IsEmpty()) {
        return graph.path.IsNone() && path.IsEmpty();
    }

    const auto text = graph.binding->Data().program->Names().Acquire(graph.path);
    return text && EqualsIgnoringAsciiCase(text.Value().View(), path);
}

} // namespace animation_graph_traced_place

uint32 AnimationGraphTracedPlace::Find(const AnimationGraphTrace& trace) const noexcept {
    if (isOutermost) {
        return trace.graphs.IsEmpty() ? NoAnimationGraphLiveIndex : 0;
    }

    for (uint32 index = 0; index < trace.graphs.Size(); ++index) {
        const AnimationTracedGraph& graph = trace.graphs[index];
        if (IsAnimationGraphOf(*this, graph.binding->Data().asset) &&
            animation_graph_traced_place::HasPath(graph, path)) {
            return index;
        }
    }

    return NoAnimationGraphLiveIndex;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
