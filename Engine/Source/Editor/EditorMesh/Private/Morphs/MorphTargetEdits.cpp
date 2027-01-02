#include "MorphTargetEdits.h"
#include "../Extensions/MeshEditorExtensions.h"

#include "../EditorMeshLog.h"
#include "../MeshNotice.h"
#include "../NoneName.h"
#include "MorphTargetRenameDialog.h"
#include "MorphTargetState.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/String.h>
#include <EditorBackend/AssetEditing/ObjectValue.h>
#include <EditorBackend/AssetEditing/RecordedEdit.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Localization/Loc.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <MeshTools/MorphTargetEditing.h>
#include <Object/ObjectRegistry.h>

namespace rocks::editor {

namespace morph_target_edits_file {

namespace {

constexpr TextLiteral NoNameText =
    Loc("MorphTargets.Rename.NoName", "Morph targets must have a name!");
constexpr TextLiteral NameInUseText = Loc("MorphTargets.Rename.NameInUse", "Name in use!");
constexpr TextLiteral EditFailedText =
    Loc("MorphTargets.EditFailed", "The morph targets could not be changed.");

constexpr StringView RenameTitle = "Rename Morph Target";
constexpr StringView DeleteTitle = "Delete Morph Targets";

} // namespace

} // namespace morph_target_edits_file

using namespace morph_target_edits_file;

MorphTargetEdits::MorphTargetEdits(Allocator& allocator) noexcept
    : allocator_(allocator), waiting_(allocator) {
}

MorphTargetEdits::~MorphTargetEdits() noexcept {
    Release();
}

Result<void> MorphTargetEdits::Start(StartArgs&& args) noexcept {
    if (args.document == nullptr || args.mesh.IsNull() || !args.state) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (args_.document != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    args_ = Move(args);
    return Result<void>::Success();
}

void MorphTargetEdits::Release() noexcept {
    waiting_.Clear();
    waitingIndex_ = 0;
    from_ = {};
    renamed_ = {};
    dialog_.Reset();
    args_ = {};
}

void MorphTargetEdits::SetOnRenamed(Renamed&& renamed) noexcept {
    renamed_ = Move(renamed);
}

bool MorphTargetEdits::CanEdit() const noexcept {
    if (args_.document == nullptr || args_.packages == nullptr || args_.document->IsReadOnly()) {
        return false;
    }

    // EditRecorded가 거절할 패키지면 미리 꺼 둔다.
    const auto outermost =
        args_.packages->Registry().GetOutermost(args_.packages->Access(), args_.mesh);
    const EditorPackageInfo* const info =
        outermost ? args_.packages->FindByPackage(outermost.Value()) : nullptr;
    return info != nullptr && !info->readOnly && !info->writeProtected;
}

// ---- 편집 ----

Result<void> MorphTargetEdits::NotifyFailed(StringView action, ErrorCode error) noexcept {
    Log::Warning(LogEditorMesh, "{Action} failed: {Error}", action, ErrorCodeName(error));
    ShowMeshNotice(allocator_, args_.window, Text(EditFailedText));
    return Result<void>::Failure(error);
}

Result<void> MorphTargetEdits::Edit(StringView title, const MeshWrite& write) noexcept {
    if (!CanEdit()) {
        return NotifyFailed(title, ErrorCode::PermissionDenied);
    }

    if (args_.extensions != nullptr) {
        if (auto ready = args_.extensions->BeforeMeshEdit(title); !ready) {
            return NotifyFailed(title, ready.Error());
        }
    }

    TransactionHistory& history = args_.document->History();
    const ObjectHandle mesh = args_.mesh;
    const auto edited = EditRecorded(
        history, *args_.packages, title, Span<const ObjectHandle>(&mesh, 1),
        RecordedWrite::CreateLambda([&]() noexcept {
            return WriteObject<SkeletalMesh>(
                history.Registry(), history.Access(), mesh,
                [&write](SkeletalMesh& value) noexcept { return write.Execute(value); });
        }));
    return edited ? Result<void>::Success() : NotifyFailed(title, edited.Error());
}

Text MorphTargetEdits::NameProblem(Name target, StringView typed) const noexcept {
    const StringView text = typed.TrimAscii();
    if (text.IsEmpty()) {
        return Text(NoNameText);
    }

    if (IsNoneName(text)) {
        return NoneNameText(text);
    }

    NamePool* const names =
        args_.document != nullptr ? args_.document->History().Registry().Names() : nullptr;
    if (names == nullptr) {
        return Text(EditFailedText);
    }

    auto borrowed = args_.document->History().Registry().Resolve<SkeletalMesh>(
        args_.document->History().Access(), args_.mesh);
    const auto mesh =
        borrowed ? borrowed.Value().Get() : Result<SkeletalMesh*>::Failure(borrowed.Error());
    if (!mesh) {
        return Text(EditFailedText);
    }

    if (auto valid = ValidateMorphTargetName(*mesh.Value(), text); !valid) {
        return valid.Error() == ErrorCode::InvalidArgument ? UnstorableNameText()
                                                           : Text(EditFailedText);
    }

    // 없는 이름을 pool에 더하지 않고 찾는다.
    const auto name = names->TryFind(text);
    if (!name) {
        return name.Error() == ErrorCode::NotFound ? Text() : NoneNameText(text);
    }

    if (name.Value() == target) {
        return {};
    }

    const auto used = HasMorphTarget(*mesh.Value(), *names, name.Value());
    if (!used) {
        return Text(EditFailedText);
    }

    return used.Value() ? Text(NameInUseText) : Text();
}

Result<void> MorphTargetEdits::Rename(Name target, StringView typed) noexcept {
    const StringView text = typed.TrimAscii();
    if (args_.document == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    NamePool* const names = args_.document->History().Registry().Names();
    String current(allocator_);
    if (auto read = args_.state->AppendName(target, current); !read) {
        return NotifyFailed(RenameTitle, read.Error());
    }

    if (current.View() == text) {
        return Result<void>::Success();
    }

    if (names == nullptr || !NameProblem(target, text).IsEmpty()) {
        return NotifyFailed(RenameTitle, ErrorCode::InvalidArgument);
    }

    const auto renamed = names->TryIntern(text);
    if (!renamed) {
        return NotifyFailed(RenameTitle, renamed.Error());
    }

    // 문서가 바뀌면 상태는 없어진 이름의 가중치를 버린다.
    const SharedPtr<MorphTargetState> state = args_.state;
    const Optional<float> weight = state->Weight(target);
    const Name to = renamed.Value();
    if (auto edited = Edit(RenameTitle, MeshWrite::CreateLambda([&](SkeletalMesh& mesh) noexcept {
                               return RenameMorphTarget(mesh, *names, target, text);
                           }));
        !edited) {
        return edited;
    }

    if (weight.HasValue()) {
        state->SetWeight(Span<const Name>(&to, 1), weight.Value());
    }

    (void)renamed_.ExecuteIfBound(target, to);
    return Result<void>::Success();
}

Result<void> MorphTargetEdits::Delete(Span<const Name> targets) noexcept {
    if (args_.document == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    NamePool* const names = args_.document->History().Registry().Names();
    if (names == nullptr) {
        return NotifyFailed(DeleteTitle, ErrorCode::NotReady);
    }

    return Edit(DeleteTitle, MeshWrite::CreateLambda([&](SkeletalMesh& mesh) noexcept {
                    return RemoveMorphTargets(mesh, *names, targets);
                }));
}

// ---- 이름 묻기 ----

void MorphTargetEdits::BeginRename(Span<const Name> targets,
                                   const SharedPtr<ui::Element>& from) noexcept {
    if (args_.document == nullptr || dialog_ || targets.IsEmpty() || !from) {
        return;
    }

    waiting_.Clear();
    waitingIndex_ = 0;
    if (auto kept = waiting_.TryAppend(targets); !kept) {
        waiting_.Clear();
        (void)NotifyFailed(RenameTitle, kept.Error());
        return;
    }

    from_ = WeakPtr<ui::Element>(from);
    AskNext();
}

void MorphTargetEdits::AskNext() noexcept {
    const SharedPtr<ui::Element> from = from_.Lock();
    while (from && waitingIndex_ < waiting_.Size()) {
        const Name target = waiting_[waitingIndex_++];
        // 앞의 물음이 열려 있는 동안 없어진 morph는 건너뛴다.
        if (args_.state->Find(target) == nullptr) {
            continue;
        }

        if (auto asked = Ask(target, *from); asked) {
            return;
        } else {
            (void)NotifyFailed(RenameTitle, asked.Error());
            break;
        }
    }

    waiting_.Clear();
    waitingIndex_ = 0;
    from_ = {};
}

Result<void> MorphTargetEdits::Ask(Name target, const ui::Element& from) noexcept {
    String name(allocator_);
    if (auto read = args_.state->AppendName(target, name); !read) {
        return read;
    }

    auto dialog = UniquePtr<MorphTargetRenameDialog>::TryMake(allocator_, allocator_);
    if (!dialog) {
        return Result<void>::Failure(dialog.Error());
    }

    auto shown = dialog.Value()->Show(
        {.from = from,
         .shaper = args_.shaper,
         .platform = args_.platform,
         .name = name.View(),
         .check = MorphTargetRenameDialog::Check::CreateLambda(
             [this, target](StringView text) noexcept { return NameProblem(target, text); }),
         .reply = MorphTargetRenameDialog::Reply::CreateLambda(
             [this, target](bool renamed, StringView text) noexcept {
                 HandleReply(target, renamed, text);
             })});
    if (shown) {
        dialog_ = Move(dialog.Value());
    }

    return shown;
}

void MorphTargetEdits::HandleReply(Name target, bool renamed, StringView name) noexcept {
    // 답한 대화상자는 이 함수가 끝날 때 사라진다.
    const UniquePtr<MorphTargetRenameDialog> answered = Move(dialog_);
    if (renamed) {
        // 실패는 Rename이 알렸다. 남은 이름은 계속 묻는다.
        (void)Rename(target, name);
    }

    AskNext();
}

MorphTargetRenameDialog* MorphTargetEdits::Dialog() const noexcept {
    return dialog_.Get();
}

} // namespace rocks::editor
