#include <UiWidget/Lists/ListViewBaseWidget.generated.h>
#include <Core/Diagnostics/Log.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogListViewWidget{"UiWidget.ListView"};

// 목록 막대가 받는 보임 정책인가(Auto·Always — 38.1절).
bool IsListScrollBarVisibility(ScrollBarVisibility visibility) noexcept {
    return visibility == ScrollBarVisibility::Auto || visibility == ScrollBarVisibility::Always;
}

} // namespace

ListViewBaseWidget::ListViewBaseWidget(Allocator& allocator) noexcept
    : itemClicked_(allocator), selectionChanged_(allocator), itemScrolled_(allocator) {
}

Result<void> ListViewBaseWidget::SetSource(const SharedRef<TableRowSource>& source) noexcept {
    if (CachedElement()) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    source_ = source.AsSharedPtr();
    return Result<void>::Success();
}

Result<SharedPtr<Element>> ListViewBaseWidget::BuildElement(ObjectRegistry& objects) noexcept {
    if (!source_) {
        return Result<SharedPtr<Element>>::Failure(ErrorCode::NotReady);
    }

    auto built = CreateView(objects.ObjectAllocator(), source_.ToSharedRef());
    if (built) {
        auto& view = StaticElementCast<ListView>(*built.Value());
        view.SetOnItemClicked(
            Delegate<void(uint64)>::CreateLambda([&objects, owner = Handle()](uint64 key) noexcept {
                auto widget =
                    objects.ResolveForWrite<ListViewBaseWidget>(objects.OwnerAccess(), owner);
                if (widget) {
                    widget.Value().Get().Value()->itemClicked_.Broadcast(
                        {objects, objects.OwnerAccess(), owner}, key);
                }
            }));
        view.SetOnSelectionChanged(Delegate<void()>::CreateLambda([&objects,
                                                                   owner = Handle()]() noexcept {
            auto widget = objects.ResolveForWrite<ListViewBaseWidget>(objects.OwnerAccess(), owner);
            if (widget) {
                widget.Value().Get().Value()->selectionChanged_.Broadcast(
                    {objects, objects.OwnerAccess(), owner});
            }
        }));
        view.SetOnItemScrolledIntoView(
            Delegate<void(uint64)>::CreateLambda([&objects, owner = Handle()](uint64 key) noexcept {
                auto widget =
                    objects.ResolveForWrite<ListViewBaseWidget>(objects.OwnerAccess(), owner);
                if (widget) {
                    widget.Value().Get().Value()->itemScrolled_.Broadcast(
                        {objects, objects.OwnerAccess(), owner}, key);
                }
            }));
    }

    return built;
}

void ListViewBaseWidget::ApplyProperties(Element& element) noexcept {
    auto& view = StaticElementCast<ListView>(element);
    view.SetSelectionMode(static_cast<ListSelectionMode>(selectionMode_));
    view.SetScrollIntoViewAlignment(static_cast<ScrollIntoViewAlignment>(scrollAlignment_));
    view.SetPointerScrolling(pointerScrolling_);
    view.SetSelectOnNavigation(selectOnNavigation_);
    (void)view.SetWheelMultiplier(wheelMultiplier_);
    view.SetShowScrollbar(showScrollbar_);
    // 손상된 에셋의 범위 밖 값은 기본으로 두되 원인을 남긴다(조용히 넘기지 않는다).
    const auto visibility = static_cast<ScrollBarVisibility>(scrollbarVisibility_);
    if (!IsListScrollBarVisibility(visibility)) {
        Log::Warning(LogListViewWidget,
                     "List scroll bar visibility value {Value} is not Auto or Always; using Auto",
                     scrollbarVisibility_);
        // Auto는 목록이 늘 받는 정책이다(실패하지 않는다).
        (void)view.SetScrollBarVisibility(ScrollBarVisibility::Auto);
    } else if (auto set = view.SetScrollBarVisibility(visibility); !set) {
        Log::Warning(LogListViewWidget, "The list scroll bar visibility could not apply: {Error}",
                     ErrorCodeName(set.Error()));
    }

    if (scrollbarPlacement_ > static_cast<uint8>(ScrollBarPlacement::Overlay)) {
        Log::Warning(LogListViewWidget,
                     "List scroll bar placement value {Value} is out of range; using Reserve",
                     scrollbarPlacement_);
        view.SetScrollBarPlacement(ScrollBarPlacement::Reserve);
    } else {
        view.SetScrollBarPlacement(static_cast<ScrollBarPlacement>(scrollbarPlacement_));
    }

    if (auto padded = view.SetScrollbarPadding(scrollbarPadding_); !padded) {
        Log::Warning(LogListViewWidget, "The list scroll bar padding could not apply: {Error}",
                     ErrorCodeName(padded.Error()));
    }
}

void ListViewBaseWidget::SetShowScrollbar(bool show) noexcept {
    showScrollbar_ = show;
    if (auto live = CachedElement()) {
        StaticElementCast<ListView>(*live).SetShowScrollbar(show);
    }
}

bool ListViewBaseWidget::IsScrollbarShown() const noexcept {
    return showScrollbar_;
}

Result<void> ListViewBaseWidget::SetScrollBarVisibility(ScrollBarVisibility visibility) noexcept {
    if (!IsListScrollBarVisibility(visibility)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    scrollbarVisibility_ = static_cast<uint8>(visibility);
    if (auto live = CachedElement()) {
        return StaticElementCast<ListView>(*live).SetScrollBarVisibility(visibility);
    }

    return Result<void>::Success();
}

ScrollBarVisibility ListViewBaseWidget::GetScrollBarVisibility() const noexcept {
    return static_cast<ScrollBarVisibility>(scrollbarVisibility_);
}

void ListViewBaseWidget::SetScrollBarPlacement(ScrollBarPlacement placement) noexcept {
    scrollbarPlacement_ = static_cast<uint8>(placement);
    if (auto live = CachedElement()) {
        StaticElementCast<ListView>(*live).SetScrollBarPlacement(placement);
    }
}

ScrollBarPlacement ListViewBaseWidget::GetScrollBarPlacement() const noexcept {
    return static_cast<ScrollBarPlacement>(scrollbarPlacement_);
}

Result<void> ListViewBaseWidget::SetScrollbarPadding(Vec4 padding) noexcept {
    if (!padding.IsFinite() || padding.x < 0 || padding.y < 0 || padding.z < 0 || padding.w < 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    scrollbarPadding_ = padding;
    if (auto live = CachedElement()) {
        return StaticElementCast<ListView>(*live).SetScrollbarPadding(padding);
    }

    return Result<void>::Success();
}

Vec4 ListViewBaseWidget::GetScrollbarPadding() const noexcept {
    return scrollbarPadding_;
}

void ListViewBaseWidget::Refresh() noexcept {
    if (auto live = CachedElement()) {
        StaticElementCast<ListView>(*live).Refresh();
    }
}

void ListViewBaseWidget::SetPointerScrolling(bool enabled) noexcept {
    pointerScrolling_ = enabled;
    if (auto live = CachedElement()) {
        StaticElementCast<ListView>(*live).SetPointerScrolling(enabled);
    }
}

void ListViewBaseWidget::SetSelectOnNavigation(bool enabled) noexcept {
    selectOnNavigation_ = enabled;
    if (auto live = CachedElement()) {
        StaticElementCast<ListView>(*live).SetSelectOnNavigation(enabled);
    }
}

Result<void> ListViewBaseWidget::SetWheelMultiplier(float multiplier) noexcept {
    if (!math::IsFinite(multiplier) || multiplier < 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    wheelMultiplier_ = multiplier;
    if (auto live = CachedElement()) {
        return StaticElementCast<ListView>(*live).SetWheelMultiplier(multiplier);
    }

    return Result<void>::Success();
}

double ListViewBaseWidget::ScrollOffset() const noexcept {
    auto live = CachedElement();
    return live ? StaticElementCast<ListView>(*live).ScrollOffset() : 0;
}

Result<void> ListViewBaseWidget::ScrollToStart() noexcept {
    return SetScrollOffset(0);
}

Result<void> ListViewBaseWidget::ScrollToEnd() noexcept {
    auto live = CachedElement();
    return live ? StaticElementCast<ListView>(*live).ScrollToEnd()
                : Result<void>::Failure(ErrorCode::NotReady);
}

Result<void> ListViewBaseWidget::SetScrollOffset(double offset) noexcept {
    auto live = CachedElement();
    return live ? StaticElementCast<ListView>(*live).SetScrollOffset(offset)
                : Result<void>::Failure(ErrorCode::NotReady);
}

Result<void> ListViewBaseWidget::ScrollIndexIntoView(uint32 index) noexcept {
    auto live = CachedElement();
    return live ? StaticElementCast<ListView>(*live).ScrollIndexIntoView(index)
                : Result<void>::Failure(ErrorCode::NotReady);
}

Result<void> ListViewBaseWidget::NavigateToIndex(uint32 index, uint32 user) noexcept {
    auto live = CachedElement();
    return live ? StaticElementCast<ListView>(*live).NavigateToIndex(index, user)
                : Result<void>::Failure(ErrorCode::NotReady);
}

Result<void> ListViewBaseWidget::SelectIndex(uint32 index) noexcept {
    auto live = CachedElement();
    return live ? StaticElementCast<ListView>(*live).SelectIndex(index)
                : Result<void>::Failure(ErrorCode::NotReady);
}

Event<uint64>& ListViewBaseWidget::OnItemClicked() noexcept {
    return itemClicked_;
}

Event<>& ListViewBaseWidget::OnSelectionChanged() noexcept {
    return selectionChanged_;
}

Event<uint64>& ListViewBaseWidget::OnItemScrolledIntoView() noexcept {
    return itemScrolled_;
}

void ListViewBaseWidget::SetSelectionMode(ListSelectionMode mode) noexcept {
    selectionMode_ = static_cast<uint8>(mode);
    if (auto live = CachedElement()) {
        StaticElementCast<ListView>(*live).SetSelectionMode(mode);
    }
}

void ListViewBaseWidget::SetScrollIntoViewAlignment(ScrollIntoViewAlignment align) noexcept {
    scrollAlignment_ = static_cast<uint8>(align);
    if (auto live = CachedElement()) {
        StaticElementCast<ListView>(*live).SetScrollIntoViewAlignment(align);
    }
}

bool ListViewBaseWidget::IsItemVisible(uint64 key) const noexcept {
    auto live = CachedElement();
    return live && StaticElementCast<ListView>(*live).IsItemVisible(key);
}

bool ListViewBaseWidget::IsRefreshPending() const noexcept {
    auto live = CachedElement();
    return live && StaticElementCast<ListView>(*live).IsRefreshPending();
}

Span<const uint64> ListViewBaseWidget::SelectedKeys() const noexcept {
    auto live = CachedElement();
    return live ? StaticElementCast<ListView>(*live).SelectedKeys() : Span<const uint64>{};
}

Result<void> ListViewBaseWidget::SetItemSelection(uint64 key, bool selected) noexcept {
    auto live = CachedElement();
    return live ? StaticElementCast<ListView>(*live).SetItemSelection(key, selected)
                : Result<void>::Failure(ErrorCode::NotReady);
}

Result<void> ListViewBaseWidget::ScrollItemIntoView(uint64 key) noexcept {
    auto live = CachedElement();
    if (!live) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto& view = StaticElementCast<ListView>(*live);
    auto index = view.FindIndex(key);
    return index ? view.ScrollIndexIntoView(index.Value()) : Result<void>::Failure(index.Error());
}

Result<void> ListViewBaseWidget::NavigateToItem(uint64 key, uint32 user) noexcept {
    auto live = CachedElement();
    if (!live) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto& view = StaticElementCast<ListView>(*live);
    auto index = view.FindIndex(key);
    return index ? view.NavigateToIndex(index.Value(), user) : Result<void>::Failure(index.Error());
}

void ListViewBaseWidget::CancelScrollIntoView() noexcept {
    if (auto live = CachedElement()) {
        StaticElementCast<ListView>(*live).CancelScrollIntoView();
    }
}

void ListViewBaseWidget::ReleaseElements() noexcept {
    if (auto live = CachedElement()) {
        auto& view = StaticElementCast<ListView>(*live);
        // 행 Widget을 풀에 돌려준다(UE ReleaseSlateResources → HandleRowReleased).
        view.ReleaseAllRows();
        view.SetOnItemClicked({});
        view.SetOnSelectionChanged({});
        view.SetOnItemScrolledIntoView({});
    }

    Widget::ReleaseElements();
}

void ListViewBaseWidget::ClearSelection() noexcept {
    if (auto live = CachedElement()) {
        StaticElementCast<ListView>(*live).ClearSelection();
    }
}

Optional<uint64> ListViewBaseWidget::SelectedKey() const noexcept {
    auto live = CachedElement();
    return live ? StaticElementCast<ListView>(*live).SelectedKey() : Optional<uint64>{};
}

} // namespace rocks::ui
