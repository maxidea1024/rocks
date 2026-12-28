#include "InspectorButtonNotice.h"
#include "InspectorButtonRow.h"
#include "InspectorSource.h"

#include <EditorBackend/Commands/ButtonPressResult.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <Localization/Loc.h>
#include <Meta/EditorMetadata.h>
#include <Object/EditorButtons.h>
#include <Object/EditorDisplayText.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>

// 원본의 버튼 줄 몫이다(Docs/Design/ScriptRuntime/55-EI13.ko.md "EI13b3 상세" — UE
// AddCallInEditorMethods). 배치 함수보다 먼저 버튼 줄을 사용자 정의 행으로 적고, 누르면 편집 명령
// PressButton을 부르고 실패를 알린다.
namespace rocks::editor {

namespace {

constexpr StringView ButtonCategorySeparator = "|";
// 행 tag의 앞말이다. 하위 묶음의 줄은 뒤에 묶음 경로를 붙인다("EditorButtons|Build").
constexpr StringView ButtonTag = "EditorButtons";
constexpr TextLiteral ButtonRowName = Loc("Inspector.Buttons.Row", "Buttons");

StringView ButtonView(Span<const char> text) noexcept {
    return StringView(text.Data(), text.Size());
}

// 범주 하나의 줄을 모으는 자리다.
struct ButtonRowDraft {
    // 범주 경로 전체다("Preview|Build").
    String category;
    // 맨 위 범주의 표시 이름이다. 버튼만 있는 범주의 제목이 된다.
    Text categoryName{};
    // 검색 글이다: 버튼 글, 함수 이름, 도움말의 원문을 공백으로 잇는다.
    String filter;
    SharedPtr<InspectorButtonRow> row;
};

Result<void> AppendWord(String& out, StringView word) noexcept {
    if (!out.IsEmpty()) {
        if (auto spaced = out.TryAppend(" "); !spaced) {
            return spaced;
        }
    }

    return out.TryAppend(word);
}

// 범주 경로를 맨 위 범주와 하위 묶음 경로로 가른다("Preview|Build" → "Preview", "Build").
void SplitCategory(StringView category, StringView& top, StringView& group) noexcept {
    if (!category.Split(ButtonCategorySeparator, top, group, StringComparison::CaseSensitive)) {
        top = category;
        group = {};
    }
}

// 묶음마다 다른 tag다. 다른 범주가 늘거나 줄어도 바뀌지 않는다. tag에 쓸 수 없는 '/'는 범주에 쓸 수
// 없는 글자 ';'로 바꿔 겹치지 않게 한다.
Result<void> AssignButtonTag(StringView group, String& out) noexcept {
    if (auto assigned = out.TryAssign(ButtonTag); !assigned || group.IsEmpty()) {
        return assigned;
    }

    if (auto separated = out.TryAppend(ButtonCategorySeparator); !separated) {
        return separated;
    }

    for (const char& character : group) {
        const StringView piece = character == '/' ? StringView(";") : StringView(&character, 1);
        if (auto appended = out.TryAppend(piece); !appended) {
            return appended;
        }
    }

    return Result<void>::Success();
}

// button이 드는 범주의 줄을 찾거나 더한다.
Result<ButtonRowDraft*> FindOrAddDraft(Allocator& allocator, const EditorButton& button,
                                       Array<ButtonRowDraft>& drafts) noexcept {
    using DraftResult = Result<ButtonRowDraft*>;
    String category(allocator);
    const bool own = button.meta->category.IsEmpty();
    auto named = own ? TypeDisplayNameSource(button.owner.Schema(), category)
                     : category.TryAssign(ButtonView(button.meta->category));
    if (!named) {
        return DraftResult::Failure(named.Error());
    }

    for (ButtonRowDraft& draft : drafts) {
        if (draft.category.View() == category.View()) {
            return DraftResult::Success(&draft);
        }
    }

    StringView top;
    StringView group;
    SplitCategory(category.View(), top, group);
    auto name = own ? TypeDisplayName(button.owner.Schema()) : CategoryText(top);
    if (!name) {
        return DraftResult::Failure(name.Error());
    }

    auto row = SharedPtr<InspectorButtonRow>::TryMake(allocator, allocator);
    if (!row) {
        return DraftResult::Failure(row.Error());
    }

    ButtonRowDraft draft{.category = Move(category),
                         .categoryName = Move(name.Value()),
                         .filter = String(allocator),
                         .row = Move(row.Value())};
    if (auto pushed = drafts.TryPushBack(Move(draft)); !pushed) {
        return DraftResult::Failure(pushed.Error());
    }

    return DraftResult::Success(&drafts.Last());
}

Result<void> AddToDraft(Allocator& allocator, const EditorButton& button,
                        ButtonRowDraft& draft) noexcept {
    const TypeSchema& owner = button.owner.Schema();
    InspectorButton item{.function = button.meta->function, .title = String(allocator)};
    if (auto titled = EditorButtonDisplayNameSource(*button.meta, item.title); !titled) {
        return titled;
    }

    auto label = EditorButtonDisplayName(owner, *button.meta);
    if (!label) {
        return Result<void>::Failure(label.Error());
    }

    auto help = EditorButtonHelp(owner, *button.meta);
    if (!help) {
        return Result<void>::Failure(help.Error());
    }

    item.label = Move(label.Value());
    item.toolTip = help.Value().IsEmpty() ? item.label.Clone() : Move(help.Value());
    if (auto labelled = AppendWord(draft.filter, item.title.View()); !labelled) {
        return labelled;
    }

    if (auto named = AppendWord(draft.filter, ButtonView(button.meta->name)); !named) {
        return named;
    }

    if (button.meta->help.Size() != 0) {
        if (auto helped = AppendWord(draft.filter, ButtonView(button.meta->help)); !helped) {
            return helped;
        }
    }

    return draft.row->items.TryPushBack(Move(item));
}

} // namespace

bool InspectorSource::ShowsButtons(const TypeLease& type) const noexcept {
    if (commands_ == nullptr || document_ == nullptr) {
        return false;
    }

    // World 밖의 Actor와 Component는 prefab 원본의 노드나 클래스 기본값이다. 버튼 함수는 World
    // 안에서만 돈다. 에셋과 설정 객체의 버튼은 보인다.
    return document_->AsWorldDocument() != nullptr ||
           (!type.IsA(ObjectTypeIdOf<Actor>()) && !type.IsA(ObjectTypeIdOf<Component>()));
}

Result<void> InspectorSource::AddButtonRows(InspectorLayoutBuilder& layout, const TypeLease& type,
                                            uint32 group) noexcept {
    if (!ShowsButtons(type)) {
        return Result<void>::Success();
    }

    Array<EditorButton> buttons(allocator_);
    if (auto collected = CollectEditorButtons(Registry().Types(), type.Id(), buttons); !collected) {
        return collected;
    }

    Array<ButtonRowDraft> drafts(allocator_);
    for (const EditorButton& button : buttons) {
        auto draft = FindOrAddDraft(allocator_, button, drafts);
        if (!draft) {
            return Result<void>::Failure(draft.Error());
        }

        if (auto added = AddToDraft(allocator_, button, *draft.Value()); !added) {
            return added;
        }
    }

    for (ButtonRowDraft& draft : drafts) {
        draft.row->source = this;
        draft.row->group = group;
        draft.row->ui = layout.RowUi();

        StringView top;
        StringView subgroup;
        SplitCategory(draft.category.View(), top, subgroup);
        String tag(allocator_);
        if (auto tagged = AssignButtonTag(subgroup, tag); !tagged) {
            return tagged;
        }

        InspectorCustomRow row;
        row.tag = tag.View();
        row.name = Text(ButtonRowName);
        row.filterText = Text::FromValue(draft.filter.View());
        row.fieldGroup = subgroup;
        row.categoryName = Move(draft.categoryName);
        row.enabled = Delegate<bool()>::CreateLambda(
            [weak = WeakPtr<InspectorButtonRow>(draft.row)]() noexcept {
                const SharedPtr<InspectorButtonRow> live = weak.Lock();
                return live && live->source->CanEdit();
            });
        row.makeWholeRow =
            InspectorRowFactory::CreateLambda([shared = draft.row](Allocator& allocator) noexcept {
                return MakeInspectorButtonRow(allocator, shared);
            });
        if (auto added = layout.AddCustomRow(top, Move(row)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

void InspectorSource::PressButton(SharedPtr<InspectorButtonRow> row, usize index) noexcept {
    if (commands_ == nullptr || document_ == nullptr || index >= row->items.Size()) {
        return;
    }

    // 함수가 선택을 바꾸면 부르는 동안 이 원본이 다시 짓거나 사라질 수 있다. 뒤에 쓸 것을 먼저
    // 옮겨 두고, 부른 뒤에는 원본에 손대지 않는다. 바뀐 값은 문서 revision 통지로 다시 읽는다.
    Allocator& allocator = allocator_;
    EditorNotifications* const notifications = notifications_;
    EditCommands& commands = *commands_;
    const InspectorButton& item = row->items[index];
    const Guid function = item.function;
    const Span<const ObjectHandle> targets = TargetsOf(row->group);
    const Text label = item.label.Clone();
    String title(allocator);
    if (auto titled = title.TryAssign(item.title.View()); !titled) {
        ButtonPressResult refused;
        refused.failure = ButtonPressFailure::Stopped;
        refused.command.status = CommandStatus::Failed;
        refused.command.error = titled.Error();
        NotifyFailedButton(allocator, notifications, label, item.title.View(), refused);
        return;
    }

    const CommandHeader header = Header(AnyRevision, 0);
    row.Reset();
    const ButtonPressResult pressed = commands.PressButton(header, targets, function, title.View());
    if (!pressed.command.IsSuccess()) {
        NotifyFailedButton(allocator, notifications, label, title.View(), pressed);
    }
}

} // namespace rocks::editor
