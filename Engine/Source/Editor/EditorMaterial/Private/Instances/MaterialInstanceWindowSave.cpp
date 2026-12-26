#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialInstanceWindow.h"

#include "../EditorMaterialLog.h"
#include "../Functions/MaterialFunctionInstanceSettings.h"
#include "../Layers/MaterialLayerChildValues.h"
#include "MaterialInstanceCreation.h"
#include "MaterialInstanceDetails.h"
#include "MaterialInstanceEditing.h"
#include "MaterialInstancePreview.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/LogicalPath.h>
#include <Core/Delegate.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/AssetOperationReport.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorFramework/Shell/AssetEditorWindow.h>
#include <EditorFramework/Shell/PathPickerMode.h>
#include <EditorFramework/Shell/ShellAssetBrowsing.h>
#include <EditorFramework/Shell/ShellPathDialogArgs.h>
#include <Localization/Loc.h>
#include <ToolElements/Docking/DockManager.h>
#include <UiFramework/Notifications/NotificationInfo.h>

// 인스턴스 창의 Save Sibling과 Save Child다(Docs/Design/MaterialEditor 15.5절 15).
namespace rocks::editor {

namespace {

constexpr TextLiteral InstanceSaveTitleText =
    Loc("MaterialEditor.Instance.SaveTitle", "Save Asset As");
constexpr TextLiteral InstanceSaveFailedText =
    Loc("MaterialEditor.Instance.SaveFailed", "The material instance was not saved");
constexpr TextLiteral FunctionInstanceSaveFailedText = Loc(
    "MaterialEditor.FunctionInstance.SaveFailed", "The material function instance was not saved");
// undo 이름이다. 자리의 함수를 바꾸는 다른 편집과 같다.
constexpr StringView PlaceLayerChildTitle = "Set Layer or Blend Asset";
constexpr TextLiteral InstancePathTakenText =
    Loc("MaterialEditor.Instance.PathTaken", "An asset already exists at {Path}.");
constexpr TextLiteral InstanceSavedText = Loc("MaterialEditor.Instance.Saved", "Saved {Name}");
constexpr TextLiteral InstanceShowSavedText =
    Loc("MaterialEditor.Instance.ShowSaved", "Show in Asset Browser");

// 물은 경로를 쓸 수 있는지 본다. 다른 이름으로 조용히 만들지 않는다.
Result<void> CheckInstancePath(EditorAssetSession& session, StringView path,
                               AssetOperationReport& report) noexcept {
    const Result<bool> isFree = session.IsPathAvailable(path, report);
    if (!isFree) {
        return Result<void>::Failure(isFree.Error());
    }

    return isFree.Value() ? Result<void>::Success()
                          : Result<void>::Failure(ErrorCode::AlreadyExists);
}

} // namespace

void MaterialInstanceWindow::SaveSibling() noexcept {
    (void)AskPath(SaveKind::Sibling);
}

void MaterialInstanceWindow::SaveChild() noexcept {
    (void)AskPath(SaveKind::Child);
}

Result<void> MaterialInstanceWindow::AskPath(SaveKind kind) noexcept {
    if (released_ || browsing_ == nullptr || browsing_->IsPathDialogOpen()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // UE처럼 형제는 부모의, 자식은 이 인스턴스의 이름과 폴더에서 시작한다.
    AssetId base = asset_;
    if (kind == SaveKind::Sibling) {
        const Result<AssetId> parent =
            isFunction_ ? ReadFunctionInstanceParent(assets_->Packages(), instance_)
                        : ReadMaterialInstanceParent(assets_->Packages(), instance_);
        if (parent && !parent.Value().IsNull()) {
            base = parent.Value();
        }
    }

    return AskPathFrom(
        base, PathChosen::CreateLambda([weak = WeakFromThis(), kind](StringView path) noexcept {
            if (const SharedPtr<MaterialInstanceWindow> window = weak.Lock()) {
                window->SaveTo(kind, path);
            }
        }));
}

Result<void> MaterialInstanceWindow::AskPathFrom(AssetId base, PathChosen&& onChosen) noexcept {
    if (released_ || browsing_ == nullptr || browsing_->IsPathDialogOpen()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    String folder(allocator_);
    String name(allocator_);
    Result<void> asked = SuggestMaterialInstancePath(*assets_, base, folder, name);
    if (asked) {
        asked = browsing_->OpenPathDialog(*docks_,
                                          {.title = Text(InstanceSaveTitleText),
                                           .mode = PathPickerMode::AssetName,
                                           .defaultFolder = folder.View(),
                                           .defaultName = name.View()},
                                          Move(onChosen));
    }

    if (!asked) {
        Log::Error(LogEditorMaterial,
                   "The path of the new material instance could not be asked for ({Error})",
                   ErrorCodeName(asked.Error()));
        if (window_ != nullptr) {
            window_->ShowError(SaveFailedText(), Text::FromValue(ErrorCodeName(asked.Error())));
        }
    }

    return asked;
}

Text MaterialInstanceWindow::SaveFailedText() const noexcept {
    return Text(isFunction_ ? FunctionInstanceSaveFailedText : InstanceSaveFailedText);
}

void MaterialInstanceWindow::SaveTo(SaveKind kind, StringView path) noexcept {
    if (!released_) {
        ShowSaved(kind == SaveKind::Sibling ? SaveSiblingTo(path) : SaveChildTo(path), path,
                  SaveFailedText());
    }
}

void MaterialInstanceWindow::ShowSaved(const Result<AssetId>& made, StringView path,
                                       const Text& failed) noexcept {
    if (made) {
        NotifySaved(made.Value());
        return;
    }

    if (window_ != nullptr) {
        window_->ShowError(failed, made.Error() == ErrorCode::AlreadyExists
                                       ? Text::Format(Text(InstancePathTakenText),
                                                      {{"Path", Text::FromValue(path)}})
                                       : Text::FromValue(ErrorCodeName(made.Error())));
    }
}

Result<AssetId> MaterialInstanceWindow::SaveSiblingTo(StringView path) noexcept {
    if (released_) {
        return Result<AssetId>::Failure(ErrorCode::NotReady);
    }

    // 미룬 편집을 원본에 쓴 뒤 복사한다.
    editing_->Flush();
    AssetOperationReport report(allocator_);
    const Result<void> checked = CheckInstancePath(*assets_, path, report);
    Result<AssetId> made = checked ? CopyMaterialInstance(*assets_, asset_, path, report)
                                   : Result<AssetId>::Failure(checked.Error());
    if (!made) {
        Log::Error(LogEditorMaterial,
                   "The material instance '{Path}' could not be copied ({Error}, {Diagnostic})",
                   path, ErrorCodeName(made.Error()), AssetDiagnosticName(report.diagnostic.code));
    }

    return made;
}

Result<AssetId> MaterialInstanceWindow::SaveChildTo(StringView path) noexcept {
    if (released_) {
        return Result<AssetId>::Failure(ErrorCode::NotReady);
    }

    editing_->Flush();
    AssetOperationReport report(allocator_);
    const Result<void> checked = CheckInstancePath(*assets_, path, report);
    Result<AssetId> made =
        checked ? CreateMaterialInstance(
                      *assets_, {.path = path, .parent = asset_, .parametersFrom = asset_}, report)
                : Result<AssetId>::Failure(checked.Error());
    if (!made) {
        Log::Error(LogEditorMaterial,
                   "The material instance '{Path}' could not be created ({Error}, {Diagnostic})",
                   path, ErrorCodeName(made.Error()), AssetDiagnosticName(report.diagnostic.code));
    }

    return made;
}

void MaterialInstanceWindow::SaveLayerChild(Guid layerId, MaterialLayerSlot slot) noexcept {
    if (released_) {
        return;
    }

    const MaterialLayerStackView& stack = editing_->Layers().own;
    const AssetId function{MaterialLayerFunctionAt(stack, FindMaterialLayer(stack, layerId), slot)};
    if (function.IsNull()) {
        return;
    }

    (void)AskPathFrom(function, PathChosen::CreateLambda([weak = WeakFromThis(), layerId,
                                                          slot](StringView path) noexcept {
                          const SharedPtr<MaterialInstanceWindow> window = weak.Lock();
                          if (window && !window->released_) {
                              window->ShowSaved(window->SaveLayerChildTo(path, layerId, slot), path,
                                                Text(FunctionInstanceSaveFailedText));
                          }
                      }));
}

Result<AssetId> MaterialInstanceWindow::SaveLayerChildTo(StringView path, Guid layerId,
                                                         MaterialLayerSlot slot) noexcept {
    using SaveResult = Result<AssetId>;
    if (released_) {
        return SaveResult::Failure(ErrorCode::NotReady);
    }

    // 묻는 사이 고친 것까지 담는다.
    editing_->Flush();
    const MaterialLayerStackView& stack = editing_->Layers().own;
    const AssetId function{MaterialLayerFunctionAt(stack, FindMaterialLayer(stack, layerId), slot)};
    if (function.IsNull()) {
        return SaveResult::Failure(ErrorCode::NotFound);
    }

    // 노드의 목록에 없는 함수를 넣으면 번역이 거절한다.
    const bool isPlaced = !editing_->Layers().choices.isLimited;
    if (isPlaced && editing_->AreLayersReadOnly()) {
        return SaveResult::Failure(ErrorCode::PermissionDenied);
    }

    const MaterialLayerScope scope{slot == MaterialLayerSlot::Layer
                                       ? material::ParameterScopeKind::Layer
                                       : material::ParameterScopeKind::LayerBlend,
                                   layerId};
    Array<MaterialParameterAssignment> values(allocator_);
    if (auto read = CollectMaterialLayerChildValues(editing_->Rows(), scope, values); !read) {
        return SaveResult::Failure(read.Error());
    }

    AssetOperationReport report(allocator_);
    const Result<void> checked = CheckInstancePath(*assets_, path, report);
    SaveResult made =
        checked
            ? CreateMaterialInstance(
                  *assets_, {.path = path, .parent = function, .parameters = values.View()}, report)
            : SaveResult::Failure(checked.Error());
    if (!made) {
        Log::Error(LogEditorMaterial,
                   "The function instance '{Path}' could not be created ({Error}, {Diagnostic})",
                   path, ErrorCodeName(made.Error()), AssetDiagnosticName(report.diagnostic.code));
        return made;
    }

    if (!isPlaced) {
        return made;
    }

    // 자리의 override는 함수가 바뀌면서 지워진다.
    using Change = Delegate<Result<bool>(MaterialLayerStackView&)>;
    const Guid child = made.Value().value;
    const auto placed = editing_->EditLayers(
        PlaceLayerChildTitle,
        Change::CreateLambda([layerId, slot, child](MaterialLayerStackView& at) noexcept {
            return Result<bool>::Success(
                SetMaterialLayerFunction(at, FindMaterialLayer(at, layerId), slot, child));
        }));
    if (!placed) {
        Log::Error(LogEditorMaterial,
                   "The new function instance '{Path}' could not be put in its layer ({Error})",
                   path, ErrorCodeName(placed.Error()));
    }

    return made;
}

void MaterialInstanceWindow::NotifySaved(AssetId asset) noexcept {
    if (window_ == nullptr) {
        return;
    }

    String path(allocator_);
    auto name = Result<LogicalPath>::Failure(ErrorCode::NotFound);
    if (ReadPath(asset, path)) {
        name = ParseLogicalPath(allocator_, path.View());
    }

    ui::NotificationInfo notice(allocator_);
    notice.text =
        Text::Format(Text(InstanceSavedText),
                     {{"Name", Text::FromValue(name ? name.Value().Name() : path.View())}});
    notice.defaultState = ui::NotificationCompletionState::Success;
    notice.hyperlinkText = Text(InstanceShowSavedText);
    // 알림은 창이 닫힌 뒤에도 남는다. 셸 서비스는 알림보다 오래 산다.
    notice.onHyperlink = Delegate<void()>::CreateLambda([browsing = browsing_, asset]() noexcept {
        if (browsing != nullptr) {
            (void)browsing->ShowAsset(asset);
        }
    });
    window_->Notify(Move(notice), false);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
