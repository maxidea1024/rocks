#pragma once

#include <EditorFramework/Menus/MenuEntryDesc.h>
#include <EditorFramework/Menus/MenuKind.h>
#include <EditorFramework/Menus/MenuSectionFill.h>

#include <Core/Containers/Array.h>
#include <Core/Lifetime/ModuleLease.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/String.h>

namespace rocks::editor::detail {

// 등록부가 복사해 쥔 자리 지정이다.
struct StoredInsert {
    explicit StoredInsert(Allocator& allocator) noexcept : target(allocator) {
    }

    MenuInsertPosition position = MenuInsertPosition::Default;
    String target;
};

// 항목 기록이다. 채울 때 동작은 이 기록을 약하게 가리키는 전달 delegate로 넘긴다(Delegate는 복사할
// 수 없고, 소유자를 놓아 기록이 사라지면 열린 메뉴의 전달은 풀린다).
struct MenuEntryRecord {
    explicit MenuEntryRecord(Allocator& allocator) noexcept
        : name(allocator), subMenu(allocator), styleName(allocator), insert(allocator) {
    }

    void Execute() noexcept {
        action.execute.ExecuteIfBound();
    }

    bool CanExecute() noexcept {
        return !action.canExecute.IsBound() || action.canExecute.Execute();
    }

    bool IsChecked() noexcept {
        return action.isChecked.IsBound() && action.isChecked.Execute();
    }

    // 툴팁을 열 때의 문구다. 비면 action.toolTip이다.
    Text Describe() noexcept {
        return action.describe.IsBound() ? action.describe.Execute() : Text();
    }

    // 툴바 단추의 지금 배지다. liveOverlay가 있을 때만 부른다.
    ui::ToolBarOverlay Overlay() noexcept {
        return liveOverlay.Execute();
    }

    bool IsShown(const MenuFillContext& context) noexcept {
        return !isShown.IsBound() || isShown.Execute(context);
    }

    uint64 owner = 0;
    String name;
    MenuEntryKind kind = MenuEntryKind::Action;
    Text label{};
    ui::MenuAction action{};
    ui::KeyChord shortcut{};
    Guid command{};
    String subMenu;
    // 툴바 칸 스타일 이름이다(MenuEntryDesc::styleName — 비면 툴바 스타일).
    String styleName;
    // 툴바에서 이 칸만의 글자 보이기다(MenuEntryDesc::showLabel).
    Optional<bool> showLabel{};
    // MenuEntryDesc::liveOverlay다.
    Delegate<ui::ToolBarOverlay()> liveOverlay{};
    bool downArrow = true;
    // 툴바에서 앞 단추의 선택지 콤보다(MenuEntryDesc::settingsCombo).
    bool settingsCombo = false;
    // MenuEntryDesc::isShown이다.
    Delegate<bool(const MenuFillContext&)> isShown{};
    StoredInsert insert;
};

// 묶음 기록이다(메뉴 기록 하나 안 같은 이름 묶음은 하나다).
struct MenuSectionRecord {
    MenuSectionRecord(Allocator& allocator) noexcept
        : name(allocator), insert(allocator), entries(allocator) {
    }

    // 묶음을 만든 소유자다. 명시 AddSection이 AddEntry가 암묵으로 만든 묶음을 받으면 그 호출자로
    // 바뀐다. 소유자가 놓였는데 남의 항목·채우기가 남으면 0(주인 없음)이 되고, 비면 지운다.
    uint64 owner = 0;
    String name;
    Text heading{};
    StoredInsert insert;
    // AddSection·AddDynamicSection이 머리글·자리를 정했으면 true다(AddEntry가 만든 묶음은 false).
    bool declared = false;
    MenuSectionFill fill{};
    // 동적 채우기를 더한 소유자다(0이면 없음).
    uint64 fillOwner = 0;
    Array<SharedPtr<MenuEntryRecord>> entries;
};

// 메뉴 기록이다. owner가 0이면 등록 전 확장만 받은 자리 메뉴다.
struct MenuRecord {
    explicit MenuRecord(Allocator& allocator) noexcept
        : name(allocator), parent(allocator), sections(allocator) {
    }

    String name;
    uint64 owner = 0;
    MenuKind kind = MenuKind::Menu;
    String parent;
    Array<UniquePtr<MenuSectionRecord>> sections;
};

struct MenuOwnerRecord {
    explicit MenuOwnerRecord(Allocator& allocator) noexcept : name(allocator) {
    }

    uint64 handle = 0;
    String name;
    ModuleLease lease{};
};

// 채울 묶음 하나다(부모 사슬을 합치고 자리를 푼 결과 — 기록을 가리킨다, 채우는 동안만 산다).
struct MenuGeneratedSection {
    explicit MenuGeneratedSection(Allocator& allocator) noexcept
        : entries(allocator), fills(allocator) {
    }

    StringView name{};
    const Text* heading = nullptr;
    const StoredInsert* insert = nullptr;
    Array<SharedPtr<MenuEntryRecord>> entries;
    Array<const MenuSectionRecord*> fills;
};

struct MenuGenerated {
    explicit MenuGenerated(Allocator& allocator) noexcept : sections(allocator) {
    }

    StringView name{};
    MenuKind kind = MenuKind::Menu;
    Array<MenuGeneratedSection> sections;
};

} // namespace rocks::editor::detail
