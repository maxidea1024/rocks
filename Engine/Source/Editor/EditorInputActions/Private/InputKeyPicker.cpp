#include "InputKeyPicker.h"

#include "InputKeyIcons.h"
#include "InputKeyPickerRow.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Input/InputTypes.h>
#include <Localization/Loc.h>
#include <UiCore/KeyEvent.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Controls/SearchBox.h>
#include <UiFramework/Layout/StackPanel.h>
#include <UiFramework/Lists/TreeView.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace input_key_picker_file {

namespace {

constexpr LogCategory LogInputKeyPicker{"EditorInputActions.KeyPicker"};

constexpr TextLiteral KeySearchHint = Loc("InputKeyBox.Search", "Search...");

// UE SKeySelector 메뉴의 목록 크기다. 찾기 칸과 여백은 이 밖이다.
constexpr Vec2 KeyPickerListSize{300.0f, 400.0f};
constexpr float KeyPickerPadding = 4.0f;
constexpr float KeyPickerPartGap = 4.0f;

// 트리의 줄 번호는 분류가 앞이고 키가 뒤다. 0은 쓰지 않는다.
constexpr uint64 FirstCategoryRow = 1;
constexpr uint64 FirstEntryRow = FirstCategoryRow + InputKeyCategoryCount;

constexpr uint64 CategoryRow(InputKeyCategory category) noexcept {
    return FirstCategoryRow + static_cast<uint64>(category);
}

constexpr uint64 EntryRow(usize entry) noexcept {
    return FirstEntryRow + entry;
}

constexpr bool IsEntryRow(uint64 key) noexcept {
    return key >= FirstEntryRow;
}

constexpr usize EntryOfRow(uint64 key) noexcept {
    return static_cast<usize>(key - FirstEntryRow);
}

void WarnKeyPicker(const Result<void>& result, StringView action) noexcept {
    if (!result) {
        Log::Warning(LogInputKeyPicker, "The key list could not {Action}: {Error}", action,
                     ErrorCodeName(result.Error()));
    }
}

} // namespace

} // namespace input_key_picker_file

using namespace input_key_picker_file;

InputKeyPicker::InputKeyPicker(Allocator& allocator) noexcept
    : Element(allocator), allocator_(allocator), catalog_(allocator), search_(allocator),
      found_(allocator), groups_(allocator) {
}

InputKeyPicker::~InputKeyPicker() noexcept {
    if (tree_) {
        tree_->SetOnItemClicked({});
    }

    if (searchBox_) {
        searchBox_->ResetCallbacks();
        if (ui::EditableTextBox* const box = searchBox_->Box(); box != nullptr) {
            box->Editor().SetOnKeyPreview({});
        }
    }
}

Result<void> InputKeyPicker::Initialize(Args&& args) noexcept {
    if (column_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!args.shaper || !args.context.IsValid() || !args.onPicked.IsBound()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    args_ = Move(args);
    auto column =
        SharedPtr<ui::StackPanel>::TryMake(allocator_, allocator_, ui::StackDirection::Vertical);
    if (!column) {
        return Result<void>::Failure(column.Error());
    }

    auto ready = catalog_.TryBuild(args_.context);
    if (ready) {
        ready = BuildParts(*column.Value());
    }

    if (ready) {
        ready = TryAddChild(column.Value());
    }

    if (ready) {
        column_ = Move(column.Value());
        ready = SetSearchText({});
    }

    return ready;
}

Result<void> InputKeyPicker::BuildParts(ui::StackPanel& column) noexcept {
    auto search =
        SharedPtr<ui::SearchBox>::TryMake(allocator_, allocator_, args_.shaper, args_.platform);
    auto tree = SharedPtr<ui::TreeView>::TryMake(allocator_, allocator_,
                                                 static_cast<ui::TableRowSource&>(*this));
    if (!search || !tree) {
        return Result<void>::Failure(!search ? search.Error() : tree.Error());
    }

    searchBox_ = Move(search.Value());
    tree_ = Move(tree.Value());
    tree_->SetSelectionMode(ui::ListSelectionMode::Single);
    tree_->SetOnItemClicked(Delegate<void(uint64)>::CreateRaw(this, &InputKeyPicker::Choose));
    auto ready = tree_->SetRowHeight(InputKeyPickerRowHeight);
    if (ready) {
        ready = searchBox_->Initialize(
            {.hint = Text(KeySearchHint),
             .delayChanges = false,
             .onTextChanged =
                 Delegate<void(StringView)>::CreateLambda([this](StringView text) noexcept {
                     WarnKeyPicker(SetSearchText(text), "search the keys");
                 }),
             .onTextCommitted = Delegate<void(StringView, ui::TextCommitReason)>::CreateRaw(
                 this, &InputKeyPicker::CommitSearch)});
    }

    if (ready) {
        searchBox_->Box()->Editor().SetOnKeyPreview(
            Delegate<ui::KeyReply(const ui::KeyEvent&)>::CreateRaw(
                this, &InputKeyPicker::PreviewSearchKey));
        ready = column.TryAddSlot(searchBox_, {.after = KeyPickerPartGap});
    }

    return ready ? column.TryAddSlot(tree_, {.rule = ui::StackSizeRule::Fill}) : Move(ready);
}

// ---- 거르기 ----

Result<void> InputKeyPicker::SetSearchText(StringView text) noexcept {
    InputKeySearch search(allocator_);
    Array<uint32> found(allocator_);
    Array<Group> groups(allocator_);
    auto ready = search.TryAssign(text);
    if (ready) {
        ready = catalog_.TryFind(search, found);
    }

    if (ready) {
        ready = groups.TryReserve(InputKeyCategoryCount);
    }

    if (!ready) {
        return ready;
    }

    const Span<const InputKeyEntry> entries = catalog_.Entries();
    for (uint32 index = 0; index < found.Size(); ++index) {
        // 목록은 분류가 이어져 있다.
        const InputKeyCategory category = entries[found[index]].category;
        if (groups.IsEmpty() || groups[groups.Size() - 1].category != category) {
            // 자리를 미리 잡았다.
            (void)groups.TryPushBack({.category = category, .first = index});
        }

        ++groups[groups.Size() - 1].count;
    }

    search_ = Move(search);
    found_ = Move(found);
    groups_ = Move(groups);
    tree_->ClearSelection();
    tree_->Refresh();
    return search_.IsEmpty() ? ShowAll() : ShowFound();
}

Result<void> InputKeyPicker::ShowAll() noexcept {
    tree_->CollapseAll();
    const Optional<input::InputKey> current = args_.current;
    if (!current.HasValue()) {
        return Result<void>::Success();
    }

    const InputKeyCategory category = InputKeyCategoryOf(current.Value());
    if (category != InputKeyCategory::Unbound) {
        if (auto expanded = tree_->SetExpanded(CategoryRow(category), true); !expanded) {
            return expanded;
        }
    }

    const usize entry = catalog_.Find(current.Value());
    return entry < catalog_.Entries().Size() ? SelectAndReveal(EntryRow(entry))
                                             : Result<void>::Success();
}

Result<void> InputKeyPicker::ShowFound() noexcept {
    auto shown = tree_->ExpandAll();
    return shown && !found_.IsEmpty() ? SelectAndReveal(EntryRow(found_[0])) : Move(shown);
}

Result<void> InputKeyPicker::SelectAndReveal(uint64 key) noexcept {
    auto index = tree_->FindIndex(key);
    if (!index) {
        return Result<void>::Failure(index.Error());
    }

    auto selected = tree_->SelectIndex(index.Value());
    return selected ? tree_->ScrollIndexIntoView(index.Value()) : Move(selected);
}

// ---- 고르기 ----

void InputKeyPicker::Choose(uint64 key) noexcept {
    if (!IsEntryRow(key)) {
        WarnKeyPicker(tree_->SetExpanded(key, !tree_->IsExpanded(key)), "open the category");
        return;
    }

    const usize entry = EntryOfRow(key);
    if (entry >= catalog_.Entries().Size()) {
        return;
    }

    // 받는 쪽이 메뉴를 닫으면 이 판이 없어진다. 부른 뒤에는 아무것도 만지지 않는다.
    const input::InputKey picked = catalog_.Entries()[entry].key;
    const Delegate<void(input::InputKey)> notify = Move(args_.onPicked);
    notify.ExecuteIfBound(picked);
}

void InputKeyPicker::ChooseSelected() noexcept {
    if (const Optional<uint64> selected = tree_->SelectedKey(); selected.HasValue()) {
        Choose(selected.Value());
    }
}

void InputKeyPicker::CommitSearch(StringView, ui::TextCommitReason reason) noexcept {
    if (reason == ui::TextCommitReason::Enter) {
        ChooseSelected();
    }
}

void InputKeyPicker::MoveSelection(bool down) noexcept {
    const Optional<uint64> before = tree_->SelectedKey();
    const auto at = before.HasValue() ? tree_->FindIndex(before.Value())
                                      : Result<uint32>::Failure(ErrorCode::NotFound);
    // 고른 줄이 없으면 아래는 처음부터 찾고 위는 아무 일도 없다.
    if (!at && !down) {
        return;
    }

    uint32 index = at ? at.Value() : 0;
    for (bool first = !at; down || index > 0; first = false) {
        if (!first) {
            index = down ? index + 1 : index - 1;
        }

        if (!tree_->SelectIndex(index)) {
            break;
        }

        // 찾는 동안에는 분류를 건너뛴다. Enter가 늘 키를 고르게 한다.
        const Optional<uint64> now = tree_->SelectedKey();
        if (now.HasValue() && (search_.IsEmpty() || IsEntryRow(now.Value()))) {
            WarnKeyPicker(tree_->ScrollIndexIntoView(index), "scroll to the key");
            return;
        }
    }

    // 끝이다. 건너뛰던 분류에 머물지 않는다.
    if (at) {
        (void)tree_->SelectIndex(at.Value());
    } else {
        tree_->ClearSelection();
    }
}

ui::KeyReply InputKeyPicker::PreviewSearchKey(const ui::KeyEvent& key) noexcept {
    // 글자 칸은 위·아래를 초점 이동으로 넘기므로 그 앞에서 받는다. 초점은 찾기 칸에 남는다.
    const bool down = key.input.key == input::Key::Down;
    if (key.input.type != input::InputEventType::KeyDown ||
        (!down && key.input.key != input::Key::Up)) {
        return ui::KeyReply::Unhandled();
    }

    MoveSelection(down);
    return ui::KeyReply::Handled();
}

ui::KeyReply InputKeyPicker::OnKeyEvent(const ui::KeyEvent& key) noexcept {
    // 목록이 초점을 가진 채 올린 Enter다. 찾기 칸의 Enter는 CommitSearch로 온다.
    const bool enter =
        key.input.key == input::Key::Enter || key.input.key == input::Key::NumpadEnter;
    if (tree_ && enter && key.input.type == input::InputEventType::KeyDown && !key.input.repeat) {
        ChooseSelected();
        return ui::KeyReply::Handled();
    }

    return Element::OnKeyEvent(key);
}

// ---- 행 ----

const InputKeyPicker::Group* InputKeyPicker::FindGroup(uint64 key) const noexcept {
    for (const Group& group : groups_) {
        if (group.category != InputKeyCategory::Unbound && CategoryRow(group.category) == key) {
            return &group;
        }
    }

    return nullptr;
}

uint32 InputKeyPicker::RootCount() const noexcept {
    return static_cast<uint32>(groups_.Size());
}

uint64 InputKeyPicker::RootKey(uint32 index) const noexcept {
    // 비우는 항목은 분류 없이 놓는다.
    const Group& group = groups_[index];
    return group.category == InputKeyCategory::Unbound ? EntryRow(found_[group.first])
                                                       : CategoryRow(group.category);
}

uint32 InputKeyPicker::ChildCount(uint64 parent) const noexcept {
    const Group* const group = FindGroup(parent);
    return group != nullptr ? group->count : 0;
}

uint64 InputKeyPicker::ChildKey(uint64 parent, uint32 index) const noexcept {
    return EntryRow(found_[FindGroup(parent)->first + index]);
}

Result<SharedPtr<ui::Element>> InputKeyPicker::CreateRow(Allocator& allocator) noexcept {
    using ElementResult = Result<SharedPtr<ui::Element>>;
    auto row = SharedPtr<InputKeyPickerRow>::TryMake(allocator, allocator);
    if (!row) {
        return ElementResult::Failure(row.Error());
    }

    auto ready = row.Value()->Initialize();
    return ready ? ElementResult::Success(Move(row.Value()))
                 : ElementResult::Failure(ready.Error());
}

Result<void> InputKeyPicker::BindRow(ui::Element& row, ui::TableItem item) noexcept {
    InputKeyPickerRow::Content content;
    if (IsEntryRow(item.key)) {
        const usize entry = EntryOfRow(item.key);
        if (entry >= catalog_.Entries().Size()) {
            return Result<void>::Failure(ErrorCode::NotReady);
        }

        // 검색이 본 글자를 그대로 보여 강조 구간이 맞는다.
        const InputKeyEntry& shown = catalog_.Entries()[entry];
        content.name = Text::FromValue(shown.shown.View());
        content.icon = InputKeyCategoryIcon(shown.category);
        content.words = search_.Words();
    } else {
        const Group* const group = FindGroup(item.key);
        if (group == nullptr) {
            return Result<void>::Failure(ErrorCode::NotReady);
        }

        content.name = InputKeyCategoryName(group->category);
        content.bold = true;
    }

    if (!content.name.IsValid()) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    return static_cast<InputKeyPickerRow&>(row).Bind(item, content, args_.shaper);
}

InputKeyPickerRow* InputKeyPicker::FindRow(StringView name) const noexcept {
    for (usize index = 0; tree_ && index < tree_->RowCount(); ++index) {
        auto* const row = ui::ElementCast<InputKeyPickerRow>(tree_->ChildAt(index));
        if (row != nullptr && row->Name() != nullptr && row->Name()->GetText() == name) {
            return row;
        }
    }

    return nullptr;
}

ui::SearchBox* InputKeyPicker::Search() const noexcept {
    return searchBox_.Get();
}

ui::TreeView* InputKeyPicker::List() const noexcept {
    return tree_.Get();
}

Optional<input::InputKey> InputKeyPicker::SelectedKey() const noexcept {
    const Optional<uint64> selected = tree_ ? tree_->SelectedKey() : Optional<uint64>();
    if (!selected.HasValue() || !IsEntryRow(selected.Value())) {
        return {};
    }

    return catalog_.Entries()[EntryOfRow(selected.Value())].key;
}

// ---- 배치 ----

Vec2 InputKeyPicker::ComputeDesiredSize(float) const noexcept {
    const float search = searchBox_ ? searchBox_->GetDesiredSize().y + KeyPickerPartGap : 0.0f;
    return KeyPickerListSize + Vec2{KeyPickerPadding * 2.0f, KeyPickerPadding * 2.0f + search};
}

Result<void> InputKeyPicker::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!column_) {
        return Result<void>::Success();
    }

    // 창이 좁으면 메뉴 자리가 여백보다 작을 수 있다. 음수 크기는 창 전체의 배치를 실패시킨다.
    const Vec2 inner{math::Max(0.0f, geometry.size.x - KeyPickerPadding * 2.0f),
                     math::Max(0.0f, geometry.size.y - KeyPickerPadding * 2.0f)};
    return column_->ArrangeIfNeeded(
        geometry.MakeChild(inner, {1, 0, 0, 1, KeyPickerPadding, KeyPickerPadding}, {}, {}));
}

} // namespace rocks::editor
