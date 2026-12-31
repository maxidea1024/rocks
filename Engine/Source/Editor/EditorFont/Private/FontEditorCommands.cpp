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

// Docs/Design/Font 17.4·17.6·17.7절.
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

// 미리 구운 글꼴의 명령 하나다. 메뉴의 차례도 이 차례이고, 다른 종류의 창에는 보이지 않는다.
struct BakedCommandRow {
    Guid id;
    StringView section;
    StringView entry;
    TextLiteral label;
    TextLiteral description;
    ui::VectorImageKey icon;
    void (FontEditorWindow::*run)() noexcept;
    bool (FontEditorWindow::*canRun)() const noexcept;
};

constexpr BakedCommandRow BakedCommandRows[] = {
    {FontReimportCommand, FontEditorBakeSection, "Reimport",
     Loc("FontEditor.Commands.Reimport", "Reimport"),
     Loc("FontEditor.Commands.ReimportToolTip",
         "Bakes the font again from its font file with the recorded settings"),
     ui::VectorImageKey::FromPath("MeshEditor/Reimport"), &FontEditorWindow::RequestReimport,
     &FontEditorWindow::CanReimport},
    {FontBakeSettingsCommand, FontEditorBakeSection, "BakeSettings",
     Loc("FontEditor.Commands.BakeSettings", "Bake Settings..."),
     Loc("FontEditor.Commands.BakeSettingsToolTip",
         "Changes the font file and the bake settings, and bakes the font again"),
     ui::VectorImageKey::FromPath("Common/Settings"), &FontEditorWindow::RequestBake,
     &FontEditorWindow::CanBake},
    {FontUpdatePageCommand, FontEditorPagesSection, "Update",
     Loc("FontEditor.Commands.Update", "Update"),
     Loc("FontEditor.Commands.UpdateToolTip",
         "Replaces the selected texture page with an image file"),
     ui::VectorImageKey::FromPath("FontEditor/UpdatePage"), &FontEditorWindow::RequestUpdatePage,
     &FontEditorWindow::CanUpdatePage},
    {FontUpdateAllPagesCommand, FontEditorPagesSection, "UpdateAll",
     Loc("FontEditor.Commands.UpdateAll", "Update All"),
     Loc("FontEditor.Commands.UpdateAllToolTip",
         "Replaces every texture page with the image files in a folder"),
     ui::VectorImageKey::FromPath("FontEditor/UpdateAllPages"),
     &FontEditorWindow::RequestUpdateAllPages, &FontEditorWindow::CanUpdateAllPages},
    {FontExportPageCommand, FontEditorPagesSection, "Export",
     Loc("FontEditor.Commands.Export", "Export"),
     Loc("FontEditor.Commands.ExportToolTip", "Writes the selected texture page to a PNG file"),
     ui::VectorImageKey::FromPath("FontEditor/ExportPage"), &FontEditorWindow::RequestExportPage,
     &FontEditorWindow::CanExportPage},
    {FontExportAllPagesCommand, FontEditorPagesSection, "ExportAll",
     Loc("FontEditor.Commands.ExportAll", "Export All"),
     Loc("FontEditor.Commands.ExportAllToolTip", "Writes every texture page to a PNG file"),
     ui::VectorImageKey::FromPath("FontEditor/ExportAllPages"),
     &FontEditorWindow::RequestExportAllPages, &FontEditorWindow::CanExportAllPages},
};

static_assert(sizeof(ColorCommandRows) / sizeof(ColorCommandRows[0]) +
                  sizeof(BakedCommandRows) / sizeof(BakedCommandRows[0]) ==
              FontEditorCommandCount);

// 정의 하나를 set에 넣는다. 이미 있으면 둔다.
template <typename Row>
Result<void> Define(ui::CommandSet& set, const Row& row) noexcept {
    return set.Find(row.id) != nullptr
               ? Result<void>::Success()
               : set.Add(row.id, Text(row.label), Text(row.description), {}, Text(CategoryText));
}

template <typename Row>
Result<void> AddEntry(MenuRegistry& menus, const MenuOwnerToken& owner, StringView menu,
                      StringView section, const Row& row) noexcept {
    return menus.AddEntry(owner, menu, section,
                          {.kind = MenuEntryKind::Command,
                           .name = row.entry,
                           .action = {.icon = row.icon},
                           .command = row.id});
}

Result<void> AddMenu(MenuRegistry& menus, const MenuOwnerToken& owner, StringView menu) noexcept {
    // 묶음은 부모의 묶음(Save·Browse) 바로 뒤다.
    for (const StringView section :
         {FontEditorBakeSection, FontEditorPagesSection, FontEditorPreviewSection}) {
        if (auto added = menus.AddSection(owner, menu, {.name = section}); !added) {
            return added;
        }
    }

    for (const BakedCommandRow& row : BakedCommandRows) {
        if (auto added = AddEntry(menus, owner, menu, row.section, row); !added) {
            return added;
        }
    }

    for (const ColorCommandRow& row : ColorCommandRows) {
        if (auto added = AddEntry(menus, owner, menu, FontEditorPreviewSection, row); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace font_editor_commands_file

} // namespace

using namespace font_editor_commands_file;

Result<void> DefineFontEditorCommands(ui::CommandSet& set) noexcept {
    for (const ColorCommandRow& row : ColorCommandRows) {
        if (auto added = Define(set, row); !added) {
            return added;
        }
    }

    for (const BakedCommandRow& row : BakedCommandRows) {
        if (auto added = Define(set, row); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> AddFontEditorMenus(MenuRegistry& menus, const MenuOwnerToken& owner) noexcept {
    for (const StringView menu : {FontEditorToolBarName, FontEditorAssetMenuName}) {
        if (auto added = AddMenu(menus, owner, menu); !added) {
            return added;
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

    for (const BakedCommandRow& row : BakedCommandRows) {
        auto mapped = list.Value()->Map(
            row.id,
            {.execute = Delegate<void()>::CreateLambda([window, run = row.run]() noexcept {
                 if (const auto live = window.Lock()) {
                     ((*live).*run)();
                 }
             }),
             .canExecute = Delegate<bool()>::CreateLambda([window, can = row.canRun]() noexcept {
                 const auto live = window.Lock();
                 return live && ((*live).*can)();
             }),
             .isVisible = Delegate<bool()>::CreateLambda([window]() noexcept {
                 const auto live = window.Lock();
                 return live && live->IsPrebaked();
             })});
        if (!mapped) {
            return Made::Failure(mapped.Error());
        }
    }

    return Made::Success(Move(list.Value()));
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
