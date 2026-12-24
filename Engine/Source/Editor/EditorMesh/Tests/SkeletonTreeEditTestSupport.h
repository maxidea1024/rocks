#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "SkeletonTreeTestSupport.h"

#include <ToolElements/Controls/InlineEditableText.h>

// Skeleton Tree 탭의 편집 화면 시험이 함께 쓰는 재료다(Docs/Design/MeshEditor 17.7·17.9절): 이름
// 칸과 문맥 메뉴.
namespace mesh_skeleton_tree_test {

inline constexpr SkeletonItemKind OnSkeleton = SkeletonItemKind::SkeletonSocket;
inline constexpr SkeletonItemKind OnMesh = SkeletonItemKind::MeshSocket;

struct SocketTreeBench : TreeBench {
    SkeletonTreeRow* Socket(SkeletonItemKind kind, StringView name) noexcept {
        return Row(kind, name);
    }

    bool IsPicked(SkeletonItemKind kind, StringView name) noexcept {
        const Span<const SkeletonItemRef> items = State().Selection().Items();
        return items.Size() == 1 && items[0] == assets.Ref(kind, name);
    }

    // 소켓 name의 부모가 bone인지다.
    bool IsUnder(SkeletonItemKind kind, StringView name, StringView bone) noexcept {
        const uint32 item = assets.Find(State(), kind, name);
        const uint32 parent =
            item != NoSkeletonItem ? State().Model().Items()[item].parent : NoSkeletonItem;
        return parent != NoSkeletonItem && State().Model().TextOf(parent) == bone;
    }

    bool IsRenaming(SkeletonItemKind kind, StringView name) noexcept {
        const SkeletonTreeRow* const row = Socket(kind, name);
        return row != nullptr && row->Editor() != nullptr && row->Editor()->IsInEditMode();
    }

    // 고치는 이름 칸의 글을 text로 바꾸고 key로 끝낸다.
    void FinishName(StringView text, input::Key key) noexcept {
        Press(input::Key::A, input::Key::LeftControl);
        Type(text);
        Press(key);
    }

    // 열린 문맥 메뉴의 항목 글을 '|'로 이은 것이다. 묶음 제목은 빠진다.
    String MenuItems() noexcept {
        String text(assets.scene.allocator);
        Append(Tree().ContextMenu()->MenuContent(), text);
        return text;
    }

    static void Append(const ui::Element* element, String& out) noexcept {
        if (element == nullptr) {
            return;
        }

        if (const auto* const row = ui::ElementCast<ui::MenuRow>(element); row != nullptr) {
            CHECK((out.IsEmpty() || out.TryAppend("|")) && out.TryAppend(row->LabelText()));
            return;
        }

        for (usize index = 0; index < element->ChildCount(); ++index) {
            Append(element->ChildAt(index), out);
        }
    }

    // 문맥 메뉴의 항목 text가 켜져 있는지다.
    bool IsMenuEnabled(StringView text) noexcept {
        const ui::MenuRow* const row = Entry(Tree().ContextMenu()->MenuContent(), text);
        return row != nullptr && row->IsEnabled();
    }

    bool RunMenu(StringView text) noexcept {
        ui::MenuRow* const row = Entry(Tree().ContextMenu()->MenuContent(), text);
        if (row == nullptr || !row->IsEnabled()) {
            return false;
        }

        row->Invoke();
        Frames();
        return true;
    }

    void OpenMenu(const ui::Element& row) noexcept {
        Click(row, input::MouseButton::Right);
        CHECK(Tree().ContextMenu()->IsOpen());
    }

    void CloseMenu() noexcept {
        Tree().ContextMenu()->Close();
        Frames();
    }
};

} // namespace mesh_skeleton_tree_test

#endif
