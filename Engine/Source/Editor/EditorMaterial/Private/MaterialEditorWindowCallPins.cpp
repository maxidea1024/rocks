#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialEditorWindow.h"

#include "EditorMaterialLog.h"
#include "MaterialCallPins.h"
#include "MaterialNodeAssets.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorFramework/Shell/AssetEditorWindow.h>
#include <EditorFramework/Shell/ShellAppliedEdits.h>
#include <GraphView/GraphSessionModel.h>
#include <Localization/Text.h>
#include <UiFramework/Notifications/NotificationInfo.h>

// 머티리얼 편집기 창의 함수 호출 노드를 부르는 함수에 맞추는 부분이다(Docs/Design/MaterialEditor
// 15.1절 MED110).
namespace rocks::editor {

namespace {

constexpr TextLiteral MaterialCallPinsUpdatedText =
    Loc("MaterialEditor.CallPins.Updated",
        "{Count, plural, one {# function call was} other {# function calls were}} updated to match "
        "the inputs and outputs of the function");

} // namespace

Result<void> MaterialEditorWindow::BuildCallPins(const MaterialEditorWindowArgs& args) noexcept {
    auto pins = UniquePtr<MaterialCallPins>::TryMake(
        allocator_, allocator_,
        MaterialCallPins::Sources{.packages = assets_->Packages(), .assets = *nodeAssets_});
    if (!pins) {
        return Result<void>::Failure(pins.Error());
    }

    callPins_ = Move(pins.Value());
    if (const ShellAppliedEdits* applied = args.editor->appliedEdits; applied != nullptr) {
        // 이 창이 고치는 에셋은 자기를 부를 수 없으므로 여기에 오지 않는다.
        callPins_->SetUnappliedCheck(MaterialCallPins::UnappliedCheck::CreateLambda(
            [applied](AssetId asset) noexcept { return applied->HasUnapplied(asset); }));
    }

    hostWindow_ = args.editor->window;
    return Result<void>::Success();
}

bool MaterialEditorWindow::CallPinsNeedFrames() const noexcept {
    return callPins_ && CanReadGraph() && !model_->IsReadOnly() &&
           callPins_->HasWork(document_->Revision());
}

void MaterialEditorWindow::UpdateCallPins() noexcept {
    if (!CallPinsNeedFrames()) {
        return;
    }

    const Result<usize> fixed = callPins_->Update(*model_, document_->Revision());
    if (!fixed) {
        Log::Error(LogEditorMaterial,
                   "The function calls of the material {Asset} could not be updated ({Error})",
                   asset_, ErrorCodeName(fixed.Error()));
        return;
    }

    if (fixed.Value() == 0 || hostWindow_ == nullptr) {
        return;
    }

    ui::NotificationInfo notice(allocator_);
    notice.text = Text::Format(Text(MaterialCallPinsUpdatedText),
                               {{"Count", static_cast<uint64>(fixed.Value())}});
    hostWindow_->Notify(Move(notice), false);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
