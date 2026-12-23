#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MeshEditorCommands.h"

#include "EditorMeshLog.h"
#include "MeshLodImport.h"

#include <EditorFramework/Menus/MenuEntryDesc.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Menus/MenuSectionDesc.h>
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

// 창이 살아 있고 내용을 놓지 않았으면 그 재임포트다.
AssetWindowReimport* ReimportOf(const WeakPtr<MeshEditorWindow>& weak) noexcept {
    const SharedPtr<MeshEditorWindow> window = weak.Lock();
    return window ? window->Reimport() : nullptr;
}

// 창이 살아 있고 내용을 놓지 않았으면 그 LOD 임포트다.
MeshLodImport* LodImportOf(const WeakPtr<MeshEditorWindow>& weak) noexcept {
    const SharedPtr<MeshEditorWindow> window = weak.Lock();
    return window ? window->LodImport() : nullptr;
}

// 기본 메시를 재임포트한다. withLods면 성공한 뒤 따로 넣은 LOD를 모두 다시 임포트한다.
void RequestReimport(const WeakPtr<MeshEditorWindow>& weak, AssetReimportMode mode,
                     bool withLods) noexcept {
    AssetWindowReimport* reimport = ReimportOf(weak);
    if (reimport == nullptr) {
        return;
    }

    // 시작한 뒤의 실패는 host가 창으로 알린다. 여기 오는 것은 시작하지 못한 까닭이다.
    AssetWindowReimport::DoneCallback done;
    if (withLods) {
        done = AssetWindowReimport::DoneCallback::CreateLambda([weak](bool reimported) noexcept {
            // 임포트가 끝날 때까지 창을 쥔다.
            const SharedPtr<MeshEditorWindow> window = weak.Lock();
            MeshLodImport* lods = reimported && window ? window->LodImport() : nullptr;
            auto started = lods != nullptr ? lods->ImportCustomLods() : Result<void>::Success();
            if (!started) {
                Log::Warning(LogEditorMesh, "The custom LODs could not be reimported ({Error})",
                             ErrorCodeName(started.Error()));
            }
        });
    }

    if (auto requested = reimport->Request(mode, Move(done)); !requested) {
        Log::Warning(LogEditorMesh, "The mesh reimport could not start ({Error})",
                     ErrorCodeName(requested.Error()));
    }
}

Result<void> RegisterToolBar(MenuRegistry& menus, const MenuOwnerToken& owner,
                             const MeshEditorCommandNames& names) noexcept {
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
    };
    for (const Row& row : rows) {
        if (set.Find(row.id) != nullptr) {
            continue;
        }

        // 단축키는 없다(UE도 없다).
        if (auto added = set.Add(row.id, row.label, row.toolTip, {}, names.category); !added) {
            Log::Error(LogEditorMesh, "The mesh editor commands could not be defined ({Error})",
                       ErrorCodeName(added.Error()));
            return added;
        }
    }

    return Result<void>::Success();
}

Result<MenuOwnerToken> RegisterMeshEditorToolBars(MenuRegistry& menus,
                                                  const ModuleLease& lease) noexcept {
    auto owner = menus.CreateOwner(MeshEditorMenuOwnerName, lease);
    Result<void> added = owner ? RegisterToolBar(menus, owner.Value(), StaticNames)
                               : Result<void>::Failure(owner.Error());
    if (added) {
        added = RegisterToolBar(menus, owner.Value(), SkeletalNames);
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

        // canExecute가 셋을 쥔다(목록은 셋을 참조로 쥔다 — 목록이 부서질 때 함께 놓는다).
        mapped = made.Value()->Map(
            row.id, {.execute = Delegate<void()>::CreateLambda(
                         [weak, mode = row.mode, withLods = row.withLods]() noexcept {
                             RequestReimport(weak, mode, withLods);
                         }),
                     .canExecute = Delegate<bool()>::CreateLambda(
                         [weak, set, withLods = row.withLods]() noexcept {
                             const AssetWindowReimport* reimport = ReimportOf(weak);
                             const MeshLodImport* lods = LodImportOf(weak);
                             return reimport != nullptr && reimport->CanReimport() &&
                                    (!withLods || (lods != nullptr && lods->CanImport()));
                         })});
    }

    return mapped ? Result<SharedPtr<ui::CommandList>>::Success(Move(made.Value()))
                  : Result<SharedPtr<ui::CommandList>>::Failure(mapped.Error());
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
