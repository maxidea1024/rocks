#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialEditorWindow.h"

#include "EditorMaterialLog.h"
#include "Functions/MaterialCallGuard.h"
#include "GraphTools/MaterialPasteFragment.h"
#include "MaterialNodeAssets.h"
#include "NodeTitles/MaterialAssetTitles.h"

#include <AssetDatabase/AssetService.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorFramework/Shell/AssetEditorWindow.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphSessionModel.h>
#include <Localization/Loc.h>
#include <UiFramework/Notifications/NotificationInfo.h>
#include <UiFramework/Text/PlainLabel.h>

// 붙일 조각을 고치고, 함수 창이 자기를 다시 부르는 호출을 막는 부분이다(Docs/Design/MaterialEditor
// 15.2절 MED111, 15.6절).
namespace rocks::editor {

namespace {

// UE Error_CircularFunctionDependency와 같은 글이다.
constexpr TextLiteral CircularCallText =
    Loc("MaterialEditor.Function.CircularCall",
        "Can't use that material function as it would cause a circular dependency.");
constexpr TextLiteral CircularApplyText =
    Loc("MaterialEditor.Function.CircularApply",
        "This function calls itself through {Name}. Remove that function call before you apply or "
        "save the function.");

} // namespace

Result<void> MaterialEditorWindow::BuildCallGuard(const MaterialEditorWindowArgs& args) noexcept {
    hostWindow_ = args.editor->window;
    canvas_->SetOnPreparePaste(GraphCanvas::PreparePasteHandler::CreateLambda(
        [this](nodegraph::GraphFragment& fragment) noexcept { PreparePaste(fragment); }));
    // 머티리얼은 아무도 부르지 않는다.
    if (!IsFunctionWindow()) {
        return Result<void>::Success();
    }

    auto guard = UniquePtr<MaterialCallGuard>::TryMake(
        allocator_, allocator_,
        MaterialNodeAssets::Sources{.packages = assets_->Packages(),
                                    .index = assets_->Service().Index(),
                                    .catalog = *args.nodes,
                                    .edited = asset_},
        *args.registry);
    if (!guard) {
        return Result<void>::Failure(guard.Error());
    }

    callGuard_ = Move(guard.Value());
    nodeAssets_->SetCallGuard(callGuard_.Get());
    return Result<void>::Success();
}

void MaterialEditorWindow::PreparePaste(nodegraph::GraphFragment& fragment) noexcept {
    Result<usize> left = Result<usize>::Success(0);
    {
        auto read = model_->Read();
        left = read ? MoveFragmentToDomain(read.Value().Registry(), read.Value().Document().domain,
                                           fragment)
                    : Result<usize>::Failure(read.Error());
    }

    if (!left) {
        Log::Error(LogEditorMaterial,
                   "The copied nodes could not be prepared for pasting ({Error})",
                   ErrorCodeName(left.Error()));
        return;
    }

    if (left.Value() != 0) {
        Log::Warning(LogEditorMaterial,
                     "{Count} copied node(s) were not pasted because this graph cannot use them",
                     left.Value());
    }

    if (!callGuard_) {
        return;
    }

    if (const auto removed = callGuard_->RemoveCycles(fragment); !removed) {
        Log::Error(LogEditorMaterial,
                   "The pasted function calls could not be checked for a circular "
                   "dependency ({Error})",
                   ErrorCodeName(removed.Error()));
        return;
    }

    (void)NotifyRefusedCall();
}

bool MaterialEditorWindow::NotifyRefusedCall() noexcept {
    if (!callGuard_ || !callGuard_->TakeRefusal()) {
        return false;
    }

    if (hostWindow_ != nullptr) {
        ui::NotificationInfo notice(allocator_);
        notice.text = Text(CircularCallText);
        notice.defaultState = ui::NotificationCompletionState::Fail;
        hostWindow_->Notify(Move(notice), false);
    }

    return true;
}

Result<Optional<Text>> MaterialEditorWindow::ReadCallRefusal() noexcept {
    using Out = Result<Optional<Text>>;
    AssetId cycle{};
    {
        auto read = model_->Read();
        if (!read) {
            return Out::Failure(read.Error());
        }

        const auto found = callGuard_->FindCycle(read.Value().View());
        if (!found) {
            return Out::Failure(found.Error());
        }

        cycle = found.Value();
    }

    if (cycle.IsNull()) {
        return Out::Success({});
    }

    String name(allocator_);
    if (const auto named = ReadMaterialAssetName(allocator_, assets_->Service().Index(),
                                                 assets_->Packages(), cycle, name);
        !named) {
        return Out::Failure(named.Error());
    }

    return Out::Success(Text::Format(Text(CircularApplyText),
                                     {{"Name", ui::BlankIfEmpty(Text::FromValue(name.View()))}}));
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
