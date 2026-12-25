#include "GraphActionDragOperation.h"

#include <Core/Move.h>

namespace rocks::editor {

GraphActionDragOperation::GraphActionDragOperation(Allocator& allocator,
                                                   SharedPtr<ui::TextShaper> shaper) noexcept
    : EditorDragOperation(Move(shaper)), name_(allocator) {
}

GraphActionDragOperation::~GraphActionDragOperation() noexcept = default;

Result<void> GraphActionDragOperation::SetEntry(const nodegraph::GraphActionEntry& entry) noexcept {
    name_.Clear();
    if (auto copied = name_.TryAppend(entry.displayName); !copied) {
        return copied;
    }

    entry_ = {};
    entry_.kind = entry.kind;
    entry_.displayName = name_.View();
    entry_.nodeType = entry.nodeType;
    entry_.domainAction = entry.domainAction;
    entry_.hostItem = entry.hostItem;
    SetLabel(Text::FromValue(name_.View()));
    ForgetJudgement();
    return Result<void>::Success();
}

Optional<ui::DragOverReply>
GraphActionDragOperation::Judged(const GraphCanvas& canvas,
                                 const Optional<GraphPinRef>& pin) const noexcept {
    return judgedCanvas_ == &canvas && judgedPin_ == pin ? Optional<ui::DragOverReply>(judged_)
                                                         : Optional<ui::DragOverReply>();
}

void GraphActionDragOperation::KeepJudgement(const GraphCanvas& canvas,
                                             const Optional<GraphPinRef>& pin,
                                             ui::DragOverReply reply) noexcept {
    judgedCanvas_ = &canvas;
    judgedPin_ = pin;
    judged_ = reply;
}

void GraphActionDragOperation::ForgetJudgement() noexcept {
    judgedCanvas_ = nullptr;
}

} // namespace rocks::editor
