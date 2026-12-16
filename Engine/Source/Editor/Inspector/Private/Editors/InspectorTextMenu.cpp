#include "InspectorTextMenu.h"

#include <Core/Guid.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/TextPattern.h>

// Text 값 칸 상태다(Docs/Design/Localization 6.4절 "LZ5c1 구현 규칙" — UE
// STextPropertyEditableTextBox의 OnTextCommitted·HandleLocalizableCheckStateChanged·툴팁).
namespace rocks::editor {

namespace {

// 읽기 전용 줄 문구다(UE 고급 메뉴 Key 행·"culture invariant" 경고 — Rocks는 에셋 문구 id가
// Guid다).
constexpr TextLiteral TextKeyLine = Loc("Inspector.Text.KeyLine", "Key {Key}");
constexpr TextLiteral TextIdLine = Loc("Inspector.Text.IdLine", "Id {Id}");
constexpr TextLiteral TextNotLocalizedLine = Loc("Inspector.Text.NotLocalized", "Not localized");
constexpr TextLiteral TextToolTipPattern =
    Loc("Inspector.Text.ToolTip", "{Identity}\nSource: {Source}\nShown: {Shown}");
constexpr TextLiteral TextToolTipNoIdentityPattern =
    Loc("Inspector.Text.ToolTipNoIdentity", "Source: {Source}\nShown: {Shown}");
constexpr TextLiteral TextPatternErrorText =
    Loc("Inspector.Text.PatternError", "The text has a format error ({Error} at byte {Offset})");
constexpr TextLiteral TextRejectedText =
    Loc("Inspector.Text.Rejected", "The text could not be set ({Issue}, {Error})");
constexpr TextLiteral TextFailedText =
    Loc("Inspector.Text.Failed", "The text could not be set ({Error})");
constexpr TextLiteral TextReadFailedText =
    Loc("Inspector.Text.ReadFailed", "The text could not be read ({Error})");

// Format 인자는 비지 않은 Text여야 한다 — 빈 줄은 빈 글자 Text로 넘긴다.
Text NonEmptyArgument(Text text) noexcept {
    return text.IsValid() ? Move(text) : Text::FromValue({});
}

// 오류 코드 하나를 담은 문구다(pattern의 {Error}).
Text ErrorCodeText(TextLiteral pattern, ErrorCode code) noexcept {
    // 인자는 Text를 빌린다 — 이름 붙은 값으로 둔다.
    const Text error = Text::FromValue(ErrorCodeName(code));
    const TextArgument arguments[] = {{"Error", error}};
    return Text::Format(Text(pattern), arguments);
}

} // namespace

InspectorTextMenu::InspectorTextMenu(Allocator& allocator, const FieldHandle& handle,
                                     bool readOnly) noexcept
    : allocator_(allocator), handle_(handle), readOnly_(readOnly), values_(allocator) {
}

Result<void> InspectorTextMenu::Refresh() noexcept {
    error_.Reset();
    return Reload();
}

Result<void> InspectorTextMenu::Reload() noexcept {
    readable_ = false;
    undetermined_ = false;
    mixed_ = false;
    if (auto read = handle_.ReadEach(values_); !read) {
        return read;
    }

    for (const FieldValue& value : values_) {
        if (value.kind != ValueKind::Text) {
            values_.Clear();
            return Result<void>::Failure(ErrorCode::TypeMismatch);
        }
    }

    readable_ = !values_.IsEmpty();
    // 칸은 원문이 같으면 그 원문이다(UE GetTextValue — 원문 글자 비교, id가 달라도). 식별·표시
    // 줄은 값(id 포함)이 다르면 Multiple Values다.
    for (usize index = 1; index < values_.Size(); ++index) {
        if (!values_[0].text.IsIdentical(values_[index].text)) {
            mixed_ = true;
        }

        if (values_[0].text.SourcePattern() != values_[index].text.SourcePattern()) {
            undetermined_ = true;
            break;
        }
    }

    return Result<void>::Success();
}

InspectorTextMenu::Kind InspectorTextMenu::KindAt(usize index) const noexcept {
    TextPersistentView view;
    if (!values_[index].text.TryGetPersistentForm(view)) {
        return Kind::Other;
    }

    switch (view.form) {
    case TextPersistentForm::Empty:
        return Kind::Empty;
    case TextPersistentForm::Invariant:
        return Kind::Invariant;
    case TextPersistentForm::Localized:
        return Kind::Localized;
    case TextPersistentForm::CodeLiteral:
        return Kind::Code;
    }

    return Kind::Other;
}

bool InspectorTextMenu::AnyKind(Kind kind) const noexcept {
    for (usize index = 0; index < values_.Size(); ++index) {
        if (KindAt(index) == kind) {
            return true;
        }
    }

    return false;
}

bool InspectorTextMenu::AllEditable() const noexcept {
    return !AnyKind(Kind::Code) && !AnyKind(Kind::Other);
}

bool InspectorTextMenu::CanEditSource() const noexcept {
    return !readOnly_ && readable_ && AllEditable();
}

StringView InspectorTextMenu::Source() const noexcept {
    return readable_ && !undetermined_ ? values_[0].text.SourcePattern() : StringView{};
}

InspectorLocalizeState InspectorTextMenu::LocalizeState() const noexcept {
    if (!readable_) {
        return InspectorLocalizeState::Off;
    }

    // UE와 같이 Invariant가 아닌 값(빈 값 포함)은 번역 대상으로 본다.
    const bool first = KindAt(0) != Kind::Invariant;
    for (usize index = 1; index < values_.Size(); ++index) {
        if ((KindAt(index) != Kind::Invariant) != first) {
            return InspectorLocalizeState::Mixed;
        }
    }

    return first ? InspectorLocalizeState::On : InspectorLocalizeState::Off;
}

bool InspectorTextMenu::CanChangeForm() const noexcept {
    return !readOnly_ && readable_ && !AnyKind(Kind::Other);
}

bool InspectorTextMenu::CanUnlink() const noexcept {
    return CanChangeForm() && AnyKind(Kind::Code);
}

void InspectorTextMenu::NotifyChanged() noexcept {
    if (onChanged_.IsBound()) {
        onChanged_.Execute();
    }
}

void InspectorTextMenu::ShowError(Text error) noexcept {
    error_ = Move(error);
    NotifyChanged();
}

Result<CommandResult> InspectorTextMenu::Send(Span<const TextEditRequest> requests) noexcept {
    auto set = handle_.SetText(requests);
    if (!set) {
        error_ = ErrorCodeText(TextFailedText, set.Error());
    } else if (set.Value().status == CommandStatus::Rejected ||
               set.Value().status == CommandStatus::Failed) {
        // 인자는 Text를 빌린다 — 이름 붙은 값으로 둔다.
        const Text issue = Text::FromValue(CommandIssueName(set.Value().issue));
        const Text error = Text::FromValue(ErrorCodeName(set.Value().error));
        const TextArgument arguments[] = {{"Issue", issue}, {"Error", error}};
        error_ = Text::Format(Text(TextRejectedText), arguments);
    } else {
        error_.Reset();
    }

    // requests의 원문은 values_를 빌렸다 — 명령이 끝난 뒤에 다시 읽는다. 다시 읽지 못하면 동작이
    // 꺼지고 칸이 그 오류를 보인다(명령 결과는 그대로 돌려준다).
    if (auto read = Reload(); !read && !error_.IsValid()) {
        error_ = ErrorCodeText(TextReadFailedText, read.Error());
    }

    NotifyChanged();
    return set;
}

Result<CommandResult> InspectorTextMenu::Commit(StringView text) noexcept {
    if (auto read = Reload(); !read) {
        ShowError(ErrorCodeText(TextReadFailedText, read.Error()));
        return Result<CommandResult>::Failure(read.Error());
    }

    if (!CanEditSource()) {
        return Result<CommandResult>::Failure(ErrorCode::PermissionDenied);
    }

    Array<TextEditRequest> requests(allocator_);
    if (auto reserved = requests.TryReserve(values_.Size()); !reserved) {
        return Result<CommandResult>::Failure(reserved.Error());
    }

    bool anyAsset = false;
    for (usize index = 0; index < values_.Size(); ++index) {
        // 원문이 이미 text인 대상은 그대로다(UE 1175–1179행 — 같은 글자면 그 대상의 Text를 새로
        // 만들지 않는다, id·형태 유지). 나머지는 형태 유지다(UE bPreserveCultureInvariance —
        // Rocks는 기본값 예외를 두지 않는다).
        TextEditForm form = TextEditForm::Keep;
        if (values_[index].text.SourcePattern() != text) {
            const bool invariant = KindAt(index) == Kind::Invariant;
            anyAsset = anyAsset || !invariant;
            form = invariant ? TextEditForm::Invariant : TextEditForm::Asset;
        }

        // 용량을 위에서 잡았으므로 실패하지 않는다.
        (void)requests.TryPushBack(TextEditRequest{.form = form, .source = text, .key = {}});
    }

    if (anyAsset) {
        if (const TextPatternFailure failure = ValidateTextPattern(text); failure.Failed()) {
            const Text error = Text::FromValue(TextPatternErrorName(failure.error));
            const TextArgument arguments[] = {{"Error", error},
                                              {"Offset", static_cast<int64>(failure.offset)}};
            ShowError(Text::Format(Text(TextPatternErrorText), arguments));
            return Result<CommandResult>::Failure(ErrorCode::InvalidArgument);
        }
    }

    return Send(requests.View());
}

Result<CommandResult> InspectorTextMenu::SetLocalizable(bool localizable) noexcept {
    if (auto read = Reload(); !read) {
        ShowError(ErrorCodeText(TextReadFailedText, read.Error()));
        return Result<CommandResult>::Failure(read.Error());
    }

    if (!CanChangeForm()) {
        return Result<CommandResult>::Failure(ErrorCode::PermissionDenied);
    }

    Array<TextEditRequest> requests(allocator_);
    if (auto reserved = requests.TryReserve(values_.Size()); !reserved) {
        return Result<CommandResult>::Failure(reserved.Error());
    }

    for (usize index = 0; index < values_.Size(); ++index) {
        const Kind kind = KindAt(index);
        TextEditRequest request{.form = TextEditForm::Keep, .source = {}, .key = {}};
        if (localizable && kind == Kind::Invariant) {
            // 같은 원문의 에셋 문구다(새 id — UE GetStableTextId EditedKey).
            request = {.form = TextEditForm::Asset,
                       .source = values_[index].text.SourcePattern(),
                       .key = {}};
        } else if (!localizable && (kind == Kind::Localized || kind == Kind::Code)) {
            request = {.form = TextEditForm::Invariant,
                       .source = values_[index].text.SourcePattern(),
                       .key = {}};
        }

        // 용량을 위에서 잡았으므로 실패하지 않는다.
        (void)requests.TryPushBack(request);
    }

    return Send(requests.View());
}

Result<CommandResult> InspectorTextMenu::PickCode(StringView key) noexcept {
    if (auto read = Reload(); !read) {
        ShowError(ErrorCodeText(TextReadFailedText, read.Error()));
        return Result<CommandResult>::Failure(read.Error());
    }

    if (!CanChangeForm()) {
        return Result<CommandResult>::Failure(ErrorCode::PermissionDenied);
    }

    const TextEditRequest request{.form = TextEditForm::Code, .source = {}, .key = key};
    return Send(Span<const TextEditRequest>(&request, 1));
}

Result<CommandResult> InspectorTextMenu::Unlink() noexcept {
    if (auto read = Reload(); !read) {
        ShowError(ErrorCodeText(TextReadFailedText, read.Error()));
        return Result<CommandResult>::Failure(read.Error());
    }

    if (!CanUnlink()) {
        return Result<CommandResult>::Failure(ErrorCode::PermissionDenied);
    }

    Array<TextEditRequest> requests(allocator_);
    if (auto reserved = requests.TryReserve(values_.Size()); !reserved) {
        return Result<CommandResult>::Failure(reserved.Error());
    }

    for (usize index = 0; index < values_.Size(); ++index) {
        TextEditRequest request{.form = TextEditForm::Keep, .source = {}, .key = {}};
        if (KindAt(index) == Kind::Code) {
            request = {.form = TextEditForm::Asset,
                       .source = values_[index].text.SourcePattern(),
                       .key = {}};
        }

        // 용량을 위에서 잡았으므로 실패하지 않는다.
        (void)requests.TryPushBack(request);
    }

    return Send(requests.View());
}

Result<Text> InspectorTextMenu::IdentityText() const noexcept {
    if (!readable_) {
        return Result<Text>::Success(Text{});
    }

    if (mixed_) {
        return Result<Text>::Success(Text(InspectorMultipleValuesText));
    }

    TextPersistentView view;
    if (!values_[0].text.TryGetPersistentForm(view)) {
        return Result<Text>::Success(Text{});
    }

    switch (view.form) {
    case TextPersistentForm::Invariant:
        return Result<Text>::Success(Text(TextNotLocalizedLine));
    case TextPersistentForm::CodeLiteral: {
        const Text key = Text::FromValue(view.key);
        const TextArgument arguments[] = {{"Key", key}};
        return Result<Text>::Success(Text::Format(Text(TextKeyLine), arguments));
    }
    case TextPersistentForm::Localized: {
        auto id = TryFormat(allocator_, "{}", view.id);
        if (!id) {
            return Result<Text>::Failure(id.Error());
        }

        const Text shownId = Text::FromValue(id.Value().View());
        const TextArgument arguments[] = {{"Id", shownId}};
        return Result<Text>::Success(Text::Format(Text(TextIdLine), arguments));
    }
    case TextPersistentForm::Empty:
        break;
    }

    return Result<Text>::Success(Text{});
}

Text InspectorTextMenu::SourceText() const noexcept {
    if (!readable_) {
        return Text{};
    }

    if (undetermined_) {
        return Text(InspectorMultipleValuesText);
    }

    const StringView source = values_[0].text.SourcePattern();
    return source.IsEmpty() ? Text{} : Text::FromValue(source);
}

Text InspectorTextMenu::ShownText() const noexcept {
    if (!readable_) {
        return Text{};
    }

    return mixed_ ? Text(InspectorMultipleValuesText) : values_[0].text.Clone();
}

Result<Text> InspectorTextMenu::ToolTip() const noexcept {
    // 읽지 못했거나 빈 값이면 툴팁이 없다(보일 줄이 없다).
    if (!readable_ || (!mixed_ && KindAt(0) == Kind::Empty)) {
        return Result<Text>::Success(Text{});
    }

    auto identity = IdentityText();
    if (!identity) {
        return identity;
    }

    const Text source = NonEmptyArgument(SourceText());
    const Text shown = NonEmptyArgument(ShownText());
    if (!identity.Value().IsValid()) {
        // 식별 줄이 없는 값(Format·숫자 이력)은 두 줄이다.
        const TextArgument arguments[] = {{"Source", source}, {"Shown", shown}};
        return Result<Text>::Success(Text::Format(Text(TextToolTipNoIdentityPattern), arguments));
    }

    const Text named = Move(identity.Value());
    const TextArgument arguments[] = {{"Identity", named}, {"Source", source}, {"Shown", shown}};
    return Result<Text>::Success(Text::Format(Text(TextToolTipPattern), arguments));
}

StringView InspectorTextMenu::CodeKey() const noexcept {
    if (!readable_ || mixed_) {
        return {};
    }

    TextPersistentView view;
    if (!values_[0].text.TryGetPersistentForm(view) ||
        view.form != TextPersistentForm::CodeLiteral) {
        return {};
    }

    return view.key;
}

} // namespace rocks::editor
