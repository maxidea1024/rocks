#include "MessageLogView.h"

#include "MessageLogCategoryRow.h"
#include "MessageLogCategorySource.h"

#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/MessageLog/MessageLogListView.h>
#include <EditorFramework/MessageLog/MessageLogRegistry.h>

#include <Core/Diagnostics/Log.h>
#include <Localization/Loc.h>
#include <UiCore/ColorRef.h>
#include <UiCore/Style.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/UiTimer.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/Splitter.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Lists/ListView.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

// 범주 목록 몫이다(UE SMessageLog.cpp 41·56행 — 0.28 : 0.72).
constexpr float MessageLogCategoryShare = 0.28f;
// 갱신 간격이다(초 — Output Log와 같은 꼴의 타이머).
constexpr double MessageLogRefreshSeconds = 0.2;
// 창 안 여백과 두 칸 사이 손잡이다(UE SMessageLog.cpp 32–39행).
constexpr Vec4 MessageLogPanelPadding{20, 13.97f, 16, 16};
constexpr float MessageLogHandleSize = 10.0f;
// 범주 목록 둘레 여백이다(UE SMessageLog.cpp 46행).
constexpr Vec4 MessageLogCategoryPadding{16, 8, 0, 0};
// 안내 글의 여백이다.
constexpr Vec4 MessageLogTextPadding{8, 4, 8, 4};

constexpr TextLiteral MessageLogEmptyText =
    Loc("Shell.MessageLog.Empty", "No message logs are registered.");

ui::StackSlot MessageLogPaddedSlot() noexcept {
    return {.before = MessageLogTextPadding.y,
            .after = MessageLogTextPadding.w,
            .crossBefore = MessageLogTextPadding.x,
            .crossAfter = MessageLogTextPadding.z};
}

} // namespace

MessageLogView::MessageLogView(Allocator& allocator, SharedPtr<ui::TextShaper> shaper,
                               MessageLogRegistry& registry, SourceCodeAccess* sourceCode,
                               ui::Platform platform) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)), registry_(registry),
      sourceCode_(sourceCode), platform_(platform), categoryNames_(allocator),
      categoryCounts_(allocator) {
}

MessageLogView::~MessageLogView() noexcept {
    // 메시지 목록은 이 화면보다 오래 남을 수 있다.
    if (list_) {
        list_->SetSource(nullptr);
    }
}

Result<void> MessageLogView::Initialize() noexcept {
    if (initialized_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!shaper_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto categorySource = SharedPtr<MessageLogCategorySource>::TryMake(allocator_, *this);
    auto splitter = SharedPtr<ui::Splitter>::TryMake(allocator_, allocator_);
    auto frame = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    if (!categorySource || !splitter || !frame) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    categorySource_ = categorySource.Value();
    splitter_ = splitter.Value();
    splitter_->SetOrientation(ui::StackDirection::Horizontal);
    frame_ = frame.Value();
    ui::SplitterStyle style = ui::DefaultSplitterPanelStyle();
    style.handleSize = MessageLogHandleSize;
    style.hitSize = MessageLogHandleSize;
    Result<void> built = splitter_->SetStyle(style);
    if (built) {
        built = frame_->SetStyleBrush(ui::StyleBrush::Color(ui::ThemeSlot::Panel));
    }

    if (built) {
        built = frame_->SetPadding(MessageLogPanelPadding);
    }

    if (built) {
        built = BuildLeft(*splitter_);
    }

    if (built) {
        built = BuildRight(*splitter_);
    }

    if (built) {
        built = frame_->TryAddChild(splitter_);
    }

    if (built) {
        built = TryAddChild(frame_);
    }

    if (!built) {
        return built;
    }

    MessageLogView* self = this;
    categories_->SetSelectionMode(ui::ListSelectionMode::Single);
    categories_->SetOnSelectionChanged(
        Delegate<void(ui::SelectionCause)>::CreateLambda([self](ui::SelectionCause) noexcept {
            if (self->selectingCategory_) {
                return;
            }

            // 낡은 범주 목록의 index는 다른 listing일 수 있다. 다시 지은 쪽이 고른다.
            if (self->registry_.Version() != self->registryVersion_) {
                self->Refresh();
                return;
            }

            const Optional<uint64> key = self->categories_->SelectedKey();
            const usize index = key ? IndexOf(*key) : NoListing;
            if (index != NoListing && index != self->selectedListing_) {
                (void)self->SelectListing(index);
            }
        }));
    initialized_ = true;
    RebuildCategories();
    list_->SetSource(this);
    ShowHint();
    usize requested = 0;
    if (registry_.TakeShowRequest(requested)) {
        (void)SelectListing(requested);
    }

    return Result<void>::Success();
}

Result<void> MessageLogView::BuildLeft(ui::Splitter& splitter) noexcept {
    auto frame = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    auto list =
        SharedPtr<ui::ListView>::TryMake(allocator_, allocator_, categorySource_.ToSharedRef());
    if (!frame || !list) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    categories_ = list.Value();
    Result<void> built = categories_->SetRowHeight(MessageLogCategoryRowHeight);
    if (built) {
        built = frame.Value()->SetStyleBrush(ui::StyleBrush::Color(ui::ThemeSlot::Recessed));
    }

    if (built) {
        built = frame.Value()->SetPadding(MessageLogCategoryPadding);
    }

    if (built) {
        built = frame.Value()->TryAddChild(categories_);
    }

    if (built) {
        built = splitter.AddSlot(frame.Value(), {.value = MessageLogCategoryShare});
    }

    return built;
}

Result<void> MessageLogView::BuildRight(ui::Splitter& splitter) noexcept {
    auto stack = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    auto hint = ui::MakePlainLabel(allocator_, shaper_, MessageLogEmptyText, ui::NormalFontSize);
    auto list = SharedPtr<MessageLogListView>::TryMake(allocator_, allocator_);
    if (!stack || !hint || !list) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    emptyHint_ = hint.Value();
    emptyHint_->SetColor(ui::ColorRef{ui::ColorSource::SubduedForeground});
    emptyHint_->SetVisibility(ui::Visibility::Collapsed);
    list_ = list.Value();
    Result<void> built =
        list_->Initialize({.shaper = shaper_, .sourceCode = sourceCode_, .platform = platform_});
    if (built) {
        built = stack.Value()->TryAddSlot(emptyHint_, MessageLogPaddedSlot());
    }

    if (built) {
        built = stack.Value()->TryAddSlot(list_, ui::Fill(1));
    }

    if (built) {
        built = splitter.AddSlot(stack.Value(), {.value = 1 - MessageLogCategoryShare});
    }

    return built;
}

void MessageLogView::Refresh() noexcept {
    if (!initialized_) {
        return;
    }

    if (registry_.Version() != registryVersion_) {
        RebuildCategories();
    }

    usize requested = 0;
    if (registry_.TakeShowRequest(requested)) {
        (void)SelectListing(requested);
        return;
    }

    UpdateCategoryCounts();
    list_->Refresh();
    ShowHint();
}

void MessageLogView::UpdateCategoryCounts() noexcept {
    bool changed = false;
    for (usize index = 0; index < categoryCounts_.Size(); ++index) {
        const usize count = registry_.ListingAt(index).Count();
        if (categoryCounts_[index] != count) {
            categoryCounts_[index] = count;
            changed = true;
        }
    }

    if (changed) {
        categories_->Refresh();
    }
}

MessageLogListing* MessageLogView::Listing() const noexcept {
    return SelectedListingObject();
}

uint64 MessageLogView::Version() const noexcept {
    return registry_.Version() == registryVersion_ ? selectionVersion_ : 0;
}

void MessageLogView::Update() noexcept {
    RebuildCategories();
    ShowHint();
}

MessageLogListing* MessageLogView::SelectedListingObject() const noexcept {
    return selectedListing_ < registry_.Count() ? &registry_.ListingAt(selectedListing_) : nullptr;
}

Result<void> MessageLogView::SelectListing(usize index) noexcept {
    if (initialized_ && registry_.Version() != registryVersion_) {
        RebuildCategories();
    }

    if (index >= registry_.Count() || index >= categoryNames_.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    PickListing(index);
    list_->Refresh();
    ShowHint();
    return Result<void>::Success();
}

void MessageLogView::PickListing(usize index) noexcept {
    selectedListing_ = index;
    selectedSerial_ = index != NoListing ? registry_.SerialAt(index) : 0;
    ++selectionVersion_;
    if (index == NoListing) {
        return;
    }

    selectingCategory_ = true;
    categories_->ClearSelection();
    auto selected = categories_->SetItemSelection(KeyOf(index), true);
    selectingCategory_ = false;
    if (!selected) {
        Log::Warning(LogEditorFramework, "The Message Log category could not be selected ({Error})",
                     ErrorCodeName(selected.Error()));
    }
}

usize MessageLogView::CategoryCount() const noexcept {
    return categoryNames_.Size();
}

const Text& MessageLogView::CategoryName(usize index) const noexcept {
    return categoryNames_[index];
}

usize MessageLogView::CategoryMessageCount(usize index) const noexcept {
    return categoryCounts_[index];
}

void MessageLogView::RebuildCategories() noexcept {
    // 고른 listing은 등록 번호로만 잇는다(앞 항목이 빠지면 index와 Count가 함께 준다 — d3 리뷰
    // S1).
    const uint32 selectedSerial = selectedSerial_;
    categoryNames_.Clear();
    categoryCounts_.Clear();
    for (usize index = 0; index < registry_.Count(); ++index) {
        auto added = categoryNames_.TryPushBack(registry_.NameAt(index).Clone());
        if (added) {
            added = categoryCounts_.TryPushBack(registry_.ListingAt(index).Count());
        }

        if (!added) {
            Log::Warning(LogEditorFramework,
                         "The Message Log categories could not be listed ({Error})",
                         ErrorCodeName(added.Error()));
            categoryNames_.Clear();
            categoryCounts_.Clear();
            break;
        }
    }

    registryVersion_ = registry_.Version();
    categories_->Refresh();
    usize kept = NoListing;
    for (usize index = 0; index < categoryNames_.Size(); ++index) {
        if (selectedSerial != 0 && registry_.SerialAt(index) == selectedSerial) {
            kept = index;
            break;
        }
    }

    if (kept == NoListing && !categoryNames_.IsEmpty()) {
        kept = 0;
    }

    PickListing(kept);
}

void MessageLogView::ShowHint() noexcept {
    const bool empty = registry_.Count() == 0;
    emptyHint_->SetVisibility(empty ? ui::Visibility::Visible : ui::Visibility::Collapsed);
    list_->SetVisibility(empty ? ui::Visibility::Collapsed : ui::Visibility::Visible);
}

Vec2 MessageLogView::ComputeDesiredSize(float) const noexcept {
    return frame_ ? frame_->GetDesiredSize() : Vec2{};
}

Result<void> MessageLogView::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    return initialized_ ? frame_->ArrangeIfNeeded(geometry.MakeChild(geometry.size, {}, {}, {}))
                        : Result<void>::Success();
}

ui::KeyReply MessageLogView::OnKeyEvent(const ui::KeyEvent& key) noexcept {
    const ui::KeyReply reply = list_ ? list_->OnKeyEvent(key) : Element::OnKeyEvent(key);
    return reply.IsHandled() ? reply : Element::OnKeyEvent(key);
}

void MessageLogView::OnUiHostServicesChanged() noexcept {
    timer_.Reset();
    Element::OnUiHostServicesChanged();
    ui::Application* app = ui::Application::Find(*this);
    SharedPtr<ui::Element> self = Parent() ? Parent()->FindChild(this) : SharedPtr<ui::Element>{};
    if (!app || self.Get() != this) {
        return;
    }

    auto timer = app->StartTimer(self, MessageLogRefreshSeconds,
                                 Delegate<void()>::CreateLambda([this]() noexcept { Refresh(); }));
    if (!timer) {
        Log::Warning(LogEditorFramework, "The Message Log refresh timer could not start ({Error})",
                     ErrorCodeName(timer.Error()));
        return;
    }

    timer_ = Move(timer.Value());
}

} // namespace rocks::editor
