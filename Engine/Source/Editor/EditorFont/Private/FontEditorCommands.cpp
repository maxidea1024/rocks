#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "FontEditorCommands.h"

#include "FontEditorPreferences.h"
#include "FontEditorWindow.h"

#include <Base/InitializerList.h>
#include <Core/Delegate.h>
#include <Core/Move.h>
#include <EditorFont/FontEditorIds.h>
#include <EditorFramework/Menus/MenuEntryDesc.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <Localization/Loc.h>
#include <UiCore/VectorImageKey.h>
#include <UiFramework/Application/Commands.h>

// Docs/Design/Font 17.4절.
namespace rocks::editor {

namespace {

namespace font_editor_commands_file {

constexpr TextLiteral CategoryText = Loc("FontEditor.Commands.Category", "Font Editor");

// 색 명령 하나의 정의와 메뉴의 자리다. 메뉴의 차례도 이 차례다.
struct ColorCommandRow {
    Guid id;
    StringView entry;
    TextLiteral label;
    TextLiteral description;
    ui::VectorImageKey icon;
    FontPreviewColor color;
};

constexpr ColorCommandRow ColorCommandRows[] = {
    {FontBackgroundColorCommand, "Background", Loc("FontEditor.Commands.Background", "Background"),
     Loc("FontEditor.Commands.BackgroundToolTip",
         "Changes the background color of the font preview"),
     ui::VectorImageKey::FromPath("FontEditor/Background"), FontPreviewColor::Background},
    {FontForegroundColorCommand, "Foreground", Loc("FontEditor.Commands.Foreground", "Foreground"),
     Loc("FontEditor.Commands.ForegroundToolTip",
         "Changes the foreground color of the font preview"),
     ui::VectorImageKey::FromPath("FontEditor/Foreground"), FontPreviewColor::Foreground},
};

static_assert(sizeof(ColorCommandRows) / sizeof(ColorCommandRows[0]) == FontEditorCommandCount);

} // namespace font_editor_commands_file

} // namespace

using namespace font_editor_commands_file;

Result<void> DefineFontEditorCommands(ui::CommandSet& set) noexcept {
    for (const ColorCommandRow& row : ColorCommandRows) {
        if (set.Find(row.id) != nullptr) {
            continue;
        }

        if (auto added =
                set.Add(row.id, Text(row.label), Text(row.description), {}, Text(CategoryText));
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> AddFontEditorMenus(MenuRegistry& menus, const MenuOwnerToken& owner) noexcept {
    // 묶음은 부모의 묶음(Save·Browse) 바로 뒤다.
    const MenuSectionDesc section{.name = FontEditorPreviewSection};
    for (StringView menu : {FontEditorToolBarName, FontEditorAssetMenuName}) {
        if (auto added = menus.AddSection(owner, menu, section); !added) {
            return added;
        }

        for (const ColorCommandRow& row : ColorCommandRows) {
            if (auto added = menus.AddEntry(owner, menu, FontEditorPreviewSection,
                                            {.kind = MenuEntryKind::Command,
                                             .name = row.entry,
                                             .action = {.icon = row.icon},
                                             .command = row.id});
                !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

Result<SharedPtr<ui::CommandList>>
MakeFontEditorCommandList(Allocator& allocator, const SharedPtr<ui::CommandSet>& set,
                          const ui::BindingManager& bindings,
                          const WeakPtr<FontEditorWindow>& window) noexcept {
    using Made = Result<SharedPtr<ui::CommandList>>;
    if (!set) {
        return Made::Failure(ErrorCode::InvalidArgument);
    }

    auto list = SharedPtr<ui::CommandList>::TryMake(allocator, allocator, *set, bindings);
    if (!list) {
        return Made::Failure(list.Error());
    }

    for (const ColorCommandRow& row : ColorCommandRows) {
        // 목록은 셋을 참조로 쥔다 — 명령이 셋을 함께 쥔다.
        auto mapped = list.Value()->Map(
            row.id,
            {.execute = Delegate<void()>::CreateLambda([window, color = row.color]() noexcept {
                 if (const auto live = window.Lock()) {
                     live->RequestColor(color);
                 }
             }),
             .canExecute = Delegate<bool()>::CreateLambda([window, set]() noexcept {
                 const auto live = window.Lock();
                 return live && live->CanChooseColor();
             })});
        if (!mapped) {
            return Made::Failure(mapped.Error());
        }
    }

    return Made::Success(Move(list.Value()));
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
