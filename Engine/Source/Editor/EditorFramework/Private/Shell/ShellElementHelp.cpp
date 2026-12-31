#include "ShellElementHelp.h"

#include <EditorFramework/Shell/ShellExtensions.h>

#include <Core/Containers/Array.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <UiFramework/Application/Application.h>

namespace rocks::editor {

namespace {

constexpr uint32 HelpUser = 0;
// 품은 것의 이름은 가까운 몇이면 자리를 안다.
constexpr usize MaxOwners = 6;
// 이보다 긴 이름은 이름이 아니다.
constexpr usize MaxNameBytes = 200;
// 스스로 정하지 않은 이름은 자식 글자를 모두 이은 것이다. 이보다 길면 목록이나 글 전체라 이름으로
// 쓰지 않고, 이름이 있는 바깥 요소를 찾는다.
constexpr usize MaxJoinedNameBytes = 80;

// element의 이름을 읽는다. 스스로 정한 이름만 읽을지는 ownOnly다.
Result<void> ReadName(const ui::Element& element, bool ownOnly, String& out) noexcept {
    out.Clear();
    const bool own = element.HasOwnAccessibleText();
    if (ownOnly && !own) {
        return Result<void>::Success();
    }

    auto read = element.GetAccessibleText(out);
    if (read && out.ByteCount() > (own ? MaxNameBytes : MaxJoinedNameBytes)) {
        out.Clear();
    }

    return read;
}

} // namespace

Result<void> ExplainHoveredElement(ui::Application& app, const Text& windowTitle,
                                   ShellExtensions& extensions, Allocator& allocator) noexcept {
    SharedPtr<ui::Element> element = app.HoveredElement(HelpUser);
    if (!element) {
        element = app.GetFocus(HelpUser);
    }

    String name(allocator);
    String toolTip(allocator);
    // 이름이나 툴팁이 있는 가장 가까운 요소가 물은 것이다(글자와 그림은 단추 안에 있다).
    const ui::Element* subject = element.Get();
    for (; subject != nullptr; subject = subject->Parent()) {
        auto read = subject->GetToolTipText(toolTip);
        if (read) {
            read = ReadName(*subject, false, name);
        }

        if (!read) {
            return read;
        }

        if (!toolTip.IsEmpty() || !name.IsEmpty()) {
            break;
        }
    }

    if (subject == nullptr) {
        return Result<void>::Success();
    }

    Array<String> owners(allocator);
    for (const ui::Element* owner = subject->Parent();
         owner != nullptr && owners.Size() < MaxOwners; owner = owner->Parent()) {
        String text(allocator);
        if (auto read = ReadName(*owner, true, text); !read) {
            return read;
        }

        const StringView last = owners.IsEmpty() ? name.View() : owners[owners.Size() - 1].View();
        if (text.IsEmpty() || text.View() == last) {
            continue;
        }

        if (auto kept = owners.TryPushBack(Move(text)); !kept) {
            return kept;
        }
    }

    Array<StringView> ownerViews(allocator);
    for (const String& owner : owners) {
        if (auto kept = ownerViews.TryPushBack(owner.View()); !kept) {
            return kept;
        }
    }

    String window(allocator);
    if (windowTitle.IsValid()) {
        if (auto resolved = element->ResolveDisplayText(windowTitle, window); !resolved) {
            return resolved;
        }
    }

    extensions.ExplainElement({.name = name.View(),
                               .toolTip = toolTip.View(),
                               .owners = ownerViews.View(),
                               .window = window.View()});
    return Result<void>::Success();
}

} // namespace rocks::editor
