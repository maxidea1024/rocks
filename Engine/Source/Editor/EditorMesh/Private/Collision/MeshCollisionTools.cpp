#include "MeshCollisionTools.h"

#include "../EditorMeshLog.h"
#include "../MeshNotice.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/AssetService.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <EditorBackend/AssetEditing/AssetDocument.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorFramework/Shell/AssetWindowReimport.h>
#include <EditorFramework/Shell/ShellAssetBrowsing.h>
#include <EditorMesh/MeshEditorIds.h>
#include <Localization/Loc.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Object/NativeClass.h>
#include <Platform/RevealInFileManager.h>
#include <PlatformWindow/Clipboard.h>
#include <ToolElements/Dialogs/MessageDialog.h>
#include <ToolElements/Docking/DockManager.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace mesh_collision_tools_file {

namespace {

constexpr TextLiteral ConvertBoxesQuestionText =
    Loc("MeshEditor.Collision.ConvertBoxesQuestion",
        "Are you sure you want to convert all box collision?");

constexpr TextLiteral CopyFailedText =
    Loc("MeshEditor.Collision.CopyFailed", "The selected collision could not be copied.");
constexpr TextLiteral ClipboardFailedText =
    Loc("MeshEditor.Collision.ClipboardFailed", "The clipboard could not be read.");
constexpr TextLiteral FindSourceFailedText =
    Loc("MeshEditor.Collision.FindSourceFailed", "The source file could not be shown.");
constexpr TextLiteral OpenTabFailedText =
    Loc("MeshEditor.Collision.OpenTabFailed", "The Convex Decomposition tab could not be opened.");
constexpr TextLiteral ConvertFailedText =
    Loc("MeshEditor.Collision.ConvertFailed", "The box collision could not be converted.");
constexpr TextLiteral ConvertStaleText =
    Loc("MeshEditor.Collision.ConvertStale",
        "The mesh changed while the question was open, so the box collision was not converted.");

void WarnCollision(StringView what, ErrorCode error) noexcept {
    Log::Warning(LogEditorMesh, "Could not {Action}: {Error}", what, ErrorCodeName(error));
}

} // namespace

} // namespace mesh_collision_tools_file

using namespace mesh_collision_tools_file;

MeshCollisionTools::MeshCollisionTools(Allocator& allocator) noexcept
    : allocator_(allocator), platform_{.readClipboardText = &platform::ReadClipboardText,
                                       .writeClipboardText = &platform::WriteClipboardText},
      editing_(allocator) {
}

MeshCollisionTools::~MeshCollisionTools() noexcept {
    Release();
}

Result<void> MeshCollisionTools::Start(const AssetEditorArgs& args,
                                       CollisionWorker& worker) noexcept {
    if (started_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    const AssetDetailsArgs& details = args.details;
    if (auto editing = editing_.Start({.document = details.document,
                                       .commands = details.commands,
                                       .mesh = details.object,
                                       .assets = details.assets,
                                       .window = args.window});
        !editing) {
        return editing;
    }

    auto tab = SharedPtr<ConvexDecompositionTab>::TryMake(allocator_, allocator_);
    Result<void> ready = tab ? tab.Value()->Start({.editing = &editing_,
                                                   .worker = &worker,
                                                   .shaper = details.shaper,
                                                   .platform = platform_})
                             : Result<void>::Failure(tab.Error());
    if (!ready) {
        editing_.Release();
        return ready;
    }

    decomposition_ = Move(tab.Value());
    details_ = details;
    details_.instanceLayouts = {};
    reimport_ = args.reimport;
    window_ = args.window;
    asset_ = details.document->AsAssetDocument()->GetAssetId();
    started_ = true;
    return Result<void>::Success();
}

void MeshCollisionTools::SetDocks(const SharedPtr<ui::DockManager>& docks) noexcept {
    docks_ = WeakPtr<ui::DockManager>(docks);
    if (decomposition_) {
        decomposition_->SetElement(SharedPtr<ui::Element>(docks));
    }
}

void MeshCollisionTools::Release() noexcept {
    if (!started_) {
        return;
    }

    started_ = false;
    // 열린 동안에는 창이 대화상자를 쥐므로 참조만 놓으면 닫히지 않는다.
    if (const SharedPtr<ui::MessageDialog> dialog = Move(dialog_); dialog && dialog->IsOpen()) {
        if (auto closed = dialog->Close(); !closed) {
            WarnCollision("close the open question", closed.Error());
        }
    }

    decomposition_->Release();
    editing_.Release();
    details_ = {};
    reimport_ = nullptr;
    window_ = nullptr;
    docks_ = {};
}

void MeshCollisionTools::Fail(TextLiteral text, StringView what, ErrorCode error) noexcept {
    WarnCollision(what, error);
    ShowMeshNotice(allocator_, window_, Text(text));
}

// ---- 켜짐 ----

bool MeshCollisionTools::CanPaste() const noexcept {
    if (!started_ || !editing_.CanEdit() || platform_.readClipboardText == nullptr) {
        return false;
    }

    // 클립보드에 글이 없는 것도 읽기 실패다.
    String text(allocator_);
    return platform_.readClipboardText(text).IsOk() && IsCollisionText(text.View());
}

bool MeshCollisionTools::CanCopyFromSelected() const noexcept {
    return started_ && editing_.CanEdit() && !SelectedMesh().IsNull();
}

bool MeshCollisionTools::CanFindSource() const noexcept {
    if (!started_ || reimport_ == nullptr) {
        return false;
    }

    String file(allocator_);
    bool exists = false;
    return reimport_->SourceFile(file, exists).IsOk() && exists;
}

AssetId MeshCollisionTools::SelectedMesh() const noexcept {
    if (details_.browsing == nullptr || details_.assets == nullptr) {
        return {};
    }

    Array<AssetId> selected(allocator_);
    if (auto read = details_.browsing->SelectedAssets(selected); !read) {
        WarnCollision("read the assets selected in the Asset Browser", read.Error());
        return {};
    }

    if (selected.Size() != 1 || selected[0] == asset_) {
        return {};
    }

    auto entry = details_.assets->Service().Index().FindById(selected[0]);
    const bool mesh =
        entry && !entry.Value()->duplicateId && entry.Value()->type == ObjectTypeIdOf<StaticMesh>();
    return mesh ? selected[0] : AssetId{};
}

// ---- 명령 ----

void MeshCollisionTools::CopySelected() noexcept {
    if (!started_ || platform_.writeClipboardText == nullptr ||
        editing_.State().Selected().IsEmpty()) {
        return;
    }

    String text(allocator_);
    Result<void> copied = editing_.WriteSelected(text);
    if (copied) {
        copied = platform_.writeClipboardText(text.View());
    }

    if (!copied) {
        Fail(CopyFailedText, "copy the selected collision", copied.Error());
    }
}

void MeshCollisionTools::Paste() noexcept {
    if (!started_ || !editing_.CanEdit() || platform_.readClipboardText == nullptr) {
        return;
    }

    String text(allocator_);
    if (auto read = platform_.readClipboardText(text); !read) {
        Fail(ClipboardFailedText, "read the clipboard", read.Error());
        return;
    }

    if (IsCollisionText(text.View())) {
        // 실패는 편집이 알린다.
        (void)editing_.Paste(text.View());
    }
}

void MeshCollisionTools::CopyFromSelected() noexcept {
    if (!started_ || !editing_.CanEdit()) {
        return;
    }

    if (const AssetId mesh = SelectedMesh(); !mesh.IsNull()) {
        (void)editing_.CopyFrom(mesh);
    }
}

void MeshCollisionTools::FindSource() noexcept {
    if (!started_ || reimport_ == nullptr) {
        return;
    }

    String file(allocator_);
    bool exists = false;
    if (auto found = reimport_->SourceFile(file, exists); !found) {
        Fail(FindSourceFailedText, "find the source file of the mesh", found.Error());
        return;
    }

    if (!exists) {
        return;
    }

    if (revealHook_.IsBound()) {
        revealHook_.Execute(file.View());
        return;
    }

    if (!platform::RevealInFileManager(file.View().Data(), file.View().ByteCount())) {
        Log::Warning(LogEditorMesh, "The source file {File} could not be shown in the file manager",
                     file.View());
        ShowMeshNotice(allocator_, window_, Text(FindSourceFailedText));
    }
}

void MeshCollisionTools::OpenDecomposition() noexcept {
    const SharedPtr<ui::DockManager> docks = docks_.Lock();
    if (!started_ || !docks) {
        return;
    }

    Result<void> shown = docks->IsOpen(StaticMeshEditorConvexDecompositionTab)
                             ? Result<void>::Success()
                             : docks->OpenTab(StaticMeshEditorConvexDecompositionTab);
    if (shown) {
        shown = docks->ActivateTab(StaticMeshEditorConvexDecompositionTab);
    }

    if (!shown) {
        Fail(OpenTabFailedText, "open the Convex Decomposition tab", shown.Error());
    }
}

// ---- 묻기 ----

void MeshCollisionTools::AskConvertBoxes() noexcept {
    // 이미 묻고 있으면 그 답을 기다린다.
    if (!started_ || !editing_.CanEdit() || !editing_.HasBoxes() ||
        (dialog_ && dialog_->IsOpen())) {
        return;
    }

    ConfirmReply reply = ConfirmReply::CreateLambda(
        [weak = WeakFromThis(), revision = details_.document->Revision()](bool accepted) noexcept {
            if (const SharedPtr<MeshCollisionTools> tools = weak.Lock()) {
                tools->AnswerConvertBoxes(revision, accepted);
            }
        });
    if (confirmHook_.IsBound()) {
        confirmHook_.Execute(Text(ConvertBoxesQuestionText), Move(reply));
        return;
    }

    if (auto asked = ShowConfirm(Text(ConvertBoxesQuestionText), Move(reply)); !asked) {
        Fail(ConvertFailedText, "ask before converting the box collision", asked.Error());
    }
}

Result<void> MeshCollisionTools::ShowConfirm(Text&& message, ConfirmReply&& reply) noexcept {
    const SharedPtr<ui::DockManager> docks = docks_.Lock();
    if (!docks) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto dialog =
        SharedPtr<ui::MessageDialog>::TryMake(allocator_, allocator_, details_.shaper, platform_);
    if (!dialog) {
        return Result<void>::Failure(dialog.Error());
    }

    if (auto ready = dialog.Value()->Initialize(
            {.type = ui::AppMessageType::YesNo, .message = Move(message)});
        !ready) {
        return ready;
    }

    // Delegate를 품은 람다는 인라인 저장소보다 커서 allocator에 둔다.
    auto answered = ui::MessageDialog::ResultCallback::TryCreateLambda(
        allocator_, [reply = Move(reply)](ui::AppReturnType result) mutable noexcept {
            reply.Execute(result == ui::AppReturnType::Yes);
        });
    if (!answered) {
        return Result<void>::Failure(answered.Error());
    }

    if (auto shown = dialog.Value()->Show(*docks, Move(answered.Value())); !shown) {
        return shown;
    }

    dialog_ = Move(dialog.Value());
    return Result<void>::Success();
}

void MeshCollisionTools::AnswerConvertBoxes(uint64 revision, bool accepted) noexcept {
    dialog_.Reset();
    if (!accepted || !started_) {
        return;
    }

    if (details_.document->Revision() != revision) {
        Log::Warning(LogEditorMesh, "The mesh changed while the question was open; the box "
                                    "collision was not converted");
        ShowMeshNotice(allocator_, window_, Text(ConvertStaleText));
        return;
    }

    (void)editing_.ConvertBoxes();
}

} // namespace rocks::editor
