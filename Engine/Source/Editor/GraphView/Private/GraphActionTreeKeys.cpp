#include "GraphActionTreeKeys.h"

#include "GraphActionTree.h"
#include "GraphViewLog.h"

#include <Core/Diagnostics/Log.h>
#include <Input/InputTypes.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/SearchBox.h>
#include <UiFramework/Lists/TreeView.h>

namespace rocks::editor {

void SelectGraphActionKey(ui::TreeView& view, uint64 key) noexcept {
    view.ClearSelection();
    if (key == 0) {
        return;
    }

    if (auto selected = view.SetItemSelection(key, true); !selected) {
        Log::Warning(LogGraphView, "A graph node list could not select an entry ({Error})",
                     ErrorCodeName(selected.Error()));
        return;
    }

    if (auto index = view.FindIndex(key); index) {
        (void)view.ScrollIndexIntoView(index.Value());
    }
}

Result<void> CollectVisibleGraphActions(const ui::TreeView& view, const GraphActionTree& actions,
                                        uint64 node, Array<uint64>& out) noexcept {
    for (uint32 index = 0; index < actions.ChildCount(node); ++index) {
        const uint64 child = actions.ChildKey(node, index);
        if (!actions.IsCategoryKey(child)) {
            if (auto pushed = out.TryPushBack(child); !pushed) {
                return pushed;
            }

            continue;
        }

        if (view.IsExpanded(child)) {
            if (auto nested = CollectVisibleGraphActions(view, actions, child, out); !nested) {
                return nested;
            }
        }
    }

    return Result<void>::Success();
}

void SelectNextGraphAction(ui::TreeView& view, const GraphActionTree& actions, Allocator& scratch,
                           int32 step) noexcept {
    Array<uint64> shown(scratch);
    if (auto collected = CollectVisibleGraphActions(view, actions, 0, shown); !collected) {
        Log::Warning(LogGraphView, "A graph node list could not move its selection ({Error})",
                     ErrorCodeName(collected.Error()));
        return;
    }

    if (shown.IsEmpty()) {
        return;
    }

    const Optional<uint64> selected = view.SelectedKey();
    usize at = 0;
    bool found = false;
    for (usize index = 0; selected && index < shown.Size(); ++index) {
        if (shown[index] == *selected) {
            at = index;
            found = true;
            break;
        }
    }

    if (found) {
        // 끝에서 멈춘다(UE SelectNextAction — 돌아가지 않는다).
        if (step > 0 && at + 1 < shown.Size()) {
            ++at;
        } else if (step < 0 && at > 0) {
            --at;
        }
    }

    SelectGraphActionKey(view, shown[at]);
}

bool HandleGraphActionArrowKey(ui::Element& owner, uint32 user, const input::InputEvent& event,
                               ui::KeyChord chord, const ui::SearchBox& search, ui::TreeView& view,
                               const GraphActionTree& actions, Allocator& scratch) noexcept {
    const bool vertical = event.key == input::Key::Up || event.key == input::Key::Down;
    if (!vertical || event.type != input::InputEventType::KeyDown || chord.control || chord.alt ||
        chord.shift) {
        return false;
    }

    // 트리에 초점이 있으면 트리가 처리한다.
    ui::Application* app = ui::Application::Find(owner);
    const SharedPtr<ui::Element> focus =
        app != nullptr ? app->GetFocus(user) : SharedPtr<ui::Element>();
    if (focus.Get() == nullptr || !focus->IsWithin(search)) {
        return false;
    }

    SelectNextGraphAction(view, actions, scratch, event.key == input::Key::Up ? -1 : 1);
    return true;
}

} // namespace rocks::editor
