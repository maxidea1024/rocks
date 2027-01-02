#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MeshEditorCommands.h"

#include "Clothing/Paint/ClothPaintCommands.h"
#include "Collision/MeshCollisionCommands.h"
#include "Curves/CurveInfoCommands.h"
#include "Sockets/MeshSocketMenus.h"
#include "EditorMeshLog.h"
#include "MeshEditorRegistration.h"
#include "MeshReimportMenu.h"
#include "Preview/MeshPreviewToolBar.h"
#include "Skeleton/SkeletalMeshViewCommands.h"
#include "Skeleton/SkeletonCommands.h"
#include "Viewport/StaticMeshViewCommands.h"

#include <EditorFramework/Menus/MenuEntryDesc.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Menus/MenuSectionDesc.h>
#include <EditorFramework/Menus/MenuSectionFill.h>
#include <EditorFramework/Shell/AssetEditorMenuContext.h>
#include <EditorFramework/Shell/AssetWindowReimport.h>
#include <EditorMesh/MeshEditorIds.h>

#include <Core/Delegate.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Localization/Loc.h>

namespace rocks::editor {

namespace {

// 메뉴 소유자 이름은 모듈 이름이다(다른 편집기 모듈과 같은 관례).
constexpr StringView MeshEditorMenuOwnerName = "EditorMesh";
constexpr StringView ReimportMeshEntry = "ReimportMesh";
constexpr StringView ReimportMeshNewFileEntry = "ReimportMeshWithNewFile";
constexpr StringView ReimportLodsEntry = "ReimportAllMesh";
constexpr StringView ReimportLodsNewFileEntry = "ReimportAllMeshWithNewFile";
constexpr StringView ReimportOptionsEntry = "ReimportOptions";

// 명령 글이다(UE StaticMeshEditorActions.cpp 29·31행, SkeletalMeshEditorCommands.cpp — 같은 글).
constexpr TextLiteral StaticCommandCategory =
    Loc("StaticMeshEditor.Commands.Category", "StaticMesh Editor");
constexpr TextLiteral SkeletalCommandCategory =
    Loc("SkeletalMeshEditor.Commands.Category", "Skeletal Mesh Editor");
constexpr TextLiteral ReimportMeshText = Loc("MeshEditor.Commands.ReimportMesh", "Reimport Mesh");
constexpr TextLiteral ReimportMeshToolTip =
    Loc("MeshEditor.Commands.ReimportMeshToolTip", "Reimport the base mesh.");
constexpr TextLiteral ReimportMeshNewFileText =
    Loc("MeshEditor.Commands.ReimportMeshNewFile", "Reimport Mesh With New File");
constexpr TextLiteral ReimportMeshNewFileToolTip =
    Loc("MeshEditor.Commands.ReimportMeshNewFileToolTip",
        "Reimport the base mesh using a new source file.");
constexpr TextLiteral ReimportLodsText =
    Loc("MeshEditor.Commands.ReimportLods", "Reimport Mesh + LODs");
constexpr TextLiteral ReimportLodsToolTip = Loc("MeshEditor.Commands.ReimportLodsToolTip",
                                                "Reimport the base mesh and all the custom LODs.");
constexpr TextLiteral ReimportLodsNewFileText =
    Loc("MeshEditor.Commands.ReimportLodsNewFile", "Reimport Mesh + LODs With New File");
constexpr TextLiteral StaticReimportLodsNewFileToolTip =
    Loc("StaticMeshEditor.Commands.ReimportLodsNewFileToolTip",
        "Reimport the base mesh using a new source file and all the custom LODs (No new source "
        "file for the custom LODs).");
constexpr TextLiteral SkeletalReimportLodsNewFileToolTip =
    Loc("SkeletalMeshEditor.Commands.ReimportLodsNewFileToolTip",
        "Reimport the base mesh using a new source file and all the custom LODs (No new source "
        "file for LODs).");
constexpr TextLiteral ReimportOptionsText =
    Loc("MeshEditor.ToolBar.ReimportOptions", "Reimport Options");
// 천 칠하기 토글이다(UE ClothPaintingModule.cpp·ClothPaintToolCommands.cpp).
constexpr StringView ClothPaintEntry = "ClothPaint";
constexpr TextLiteral ClothPaintText =
    Loc("SkeletalMeshEditor.Commands.ClothPaint", "Enable Cloth Paint");
constexpr TextLiteral ClothPaintToolTip =
    Loc("SkeletalMeshEditor.Commands.ClothPaintToolTip",
        "Toggles between selection and clothing paint modes.");
constexpr TextLiteral ClothPaintActivateText =
    Loc("SkeletalMeshEditor.ClothPaint.Activate", "Activate Cloth Paint");
constexpr TextLiteral ClothPaintActivateToolTip =
    Loc("SkeletalMeshEditor.ClothPaint.ActivateToolTip",
        "Activate the cloth paint tool, and open the Clothing window to allow selection of the "
        "clothing assets and of their paint targets.");
constexpr TextLiteral ClothPaintDeactivateText =
    Loc("SkeletalMeshEditor.ClothPaint.Deactivate", "Deactivate Cloth Paint");
constexpr TextLiteral ClothPaintDeactivateToolTip =
    Loc("SkeletalMeshEditor.ClothPaint.DeactivateToolTip",
        "Deactivate the cloth paint tool, and go back to the current selection mode.");
constexpr ui::VectorImageKey ClothPaintIcon = ui::VectorImageKey::FromPath("MeshEditor/ClothPaint");
constexpr ui::VectorImageKey ReimportMeshIcon = ui::VectorImageKey::FromPath("MeshEditor/Reimport");

// 편집기 하나의 id와 메뉴 이름이다.
struct MeshEditorCommandNames {
    Guid reimport;
    Guid reimportNewFile;
    Guid reimportLods;
    Guid reimportLodsNewFile;
    TextLiteral lodsNewFileToolTip;
    TextLiteral category;
    StringView toolBar;
    StringView reimportMenu;
};

constexpr MeshEditorCommandNames StaticNames{.reimport = StaticMeshReimportCommand,
                                             .reimportNewFile = StaticMeshReimportNewFileCommand,
                                             .reimportLods = StaticMeshReimportLodsCommand,
                                             .reimportLodsNewFile =
                                                 StaticMeshReimportLodsNewFileCommand,
                                             .lodsNewFileToolTip = StaticReimportLodsNewFileToolTip,
                                             .category = StaticCommandCategory,
                                             .toolBar = StaticMeshEditorToolBarName,
                                             .reimportMenu = StaticMeshEditorReimportMenuName};
constexpr MeshEditorCommandNames SkeletalNames{
    .reimport = SkeletalMeshReimportCommand,
    .reimportNewFile = SkeletalMeshReimportNewFileCommand,
    .reimportLods = SkeletalMeshReimportLodsCommand,
    .reimportLodsNewFile = SkeletalMeshReimportLodsNewFileCommand,
    .lodsNewFileToolTip = SkeletalReimportLodsNewFileToolTip,
    .category = SkeletalCommandCategory,
    .toolBar = SkeletalMeshEditorToolBarName,
    .reimportMenu = SkeletalMeshEditorReimportMenuName};

constexpr const MeshEditorCommandNames& NamesOf(MeshEditorKind kind) noexcept {
    return kind == MeshEditorKind::Skeletal ? SkeletalNames : StaticNames;
}

// 스킨 메시의 펼침은 열 때마다 메시의 내용 원본을 보고 채운다(11.4절 3).
Result<void> AddSkeletalReimportOptions(MenuRegistry& menus, const MenuOwnerToken& owner,
                                        const MeshEditorRegistration& windows) noexcept {
    const MeshEditorRegistration* finder = &windows;
    return menus.AddDynamicSection(
        owner, SkeletalNames.reimportMenu, {.name = MeshEditorReimportSection},
        {.menu = MenuDynamicFill::CreateLambda([finder](ui::MenuBuilder& menu,
                                                        const MenuFillContext& context) noexcept {
             const auto* editor = context.Find<AssetEditorMenuContext>();
             return FillSkeletalReimportMenu(
                 menu, context, finder->FindWindow(editor != nullptr ? editor->docks : nullptr));
         })});
}

// 창의 천 칠하기를 켜고 끄는 명령이다. 글과 도움말이 켜짐을 따른다(14.6절 1). owned는 명령 셋이다
// (목록은 셋을 참조로 쥔다 — 목록이 부서질 때 함께 놓는다).
Result<void> MapClothPaint(ui::CommandList& list, const SharedPtr<ui::CommandSet>& owned,
                           const WeakPtr<MeshEditorWindow>& weak) noexcept {
    const auto active = [weak]() noexcept {
        const SharedPtr<MeshEditorWindow> window = weak.Lock();
        return window && window->IsClothPaintActive();
    };
    return list.Map(SkeletalMeshClothPaintCommand,
                    {.execute = Delegate<void()>::CreateLambda([weak]() noexcept {
                         if (const SharedPtr<MeshEditorWindow> window = weak.Lock()) {
                             window->SetClothPaintActive(!window->IsClothPaintActive());
                         }
                     }),
                     .canExecute = Delegate<bool()>::CreateLambda([weak, owned]() noexcept {
                         const SharedPtr<MeshEditorWindow> window = weak.Lock();
                         return window && window->Clothing() != nullptr;
                     }),
                     .isChecked = Delegate<bool()>::CreateLambda(active),
                     .describe = Delegate<Text()>::CreateLambda([active]() noexcept {
                         return Text(active() ? ClothPaintDeactivateToolTip
                                              : ClothPaintActivateToolTip);
                     }),
                     .label = Delegate<Text()>::CreateLambda([active]() noexcept {
                         return Text(active() ? ClothPaintDeactivateText : ClothPaintActivateText);
                     })});
}

Result<void> RegisterToolBar(MenuRegistry& menus, const MenuOwnerToken& owner, MeshEditorKind kind,
                             const MeshEditorRegistration& windows) noexcept {
    const MeshEditorCommandNames& names = NamesOf(kind);
    const auto command = [](StringView name, Guid id, ui::VectorImageKey icon = {}) noexcept {
        return MenuEntryDesc{
            .kind = MenuEntryKind::Command, .name = name, .action = {.icon = icon}, .command = id};
    };

    // 묶음은 부모 CommonActions 바로 뒤다(UE StaticMeshEditor.cpp 955행).
    Result<void> added = menus.AddSection(owner, names.toolBar, {.name = MeshEditorToolBarSection});
    if (added) {
        added = menus.AddEntry(owner, names.toolBar, MeshEditorToolBarSection,
                               command(ReimportMeshEntry, names.reimport, ReimportMeshIcon));
    }

    if (added) {
        added = menus.RegisterMenu(owner, names.reimportMenu);
    }

    // 앞 단추에 붙은 선택지 콤보다(UE bSimpleComboBox). 글은 넘침 메뉴와 접근 이름으로만 쓰인다.
    if (added) {
        added = menus.AddEntry(owner, names.toolBar, MeshEditorToolBarSection,
                               {.kind = MenuEntryKind::SubMenu,
                                .name = ReimportOptionsEntry,
                                .label = Text(ReimportOptionsText),
                                .subMenu = names.reimportMenu,
                                .settingsCombo = true});
    }

    if (added && kind == MeshEditorKind::Skeletal) {
        added =
            menus.AddEntry(owner, names.toolBar, MeshEditorToolBarSection,
                           command(ClothPaintEntry, SkeletalMeshClothPaintCommand, ClothPaintIcon));
        if (!added) {
            return added;
        }

        return AddSkeletalReimportOptions(menus, owner, windows);
    }

    // 펼침의 차례다(UE StaticMeshEditor.cpp 960–963행).
    struct Row {
        StringView name;
        Guid id;
    };

    const Row rows[] = {
        {ReimportMeshEntry, names.reimport},
        {ReimportMeshNewFileEntry, names.reimportNewFile},
        {ReimportLodsEntry, names.reimportLods},
        {ReimportLodsNewFileEntry, names.reimportLodsNewFile},
    };
    for (const Row& row : rows) {
        if (added) {
            added = menus.AddEntry(owner, names.reimportMenu, MeshEditorReimportSection,
                                   command(row.name, row.id));
        }
    }

    return added;
}

} // namespace

Result<void> DefineMeshEditorCommands(MeshEditorKind kind, ui::CommandSet& set) noexcept {
    const MeshEditorCommandNames& names = NamesOf(kind);
    struct Row {
        Guid id;
        TextLiteral label;
        TextLiteral toolTip;
    };

    const Row rows[] = {
        {names.reimport, ReimportMeshText, ReimportMeshToolTip},
        {names.reimportNewFile, ReimportMeshNewFileText, ReimportMeshNewFileToolTip},
        {names.reimportLods, ReimportLodsText, ReimportLodsToolTip},
        {names.reimportLodsNewFile, ReimportLodsNewFileText, names.lodsNewFileToolTip},
        {SkeletalMeshClothPaintCommand, ClothPaintText, ClothPaintToolTip},
    };
    for (const Row& row : rows) {
        const bool skipped =
            row.id == SkeletalMeshClothPaintCommand && kind != MeshEditorKind::Skeletal;
        if (skipped || set.Find(row.id) != nullptr) {
            continue;
        }

        // 단축키는 없다(UE도 없다).
        if (auto added = set.Add(row.id, row.label, row.toolTip, {}, names.category); !added) {
            Log::Error(LogEditorMesh, "The mesh editor commands could not be defined ({Error})",
                       ErrorCodeName(added.Error()));
            return added;
        }
    }

    if (kind != MeshEditorKind::Skeletal) {
        auto collision = DefineMeshCollisionCommands(set, names.category);
        if (!collision) {
            Log::Error(LogEditorMesh, "The collision commands could not be defined ({Error})",
                       ErrorCodeName(collision.Error()));
            return collision;
        }

        auto views = DefineStaticMeshViewCommands(set, names.category);
        if (!views) {
            Log::Error(LogEditorMesh, "The viewport commands could not be defined ({Error})",
                       ErrorCodeName(views.Error()));
        }

        return views;
    }

    auto painting = DefineClothPaintCommands(set);
    if (!painting) {
        Log::Error(LogEditorMesh, "The cloth paint commands could not be defined ({Error})",
                   ErrorCodeName(painting.Error()));
        return painting;
    }

    auto sockets = DefineSkeletonCommands(set, names.category);
    if (!sockets) {
        Log::Error(LogEditorMesh, "The socket commands could not be defined ({Error})",
                   ErrorCodeName(sockets.Error()));
        return sockets;
    }

    auto curves = DefineCurveInfoCommands(set, names.category);
    if (!curves) {
        Log::Error(LogEditorMesh, "The curve commands could not be defined ({Error})",
                   ErrorCodeName(curves.Error()));
        return curves;
    }

    auto views = DefineSkeletalMeshViewCommands(set, names.category);
    if (!views) {
        Log::Error(LogEditorMesh, "The viewport commands could not be defined ({Error})",
                   ErrorCodeName(views.Error()));
    }

    return views;
}

Result<MenuOwnerToken> RegisterMeshEditorToolBars(MenuRegistry& menus, const ModuleLease& lease,
                                                  const MeshEditorRegistration& windows) noexcept {
    auto owner = menus.CreateOwner(MeshEditorMenuOwnerName, lease);
    Result<void> added =
        owner ? RegisterToolBar(menus, owner.Value(), MeshEditorKind::Static, windows)
              : Result<void>::Failure(owner.Error());
    if (added) {
        added = RegisterToolBar(menus, owner.Value(), MeshEditorKind::Skeletal, windows);
    }

    if (added) {
        added = RegisterMeshCollisionMenus(menus, owner.Value(), windows);
    }

    // Collision이 지은 Command 묶음에 더한다.
    if (added) {
        added = RegisterStaticMeshUvMenu(menus, owner.Value(), windows);
    }

    if (added) {
        added = RegisterMeshSocketMenus(menus, owner.Value());
    }

    if (added) {
        added = RegisterMeshPreviewToolBar(menus, owner.Value(), windows);
    }

    if (!added) {
        Log::Error(LogEditorMesh, "The mesh editor toolbars could not be registered ({Error})",
                   ErrorCodeName(added.Error()));
        return Result<MenuOwnerToken>::Failure(added.Error());
    }

    return Result<MenuOwnerToken>::Success(Move(owner.Value()));
}

Result<SharedPtr<ui::CommandList>>
MakeMeshEditorCommandList(Allocator& allocator, MeshEditorKind kind, SharedPtr<ui::CommandSet> set,
                          const ui::BindingManager& bindings,
                          const SharedPtr<MeshEditorWindow>& window) noexcept {
    if (!set || !window) {
        return Result<SharedPtr<ui::CommandList>>::Failure(ErrorCode::InvalidArgument);
    }

    auto made = SharedPtr<ui::CommandList>::TryMake(allocator, allocator, *set, bindings);
    if (!made) {
        return Result<SharedPtr<ui::CommandList>>::Failure(made.Error());
    }

    const MeshEditorCommandNames& names = NamesOf(kind);
    const WeakPtr<MeshEditorWindow> weak(window);
    struct Row {
        Guid id;
        AssetReimportMode mode;
        bool withLods;
    };

    const Row rows[] = {
        {names.reimport, AssetReimportMode::Recorded, false},
        {names.reimportNewFile, AssetReimportMode::NewFile, false},
        {names.reimportLods, AssetReimportMode::Recorded, true},
        {names.reimportLodsNewFile, AssetReimportMode::NewFile, true},
    };
    Result<void> mapped = Result<void>::Success();
    for (const Row& row : rows) {
        if (!mapped) {
            break;
        }

        // 스킨 메시는 마지막으로 읽은 내용을 다시 읽는다(11.4절 4 — 정적 메시는 늘 전체다).
        // canExecute가 셋을 쥔다(목록은 셋을 참조로 쥔다 — 목록이 부서질 때 함께 놓는다).
        mapped = made.Value()->Map(
            row.id,
            {.execute = Delegate<void()>::CreateLambda([weak, mode = row.mode,
                                                        withLods = row.withLods]() noexcept {
                 ReimportMesh(
                     weak, {.content = LastMeshContent(weak), .mode = mode, .withLods = withLods});
             }),
             .canExecute =
                 Delegate<bool()>::CreateLambda([weak, set, withLods = row.withLods]() noexcept {
                     return CanReimportMesh(
                         weak, {.content = LastMeshContent(weak), .withLods = withLods});
                 })});
    }

    if (mapped) {
        mapped = kind == MeshEditorKind::Skeletal
                     ? MapClothPaint(*made.Value(), set, weak)
                     : MapMeshCollisionCommands(*made.Value(), set, weak);
    }

    if (mapped) {
        mapped = kind == MeshEditorKind::Skeletal
                     ? MapSkeletalMeshViewCommands(*made.Value(), set, weak, allocator)
                     : MapStaticMeshViewCommands(*made.Value(), set, weak);
    }

    if (mapped) {
        window->SetViewCommands(window, made.Value());
    }

    return mapped ? Result<SharedPtr<ui::CommandList>>::Success(Move(made.Value()))
                  : Result<SharedPtr<ui::CommandList>>::Failure(mapped.Error());
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
