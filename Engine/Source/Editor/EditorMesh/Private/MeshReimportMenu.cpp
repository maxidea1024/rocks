#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MeshReimportMenu.h"
#include "Extensions/MeshEditorExtensions.h"

#include "EditorMeshLog.h"
#include "MeshLodImport.h"
#include "SkeletalContentImport.h"

#include <EditorFramework/Menus/MenuFillContext.h>
#include <EditorMesh/MeshEditorIds.h>

#include <Core/Delegate.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <Localization/Loc.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Menus/MenuBuilder.h>

namespace rocks::editor {

namespace {

// 글은 UE와 같다(SkeletalMeshEditor.cpp 536–630행, UE SkinnedMeshImporterConstants의 원본 이름).
constexpr TextLiteral ReimportContentText =
    Loc("SkeletalMeshEditor.Reimport.Content", "Reimport Content");
constexpr TextLiteral ReimportContentToolTip =
    Loc("SkeletalMeshEditor.Reimport.ContentToolTip",
        "Reimport Geometry or Skinning Weights content, this will create multi import source "
        "file.");
constexpr TextLiteral GeometryOnlyText =
    Loc("SkeletalMeshEditor.Reimport.GeometryOnly", "Geometry");
constexpr TextLiteral GeometryOnlyToolTip =
    Loc("SkeletalMeshEditor.Reimport.GeometryOnlyToolTip", "Reimport Geometry Only");
constexpr TextLiteral SkinOnlyText =
    Loc("SkeletalMeshEditor.Reimport.SkinOnly", "Skinning And Weights");
constexpr TextLiteral SkinOnlyToolTip =
    Loc("SkeletalMeshEditor.Reimport.SkinOnlyToolTip", "Reimport Skinning And Weights Only");
constexpr TextLiteral AllSourceText =
    Loc("SkeletalMeshEditor.Reimport.AllSource", "Geometry and Skinning Weights");
constexpr TextLiteral GeometrySourceText =
    Loc("SkeletalMeshEditor.Reimport.GeometrySource", "Geometry");
constexpr TextLiteral SkinSourceText =
    Loc("SkeletalMeshEditor.Reimport.SkinSource", "Skinning Weights");
constexpr TextLiteral SourceToolTip =
    Loc("SkeletalMeshEditor.Reimport.SourceToolTip", "Reimport {Name} File: {Path}");

// 펼침의 명령과 그 뜻이다(순서는 UE SkeletalMeshEditor.cpp와 같다).
struct ReimportCommand {
    Guid id;
    AssetReimportMode mode;
    bool withLods;
};

constexpr ReimportCommand ReimportCommands[] = {
    {SkeletalMeshReimportCommand, AssetReimportMode::Recorded, false},
    {SkeletalMeshReimportNewFileCommand, AssetReimportMode::NewFile, false},
    {SkeletalMeshReimportLodsCommand, AssetReimportMode::Recorded, true},
    {SkeletalMeshReimportLodsNewFileCommand, AssetReimportMode::NewFile, true},
};

// 원본 셋의 이름이다(순서도 UE와 같다).
struct ContentSource {
    SkeletalMeshContent content;
    TextLiteral name;
};

constexpr ContentSource ContentSourceRows[] = {
    {SkeletalMeshContent::All, AllSourceText},
    {SkeletalMeshContent::Geometry, GeometrySourceText},
    {SkeletalMeshContent::SkinWeights, SkinSourceText},
};

ui::MenuAction ChoiceAction(const WeakPtr<MeshEditorWindow>& weak, const MeshReimportChoice& choice,
                            Text&& toolTip) noexcept {
    return {.execute = Delegate<void()>::CreateLambda(
                [weak, choice]() noexcept { ReimportMesh(weak, choice); }),
            .canExecute = Delegate<bool()>::CreateLambda(
                [weak, choice]() noexcept { return CanReimportMesh(weak, choice); }),
            .toolTip = Move(toolTip)};
}

// 창의 임포트 가운데 하나라도 도는 중이거나 파일을 묻는 중인지다. 둘이 겹치면 파일 대화상자가
// 이어서 뜬다.
bool IsImporting(const MeshEditorWindow& window) noexcept {
    const AssetWindowReimport* reimport = window.Reimport();
    const SkeletalContentImport* import = window.ContentImport();
    const MeshLodImport* lods = window.LodImport();
    return (reimport != nullptr && reimport->IsBusy()) || (import != nullptr && import->IsBusy()) ||
           (lods != nullptr && lods->IsBusy());
}

// "Reimport Content" 하위 메뉴다. 늘 새 파일을 묻는다.
Result<void> FillContentMenu(ui::MenuBuilder& menu,
                             const WeakPtr<MeshEditorWindow>& weak) noexcept {
    menu.AddEntry(Text(GeometryOnlyText), ChoiceAction(weak,
                                                       {.content = SkeletalMeshContent::Geometry,
                                                        .mode = AssetReimportMode::NewFile},
                                                       Text(GeometryOnlyToolTip)));
    menu.AddEntry(Text(SkinOnlyText), ChoiceAction(weak,
                                                   {.content = SkeletalMeshContent::SkinWeights,
                                                    .mode = AssetReimportMode::NewFile},
                                                   Text(SkinOnlyToolTip)));
    return Result<void>::Success();
}

// 명령 하나의 하위 메뉴다: 원본 셋 가운데 다시 읽을 것을 고른다.
Result<void> FillSourceMenu(ui::MenuBuilder& menu, const WeakPtr<MeshEditorWindow>& weak,
                            const ReimportCommand& command) noexcept {
    const SharedPtr<MeshEditorWindow> window = weak.Lock();
    const SkeletalContentImport* import = window ? window->ContentImport() : nullptr;
    if (import == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    String path(window->GetAllocator());
    for (const ContentSource& source : ContentSourceRows) {
        // 경로를 몰라도 고를 수는 있다(누르면 파일을 묻거나 까닭을 알린다).
        path.Clear();
        if (auto found = import->SourceFile(source.content, path); !found) {
            Log::Warning(LogEditorMesh, "The source file of '{Source}' could not be read ({Error})",
                         Text(source.name).SourcePattern(), ErrorCodeName(found.Error()));
            path.Clear();
        }

        menu.AddEntry(
            Text(source.name),
            ChoiceAction(
                weak,
                {.content = source.content, .mode = command.mode, .withLods = command.withLods},
                SourceToolTip.Format(
                    {{"Name", Text(source.name)}, {"Path", Text::FromValue(path.View())}})));
    }

    return Result<void>::Success();
}

// 성공한 뒤 따로 넣은 LOD를 모두 다시 임포트하는 끝 알림이다.
AssetWindowReimport::DoneCallback ThenCustomLods(const WeakPtr<MeshEditorWindow>& weak) noexcept {
    return AssetWindowReimport::DoneCallback::CreateLambda([weak](bool reimported) noexcept {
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

} // namespace

SkeletalMeshContent LastMeshContent(const WeakPtr<MeshEditorWindow>& weak) noexcept {
    const SharedPtr<MeshEditorWindow> window = weak.Lock();
    const SkeletalContentImport* import = window ? window->ContentImport() : nullptr;
    if (import == nullptr) {
        return SkeletalMeshContent::All;
    }

    auto sources = import->ReadSources();
    return sources ? sources.Value().last : SkeletalMeshContent::All;
}

bool CanReimportMesh(const WeakPtr<MeshEditorWindow>& weak,
                     const MeshReimportChoice& choice) noexcept {
    const SharedPtr<MeshEditorWindow> window = weak.Lock();
    if (!window || IsImporting(*window)) {
        return false;
    }

    const MeshLodImport* lods = window->LodImport();
    if (choice.withLods && (lods == nullptr || !lods->CanImport())) {
        return false;
    }

    const SkeletalContentImport* import = window->ContentImport();
    if (choice.content != SkeletalMeshContent::All) {
        return import != nullptr && import->CanImport();
    }

    const AssetWindowReimport* reimport = window->Reimport();
    return reimport != nullptr && reimport->CanReimport();
}

void ReimportMesh(const WeakPtr<MeshEditorWindow>& weak,
                  const MeshReimportChoice& choice) noexcept {
    const SharedPtr<MeshEditorWindow> window = weak.Lock();
    if (!window) {
        return;
    }

    AssetWindowReimport* reimport = window->Reimport();
    SkeletalContentImport* import = window->ContentImport();
    const bool whole = choice.content == SkeletalMeshContent::All;
    if (whole ? reimport == nullptr : import == nullptr) {
        return;
    }

    if (IsImporting(*window)) {
        Log::Warning(LogEditorMesh,
                     "The mesh reimport could not start because another import is running");
        return;
    }

    // 재임포트의 Transaction은 셸이 연다.
    if (whole && !window->Extensions().BeforeMeshEdit("Reimport")) {
        return;
    }

    AssetWindowReimport::DoneCallback done;
    if (choice.withLods) {
        done = ThenCustomLods(weak);
    }

    // 시작한 뒤의 실패는 창으로 알린다. 여기 오는 것은 시작하지 못한 까닭이다.
    auto requested = whole ? reimport->Request(choice.mode, Move(done))
                           : import->Import(choice.content, choice.mode, Move(done));
    if (!requested) {
        Log::Warning(LogEditorMesh, "The mesh reimport could not start ({Error})",
                     ErrorCodeName(requested.Error()));
    }
}

Result<void> FillSkeletalReimportMenu(ui::MenuBuilder& menu, const MenuFillContext& context,
                                      const SharedPtr<MeshEditorWindow>& window) noexcept {
    const SkeletalContentImport* import = window ? window->ContentImport() : nullptr;
    if (import == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto sources = import->ReadSources();
    if (!sources) {
        return Result<void>::Failure(sources.Error());
    }

    const WeakPtr<MeshEditorWindow> weak(window);
    for (const ReimportCommand& command : ReimportCommands) {
        const ui::CommandList* commands = context.FindCommands(command.id);
        const ui::CommandInfo* info =
            commands != nullptr ? commands->Definitions().Find(command.id) : nullptr;
        if (info == nullptr) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        if (!sources.Value().separate) {
            menu.AddCommand(command.id, *commands);
            continue;
        }

        menu.AddSubMenu(info->label,
                        ui::MenuFill::CreateLambda([weak, &command](ui::MenuBuilder& sub) noexcept {
                            return FillSourceMenu(sub, weak, command);
                        }),
                        {.toolTip = info->description.Clone()});
    }

    if (!sources.Value().separate) {
        menu.AddSubMenu(Text(ReimportContentText),
                        ui::MenuFill::CreateLambda([weak](ui::MenuBuilder& sub) noexcept {
                            return FillContentMenu(sub, weak);
                        }),
                        {.toolTip = Text(ReimportContentToolTip)});
    }

    return Result<void>::Success();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
