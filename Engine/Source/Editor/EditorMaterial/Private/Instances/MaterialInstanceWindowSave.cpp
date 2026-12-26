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

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Delegate.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/AssetOperationReport.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorFramework/Shell/ShellAssetBrowsing.h>
#include <ToolElements/Docking/DockManager.h>

// 인스턴스 창의 Save Sibling과 Save Child다(Docs/Design/MaterialEditor 15.5절 15).
namespace rocks::editor {

namespace {

// undo 이름이다. 자리의 함수를 바꾸는 다른 편집과 같다.
constexpr StringView PlaceLayerChildTitle = "Set Layer or Blend Asset";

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

    return AskPathFrom(base, PathDialogCallback::CreateLambda([weak = WeakFromThis(),
                                                               kind](StringView path) noexcept {
                           if (const SharedPtr<MaterialInstanceWindow> window = weak.Lock()) {
                               window->SaveTo(kind, path);
                           }
                       }));
}

Result<void> MaterialInstanceWindow::AskPathFrom(AssetId base,
                                                 PathDialogCallback&& onChosen) noexcept {
    return released_ ? Result<void>::Failure(ErrorCode::NotReady)
                     : AskMaterialInstancePath(allocator_, Saving(), *docks_, base,
                                               SaveFailedText(), Move(onChosen));
}

MaterialInstanceSaving MaterialInstanceWindow::Saving() const noexcept {
    return {.assets = assets_, .browsing = browsing_, .window = window_};
}

Text MaterialInstanceWindow::SaveFailedText() const noexcept {
    return MaterialInstanceSaveFailedText(isFunction_);
}

void MaterialInstanceWindow::SaveTo(SaveKind kind, StringView path) noexcept {
    if (!released_) {
        ShowMaterialInstanceSaved(allocator_, Saving(),
                                  kind == SaveKind::Sibling ? SaveSiblingTo(path)
                                                            : SaveChildTo(path),
                                  path, SaveFailedText());
    }
}

Result<AssetId> MaterialInstanceWindow::SaveSiblingTo(StringView path) noexcept {
    if (released_) {
        return Result<AssetId>::Failure(ErrorCode::NotReady);
    }

    // 미룬 편집을 원본에 쓴 뒤 복사한다.
    editing_->Flush();
    AssetOperationReport report(allocator_);
    const Result<void> checked = CheckNewMaterialInstancePath(*assets_, path, report);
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
    return SaveNewMaterialInstance(allocator_, *assets_,
                                   {.path = path, .parent = asset_, .parametersFrom = asset_});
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

    (void)AskPathFrom(function, PathDialogCallback::CreateLambda([weak = WeakFromThis(), layerId,
                                                                  slot](StringView path) noexcept {
                          const SharedPtr<MaterialInstanceWindow> window = weak.Lock();
                          if (window && !window->released_) {
                              ShowMaterialInstanceSaved(
                                  window->allocator_, window->Saving(),
                                  window->SaveLayerChildTo(path, layerId, slot), path,
                                  MaterialInstanceSaveFailedText(true));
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

    SaveResult made = SaveNewMaterialInstance(
        allocator_, *assets_, {.path = path, .parent = function, .parameters = values.View()});
    if (!made || !isPlaced) {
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

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
