#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialInstanceWindow.h"

#include "../EditorMaterialLog.h"
#include "../Functions/MaterialFunctionInstanceStandIn.h"
#include "../NodeTitles/MaterialAssetTitles.h"
#include "../Preview/MaterialPreview.h"
#include "MaterialInstanceEditing.h"
#include "MaterialInstanceErrors.h"

#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Delegate.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorFramework/Shell/AssetEditorExtension.h>
#include <EditorFramework/Shell/ShellAppliedEdits.h>
#include <EditorViewport/EditorPreviewAlert.h>
#include <EditorViewport/EditorPreviewViewport.h>
#include <Localization/Loc.h>
#include <ShaderCompiler/DevelopmentMaterialBundles.h>

// 인스턴스 창의 viewport에 보이는 경고다(Docs/Design/MaterialEditor 15.5c절): 셰이더 오류의 띠와
// 저장된 판을 보인다는 알림이다.
namespace rocks::editor {

namespace {

constexpr TextLiteral InstanceErrorsText =
    Loc("MaterialEditor.Instance.HasErrors", "This material instance has errors.");
constexpr TextLiteral InstanceParentErrorsText =
    Loc("MaterialEditor.Instance.ParentHasErrors", "The parent material has errors.");
constexpr TextLiteral InstanceSharedErrorsText =
    Loc("MaterialEditor.Instance.ShadersHaveErrors", "The shaders of this material have errors.");
constexpr TextLiteral FunctionInstanceErrorsText =
    Loc("MaterialEditor.FunctionInstance.HasErrors", "This material function instance has errors.");
constexpr TextLiteral FunctionInstanceParentErrorsText =
    Loc("MaterialEditor.FunctionInstance.ParentHasErrors", "The parent function has errors.");
constexpr TextLiteral FunctionInstanceSharedErrorsText =
    Loc("MaterialEditor.FunctionInstance.ShadersHaveErrors",
        "The shaders of this material function have errors.");
constexpr TextLiteral InstanceMoreErrorsText =
    Loc("MaterialEditor.Instance.MoreErrors", "{First} (and {Count} more)",
        {.note = "First is the first shader error. Count is the number of the other errors."});
constexpr TextLiteral InstanceOpenOwnerText = Loc(
    "MaterialEditor.Instance.OpenErrorOwner", "Open {Name}",
    {.note = "A link that opens the parent material or function. Name is the name of that asset."});
constexpr TextLiteral InstanceOpenParentText =
    Loc("MaterialEditor.Instance.OpenErrorParent", "Open Parent");

} // namespace

Result<void> MaterialInstanceWindow::BuildErrors(const MaterialInstanceWindowArgs& args) noexcept {
    // 번역 대상을 모르면 오류를 볼 수 없다. 까닭은 등록이 로그에 남겼다.
    if (!args.target) {
        return Result<void>::Success();
    }

    auto errors = UniquePtr<MaterialInstanceErrors>::TryMake(
        allocator_, allocator_,
        MaterialDiagnosis::Sources{.packages = assets_->Packages(),
                                   .catalog = *args.catalog,
                                   .material = instance_,
                                   .target = *args.target,
                                   .shaders = &shader::DevelopmentMaterialBundles(),
                                   .applied = args.editor->appliedEdits,
                                   .edited = isFunction_ ? asset_ : AssetId{},
                                   .standIn = editing_->StandIn()},
        editing_->StandIn());
    if (!errors) {
        return Result<void>::Failure(errors.Error());
    }

    errors_ = Move(errors.Value());
    return Result<void>::Success();
}

bool MaterialInstanceWindow::WantsErrors() const noexcept {
    // 끄는 중의 값은 놓은 뒤에 본다. 부모와 함수는 적용한 판을 보므로 미리보기와 같다.
    return errors_ && !editing_->IsDragging() && errors_->HasWork(editing_->Revision());
}

void MaterialInstanceWindow::UpdateErrors() noexcept {
    if (!errors_) {
        return;
    }

    // 링크에 보이는 이름은 색인이 바뀌면 다를 수 있다.
    const uint64 index = assets_->Service().Index().Revision();
    const bool isNameStale = !errors_->Owner().IsNull() && index != shownErrorsIndex_;
    if ((WantsErrors() && errors_->Update(editing_->Revision())) || isNameStale) {
        shownErrorsIndex_ = index;
        ShowErrors();
    }
}

void MaterialInstanceWindow::ShowErrors() noexcept {
    EditorPreviewAlert alert;
    if (errors_->Count() != 0) {
        const Text first = Text::FromValue(errors_->First());
        const uint64 others = errors_->Count() - 1;
        alert.detail = others == 0 ? first.Clone()
                                   : Text::Format(Text(InstanceMoreErrorsText),
                                                  {{"First", first.Clone()}, {"Count", others}});
        const AssetId owner = errors_->Owner();
        const TextLiteral& shared =
            isFunction_ ? FunctionInstanceSharedErrorsText : InstanceSharedErrorsText;
        const TextLiteral& own = isFunction_ ? FunctionInstanceErrorsText : InstanceErrorsText;
        const TextLiteral& parent =
            isFunction_ ? FunctionInstanceParentErrorsText : InstanceParentErrorsText;
        alert.message = Text(!errors_->IsOwnerKnown() ? shared : owner.IsNull() ? own : parent);
        if (!owner.IsNull() && openAsset_.IsBound()) {
            String name(allocator_);
            const auto named = ReadMaterialAssetName(allocator_, assets_->Service().Index(),
                                                     assets_->Packages(), owner, name);
            alert.link = named && named.Value()
                             ? Text::Format(Text(InstanceOpenOwnerText),
                                            {{"Name", Text::FromValue(name.View())}})
                             : Text(InstanceOpenParentText);
            // 띠는 창보다 오래 살 수 있다.
            alert.onLink = Delegate<void()>::CreateLambda([weak = WeakFromThis()]() noexcept {
                if (const SharedPtr<MaterialInstanceWindow> self = weak.Lock()) {
                    self->OpenErrorOwner();
                }
            });
        }
    }

    // 함수는 부르는 머티리얼에서 컴파일하므로 셰이더 수가 뜻이 없다(UE에도 없다).
    preview_->SetShaderCount(isFunction_ ? 0 : errors_->ShaderCount());
    preview_->Viewport()->SetAlert(Move(alert));
}

void MaterialInstanceWindow::OpenErrorOwner() noexcept {
    if (released_ || !errors_ || errors_->Owner().IsNull()) {
        return;
    }

    // 여는 동안 errors_가 바뀔 수 있어 먼저 읽는다. 실패는 여는 쪽이 알린다.
    const TypeId type = errors_->OwnerType();
    const AssetId owner = errors_->Owner();
    openAsset_.ExecuteIfBound(type, owner);
}

MaterialPreviewNotice MaterialInstanceWindow::PreviewNotice() const noexcept {
    switch (appliedEdits_ != nullptr ? appliedEdits_->WhyUnshown(asset_)
                                     : UnshownEditsReason::None) {
    case UnshownEditsReason::NoFile:
        return MaterialPreviewNotice::SavedNoFile;
    case UnshownEditsReason::ReadOnly:
        return MaterialPreviewNotice::SavedReadOnly;
    case UnshownEditsReason::MissingReference:
        return MaterialPreviewNotice::SavedMissingReference;
    case UnshownEditsReason::None:
        break;
    }

    return MaterialPreviewNotice::None;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
