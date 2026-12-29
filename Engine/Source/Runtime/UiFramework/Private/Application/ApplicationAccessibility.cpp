#include "AccessibleTreeBuilder.h"

#include <Core/Diagnostics/Log.h>
#include <Localization/TextContext.h>
#include <UiFramework/Application/Application.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogUiAccessibility{"UiFramework.Accessibility"};

// 요소와 조상이 포인터 입력을 받는지다(HitTestInvisible이면 눌러 쓸 수 없는 요소다).
bool IsPointerReachable(const Element& element) noexcept {
    for (const Element* current = &element; current; current = current->Parent()) {
        if (current->GetVisibility() == Visibility::HitTestInvisible) {
            return false;
        }
    }

    return true;
}

} // namespace

Result<Array<AccessibleNode>> Application::AccessibleTree(uint32 user) const noexcept {
    const SharedPtr<Element> focus = GetFocus(user);
    AccessibleTreeBuilder builder(allocator_, focus.Get());
    if (auto built = builder.Build(root_); !built) {
        return Result<Array<AccessibleNode>>::Failure(built.Error());
    }

    return Result<Array<AccessibleNode>>::Success(Move(builder.Nodes()));
}

void Application::Announce(const Text& text) const noexcept {
    const SharedPtr<AnnouncementService> service =
        host_ ? host_->Announcements() : SharedPtr<AnnouncementService>{};
    if (!service || !text.IsValid()) {
        return;
    }

    auto resolved = ResolveText(text, host_->TextContext());
    if (!resolved) {
        Log::Error(LogUiAccessibility, "An announcement could not be resolved: {Error}",
                   ErrorCodeName(resolved.Error()));
        return;
    }

    if (const StringView shown = resolved.Value().value.View(); !shown.IsEmpty()) {
        service->Announce(shown);
    }
}

bool Application::RevealInAncestors(const SharedPtr<Element>& target) noexcept {
    bool revealed = false;
    for (Element* current = target ? target->Parent() : nullptr; current;
         current = current->Parent()) {
        revealed = current->RevealDescendant(target) || revealed;
    }

    return revealed;
}

bool Application::PerformAccessibleAction(const SharedPtr<Element>& element,
                                          AccessibleAction action,
                                          const AccessibleArgument& argument) noexcept {
    // 동작이 요소나 부모를 트리에서 떼거나 해제할 수 있다.
    const SharedPtr<Element> target = element;
    const SharedPtr<Element> root = root_;
    if (!target || !root || !target->IsAccessible()) {
        return false;
    }

    if (action == AccessibleAction::ScrollIntoView || action == AccessibleAction::RevealText) {
        // 꺼진 요소도 읽을 수 있어야 하므로 켜짐은 보지 않는다.
        if (!target->IsInputPathActive(*root, false, false)) {
            return false;
        }

        // 구간은 요소가 자기 안에서 보이게 하고, 요소 자체는 조상이 보이게 한다.
        const bool textRevealed = action == AccessibleAction::RevealText &&
                                  target->PerformAccessibleAction(action, argument);
        return RevealInAncestors(target) || textRevealed;
    }

    if (!target->IsInputPathActive(*root, false)) {
        return false;
    }

    if (action == AccessibleAction::Focus) {
        if (!target->SupportsKeyboardFocus() ||
            !SetFocus(argument.user, target, FocusCause::Navigation)) {
            return false;
        }

        (void)RevealInAncestors(GetFocus(argument.user));
        return true;
    }

    if (!IsPointerReachable(*target)) {
        return false;
    }

    if (target->GetAccessibleActions().Contains(action)) {
        return target->PerformAccessibleAction(action, argument);
    }

    Element* parent = target->Parent();
    if (!parent) {
        return false;
    }

    const SharedPtr<Element> owner = parent->Parent() ? parent->Parent()->FindChild(parent) : root;
    AccessibleItem item;
    item.role = target->GetAccessibleRole();
    item.state = target->GetAccessibleState();
    parent->DescribeAccessibleChild(*target, item);
    return item.actions.Contains(action) &&
           parent->PerformAccessibleChildAction(*target, action, argument);
}

} // namespace rocks::ui
