#include "LayoutPage.h"
#include <UiWindowHost/Text/FontTextShaper.h>

#include <Core/Text/StringBuilder.h>
#include <Localization/Loc.h>
#include <UiFramework/Layout/AnchorCanvas.h>
#include <UiFramework/Layout/DeferredBox.h>
#include <UiFramework/Lists/Carousel.h>
#include <UiFramework/Lists/CarouselPage.h>
#include <UiFramework/Lists/HeaderRow.h>
#include <UiFramework/Layout/FitBox.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/Grid.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Window/WindowTitleBar.h>
#include <UiFramework/Layout/ScaleLayer.h>
#include <UiFramework/Scrolling/ScrollView.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Layout/Splitter.h>
#include <UiFramework/Layout/Switcher.h>
#include <UiFramework/Layout/UniformGrid.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Window/WindowTitleBarArea.h>
#include <UiFramework/Layout/WrapStack.h>

namespace rocks::ui::gallery {

namespace {

// 무대(견본을 담는 테두리 상자) 크기다.
constexpr Vec2 WideStage{320, 44};
constexpr Vec2 TallStage{140, 150};
constexpr Vec2 GridStage{320, 120};
constexpr Vec2 UniformStage{320, 80};
constexpr Vec2 WrapStage{320, 110};
constexpr Vec2 OverlayStage{200, 80};
// 분할 막대 견본 무대와 가운데 칸 최소 길이다.
constexpr Vec2 SplitterStage{420, 120};
constexpr float SplitterSampleMinimum = 60.0f;
// 열 머리 견본 폭과 고정·수동 열 폭이다.
constexpr Vec2 HeaderStage{420, 40};
constexpr float HeaderEyeWidth = 24.0f;
constexpr float HeaderTypeWidth = 110.0f;
constexpr Vec2 FitStage{110, 70};
constexpr Vec2 CanvasStage{320, 120};
constexpr Vec2 ScrollStage{200, 100};
constexpr Vec2 HorizontalScrollStage{200, 44};
// 스크롤 막대 정책 견본 하나의 무대다(넷을 나란히 둔다 — 23.6절).
constexpr Vec2 PolicyScrollStage{96, 72};
constexpr float PolicyGap = 8;
constexpr Vec2 SwitchStage{160, 60};
constexpr Vec2 DockStage{520, 260};
// 무대 테두리·안쪽 여백·상자 반경이다.
constexpr float LayoutStageRadius = 4;
constexpr float StagePadding = 6;
// 견본 상자 크기다.
constexpr Vec2 FitContentSize{100, 40};
constexpr Vec2 BadgeSize{56, 22};
// 지연 그리기 견본의 상자 크기와 무대 오른쪽 밖으로 걸치는 폭이다.
constexpr Vec2 DeferredBadgeSize{80, 22};
constexpr float DeferredOverhang = 40;
constexpr Vec2 CanvasBlockSize{70, 24};
constexpr float WrapExtent = 300;
constexpr Vec2 WrapSpacing{4, 4};
constexpr usize WrapBlockCount = 12;
constexpr usize ScrollRowCount = 12;
constexpr float UniformCellPadding = 2;
constexpr float SpacedSlot = 4;
constexpr float SmallScale = 0.75f;
constexpr float LargeScale = 1.25f;
constexpr float CarouselSpeed = 4;
constexpr float DockSideFraction = 0.3f;
constexpr float DockBottomFraction = 0.35f;
// 전환 견본의 페이지 이름이다.
constexpr const char* Pages[] = {"Page 1", "Page 2", "Page 3"};
constexpr usize PageCount = sizeof(Pages) / sizeof(Pages[0]);
// 상자 색 순서다(테마 강조색).
constexpr ThemeSlot BlockColors[] = {ThemeSlot::AccentBlue,   ThemeSlot::AccentGreen,
                                     ThemeSlot::AccentOrange, ThemeSlot::AccentPurple,
                                     ThemeSlot::AccentPink,   ThemeSlot::AccentYellow};
constexpr usize BlockColorCount = sizeof(BlockColors) / sizeof(BlockColors[0]);

// 색 상자 하나(둥근 채움 + 어두운 레이블)다.
Result<SharedPtr<Element>> MakeBlock(GalleryContext& context, StringView label,
                                     usize colorIndex) noexcept {
    auto block = MakeBlock(context, label, BlockColors[colorIndex % BlockColorCount]);
    if (!block) {
        return Result<SharedPtr<Element>>::Failure(block.Error());
    }

    return Result<SharedPtr<Element>>::Success(block.Value());
}

// 테두리를 그린 고정 크기 무대에 content를 담는다(Recessed 채움 + Dropdown 외곽선).
Result<SharedPtr<Element>> MakeStage(GalleryContext& context, const SharedPtr<Element>& content,
                                     Vec2 size) noexcept {
    auto frame = SharedPtr<Frame>::TryMake(context.allocator, context.allocator);
    if (!frame) {
        return Result<SharedPtr<Element>>::Failure(frame.Error());
    }

    const ThemeColors& theme = DefaultThemeColors();
    auto result = frame.Value()->Construct(
        {.content = content,
         .brush = Brush::RoundedBox(theme.Get(ThemeSlot::Recessed), LayoutStageRadius,
                                    theme.Get(ThemeSlot::Dropdown), 1.0f),
         .padding = {StagePadding, StagePadding, StagePadding, StagePadding}});
    if (!result) {
        return Result<SharedPtr<Element>>::Failure(result.Error());
    }

    return Sized(context, frame.Value(), size);
}

template <typename T>
Result<SharedPtr<Element>> Up(Result<SharedPtr<T>>&& made) noexcept {
    if (!made) {
        return Result<SharedPtr<Element>>::Failure(made.Error());
    }

    return Result<SharedPtr<Element>>::Success(made.Value());
}

Result<SharedPtr<Element>> MakeStack(GalleryContext& context, bool horizontal) noexcept {
    SharedPtr<StackPanel> stack;
    if (horizontal) {
        auto made = SharedPtr<HorizontalStack>::TryMake(context.allocator, context.allocator);
        if (!made) {
            return Result<SharedPtr<Element>>::Failure(made.Error());
        }

        stack = made.Value();
    } else {
        auto made = SharedPtr<VerticalStack>::TryMake(context.allocator, context.allocator);
        if (!made) {
            return Result<SharedPtr<Element>>::Failure(made.Error());
        }

        stack = made.Value();
    }

    struct Part {
        const char* label;
        StackSlot slot;
    };

    const Part parts[] = {
        {"Auto", {.after = SpacedSlot}},
        {"Auto", {.after = SpacedSlot}},
        {"Fill 1", {.rule = StackSizeRule::Fill, .weight = 1, .after = SpacedSlot}},
        {"Fill 2", {.rule = StackSizeRule::Fill, .weight = 2}}};
    for (usize i = 0; i < sizeof(parts) / sizeof(parts[0]); ++i) {
        auto block = MakeBlock(context, parts[i].label, i);
        if (!block) {
            return block;
        }

        auto added = stack->TryAddSlot(block.Value(), parts[i].slot);
        if (!added) {
            return Result<SharedPtr<Element>>::Failure(added.Error());
        }
    }

    return MakeStage(context, stack, horizontal ? WideStage : TallStage);
}

Result<SharedPtr<Element>> MakeGrid(GalleryContext& context) noexcept {
    auto grid = SharedPtr<Grid>::TryMake(context.allocator, context.allocator);
    if (!grid) {
        return Result<SharedPtr<Element>>::Failure(grid.Error());
    }

    struct Cell {
        const char* label;
        GridSlot slot;
    };

    constexpr Vec4 Gap{2, 2, 2, 2};
    const Cell cells[] = {
        {"span 2", {.column = 0, .row = 0, .columnSpan = 2, .padding = Gap}},
        {"0,2", {.column = 2, .row = 0, .padding = Gap}},
        {"1,0", {.column = 0, .row = 1, .padding = Gap}},
        {"1,1 span 2 rows", {.column = 1, .row = 1, .rowSpan = 2, .padding = Gap}},
        {"1,2", {.column = 2, .row = 1, .padding = Gap}},
        {"2,0", {.column = 0, .row = 2, .padding = Gap}},
        {"2,2", {.column = 2, .row = 2, .padding = Gap}}};
    for (usize i = 0; i < sizeof(cells) / sizeof(cells[0]); ++i) {
        auto block = MakeBlock(context, cells[i].label, i);
        if (!block) {
            return block;
        }

        auto added = grid.Value()->TryAddSlot(block.Value(), cells[i].slot);
        if (!added) {
            return Result<SharedPtr<Element>>::Failure(added.Error());
        }
    }

    // 가운데 열이 남은 폭을 더 받는다(채움 비율 1 : 2 : 1).
    auto filled = grid.Value()->SetColumnFill(0, 1);
    if (filled) {
        filled = grid.Value()->SetColumnFill(1, 2);
    }

    if (filled) {
        filled = grid.Value()->SetColumnFill(2, 1);
    }

    if (!filled) {
        return Result<SharedPtr<Element>>::Failure(filled.Error());
    }

    return MakeStage(context, grid.Value(), GridStage);
}

Result<SharedPtr<Element>> MakeUniformGrid(GalleryContext& context) noexcept {
    auto grid = SharedPtr<UniformGrid>::TryMake(context.allocator, context.allocator);
    if (!grid) {
        return Result<SharedPtr<Element>>::Failure(grid.Error());
    }

    constexpr uint32 Columns = 4;
    constexpr uint32 Rows = 2;
    auto padded = grid.Value()->SetCellPadding(
        {UniformCellPadding, UniformCellPadding, UniformCellPadding, UniformCellPadding});
    if (!padded) {
        return Result<SharedPtr<Element>>::Failure(padded.Error());
    }

    StringBuilder<> label(context.allocator);
    for (uint32 row = 0; row < Rows; ++row) {
        for (uint32 column = 0; column < Columns; ++column) {
            label.Clear();
            auto formatted = label.TryAppendFormat("{},{}", row, column);
            auto block = formatted ? MakeBlock(context, label.View(), row * Columns + column)
                                   : Result<SharedPtr<Element>>::Failure(formatted.Error());
            if (!block) {
                return block;
            }

            auto added = grid.Value()->TryAddSlot(block.Value(), row, column);
            if (!added) {
                return Result<SharedPtr<Element>>::Failure(added.Error());
            }
        }
    }

    return MakeStage(context, grid.Value(), UniformStage);
}

Result<SharedPtr<Element>> MakeWrap(GalleryContext& context) noexcept {
    auto wrap = SharedPtr<WrapStack>::TryMake(context.allocator, context.allocator);
    if (!wrap) {
        return Result<SharedPtr<Element>>::Failure(wrap.Error());
    }

    constexpr const char* Labels[] = {"Wrap", "Box",  "keeps", "adding", "items", "to",
                                      "the",  "line", "until", "it",     "is",    "full"};
    auto result = wrap.Value()->SetPreferredExtent(WrapExtent);
    if (result) {
        result = wrap.Value()->SetSpacing(WrapSpacing);
    }

    for (usize i = 0; result && i < WrapBlockCount; ++i) {
        auto block = MakeBlock(context, Labels[i], i);
        result = block ? wrap.Value()->TryAddSlot(block.Value(), {})
                       : Result<void>::Failure(block.Error());
    }

    if (!result) {
        return Result<SharedPtr<Element>>::Failure(result.Error());
    }

    return MakeStage(context, wrap.Value(), WrapStage);
}

// 분할 막대 견본(UE SSplitter — 26.4절): 가로 셋(1 : 1 : 2, 가운데 최소 60)과 그 오른쪽 칸 안 세로
// 둘(내용 크기 머리 + 비율 몸통). 손잡이를 끌면 크기가 바뀐다.
Result<SharedPtr<Element>> MakeSplitter(GalleryContext& context) noexcept {
    auto outer = SharedPtr<Splitter>::TryMake(context.allocator, context.allocator);
    auto inner = SharedPtr<Splitter>::TryMake(context.allocator, context.allocator);
    auto left = MakeBlock(context, "Fraction 1", 0);
    auto middle = MakeBlock(context, "Min 60", 1);
    auto top = MakeBlock(context, "Content size", 2);
    auto bottom = MakeBlock(context, "Fraction", 3);
    if (const ErrorCode error = FirstError(outer, inner, left, middle, top, bottom);
        error != ErrorCode::None) {
        return Result<SharedPtr<Element>>::Failure(error);
    }

    inner.Value()->SetOrientation(StackDirection::Vertical);
    auto result =
        inner.Value()->AddSlot(top.Value(), {.sizeRule = SplitterSizeRule::SizeToContent});
    if (result) {
        result = inner.Value()->AddSlot(bottom.Value());
    }

    if (result) {
        result = outer.Value()->AddSlot(left.Value());
    }

    if (result) {
        result = outer.Value()->AddSlot(middle.Value(), {.minSize = SplitterSampleMinimum});
    }

    if (result) {
        result = outer.Value()->AddSlot(inner.Value(), {.value = 2});
    }

    if (!result) {
        return Result<SharedPtr<Element>>::Failure(result.Error());
    }

    return MakeStage(context, outer.Value(), SplitterStage);
}

// 열 머리 견본(UE SHeaderRow — 26.5절): 고정 눈 열(정렬·숨김 불가), 채움 Name, 수동 Type. 머리를
// 누르면 정렬 상태가 오름 → 내림 ↔ 오름으로 바뀌고(다른 열은 없음), 경계를 끌면 폭이 바뀐다.
Result<SharedPtr<Element>> MakeHeaderRow(GalleryContext& context) noexcept {
    auto shaper =
        SharedPtr<FontTextShaper>::TryMake(context.allocator, context.allocator, context.text);
    if (!shaper) {
        return Result<SharedPtr<Element>>::Failure(shaper.Error());
    }

    auto header =
        SharedPtr<HeaderRow>::TryMake(context.allocator, context.allocator, shaper.Value());
    if (!header) {
        return Result<SharedPtr<Element>>::Failure(header.Error());
    }

    HeaderRow& row = *header.Value();
    auto ready = row.Initialize(SmallFontSize);
    if (ready) {
        auto added = row.AddColumn({.id = "Visible",
                                    .sizing = HeaderColumnSizing::Fixed,
                                    .width = HeaderEyeWidth,
                                    .sortable = false,
                                    .hideable = false});
        ready = added ? Result<void>::Success() : Result<void>::Failure(added.Error());
    }

    if (ready) {
        auto added = row.AddColumn({.id = "Name",
                                    .label = Loc("Gallery.Layout.Name", "Name"),
                                    .toolTip = Loc("Gallery.Layout.ItemName", "Item name"),
                                    .sortMode = ColumnSortMode::Ascending});
        ready = added ? Result<void>::Success() : Result<void>::Failure(added.Error());
    }

    if (ready) {
        auto added = row.AddColumn({.id = "Type",
                                    .label = Loc("Gallery.Layout.Type", "Type"),
                                    .sizing = HeaderColumnSizing::Manual,
                                    .width = HeaderTypeWidth});
        ready = added ? Result<void>::Success() : Result<void>::Failure(added.Error());
    }

    if (!ready) {
        return Result<SharedPtr<Element>>::Failure(ready.Error());
    }

    // 정렬은 한 열만이다 — 요청한 열을 그 상태로, 다른 열은 없음으로 돌린다.
    HeaderRow* target = header.Value().Get();
    row.SetOnSort(
        HeaderRow::SortRequest::CreateLambda([target](usize column, ColumnSortMode mode) noexcept {
            for (usize i = 0; i < target->ColumnCount(); ++i) {
                (void)target->SetSortMode(i, i == column ? mode : ColumnSortMode::None);
            }
        }));
    return MakeStage(context, header.Value(), HeaderStage);
}

Result<SharedPtr<Element>> MakeOverlay(GalleryContext& context) noexcept {
    auto overlay = SharedPtr<Overlay>::TryMake(context.allocator, context.allocator);
    auto base = MakeBlock(context, "Base layer", 0);
    auto badge = MakeBlock(context, "Top", 2);
    if (const ErrorCode error = FirstError(overlay, base, badge); error != ErrorCode::None) {
        return Result<SharedPtr<Element>>::Failure(error);
    }

    // 위 층은 앵커 배치로 오른쪽 위 구석에 둔다.
    auto corner = SharedPtr<AnchorCanvas>::TryMake(context.allocator, context.allocator);
    if (!corner) {
        return Result<SharedPtr<Element>>::Failure(corner.Error());
    }

    auto result =
        corner.Value()->TryAddSlot(badge.Value(), {.anchorMin = {1, 0},
                                                   .anchorMax = {1, 0},
                                                   .offset = {0, 0, BadgeSize.x, BadgeSize.y},
                                                   .alignment = {1, 0}});
    if (result) {
        result = overlay.Value()->TryAddSlot(base.Value(), 0);
    }

    if (result) {
        result = overlay.Value()->TryAddSlot(corner.Value(), 1);
    }

    if (!result) {
        return Result<SharedPtr<Element>>::Failure(result.Error());
    }

    return MakeStage(context, overlay.Value(), OverlayStage);
}

// 지연 그리기 견본이다(Docs/Design/UiToolkit 48.3절). 자르는 무대 안 두 상자가 오른쪽 가장자리
// 밖으로 걸친다. 보통 상자는 무대 clip에 잘리고, DeferredBox 안 상자는 창 내용 위에 clip 없이 다
// 보인다(올리면 그려진 자리에서 맞는다).
Result<SharedPtr<Element>> MakeDeferred(GalleryContext& context) noexcept {
    auto canvas = SharedPtr<AnchorCanvas>::TryMake(context.allocator, context.allocator);
    auto deferred = SharedPtr<DeferredBox>::TryMake(context.allocator, context.allocator);
    auto clipped = MakeBlock(context, "Clipped", 1);
    auto floating = MakeBlock(context, "Deferred", 4);
    if (const ErrorCode error = FirstError(canvas, deferred, clipped, floating);
        error != ErrorCode::None) {
        return Result<SharedPtr<Element>>::Failure(error);
    }

    canvas.Value()->SetClipping(ElementClipping::ClipToBounds);
    auto result = deferred.Value()->TryAddChild(floating.Value());
    if (result) {
        result = canvas.Value()->TryAddSlot(
            clipped.Value(),
            {.anchorMin = {1, 0},
             .anchorMax = {1, 0},
             .offset = {DeferredOverhang, 0, DeferredBadgeSize.x, DeferredBadgeSize.y},
             .alignment = {1, 0}});
    }

    if (result) {
        result = canvas.Value()->TryAddSlot(
            deferred.Value(),
            {.anchorMin = {1, 1},
             .anchorMax = {1, 1},
             .offset = {DeferredOverhang, 0, DeferredBadgeSize.x, DeferredBadgeSize.y},
             .alignment = {1, 1}});
    }

    if (!result) {
        return Result<SharedPtr<Element>>::Failure(result.Error());
    }

    return MakeStage(context, canvas.Value(), OverlayStage);
}

Result<SharedPtr<Element>> MakeFit(GalleryContext& context, FitMode mode,
                                   StringView label) noexcept {
    auto fit = SharedPtr<FitBox>::TryMake(context.allocator, context.allocator);
    auto block = MakeBlock(context, label, static_cast<usize>(mode));
    if (const ErrorCode error = FirstError(fit, block); error != ErrorCode::None) {
        return Result<SharedPtr<Element>>::Failure(error);
    }

    auto sized = Sized(context, block.Value(), FitContentSize);
    if (!sized) {
        return sized;
    }

    fit.Value()->SetFit(mode);
    if (auto added = fit.Value()->TryAddChild(sized.Value()); !added) {
        return Result<SharedPtr<Element>>::Failure(added.Error());
    }

    return MakeStage(context, fit.Value(), FitStage);
}

Result<SharedPtr<Element>> MakeScaled(GalleryContext& context, float scale,
                                      StringView label) noexcept {
    auto layer = SharedPtr<ScaleLayer>::TryMake(context.allocator, context.allocator);
    auto block = MakeBlock(context, label, 3);
    if (const ErrorCode error = FirstError(layer, block); error != ErrorCode::None) {
        return Result<SharedPtr<Element>>::Failure(error);
    }

    auto result = layer.Value()->SetScale(scale);
    if (result) {
        result = layer.Value()->TryAddChild(block.Value());
    }

    if (!result) {
        return Result<SharedPtr<Element>>::Failure(result.Error());
    }

    return Result<SharedPtr<Element>>::Success(layer.Value());
}

Result<SharedPtr<Element>> MakeCanvas(GalleryContext& context) noexcept {
    auto canvas = SharedPtr<AnchorCanvas>::TryMake(context.allocator, context.allocator);
    if (!canvas) {
        return Result<SharedPtr<Element>>::Failure(canvas.Error());
    }

    struct Anchored {
        const char* label;
        CanvasSlot slot;
    };

    const Vec2 size = CanvasBlockSize;
    const Anchored items[] = {
        {"top left",
         {.anchorMin = {0, 0},
          .anchorMax = {0, 0},
          .offset = {0, 0, size.x, size.y},
          .alignment = {0, 0}}},
        {"top right",
         {.anchorMin = {1, 0},
          .anchorMax = {1, 0},
          .offset = {0, 0, size.x, size.y},
          .alignment = {1, 0}}},
        {"bottom left",
         {.anchorMin = {0, 1},
          .anchorMax = {0, 1},
          .offset = {0, 0, size.x, size.y},
          .alignment = {0, 1}}},
        {"bottom right",
         {.anchorMin = {1, 1},
          .anchorMax = {1, 1},
          .offset = {0, 0, size.x, size.y},
          .alignment = {1, 1}}},
        {"center",
         {.anchorMin = {0.5f, 0.5f}, .anchorMax = {0.5f, 0.5f}, .offset = {0, 0, size.x, size.y}}},
    };
    for (usize i = 0; i < sizeof(items) / sizeof(items[0]); ++i) {
        auto block = MakeBlock(context, items[i].label, i);
        if (!block) {
            return block;
        }

        auto added = canvas.Value()->TryAddSlot(block.Value(), items[i].slot);
        if (!added) {
            return Result<SharedPtr<Element>>::Failure(added.Error());
        }
    }

    return MakeStage(context, canvas.Value(), CanvasStage);
}

// prefix는 칸 이름 앞말이다("Row"·"Item", 정책 견본은 정책 이름).
Result<SharedPtr<Element>> MakeScroll(GalleryContext& context, bool horizontal,
                                      ScrollBarVisibility visibility = ScrollBarVisibility::Auto,
                                      StringView prefix = {}, Vec2 stage = ScrollStage) noexcept {
    auto scroll = SharedPtr<ScrollView>::TryMake(context.allocator, context.allocator,
                                                 horizontal ? StackDirection::Horizontal
                                                            : StackDirection::Vertical);
    if (!scroll) {
        return Result<SharedPtr<Element>>::Failure(scroll.Error());
    }

    scroll.Value()->SetScrollBarVisibility(visibility);

    // ScrollView는 내용 하나를 받는다. 상자들은 같은 방향 스택에 담는다.
    SharedPtr<StackPanel> list;
    if (horizontal) {
        auto made = SharedPtr<HorizontalStack>::TryMake(context.allocator, context.allocator);
        if (!made) {
            return Result<SharedPtr<Element>>::Failure(made.Error());
        }

        list = made.Value();
    } else {
        auto made = SharedPtr<VerticalStack>::TryMake(context.allocator, context.allocator);
        if (!made) {
            return Result<SharedPtr<Element>>::Failure(made.Error());
        }

        list = made.Value();
    }

    StringBuilder<> label(context.allocator);
    for (usize i = 0; i < ScrollRowCount; ++i) {
        label.Clear();
        const StringView name = !prefix.IsEmpty() ? prefix : horizontal ? "Item" : "Row";
        auto formatted = label.TryAppendFormat("{} {}", name, i + 1);
        auto block = formatted ? MakeBlock(context, label.View(), i)
                               : Result<SharedPtr<Element>>::Failure(formatted.Error());
        if (!block) {
            return block;
        }

        auto added = list->TryAddSlot(block.Value(), {.after = SpacedSlot});
        if (!added) {
            return Result<SharedPtr<Element>>::Failure(added.Error());
        }
    }

    if (auto added = scroll.Value()->TryAddChild(list); !added) {
        return Result<SharedPtr<Element>>::Failure(added.Error());
    }

    return MakeStage(context, scroll.Value(), horizontal ? HorizontalScrollStage : stage);
}

// 두 줄(위·아래)에 견본을 나란히 둔다(넓은 견본 넷을 좁은 칸에 — 스크롤 막대 정책 행).
Result<SharedPtr<Element>> MakePairRows(GalleryContext& context, Span<const SharedPtr<Element>> top,
                                        Span<const SharedPtr<Element>> bottom) noexcept {
    auto column = SharedPtr<VerticalStack>::TryMake(context.allocator, context.allocator);
    if (!column) {
        return Result<SharedPtr<Element>>::Failure(column.Error());
    }

    const Span<const SharedPtr<Element>> lines[] = {top, bottom};
    for (usize line = 0; line < 2; ++line) {
        auto row = SharedPtr<HorizontalStack>::TryMake(context.allocator, context.allocator);
        if (!row) {
            return Result<SharedPtr<Element>>::Failure(row.Error());
        }

        for (usize i = 0; i < lines[line].Size(); ++i) {
            auto added =
                row.Value()->TryAddSlot(lines[line][i], {.before = i == 0 ? 0 : PolicyGap});
            if (!added) {
                return Result<SharedPtr<Element>>::Failure(added.Error());
            }
        }

        auto added = column.Value()->TryAddSlot(row.Value(), {.before = line == 0 ? 0 : PolicyGap});
        if (!added) {
            return Result<SharedPtr<Element>>::Failure(added.Error());
        }
    }

    return Result<SharedPtr<Element>>::Success(column.Value());
}

// 단추로 바꾸는 전환 상자다(Switcher 또는 Carousel).
template <typename T>
Result<SharedPtr<Element>> MakeSwitchRow(GalleryContext& context, bool carousel) noexcept {
    Allocator& allocator = context.allocator;
    auto switcher = SharedPtr<T>::TryMake(allocator, allocator);
    auto row = SharedPtr<HorizontalStack>::TryMake(allocator, allocator);
    if (const ErrorCode error = FirstError(switcher, row); error != ErrorCode::None) {
        return Result<SharedPtr<Element>>::Failure(error);
    }

    for (usize i = 0; i < PageCount; ++i) {
        auto block = MakeBlock(context, Pages[i], i);
        if (!block) {
            return block;
        }

        Result<void> added = Result<void>::Success();
        if (carousel) {
            // 캐러셀 페이지는 처음 보일 때 내용을 만든다(UE 대응 없음 — CarouselPage lazy 생성).
            auto page = SharedPtr<CarouselPage>::TryMake(
                allocator, allocator,
                CarouselPage::Factory::CreateLambda(
                    [target = &context, i]() noexcept { return MakeBlock(*target, Pages[i], i); }));
            added = page ? StaticElementCast<Carousel>(*switcher.Value()).AddPage(page.Value())
                         : Result<void>::Failure(page.Error());
        } else {
            added = switcher.Value()->TryAddChild(block.Value());
        }

        if (!added) {
            return Result<SharedPtr<Element>>::Failure(added.Error());
        }
    }

    auto stage = MakeStage(context, switcher.Value(), SwitchStage);
    if (!stage) {
        return stage;
    }

    auto added = row.Value()->TryAddSlot(stage.Value(), {.after = SpacedSlot});
    for (usize i = 0; added && i < PageCount; ++i) {
        auto button = MakeTextButton(context, Pages[i]);
        if (!button) {
            return Result<SharedPtr<Element>>::Failure(button.Error());
        }

        button.Value()->SetOnClicked(Delegate<void()>::CreateLambda(
            [target = WeakPtr<T>(switcher.Value()), i, carousel]() noexcept {
                auto locked = target.Lock();
                if (!locked) {
                    return;
                }

                if (carousel) {
                    (void)StaticElementCast<Carousel>(*locked).Show(i, true, CarouselSpeed);
                } else {
                    (void)locked->SetActiveIndex(i);
                }
            }));
        added = row.Value()->TryAddSlot(button.Value(),
                                        {.after = SpacedSlot, .alignment = StackAlignment::Center});
    }

    if (!added) {
        return Result<SharedPtr<Element>>::Failure(added.Error());
    }

    return Result<SharedPtr<Element>>::Success(row.Value());
}

Result<SharedPtr<Element>> MakeTitleBar(GalleryContext& context) noexcept {
    auto area = SharedPtr<WindowTitleBarArea>::TryMake(context.allocator, context.allocator);
    auto block = MakeBlock(context, "Drag here to move the window", 0);
    if (const ErrorCode error = FirstError(area, block); error != ErrorCode::None) {
        return Result<SharedPtr<Element>>::Failure(error);
    }

    if (auto added = area.Value()->TryAddChild(block.Value()); !added) {
        return Result<SharedPtr<Element>>::Failure(added.Error());
    }

    return MakeStage(context, area.Value(), WideStage);
}

// 탭 묶음 셋(왼쪽·가운데·아래)을 나눈 도킹 영역이다.
Result<SharedPtr<DockManager>> MakeDocking(GalleryContext& context) noexcept {
    auto dock = SharedPtr<DockManager>::TryMake(context.allocator, context.allocator);
    auto shaper =
        SharedPtr<FontTextShaper>::TryMake(context.allocator, context.allocator, context.text);
    if (!dock || !shaper) {
        return Result<SharedPtr<DockManager>>::Failure(!dock ? dock.Error() : shaper.Error());
    }

    // 탭 닫기 단추 툴팁 "Close Tab"용이다(6.1절).
    dock.Value()->SetTextShaper(shaper.Value());

    struct Panel {
        const char* id;
        DockRole role;
    };

    constexpr Panel Panels[] = {{"Outliner", DockRole::Panel},
                                {"Viewport", DockRole::Document},
                                {"Details", DockRole::Panel},
                                {"Output Log", DockRole::Panel},
                                {"Content", DockRole::Panel}};
    for (usize i = 0; i < sizeof(Panels) / sizeof(Panels[0]); ++i) {
        auto header = MakeText(context, Panels[i].id);
        auto body = MakeBlock(context, Panels[i].id, i);
        if (const ErrorCode error = FirstError(header, body); error != ErrorCode::None) {
            return Result<SharedPtr<DockManager>>::Failure(error);
        }

        auto padded = PadContent(context, body.Value(), {8, 8, 8, 8});
        if (!padded) {
            return Result<SharedPtr<DockManager>>::Failure(padded.Error());
        }

        auto registered = dock.Value()->RegisterTab(
            {Panels[i].id, header.Value(), padded.Value(), Panels[i].role, true});
        if (!registered) {
            return Result<SharedPtr<DockManager>>::Failure(registered.Error());
        }
    }

    DockManager& area = *dock.Value();
    if (!area.OpenTab("Viewport") ||
        !area.Dock("Outliner", "Viewport", DockSide::Left, DockSideFraction) ||
        !area.Dock("Details", "Viewport", DockSide::Right, DockSideFraction) ||
        !area.Dock("Output Log", "Viewport", DockSide::Bottom, DockBottomFraction) ||
        !area.Dock("Content", "Output Log", DockSide::Center)) {
        return Result<SharedPtr<DockManager>>::Failure(ErrorCode::InvalidArgument);
    }

    return dock;
}

// 직접 그린 창의 제목 막대 견본이다(9.1절 UW7b). 실제 창 동작 대신 아무것도 하지 않는다.
struct TitleBarSample {
    StringView title;
    float width;
    bool active;
    bool maximized;
    bool canMaximize;
};

Result<SharedPtr<Element>> MakeTitleBar(GalleryContext& context,
                                        const TitleBarSample& sample) noexcept {
    const WindowStyle& style = DefaultWindowStyle();
    auto title = MakeText(context, sample.title, style.title.font);
    auto bar = SharedPtr<WindowTitleBar>::TryMake(context.allocator, context.allocator);
    auto made =
        SharedPtr<FontTextShaper>::TryMake(context.allocator, context.allocator, context.text);
    if (const ErrorCode error = FirstError(title, bar, made); error != ErrorCode::None) {
        return Result<SharedPtr<Element>>::Failure(error);
    }

    // 창 단추 툴팁은 묶인 레이블이다(언어 전환을 따른다 — Docs/Design/Localization 9.2b절 LZ2b5).
    Allocator* allocator = &context.allocator;
    const SharedPtr<TextShaper> shaper = made.Value();
    auto built = bar.Value()->Construct(
        {.title = title.Value(),
         .canMaximize = sample.canMaximize,
         .makeLabel =
             Delegate<Result<SharedPtr<TextLabel>>(const Text&, const FontStyle&)>::CreateLambda(
                 [allocator, shaper](const Text& text, const FontStyle& font) noexcept {
                     return MakeStyledLabel(*allocator, shaper, text, font);
                 })});
    if (!built) {
        return Result<SharedPtr<Element>>::Failure(built.Error());
    }

    bar.Value()->SetActive(sample.active);
    bar.Value()->SetMaximized(sample.maximized);
    return MakeStage(
        context, bar.Value(),
        {sample.width, WindowTitleBar::DesiredHeight(style, title.Value()->GetDesiredSize().y) +
                           2 * StagePadding});
}

} // namespace

Result<LayoutPage> BuildLayoutPage(GalleryContext& context) noexcept {
    // 도킹 견본(520)이 넓어 묶음 둘이 창(1280)에 들어가지 않는다 — 한 묶음으로 세로로 둔다.
    auto grid = UniquePtr<GalleryGrid>::TryMake(context.allocator, context, 1u);
    if (!grid) {
        return Result<LayoutPage>::Failure(grid.Error());
    }

    GalleryGrid& rows = *grid.Value();
    BuildStatus status;
    const auto one = [&](StringView name, StringView usage,
                         Result<SharedPtr<Element>> sample) noexcept {
        if (status.Take(sample, name)) {
            rows.AddRow(name, usage, sample.Value());
        }
    };
    // 도킹은 에디터의 바탕이라 맨 위에 둔다(self-test도 화면 안에서 끈다).
    auto docking = MakeDocking(context);
    if (status.Take(docking, "Docking")) {
        one("Docking", "DockManager (split, tab drag)",
            MakeStage(context, docking.Value(), DockStage));
    }

    // 직접 그린 창 제목 막대: 활성·비활성(흐림)·최대화(복원 아이콘)·크기 고정(최대화 꺼짐)·좁은
    // 폭(제목 잘림). 창 버튼에 올리면 툴팁, 누르면 올림·눌림 바탕(닫기는 빨강)을 본다.
    {
        constexpr float BarWidth = 420;
        constexpr float NarrowWidth = 200;
        const TitleBarSample samples[] = {
            {"Rocks Editor", BarWidth, true, false, true},
            {"Inactive Window", BarWidth, false, false, true},
            {"Maximized Window", BarWidth, true, true, true},
            {"Fixed Size Dialog", BarWidth, true, false, false},
            {"A Very Long Window Title That Does Not Fit", NarrowWidth, true, false, true}};
        constexpr StringView names[] = {
            "Window Title Bar", "Window Title Bar (inactive)", "Window Title Bar (maximized)",
            "Window Title Bar (fixed size)", "Window Title Bar (narrow)"};
        constexpr StringView usages[] = {"WindowTitleBar + DefaultWindowStyle()",
                                         "WindowTitleBar::SetActive(false)",
                                         "WindowTitleBar::SetMaximized(true)",
                                         "Args::canMaximize = false", "title clipped to its slot"};
        for (usize i = 0; i < sizeof(samples) / sizeof(samples[0]); ++i) {
            one(names[i], usages[i], MakeTitleBar(context, samples[i]));
        }
    }

    one("Horizontal Stack", "HorizontalStack (Auto, Fill)", MakeStack(context, true));
    one("Vertical Stack", "VerticalStack (Auto, Fill)", MakeStack(context, false));
    one("Grid", "Grid (span, fill weights)", MakeGrid(context));
    one("Uniform Grid", "UniformGrid", MakeUniformGrid(context));
    one("Wrap Stack", "WrapStack", MakeWrap(context));
    one("Overlay", "Overlay (z order)", MakeOverlay(context));
    one("Deferred Box", "DeferredBox (paints above the window, unclipped)", MakeDeferred(context));
    one("Splitter", "Splitter (fraction, min size, content size, nested)", MakeSplitter(context));
    one("Header Row", "HeaderRow (fixed, fill, manual, sort)", MakeHeaderRow(context));
    {
        auto fit = MakeFit(context, FitMode::Fit, "Fit");
        auto cover = MakeFit(context, FitMode::Cover, "Cover");
        auto fill = MakeFit(context, FitMode::Fill, "Fill");
        if (status.Take(fit, "Fit Box") && status.Take(cover, "Fit Box") &&
            status.Take(fill, "Fit Box")) {
            const SharedPtr<Element> parts[] = {fit.Value(), cover.Value(), fill.Value()};
            rows.AddRow("Fit Box", "FitBox (Fit, Cover, Fill)", parts);
        }
    }

    {
        auto small = MakeScaled(context, SmallScale, "x0.75");
        auto large = MakeScaled(context, LargeScale, "x1.25");
        if (status.Take(small, "Scale Layer") && status.Take(large, "Scale Layer")) {
            const SharedPtr<Element> parts[] = {small.Value(), large.Value()};
            rows.AddRow("Scale Layer", "ScaleLayer", parts);
        }
    }

    one("Anchor Canvas", "AnchorCanvas (anchors, alignment)", MakeCanvas(context));
    {
        auto vertical = MakeScroll(context, false);
        auto horizontal = MakeScroll(context, true);
        if (status.Take(vertical, "Scroll View") && status.Take(horizontal, "Scroll View")) {
            const SharedPtr<Element> parts[] = {vertical.Value(), horizontal.Value()};
            rows.AddRow("Scroll View", "ScrollView (vertical, horizontal)", parts);
        }
    }

    // 스크롤 막대 표시 정책 넷(23.6절): 넘칠 때만·늘·안 쓰면 흐려짐·올렸을 때. 둘째 묶음 폭에 맞게
    // 2x2로 둔다.
    {
        auto automatic =
            MakeScroll(context, false, ScrollBarVisibility::Auto, "Auto", PolicyScrollStage);
        auto always =
            MakeScroll(context, false, ScrollBarVisibility::Always, "Always", PolicyScrollStage);
        auto fading = MakeScroll(context, false, ScrollBarVisibility::HideWhenNotInUse, "Fade",
                                 PolicyScrollStage);
        auto hover =
            MakeScroll(context, false, ScrollBarVisibility::OnHover, "Hover", PolicyScrollStage);
        if (status.Take(automatic, "Scroll Bar Visibility") && status.Take(always) &&
            status.Take(fading) && status.Take(hover)) {
            const SharedPtr<Element> top[] = {automatic.Value(), always.Value()};
            const SharedPtr<Element> bottom[] = {fading.Value(), hover.Value()};
            auto square = MakePairRows(context, top, bottom);
            if (status.Take(square, "Scroll Bar Visibility")) {
                rows.AddRow("Scroll Bar Visibility", "Auto, Always, HideWhenNotInUse, OnHover",
                            square.Value());
            }
        }
    }

    one("Switcher", "Switcher", MakeSwitchRow<Switcher>(context, false));
    one("Carousel", "Carousel + CarouselPage", MakeSwitchRow<Carousel>(context, true));
    one("Window Title Bar Area", "WindowTitleBarArea", MakeTitleBar(context));

    if (!status.Ok()) {
        return Result<LayoutPage>::Failure(status.Error());
    }

    auto root = rows.Finish();
    if (!root) {
        return Result<LayoutPage>::Failure(root.Error());
    }

    return Result<LayoutPage>::Success({root.Value(), Move(grid.Value()), docking.Value()});
}

} // namespace rocks::ui::gallery
