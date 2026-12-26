#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialInstanceWindow.h"

#include "../Apply/MaterialApplyFlow.h"
#include "../EditorMaterialLog.h"
#include "../Functions/MaterialFunctionInstancePreviewWriter.h"
#include "../Functions/MaterialFunctionInstanceStandIn.h"
#include "../Functions/MaterialFunctionOutputs.h"
#include "../Functions/MaterialSubject.h"
#include "../MaterialDependencies.h"
#include "../NodeTitles/MaterialAssetTitles.h"
#include "../Preview/MaterialPreview.h"
#include "MaterialInstanceDetails.h"
#include "MaterialInstanceEditing.h"
#include "MaterialInstanceErrors.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorFramework/Shell/AssetEditorExtension.h>
#include <EditorFramework/Shell/ShellAppliedEdits.h>
#include <Object/ObjectRegistry.h>
#include <ToolElements/Docking/DockManager.h>

// 함수 인스턴스 창의 적용한 상태와 미리보기 사본이다(Docs/Design/MaterialEditor 15.7절). 머티리얼
// 인스턴스의 편집은 바로 보이므로 이 창에는 적용이 없다.
namespace rocks::editor {

namespace {

bool SameAssets(Span<const AssetId> left, Span<const AssetId> right) noexcept {
    bool isSame = left.Size() == right.Size();
    for (usize index = 0; isSame && index < left.Size(); ++index) {
        isSame = left[index] == right[index];
    }

    return isSame;
}

} // namespace

Result<void> MaterialInstanceWindow::BuildApply(const MaterialInstanceWindowArgs& args) noexcept {
    if (!isFunction_) {
        return Result<void>::Success();
    }

    auto sources = UniquePtr<MaterialDependencies>::TryMake(allocator_, allocator_, appliedEdits_);
    if (!sources) {
        return Result<void>::Failure(sources.Error());
    }

    previewSources_ = Move(sources.Value());
    if (auto tracked = TrackPreviewSources(); !tracked) {
        return tracked;
    }

    auto flow = SharedPtr<MaterialApplyFlow>::TryMake(allocator_, allocator_);
    if (!flow) {
        return Result<void>::Failure(flow.Error());
    }

    apply_ = Move(flow.Value());
    return apply_->Start(
        {.edits = appliedEdits_,
         .material = asset_,
         .subject = MaterialApplySubject::FunctionInstance,
         .writer = MakeMaterialFunctionInstancePreviewWriter(appliedEdits_),
         .base = MakeMaterialFunctionInstancePreviewBase(asset_, appliedEdits_),
         .preferences = args.preferences,
         .shaper = args.editor->details.shaper,
         .anchor = WeakPtr<ui::Element>(SharedPtr<ui::Element>(docks_)),
         .readErrors = MaterialApplyFlow::ReadErrors::CreateLambda(
             [this](MaterialApplyErrors& out) noexcept { return ReadApplyErrors(out); }),
         .readName = Delegate<Result<void>(String&)>::CreateLambda([this](String& out) noexcept {
             const auto named = ReadMaterialAssetName(allocator_, assets_->Service().Index(),
                                                      assets_->Packages(), asset_, out);
             if (!named) {
                 return Result<void>::Failure(named.Error());
             }

             return named.Value() ? Result<void>::Success()
                                  : Result<void>::Failure(ErrorCode::NotFound);
         })});
}

Result<void> MaterialInstanceWindow::TrackPreviewSources() noexcept {
    const Span<const AssetId> assets = editing_->StandIn()->Assets();
    previewAssets_.Clear();
    if (auto copied = previewAssets_.TryAppend(assets); !copied) {
        return copied;
    }

    return previewSources_->Track(assets_->Packages(), assets);
}

Result<void> MaterialInstanceWindow::ReadApplyErrors(MaterialApplyErrors& out) noexcept {
    // 번역 대상을 모르면 볼 수 없다. 까닭은 등록이 로그에 남겼다.
    if (!errors_) {
        return Result<void>::Success();
    }

    UpdateErrors();
    if (WantsErrors()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    out.count = errors_->Count();
    if (out.count == 0) {
        return Result<void>::Success();
    }

    String line(allocator_);
    if (auto copied = line.TryAssign(errors_->First()); !copied) {
        return copied;
    }

    return out.lines.TryPushBack(Move(line));
}

void MaterialInstanceWindow::UpdateApply() noexcept {
    if (!apply_) {
        return;
    }

    // 인스턴스의 값은 셸이 따라간다. 바탕 함수나 조상이 바뀐 것은 여기서 알린다.
    if (!SameAssets(previewAssets_.View(), editing_->StandIn()->Assets()) ||
        previewSources_->HasChanges(assets_->Packages())) {
        if (auto tracked = TrackPreviewSources(); !tracked) {
            Log::Warning(
                LogEditorMaterial,
                "The sources of the function instance preview could not be noted ({Error})",
                ErrorCodeName(tracked.Error()));
        }

        apply_->RenewPreview();
    }

    if (outputRevision_ != editing_->Revision()) {
        outputRevision_ = editing_->Revision();
        ShowFunctionOutput();
    }
}

void MaterialInstanceWindow::ShowFunctionOutput() noexcept {
    const ObjectHandle function = editing_->StandIn()->Function();
    ObjectRegistry& registry = assets_->Packages().Registry();
    if (function.IsNull()) {
        // 미리보기가 까닭을 보이고 있다.
        return;
    }

    Array<Guid> outputs(allocator_);
    {
        const auto subject =
            MaterialSubject::Read(registry, assets_->Packages().Access(), function);
        const Result<void> listed =
            subject ? ListMaterialFunctionOutputs(subject.Value().Graph(), subject.Value().Layout(),
                                                  *registry.Names(), outputs)
                    : Result<void>::Failure(subject.Error());
        if (!listed) {
            Log::Warning(LogEditorMaterial,
                         "The outputs of the material function could not be read ({Error})",
                         ErrorCodeName(listed.Error()));
            return;
        }
    }

    // 노드를 옮긴다고 보이는 출력이 바뀌지 않게, 있는 동안은 그대로 둔다.
    if (outputs.Contains(shownOutput_)) {
        return;
    }

    const Guid output = outputs.IsEmpty() ? Guid{} : outputs[0];
    if (apply_->SetViewedNode(output)) {
        shownOutput_ = output;
        preview_->SetViewedNode(output, Text());
    }
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
