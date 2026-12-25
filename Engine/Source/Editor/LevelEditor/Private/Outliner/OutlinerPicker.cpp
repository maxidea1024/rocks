#include "OutlinerPicker.h"

#include "../LevelEditorLog.h"
#include "OutlinerPickerSource.h"
#include "OutlinerRow.h"
#include "OutlinerView.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Localization/Loc.h>
#include <UiCore/KeyEvent.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/UiTimer.h>
#include <UiFramework/Controls/SearchBox.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Lists/ListView.h>

namespace rocks::editor {

namespace {

// 검색 줄 여백이다(Asset Browser 선택기 막대와 같은 값).
constexpr float PickerBarPadding = 4.0f;

ui::StackSlot PickerPaddedSlot() noexcept {
    return {.before = PickerBarPadding,
            .after = PickerBarPadding,
            .crossBefore = PickerBarPadding,
            .crossAfter = PickerBarPadding};
}

} // namespace

OutlinerPicker::OutlinerPicker(Allocator& allocator, SharedPtr<ui::TextShaper> shaper,
                               StringView name) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)), name_(name),
      search_(allocator), entries_(allocator) {
}

OutlinerPicker::~OutlinerPicker() noexcept = default;

Result<void> OutlinerPicker::InitializePicker() noexcept {
    if (initialized_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!shaper_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto built = BuildParts(); !built) {
        return built;
    }

    initialized_ = true;
    Refresh();
    return Result<void>::Success();
}

Result<void> OutlinerPicker::BuildParts() noexcept {
    auto stack = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    auto search = SharedPtr<ui::SearchBox>::TryMake(allocator_, allocator_, shaper_,
                                                    OutlinerView::ClipboardPlatform());
    auto source = SharedPtr<OutlinerPickerSource>::TryMake(allocator_, *this);
    if (!stack || !search || !source) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    source_ = source.Value();
    auto view = SharedPtr<ui::ListView>::TryMake(allocator_, allocator_, *source_);
    if (!view) {
        return Result<void>::Failure(view.Error());
    }

    OutlinerPicker* self = this;
    // 글자 바뀜은 Outliner 검색 상자처럼 늦춰 알린다(UE SSceneOutliner
    // DelayChangeNotificationsWhile Typing — Enter 확정은 늦춘 바뀜을 먼저 알린다).
    auto ready = search.Value()->Initialize(
        {.hint = Text(OutlinerSearchHintText),
         .fontSize = ui::NormalFontSize,
         .onTextChanged = Delegate<void(StringView)>::CreateLambda(
             [self](StringView text) noexcept { self->SetSearch(text); }),
         .onTextCommitted = Delegate<void(StringView, ui::TextCommitReason)>::CreateLambda(
             [self](StringView text, ui::TextCommitReason reason) noexcept {
                 self->CommitSearch(text, reason);
             })});
    if (ready) {
        ready = view.Value()->SetRowHeight(OutlinerRowHeight);
    }

    if (ready) {
        ready = stack.Value()->TryAddSlot(search.Value(), PickerPaddedSlot());
    }

    if (ready) {
        ready = stack.Value()->TryAddSlot(view.Value(), ui::Fill(1));
    }

    if (ready) {
        ready = TryAddChild(stack.Value());
    }

    if (!ready) {
        return ready;
    }

    view.Value()->SetSelectionMode(ui::ListSelectionMode::Single);
    view.Value()->SetOnItemClicked(Delegate<void(uint64)>::CreateLambda(
        [self](uint64 key) noexcept { self->Pick(IndexOfKey(key)); }));
    stack_ = stack.Value();
    searchBox_ = search.Value();
    view_ = view.Value();
    return Result<void>::Success();
}

void OutlinerPicker::Refresh() noexcept {
    entries_.Clear();
    if (auto collected = Collect(search_.View(), entries_); !collected) {
        Log::Warning(LogLevelEditor, "The {Picker} list could not be collected ({Error})", name_,
                     ErrorCodeName(collected.Error()));
        entries_.Clear();
    }

    if (view_) {
        view_->Refresh();
        view_->ClearSelection();
    }

    InvalidateLayout();
}

void OutlinerPicker::SetSearch(StringView text) noexcept {
    if (search_.View() == text) {
        return;
    }

    if (!search_.TryAssign(text)) {
        Log::Warning(LogLevelEditor, "The {Picker} search could not be applied", name_);
        return;
    }

    Refresh();
}

void OutlinerPicker::CommitSearch(StringView text, ui::TextCommitReason reason) noexcept {
    // 글이 있는 검색 상자의 Enter는 맞는 줄이 하나뿐일 때 그것이다(UE SSceneOutliner::
    // OnFilterTextCommitted·FActorPickingMode::OnFilterTextCommited).
    if (reason != ui::TextCommitReason::Enter || text.IsEmpty()) {
        return;
    }

    SetSearch(text);
    if (entries_.Size() == 1) {
        Pick(0);
    }
}

bool OutlinerPicker::PickSelected() noexcept {
    if (!view_ || view_->SelectedKeys().IsEmpty()) {
        return false;
    }

    const usize index = IndexOfKey(view_->SelectedKeys()[0]);
    if (index >= entries_.Size()) {
        return false;
    }

    Pick(index);
    return true;
}

void OutlinerPicker::Pick(usize index) noexcept {
    if (index >= entries_.Size()) {
        return;
    }

    // OnPicked가 메뉴를 닫아 이 선택기를 트리에서 뗄 수 있다 — 부르는 동안 자신을 쥔다.
    const SharedPtr<ui::Element> keep = Parent() ? Parent()->FindChild(this) : SharedPtr<Element>{};
    OnPicked(index);
}

void OutlinerPicker::StartFocusTimer() noexcept {
    if (focusDone_ || focusTimer_ || !searchBox_) {
        return;
    }

    ui::Application* app = ui::Application::Find(*this);
    const SharedPtr<ui::Element> self = Parent() ? Parent()->FindChild(this) : SharedPtr<Element>{};
    if (app == nullptr || !self) {
        return;
    }

    auto timer = app->StartFrameTimer(
        self, Delegate<void(double)>::CreateLambda([this](double) noexcept { RunPendingFocus(); }));
    if (!timer) {
        Log::Warning(LogLevelEditor,
                     "The {Picker} search box focus could not be scheduled ({Error})", name_,
                     ErrorCodeName(timer.Error()));
        focusDone_ = true;
        return;
    }

    focusTimer_ = Move(timer.Value());
}

void OutlinerPicker::RunPendingFocus() noexcept {
    if (focusDone_) {
        return;
    }

    focusDone_ = true;
    // 타이머는 이 콜백 안에서 놓아도 된다(다음 프레임부터 부르지 않는다).
    focusTimer_.Reset();
    ui::Application* app = ui::Application::Find(*this);
    if (app == nullptr || !searchBox_) {
        return;
    }

    if (auto focused = app->SetFocus(app->LastInputUser(), searchBox_, ui::FocusCause::Direct);
        !focused) {
        Log::Warning(LogLevelEditor, "The {Picker} search box could not take the focus ({Error})",
                     name_, ErrorCodeName(focused.Error()));
    }
}

ui::SearchBox* OutlinerPicker::Search() const noexcept {
    return searchBox_.Get();
}

ui::ListView* OutlinerPicker::List() const noexcept {
    return view_.Get();
}

SharedPtr<ui::Element> OutlinerPicker::FocusDelegate() const noexcept {
    return searchBox_;
}

ui::KeyReply OutlinerPicker::OnKeyEvent(const ui::KeyEvent& key) noexcept {
    // 목록의 Enter는 고른 줄이다(UE STableViewBase Enter — OnKeyPress 고름이 선택기 OnItemPicked).
    if (key.input.type == input::InputEventType::KeyDown && !key.input.repeat &&
        key.input.key == input::Key::Enter && PickSelected()) {
        return ui::KeyReply::Handled();
    }

    return Element::OnKeyEvent(key);
}

Vec2 OutlinerPicker::ComputeDesiredSize(float) const noexcept {
    if (!stack_ || !searchBox_) {
        return {MinWidth, 0};
    }

    // 너비: 검색 줄과 그려진 행 가운데 가장 넓은 것(줄지 않는다).
    float width = searchBox_->GetDesiredSize().x + 2 * PickerBarPadding;
    for (usize at = 0; view_ && at < view_->ChildCount(); ++at) {
        width = math::Max(width, view_->ChildAt(at)->GetDesiredSize().x);
    }

    expandedWidth_ = math::Max(expandedWidth_, width);
    // 높이: 검색 줄 + 행 전부, 상한 MaxHeight(넘으면 목록이 굴린다).
    const float rows = static_cast<float>(entries_.Size()) * OutlinerRowHeight;
    const float height = searchBox_->GetDesiredSize().y + 2 * PickerBarPadding + rows;
    return {expandedWidth_, math::Min(height, MaxHeight)};
}

Result<void> OutlinerPicker::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    StartFocusTimer();
    if (!stack_) {
        return Result<void>::Success();
    }

    return stack_->ArrangeIfNeeded(geometry.MakeChild(geometry.size, {1, 0, 0, 1, 0, 0}, {}, {}));
}

void OutlinerPicker::OnUiHostServicesChanged() noexcept {
    Element::OnUiHostServicesChanged();
    StartFocusTimer();
}

} // namespace rocks::editor
