#include "GalleryGrid.h"

#include <Core/Diagnostics/Log.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Scrolling/ScrollView.h>
#include <UiFramework/Layout/VerticalStack.h>

namespace rocks::ui::gallery {

namespace {

// UE NextSlot의 칸 여백이다(체크 12, 이름 (24, 16, 12, 16), 위젯 (12, 16, 12, 16)).
constexpr Vec4 TogglePadding{12, 12, 12, 12};
constexpr Vec4 NamePadding{24, 16, 12, 16};
constexpr Vec4 WidgetPadding{12, 16, 12, 16};
constexpr LogCategory LogGalleryGrid{"UiDemo.GalleryGrid"};

} // namespace

GalleryGrid::GalleryGrid(GalleryContext& context, uint32 bands) noexcept
    : context_(context), contents_(context.allocator), toggles_(context.allocator),
      names_(context.allocator), bands_(bands == 0 || bands > MaxBands ? MaxBands : bands) {
    auto grid = SharedPtr<Grid>::TryMake(context.allocator, context.allocator);
    if (!grid) {
        status_ = Result<void>::Failure(grid.Error());
        return;
    }

    grid_ = Move(grid.Value());
}

void GalleryGrid::AddRow(StringView name, StringView usage, Span<const SharedPtr<Element>> widgets,
                         float spacing) noexcept {
    if (status_) {
        status_ = TryAddRow(name, usage, widgets, spacing);
    }
}

void GalleryGrid::AddRow(StringView name, StringView usage,
                         const SharedPtr<Element>& widget) noexcept {
    AddRow(name, usage, Span<const SharedPtr<Element>>(&widget, 1));
}

Result<void> GalleryGrid::TryAddRow(StringView name, StringView usage,
                                    Span<const SharedPtr<Element>> widgets,
                                    float spacing) noexcept {
    Allocator& allocator = context_.allocator;
    auto row = SharedPtr<HorizontalStack>::TryMake(allocator, allocator);
    auto toggle = SharedPtr<CheckBox>::TryMake(allocator, allocator);
    auto names = SharedPtr<VerticalStack>::TryMake(allocator, allocator);
    auto label = MakeText(context_, name, NormalFont, ColorRef::Specified(LabelColor));
    auto rocks = MakeText(context_, usage, SmallFont, ColorRef::FromTheme(ThemeSlot::White25));
    if (const ErrorCode error = FirstError(row, toggle, names, label, rocks);
        error != ErrorCode::None) {
        return Result<void>::Failure(error);
    }

    for (usize i = 0; i < widgets.Size(); ++i) {
        if (!widgets[i]) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        auto added = row.Value()->TryAddSlot(
            widgets[i], {.before = i == 0 ? 0.0f : spacing, .alignment = StackAlignment::Center});
        if (!added) {
            return added;
        }
    }

    auto added = names.Value()->TryAddSlot(label.Value(), {.alignment = StackAlignment::End});
    if (added) {
        added = names.Value()->TryAddSlot(rocks.Value(), {.alignment = StackAlignment::End});
    }

    // 체크 상자는 행의 활성 상태를 그대로 보여 주고 바꾼다(UE
    // IsChecked_Lambda·OnCheckStateChanged). 행이 사라져도 콜백이 매달리지 않게 약한 참조로 잡는다.
    if (added) {
        added = toggle.Value()->SetState(CheckState::Checked);
    }

    if (!added) {
        return added;
    }

    toggle.Value()->SetOnChanged(Delegate<void(CheckState)>::CreateLambda(
        [content = WeakPtr<HorizontalStack>(row.Value())](CheckState state) noexcept {
            if (auto locked = content.Lock()) {
                locked->SetEnabled(state == CheckState::Checked);
            }
        }));

    if (added) {
        added = contents_.TryPushBack(row.Value());
    }

    if (added) {
        added = toggles_.TryPushBack(toggle.Value());
    }

    if (added) {
        added = names_.TryPushBack(names.Value());
    }

    if (!added) {
        return added;
    }

    ++count_;
    return Result<void>::Success();
}

float GalleryGrid::BandWidth(uint32 begin, uint32 end) const noexcept {
    float toggle = 0;
    float name = 0;
    float content = 0;
    for (uint32 i = begin; i < end; ++i) {
        const float t = toggles_[i]->GetDesiredSize().x;
        const float n = names_[i]->GetDesiredSize().x;
        const float c = contents_[i]->GetDesiredSize().x;
        toggle = t > toggle ? t : toggle;
        name = n > name ? n : name;
        content = c > content ? c : content;
    }

    return toggle + TogglePadding.x + TogglePadding.z + name + NamePadding.x + NamePadding.z +
           content + WidgetPadding.x + WidgetPadding.z;
}

uint32 GalleryGrid::ChooseSplit() noexcept {
    // 묶음마다 행 수를 늘리되(최소 RowsPerColumn) 가장 고른 경계다.
    const uint32 balanced =
        count_ > RowsPerColumn * bands_ ? (count_ + bands_ - 1) / bands_ : RowsPerColumn;
    if (bands_ < 2 || balanced >= count_) {
        return count_;
    }

    // 원하는 크기를 잰다(트리에 붙기 전이라 기본 스타일 값이다 — 경계 고르기에는 충분하다).
    for (uint32 i = 0; i < count_; ++i) {
        if (!toggles_[i]->Prepass(1) || !names_[i]->Prepass(1) || !contents_[i]->Prepass(1)) {
            Log::Warning(LogGalleryGrid, "Row {Row} could not be measured; using one band", i);
            return count_;
        }
    }

    // 고른 자리에서 가까운 순으로(첫 묶음이 더 긴 쪽 먼저) 창에 드는 경계를 찾는다.
    for (uint32 offset = 0; offset < count_; ++offset) {
        const uint32 candidates[] = {balanced + offset, balanced - offset};
        for (uint32 split : candidates) {
            if (split == 0 || split >= count_ || split > balanced + offset) {
                continue;
            }

            if (BandWidth(0, split) + BandWidth(split, count_) <= MaxContentWidth) {
                return split;
            }
        }

        if (offset >= balanced) {
            break;
        }
    }

    // 가장 고른 경계의 폭을 남긴다(어느 행이 넓은지 찾는 단서).
    Log::Info(LogGalleryGrid,
              "No two-band split of {Rows} rows fits {Width} px (balanced split: {Left} + {Right} "
              "px); using one band",
              count_, MaxContentWidth, BandWidth(0, balanced), BandWidth(balanced, count_));
    return count_;
}

Result<SharedPtr<Element>> GalleryGrid::Finish() noexcept {
    if (!status_) {
        return Result<SharedPtr<Element>>::Failure(status_.Error());
    }

    // 묶음은 bands_개까지다 — 첫 묶음 행 수(split)는 창 폭에 드는 가장 고른 경계다.
    const uint32 split = ChooseSplit();
    for (uint32 i = 0; i < count_; ++i) {
        const bool second = i >= split;
        const uint32 column = second ? ColumnsPerRow : 0;
        const uint32 line = second ? i - split : i;
        auto placed = grid_->TryAddSlot(toggles_[i], {.column = column,
                                                      .row = line,
                                                      .padding = TogglePadding,
                                                      .horizontal = StackAlignment::Start,
                                                      .vertical = StackAlignment::Center});
        if (placed) {
            placed = grid_->TryAddSlot(names_[i], {.column = column + 1,
                                                   .row = line,
                                                   .padding = NamePadding,
                                                   .horizontal = StackAlignment::End,
                                                   .vertical = StackAlignment::Center});
        }

        if (placed) {
            placed = grid_->TryAddSlot(contents_[i], {.column = column + 2,
                                                      .row = line,
                                                      .padding = WidgetPadding,
                                                      .horizontal = StackAlignment::Start,
                                                      .vertical = StackAlignment::Center});
        }

        if (!placed) {
            return Result<SharedPtr<Element>>::Failure(placed.Error());
        }
    }

    auto scroll = SharedPtr<ScrollView>::TryMake(context_.allocator, context_.allocator);
    if (!scroll) {
        return Result<SharedPtr<Element>>::Failure(scroll.Error());
    }

    scroll.Value()->SetClipToBounds(true);
    if (auto added = scroll.Value()->TryAddChild(grid_); !added) {
        return Result<SharedPtr<Element>>::Failure(added.Error());
    }

    return Result<SharedPtr<Element>>::Success(scroll.Value());
}

usize GalleryGrid::RowCount() const noexcept {
    return contents_.Size();
}

SharedPtr<Element> GalleryGrid::RowContent(usize row) const noexcept {
    return row < contents_.Size() ? contents_[row] : SharedPtr<Element>{};
}

SharedPtr<Element> GalleryGrid::RowToggle(usize row) const noexcept {
    return row < toggles_.Size() ? toggles_[row] : SharedPtr<Element>{};
}

} // namespace rocks::ui::gallery
