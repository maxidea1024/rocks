// 클래스 고르기 창의 검색 상자와 목록(Docs/Design/RocksStrata 56.4절).
#include "ClassPickerList.h"

#include "ClassPickerFilterTarget.h"
#include "ClassPickerRow.h"
#include "ClassPickerRowSource.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <EditorFramework/EditorFrameworkLog.h>
#include <Input/InputTypes.h>
#include <Localization/Loc.h>
#include <Localization/TextContext.h>
#include <UiCore/KeyEvent.h>
#include <UiCore/Style.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Controls/SearchBox.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Lists/ListView.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral ClassPickerSearchHint =
    Loc("EditorFramework.ClassPicker.Search", "Search Classes");
constexpr TextLiteral ClassPickerBadSearch =
    Loc("EditorFramework.ClassPicker.BadSearch",
        "The search text is not complete. Check its quotes, parentheses and operators.");

constexpr float ClassPickerSearchGap = 4.0f;

} // namespace

ClassPickerList::ClassPickerList(Allocator& allocator, SharedPtr<ui::TextShaper> shaper,
                                 ui::Platform platform) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)), platform_(platform),
      choices_(allocator), shown_(allocator), filter_(allocator, ui::TextFilterMode::Basic) {
}

ClassPickerList::~ClassPickerList() noexcept = default;

Result<void> ClassPickerList::Initialize(Array<ClassChoice>&& choices, Calls&& calls) noexcept {
    if (content_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!shaper_ || !calls.changed.IsBound() || !calls.picked.IsBound()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    choices_ = Move(choices);
    if (auto collected = CollectShown(); !collected) {
        return collected;
    }

    if (auto built = BuildParts(); !built) {
        return built;
    }

    calls_ = Move(calls);
    ListenToList();
    return Result<void>::Success();
}

Result<void> ClassPickerList::BuildParts() noexcept {
    auto stack = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    auto search = SharedPtr<ui::SearchBox>::TryMake(allocator_, allocator_, shaper_, platform_);
    auto source = SharedPtr<ClassPickerRowSource>::TryMake(allocator_, *this);
    auto recess = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    if (!stack || !search || !source || !recess) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    auto list = SharedPtr<ui::ListView>::TryMake(allocator_, allocator_, *source.Value());
    if (!list) {
        return Result<void>::Failure(list.Error());
    }

    list.Value()->SetSelectionMode(ui::ListSelectionMode::Single);
    // 목록이 글자를 바로 따라온다.
    auto ready =
        search.Value()->Initialize({.hint = Text(ClassPickerSearchHint),
                                    .fontSize = ui::NormalFontSize,
                                    .delayChanges = false,
                                    .onTextChanged = Delegate<void(StringView)>::CreateLambda(
                                        [this](StringView text) noexcept { SetFilter(text); })});
    if (ready) {
        search.Value()->Box()->Editor().SetOnKeyPreview(
            Delegate<ui::KeyReply(const ui::KeyEvent&)>::CreateLambda(
                [this](const ui::KeyEvent& key) noexcept { return PreviewKey(key); }));
        ready = list.Value()->SetRowHeight(ClassPickerRowHeight);
    }

    if (ready) {
        ready = recess.Value()->SetStyleBrush(ui::StyleBrush::Color(ui::ThemeSlot::Recessed));
    }

    if (ready) {
        ready = recess.Value()->TryAddChild(list.Value());
    }

    if (ready) {
        ready =
            stack.Value()->TryAddSlot(search.Value(), ui::StackSlot{.after = ClassPickerSearchGap});
    }

    if (ready) {
        ready = stack.Value()->TryAddSlot(recess.Value(), ui::Fill(1));
    }

    if (ready) {
        ready = TryAddChild(stack.Value());
    }

    if (!ready) {
        return ready;
    }

    content_ = stack.Value();
    search_ = search.Value();
    source_ = source.Value();
    list_ = list.Value();
    return Result<void>::Success();
}

void ClassPickerList::ListenToList() noexcept {
    list_->SetOnSelectionChanged(Delegate<void(ui::SelectionCause)>::CreateLambda(
        [this](ui::SelectionCause) noexcept { calls_.changed.Execute(); }));
    list_->SetOnItemDoubleClicked(Delegate<void(uint64)>::CreateLambda([this](uint64 key) noexcept {
        const ClassChoice* selected = Selected();
        if (selected != nullptr && selected == FindByKey(key)) {
            calls_.picked.Execute();
        }
    }));
}

ui::KeyReply ClassPickerList::PreviewKey(const ui::KeyEvent& key) noexcept {
    if (key.input.type != input::InputEventType::KeyDown) {
        return ui::KeyReply::Unhandled();
    }

    if (key.input.key == input::Key::Up || key.input.key == input::Key::Down) {
        (void)MoveSelection(key.input.key == input::Key::Up ? -1 : 1);
        return ui::KeyReply::Handled();
    }

    if (key.input.key != input::Key::Enter) {
        return ui::KeyReply::Unhandled();
    }

    if (!key.input.repeat && Selected() != nullptr) {
        calls_.picked.Execute();
    }

    return ui::KeyReply::Handled();
}

void ClassPickerList::SetFilter(StringView text) noexcept {
    const auto parsed = filter_.Parse(text);
    const bool isBad = !parsed && parsed.Error() == ErrorCode::InvalidArgument;
    if (!parsed && !isBad) {
        Log::Warning(LogEditorFramework, "The class search could not be applied: {Error}",
                     ErrorCodeName(parsed.Error()));
    }

    if (auto marked = search_->Box()->SetError(isBad ? Text(ClassPickerBadSearch) : Text());
        !marked) {
        Log::Warning(LogEditorFramework, "The class search could not show its error: {Error}",
                     ErrorCodeName(marked.Error()));
    }

    if (auto collected = CollectShown(); !collected) {
        Log::Warning(LogEditorFramework, "The class list could not be filtered: {Error}",
                     ErrorCodeName(collected.Error()));
        shown_.Clear();
    }

    KeepSelection();
}

Result<void> ClassPickerList::CollectShown() noexcept {
    shown_.Clear();
    const TextContextProvider* provider = DefaultTextContextProvider();
    const TextContextSnapshot context =
        provider != nullptr ? provider->Acquire() : TextContextSnapshot::Source();
    for (usize index = 0; index < choices_.Size(); ++index) {
        const Text& name = choices_[index].name;
        auto shown = ResolveText(name, context);
        if (!shown) {
            return Result<void>::Failure(shown.Error());
        }

        if (!filter_.Matches(
                ClassPickerFilterTarget(shown.Value().value.View(), name.SourcePattern()))) {
            continue;
        }

        if (auto pushed = shown_.TryPushBack(static_cast<uint32>(index)); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

void ClassPickerList::KeepSelection() noexcept {
    const Optional<uint64> selected = list_->SelectedKey();
    const usize kept = selected ? IndexOf(*selected) : IndexNone;
    if (kept == IndexNone) {
        list_->ClearSelection();
    }

    list_->Refresh();
    if (kept != IndexNone) {
        SelectAt(kept);
    } else if (!filter_.IsEmpty() && !shown_.IsEmpty()) {
        SelectAt(0);
    } else if (auto scrolled = list_->SetScrollOffset(0); !scrolled) {
        Log::Warning(LogEditorFramework, "The class list could not scroll to its top: {Error}",
                     ErrorCodeName(scrolled.Error()));
    }
}

void ClassPickerList::SelectAt(usize index) noexcept {
    const uint64 key = KeyAt(index);
    Result<void> done = Result<void>::Success();
    if (!list_->IsSelected(key)) {
        list_->ClearSelection();
        done = list_->SetItemSelection(key, true);
    }

    if (done) {
        done = list_->ScrollIndexIntoView(static_cast<uint32>(index));
    }

    if (!done) {
        Log::Warning(LogEditorFramework, "The class list could not select a class: {Error}",
                     ErrorCodeName(done.Error()));
    }
}

bool ClassPickerList::MoveSelection(int32 step) noexcept {
    const Optional<uint64> selected = list_->SelectedKey();
    const usize from = selected ? IndexOf(*selected) : IndexNone;
    const int64 count = static_cast<int64>(shown_.Size());
    const int64 start = step > 0 ? -1 : count;
    const int64 next = (from == IndexNone ? start : static_cast<int64>(from)) + step;
    if (next < 0 || next >= count) {
        return false;
    }

    SelectAt(static_cast<usize>(next));
    return true;
}

const ClassChoice* ClassPickerList::Selected() const noexcept {
    const Optional<uint64> key = list_ ? list_->SelectedKey() : Optional<uint64>();
    return key ? FindByKey(*key) : nullptr;
}

const ClassChoice* ClassPickerList::FindByKey(uint64 key) const noexcept {
    return key != 0 && key <= choices_.Size() ? &choices_[static_cast<usize>(key - 1)] : nullptr;
}

usize ClassPickerList::IndexOf(uint64 key) const noexcept {
    for (usize index = 0; index < shown_.Size(); ++index) {
        if (KeyAt(index) == key) {
            return index;
        }
    }

    return IndexNone;
}

ui::SearchBox* ClassPickerList::Search() const noexcept {
    return search_.Get();
}

ui::ListView* ClassPickerList::List() const noexcept {
    return list_.Get();
}

Vec2 ClassPickerList::ComputeDesiredSize(float) const noexcept {
    return content_ ? content_->GetDesiredSize() : Vec2();
}

Result<void> ClassPickerList::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    return content_ ? content_->ArrangeIfNeeded(
                          geometry.MakeChild(geometry.size, {1, 0, 0, 1, 0, 0}, {}, {}))
                    : Result<void>::Success();
}

} // namespace rocks::editor
