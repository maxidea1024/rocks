#include "LevelDeletion.h"

#include "../LevelEditorLog.h"
#include "../LevelScript/LevelScriptActorName.h"
#include "../Outliner/OutlinerLevelTarget.h"
#include "LevelSelection.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <EditorBackend/Commands/CommandScope.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/WorldEditing/LevelSelectionView.h>
#include <Localization/Loc.h>
#include <ToolElements/Dialogs/CustomDialog.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Text/CommonText.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>
#include <World/World.h>

namespace rocks::editor {

namespace level_deletion_file {

namespace {

constexpr StringView DeleteTitle = "Delete";
constexpr usize DeleteButton = 0;
constexpr float ParagraphGap = 8;

constexpr TextLiteral DialogTitleText =
    Loc("LevelEditor.DeleteReferenced.Title", "Delete Referenced Actor");
constexpr TextLiteral ReferencedText =
    Loc("LevelEditor.DeleteReferenced.Message",
        "The level script refers to {Count, plural, one {an actor} other {# actors}} you are "
        "deleting:",
        {.note = "Followed by one line for each reference."});
constexpr TextLiteral UseText =
    Loc("LevelEditor.DeleteReferenced.Use", "{Actor} ({Field})",
        {.note = "Field: the level script field that refers to Actor."});
constexpr TextLiteral MoreText = Loc("LevelEditor.DeleteReferenced.More", "and {Count} more");
constexpr TextLiteral QuestionText = Loc("LevelEditor.DeleteReferenced.Question",
                                         "These references will be cleared. Delete anyway?");
constexpr TextLiteral UnreadText =
    Loc("LevelEditor.DeleteReferenced.Unread",
        "Some values of the level script could not be read. They may refer to what you are "
        "deleting.");
constexpr TextLiteral UnreadQuestionText =
    Loc("LevelEditor.DeleteReferenced.UnreadQuestion", "Delete anyway?");

void WarnDelete(const CommandResult& result, StringView action) noexcept {
    if (!result.IsSuccess()) {
        Log::Warning(LogLevelEditor, "Could not {Action} ({Status}, {Issue}, {Error})", action,
                     CommandStatusName(result.status), CommandIssueName(result.issue),
                     ErrorCodeName(result.error));
    }
}

// 고른 Actor를 레벨 스크립트가 가리키는 자리다. 컴포넌트를 골랐으면 Actor를 지우지 않으므로 비어
// 있다.
Result<void> FindUses(const OutlinerEditTarget& target, Array<LevelScriptUse>& out,
                      bool& isComplete) noexcept {
    isComplete = true;
    LevelSelectionView selected(*target.allocator);
    if (auto read = selected.Read(*target.world, target.document->Selection().Elements()); !read) {
        return read;
    }

    if (!selected.Components().IsEmpty()) {
        return Result<void>::Success();
    }

    const ObjectHandle level =
        target.level.IsNull() ? target.world->PersistentLevel() : target.level;
    return FindLevelScriptUses(*target.world, level, selected.Actors(), out, isComplete);
}

// uses[index]의 Actor가 앞에 없었는지다. 필드까지 볼 때는 같은 줄이 앞에 없었는지다.
bool IsFirst(Span<const LevelScriptUse> uses, usize index, bool byField) noexcept {
    for (usize before = 0; before < index; ++before) {
        if (uses[before].actor == uses[index].actor &&
            (!byField || (uses[before].object == uses[index].object &&
                          uses[before].field.View() == uses[index].field.View()))) {
            return false;
        }
    }

    return true;
}

bool IsSame(Span<const ObjectHandle> left, Span<const ObjectHandle> right) noexcept {
    bool same = left.Size() == right.Size();
    for (usize index = 0; same && index < left.Size(); ++index) {
        same = left[index] == right[index];
    }

    return same;
}

bool HasSaved(Span<const LevelScriptUse> uses) noexcept {
    for (const LevelScriptUse& use : uses) {
        if (use.isSaved) {
            return true;
        }
    }

    return false;
}

} // namespace

} // namespace level_deletion_file

using namespace level_deletion_file;

LevelDeletion::LevelDeletion(Allocator& allocator) noexcept
    : allocator_(allocator), selected_(allocator) {
}

LevelDeletion::~LevelDeletion() noexcept {
    Close();
}

void LevelDeletion::Run(Args&& args) noexcept {
    if (Dialog() != nullptr) {
        return;
    }

    const OutlinerEditTarget target = MakeOutlinerLevelTarget(allocator_, args.source);
    Array<LevelScriptUse> uses(allocator_);
    if (target.IsValid()) {
        bool isComplete = true;
        auto found = FindUses(target, uses, isComplete);
        const bool asks = !uses.IsEmpty() || !isComplete;
        if (found && asks) {
            found = Ask(Move(args), target, uses.View(), isComplete);
        }

        if (!found) {
            Log::Warning(LogLevelEditor,
                         "The selection was not deleted: the level script references could not be "
                         "checked ({Error})",
                         ErrorCodeName(found.Error()));
            return;
        }

        if (asks) {
            return;
        }
    }

    Delete(target, {}, args.run);
}

void LevelDeletion::Close() noexcept {
    run_ = {};
    source_ = nullptr;
    // 창이 대화상자를 쥐므로 닫아야 사라진다. 닫힘은 이 객체에 알린 뒤 끝난다.
    if (Dialog() != nullptr) {
        if (auto closed = dialog_->Close(); !closed) {
            Log::Warning(LogLevelEditor, "Could not close the delete confirmation: {Error}",
                         ErrorCodeName(closed.Error()));
        }
    }
}

ui::CustomDialog* LevelDeletion::Dialog() const noexcept {
    return dialog_ && dialog_->IsOpen() ? dialog_.Get() : nullptr;
}

Result<SharedPtr<ui::Element>> LevelDeletion::MakeContent(World& world,
                                                          const SharedPtr<ui::TextShaper>& shaper,
                                                          Span<const LevelScriptUse> uses,
                                                          bool isComplete) const noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    auto lines = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    if (!lines) {
        return Made::Failure(lines.Error());
    }

    const auto add = [&](const Text& text, float before) noexcept -> Result<void> {
        auto label = ui::MakePlainLabel(allocator_, shaper, text, ui::NormalFontSize);
        return label ? lines.Value()->TryAddSlot(label.Value(), {.before = before})
                     : Result<void>::Failure(label.Error());
    };

    int64 actors = 0;
    for (usize index = 0; index < uses.Size(); ++index) {
        actors += IsFirst(uses, index, false) ? 1 : 0;
    }

    auto added = uses.IsEmpty() ? Result<void>::Success()
                                : add(Text::Format(ReferencedText, {{"Count", actors}}), 0);
    usize listed = 0;
    int64 hidden = 0;
    for (usize index = 0; added && index < uses.Size(); ++index) {
        // 배열이나 Map의 여러 자리는 한 줄이다.
        if (!IsFirst(uses, index, true)) {
            continue;
        }

        if (listed == MaxListedUses) {
            ++hidden;
            continue;
        }

        String name(allocator_);
        added = ReadActorName(world, uses[index].actor, name);
        if (added) {
            added =
                add(Text::Format(UseText, {{"Actor", Text::FromValue(name.View())},
                                           {"Field", Text::FromValue(uses[index].field.View())}}),
                    listed == 0 ? ParagraphGap : 0);
            ++listed;
        }
    }

    if (added && hidden != 0) {
        added = add(Text::Format(MoreText, {{"Count", hidden}}), 0);
    }

    if (added && !isComplete) {
        added = add(UnreadText, uses.IsEmpty() ? 0 : ParagraphGap);
    }

    if (added) {
        added = add(uses.IsEmpty() ? UnreadQuestionText : QuestionText, ParagraphGap);
    }

    return added ? Made::Success(lines.Value()) : Made::Failure(added.Error());
}

Result<void> LevelDeletion::Ask(Args&& args, const OutlinerEditTarget& target,
                                Span<const LevelScriptUse> uses, bool isComplete) noexcept {
    Array<ObjectHandle> selected(allocator_);
    if (auto kept = selected.TryAppend(target.document->Selection().Elements()); !kept) {
        return kept;
    }

    auto content = MakeContent(*target.world, args.shaper, uses, isComplete);
    if (!content) {
        return Result<void>::Failure(content.Error());
    }

    auto dialog = SharedPtr<ui::CustomDialog>::TryMake(allocator_, allocator_, args.shaper);
    if (!dialog) {
        return Result<void>::Failure(dialog.Error());
    }

    ui::CustomDialogButton buttons[] = {
        {.text = Text(ui::CommonText::Delete),
         .role = ui::CustomDialogButtonRole::Confirm,
         .primary = true},
        {.text = Text(ui::CommonText::Cancel), .role = ui::CustomDialogButtonRole::Cancel}};
    // 찾은 참조가 없으면 제목이 "가리킨다"고 말하지 않게 한다.
    auto ready = dialog.Value()->Initialize(
        {.title = Text(uses.IsEmpty() ? ui::CommonText::Delete : DialogTitleText),
         .content = content.Value(),
         .buttons = buttons});
    if (ready) {
        ready = dialog.Value()->Show(args.from, ui::CustomDialog::ClosedCallback::CreateRaw(
                                                    this, &LevelDeletion::HandleClosed));
    }

    if (!ready) {
        return ready;
    }

    dialog_ = Move(dialog.Value());
    source_ = &args.source;
    document_ = target.document->Id();
    revision_ = target.document->Revision();
    selected_ = Move(selected);
    run_ = Move(args.run);
    return Result<void>::Success();
}

void LevelDeletion::HandleClosed(int32 button) noexcept {
    EditorWorldSource* const source = source_;
    const DeleteFunction run = Move(run_);
    source_ = nullptr;
    if (source == nullptr || button != static_cast<int32>(DeleteButton)) {
        return;
    }

    const OutlinerEditTarget target = MakeOutlinerLevelTarget(allocator_, *source);
    if (!target.IsValid() || target.document->Id() != document_ ||
        target.document->Revision() != revision_ ||
        !IsSame(target.document->Selection().Elements(), selected_.View())) {
        Log::Warning(LogLevelEditor, "The selection was not deleted: the level or the selection "
                                     "changed after the question");
        return;
    }

    // 문서가 그대로면 물을 때와 같은 자리다.
    Array<LevelScriptUse> uses(allocator_);
    bool isComplete = true;
    if (auto found = FindUses(target, uses, isComplete); !found) {
        Log::Warning(LogLevelEditor,
                     "The selection was not deleted: the level script references could not be "
                     "checked ({Error})",
                     ErrorCodeName(found.Error()));
        return;
    }

    Delete(target, uses.View(), run);
}

void LevelDeletion::Delete(const OutlinerEditTarget& target, Span<const LevelScriptUse> uses,
                           const DeleteFunction& run) const noexcept {
    const auto remove = [&]() noexcept {
        return run.IsBound() ? run.Execute(target) : LevelSelection::Delete(target);
    };
    constexpr StringView Action = "delete the selection";
    if (!target.IsValid() || !HasSaved(uses)) {
        WarnDelete(remove(), Action);
        return;
    }

    CommandHeader header;
    header.document = target.document->Id();
    header.expectedRevision = target.document->Revision();
    const CommandResult begun = target.commands->BeginTransaction(header, DeleteTitle);
    if (!begun.IsSuccess()) {
        WarnDelete(begun, Action);
        return;
    }

    const CommandResult removed = remove();
    if (removed.IsSuccess()) {
        for (const LevelScriptUse& use : uses) {
            if (use.isSaved) {
                // 비우지 못해도 지운 것은 둔다. 레벨을 저장할 때 그 필드를 알린다.
                header.expectedRevision = target.document->Revision();
                WarnDelete(target.commands->ClearEntityReference(header, use.object, use.Path(),
                                                                 DeleteTitle),
                           "clear a level script reference to a deleted actor");
            }
        }
    }

    WarnDelete(FinishCommandScope(*target.commands, target.document->Id(), begun.transactionId,
                                  removed, Action),
               Action);
}

} // namespace rocks::editor
