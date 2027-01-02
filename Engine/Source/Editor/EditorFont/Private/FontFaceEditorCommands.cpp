#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "FontFaceEditorCommands.h"

#include "FontFaceEditorWindow.h"

#include <Base/InitializerList.h>
#include <Core/Delegate.h>
#include <Core/Move.h>
#include <EditorFont/FontEditorIds.h>
#include <EditorFramework/Menus/MenuEntryDesc.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Shell/AssetWindowReimport.h>
#include <Localization/Loc.h>
#include <UiCore/VectorImageKey.h>
#include <UiFramework/Application/Commands.h>

// Docs/Design/Font 17.11절.
namespace rocks::editor {

namespace {

namespace font_face_editor_commands_file {

constexpr TextLiteral CategoryText = Loc("FontFaceEditor.Commands.Category", "Font Face Editor");
constexpr ui::VectorImageKey ReimportIcon = ui::VectorImageKey::FromPath("MeshEditor/Reimport");
constexpr ui::VectorImageKey ExportIcon =
    ui::VectorImageKey::FromPath("TextureGraphEditor/ExportTextures");

// 명령 하나의 정의와 메뉴의 자리다. 메뉴의 차례도 이 차례다.
struct CommandRow {
    Guid id;
    StringView entry;
    TextLiteral label;
    TextLiteral description;
    ui::VectorImageKey icon{};
    bool inToolBar = false;
};

constexpr CommandRow CommandRows[] = {
    {FontFaceReimportCommand, "Reimport", Loc("FontFaceEditor.Commands.Reimport", "Reimport"),
     Loc("FontFaceEditor.Commands.ReimportToolTip", "Reads the source font file again"),
     ReimportIcon, true},
    {FontFaceReimportNewFileCommand,
     "ReimportWithNewFile",
     Loc("FontFaceEditor.Commands.ReimportNewFile", "Reimport With New File..."),
     Loc("FontFaceEditor.Commands.ReimportNewFileToolTip",
         "Chooses another font file for this font face"),
     {},
     false},
    {FontFaceExportCommand, "Export", Loc("FontFaceEditor.Commands.Export", "Export..."),
     Loc("FontFaceEditor.Commands.ExportToolTip", "Saves the font file in this asset to disk"),
     ExportIcon, true},
};

static_assert(sizeof(CommandRows) / sizeof(CommandRows[0]) == FontFaceEditorCommandCount);

ui::CommandAction ReimportAction(const WeakPtr<FontFaceEditorWindow>& window,
                                 AssetReimportMode mode) noexcept {
    return {.execute = Delegate<void()>::CreateLambda([window, mode]() noexcept {
                if (const auto live = window.Lock()) {
                    live->RequestReimport(mode);
                }
            }),
            .canExecute = Delegate<bool()>::CreateLambda([window]() noexcept {
                const auto live = window.Lock();
                return live && live->CanReimport();
            })};
}

} // namespace font_face_editor_commands_file

} // namespace

using namespace font_face_editor_commands_file;

Result<void> DefineFontFaceEditorCommands(ui::CommandSet& set) noexcept {
    for (const CommandRow& row : CommandRows) {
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

Result<void> AddFontFaceEditorMenus(MenuRegistry& menus, const MenuOwnerToken& owner) noexcept {
    // 묶음은 부모의 묶음(Save·Browse) 바로 뒤다.
    const MenuSectionDesc section{.name = FontFaceEditorFileSection};
    for (StringView menu : {FontFaceEditorToolBarName, FontFaceEditorAssetMenuName}) {
        if (auto added = menus.AddSection(owner, menu, section); !added) {
            return added;
        }
    }

    for (const CommandRow& row : CommandRows) {
        const auto add = [&](StringView menu) noexcept {
            return menus.AddEntry(owner, menu, FontFaceEditorFileSection,
                                  {.kind = MenuEntryKind::Command,
                                   .name = row.entry,
                                   .action = {.icon = row.icon},
                                   .command = row.id});
        };
        // Asset 메뉴의 Reimport는 모든 에셋 편집기가 함께 쓰는 항목이다.
        if (row.id != FontFaceReimportCommand) {
            if (auto added = add(FontFaceEditorAssetMenuName); !added) {
                return added;
            }
        }

        if (row.inToolBar) {
            if (auto added = add(FontFaceEditorToolBarName); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

Result<SharedPtr<ui::CommandList>>
MakeFontFaceEditorCommandList(Allocator& allocator, const SharedPtr<ui::CommandSet>& set,
                              const ui::BindingManager& bindings,
                              const WeakPtr<FontFaceEditorWindow>& window) noexcept {
    using Made = Result<SharedPtr<ui::CommandList>>;
    if (!set) {
        return Made::Failure(ErrorCode::InvalidArgument);
    }

    auto list = SharedPtr<ui::CommandList>::TryMake(allocator, allocator, *set, bindings);
    if (!list) {
        return Made::Failure(list.Error());
    }

    Result<void> mapped = list.Value()->Map(FontFaceReimportCommand,
                                            ReimportAction(window, AssetReimportMode::Recorded));
    if (mapped) {
        mapped = list.Value()->Map(FontFaceReimportNewFileCommand,
                                   ReimportAction(window, AssetReimportMode::NewFile));
    }

    if (mapped) {
        // 목록은 셋을 참조로 쥔다 — 이 명령이 셋을 함께 쥔다.
        mapped = list.Value()->Map(
            FontFaceExportCommand,
            {.execute = Delegate<void()>::CreateLambda([window]() noexcept {
                 if (const auto live = window.Lock()) {
                     live->RequestExport();
                 }
             }),
             .canExecute = Delegate<bool()>::CreateLambda([window, set]() noexcept {
                 const auto live = window.Lock();
                 return live && live->CanExport();
             })});
    }

    return mapped ? Made::Success(Move(list.Value())) : Made::Failure(mapped.Error());
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
