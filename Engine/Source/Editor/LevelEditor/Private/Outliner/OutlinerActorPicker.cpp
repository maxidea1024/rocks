#include "OutlinerActorPicker.h"

#include "../LevelEditorLog.h"
#include "../Placement/PlacementCatalog.h"
#include "OutlinerActions.h"
#include "OutlinerActorPickerSource.h"
#include "OutlinerRow.h"
#include "OutlinerView.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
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
constexpr float ActorPickerBarPadding = 4.0f;
// 타입 등록부가 없거나 아이콘을 찾지 못할 때의 아이콘 이름이다(클래스 아이콘 표의 첫 이름).
constexpr StringView ActorPickerFallbackIcon = "Actor";
constexpr TextLiteral ActorPickerSearchHint = Loc("LevelEditor.ActorPicker.Search", "Search");

ui::StackSlot ActorPickerPaddedSlot() noexcept {
    return {.before = ActorPickerBarPadding,
            .after = ActorPickerBarPadding,
            .crossBefore = ActorPickerBarPadding,
            .crossAfter = ActorPickerBarPadding};
}

} // namespace

OutlinerActorPicker::OutlinerActorPicker(Allocator& allocator, EditorLevelSession& session,
                                         TypeRegistry* types,
                                         SharedPtr<ui::TextShaper> shaper) noexcept
    : Element(allocator), allocator_(allocator), session_(session), types_(types),
      shaper_(Move(shaper)), selected_(allocator), search_(allocator), candidates_(allocator),
      icons_(allocator) {
}

OutlinerActorPicker::~OutlinerActorPicker() noexcept = default;

Result<void> OutlinerActorPicker::Initialize(Span<const ObjectHandle> selected,
                                             Delegate<void(ObjectHandle)>&& onPicked) noexcept {
    if (initialized_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!shaper_ || selected.IsEmpty() || !onPicked.IsBound()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto copied = selected_.TryAppend(selected); !copied) {
        return copied;
    }

    onPicked_ = Move(onPicked);
    if (auto built = BuildParts(); !built) {
        return built;
    }

    if (types_ == nullptr) {
        Log::Warning(LogLevelEditor,
                     "The Attach To picker has no type registry; every row shows the Actor icon");
    }

    initialized_ = true;
    Refresh();
    return Result<void>::Success();
}

Result<void> OutlinerActorPicker::BuildParts() noexcept {
    auto stack = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    auto search = SharedPtr<ui::SearchBox>::TryMake(allocator_, allocator_, shaper_,
                                                    OutlinerView::ClipboardPlatform());
    auto source = SharedPtr<OutlinerActorPickerSource>::TryMake(allocator_, *this);
    if (!stack || !search || !source) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    source_ = source.Value();
    auto view = SharedPtr<ui::ListView>::TryMake(allocator_, allocator_, *source_);
    if (!view) {
        return Result<void>::Failure(view.Error());
    }

    OutlinerActorPicker* self = this;
    // 후보가 짧아 글자마다 바로 거른다(UE SSearchBox 기본 — 늦춤 없음).
    auto ready = search.Value()->Initialize(
        {.hint = Text(ActorPickerSearchHint),
         .fontSize = ui::NormalFontSize,
         .delayChanges = false,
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
        ready = stack.Value()->TryAddSlot(search.Value(), ActorPickerPaddedSlot());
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

void OutlinerActorPicker::Refresh() noexcept {
    candidates_.Clear();
    icons_.Clear();
    World* world = session_.GetWorld();
    if (world != nullptr) {
        auto collected = OutlinerActions::AttachCandidates(
            allocator_, *world, session_.Level(), selected_.View(), search_.View(), candidates_);
        if (!collected) {
            Log::Warning(LogLevelEditor,
                         "The Attach To candidates could not be collected ({Error})",
                         ErrorCodeName(collected.Error()));
        }
    }

    bool listed = true;
    if (types_ != nullptr) {
        PlacementCatalog catalog(allocator_, *types_);
        listed = CollectIcons(&catalog);
    } else {
        listed = CollectIcons(nullptr);
    }

    if (!listed) {
        Log::Warning(LogLevelEditor, "The Attach To candidate icons could not be listed");
        candidates_.Clear();
        icons_.Clear();
    }

    if (view_) {
        view_->Refresh();
        view_->ClearSelection();
    }

    InvalidateLayout();
}

bool OutlinerActorPicker::CollectIcons(PlacementCatalog* catalog) noexcept {
    for (const OutlinerAttachCandidate& candidate : candidates_) {
        StringView iconName = ActorPickerFallbackIcon;
        if (catalog != nullptr) {
            auto named = catalog->ClassIconName(candidate.type);
            if (named) {
                iconName = named.Value();
            } else {
                Log::Warning(
                    LogLevelEditor,
                    "The class icon of an Attach To candidate could not be found ({Error})",
                    ErrorCodeName(named.Error()));
            }
        }

        if (!icons_.TryPushBack(PlacementCatalog::ClassIconKey(iconName))) {
            return false;
        }
    }

    return true;
}

void OutlinerActorPicker::SetSearch(StringView text) noexcept {
    if (search_.View() == text) {
        return;
    }

    if (!search_.TryAssign(text)) {
        Log::Warning(LogLevelEditor, "The Attach To search could not be applied");
        return;
    }

    Refresh();
}

ui::VectorImageKey OutlinerActorPicker::IconAt(usize index) const noexcept {
    return index < icons_.Size() ? icons_[index] : ui::VectorImageKey{};
}

void OutlinerActorPicker::CommitSearch(StringView text, ui::TextCommitReason reason) noexcept {
    // 글이 있는 검색 상자의 Enter는 맞는 후보가 하나뿐일 때 그것이다(UE SSceneOutliner::
    // OnFilterTextCommitted·FActorPickingMode::OnFilterTextCommited).
    if (reason != ui::TextCommitReason::Enter || text.IsEmpty()) {
        return;
    }

    SetSearch(text);
    if (candidates_.Size() == 1) {
        Pick(0);
    }
}

bool OutlinerActorPicker::PickSelected() noexcept {
    if (!view_ || view_->SelectedKeys().IsEmpty()) {
        return false;
    }

    const usize index = IndexOfKey(view_->SelectedKeys()[0]);
    if (index >= candidates_.Size()) {
        return false;
    }

    Pick(index);
    return true;
}

void OutlinerActorPicker::Pick(usize index) noexcept {
    if (index >= candidates_.Size()) {
        return;
    }

    // onPicked가 메뉴를 닫아 이 선택기를 트리에서 뗄 수 있다 — 부르는 동안 자신(delegate·목록)을
    // 쥐고, 값은 먼저 꺼낸다.
    const SharedPtr<ui::Element> keep = Parent() ? Parent()->FindChild(this) : SharedPtr<Element>{};
    const ObjectHandle actor = candidates_[index].actor;
    onPicked_.Execute(actor);
}

void OutlinerActorPicker::StartFocusTimer() noexcept {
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
                     "The Attach To search box focus could not be scheduled ({Error})",
                     ErrorCodeName(timer.Error()));
        focusDone_ = true;
        return;
    }

    focusTimer_ = Move(timer.Value());
}

void OutlinerActorPicker::RunPendingFocus() noexcept {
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
        Log::Warning(LogLevelEditor, "The Attach To search box could not take the focus ({Error})",
                     ErrorCodeName(focused.Error()));
    }
}

ui::SearchBox* OutlinerActorPicker::Search() const noexcept {
    return searchBox_.Get();
}

ui::ListView* OutlinerActorPicker::List() const noexcept {
    return view_.Get();
}

SharedPtr<ui::Element> OutlinerActorPicker::FocusDelegate() const noexcept {
    return searchBox_;
}

ui::KeyReply OutlinerActorPicker::OnKeyEvent(const ui::KeyEvent& key) noexcept {
    // 목록의 Enter는 고른 후보다(UE STableViewBase Enter — OnKeyPress 고름이 선택기 OnItemPicked).
    if (key.input.type == input::InputEventType::KeyDown && !key.input.repeat &&
        key.input.key == input::Key::Enter && PickSelected()) {
        return ui::KeyReply::Handled();
    }

    return Element::OnKeyEvent(key);
}

Vec2 OutlinerActorPicker::ComputeDesiredSize(float) const noexcept {
    if (!stack_ || !searchBox_) {
        return {MinWidth, 0};
    }

    // 너비: 검색 줄과 그려진 행 가운데 가장 넓은 것(줄지 않는다).
    float width = searchBox_->GetDesiredSize().x + 2 * ActorPickerBarPadding;
    for (usize at = 0; view_ && at < view_->ChildCount(); ++at) {
        width = math::Max(width, view_->ChildAt(at)->GetDesiredSize().x);
    }

    expandedWidth_ = math::Max(expandedWidth_, width);
    // 높이: 검색 줄 + 행 전부, 상한 MaxHeight(넘으면 목록이 굴린다).
    const float rows = static_cast<float>(candidates_.Size()) * OutlinerRowHeight;
    const float height = searchBox_->GetDesiredSize().y + 2 * ActorPickerBarPadding + rows;
    return {expandedWidth_, math::Min(height, MaxHeight)};
}

Result<void> OutlinerActorPicker::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    StartFocusTimer();
    if (!stack_) {
        return Result<void>::Success();
    }

    return stack_->ArrangeIfNeeded(geometry.MakeChild(geometry.size, {1, 0, 0, 1, 0, 0}, {}, {}));
}

void OutlinerActorPicker::OnUiHostServicesChanged() noexcept {
    Element::OnUiHostServicesChanged();
    StartFocusTimer();
}

} // namespace rocks::editor
