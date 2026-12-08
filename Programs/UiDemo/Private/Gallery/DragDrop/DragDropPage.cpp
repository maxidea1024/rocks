#include "DragDropPage.h"

#include <UiWindowHost/Text/FontTextShaper.h>

#include <UiCore/Styles/CoreStyles.h>

namespace rocks::ui::gallery {

namespace {

constexpr StringView ChipNames[DragChipCount] = {"Red", "Green", "Blue"};
constexpr ThemeSlot ChipColors[DragChipCount] = {ThemeSlot::AccentRed, ThemeSlot::AccentGreen,
                                                 ThemeSlot::AccentBlue};
constexpr StringView ListNames[] = {"Alpha", "Bravo", "Charlie", "Delta", "Echo"};
constexpr StringView SampleThemeName = "Drag Sample";
// 견본 테마 색(HSV — 색상 도, 채도, 명도, 알파)이다. 맨 앞에 더하므로 막대에는 거꾸로 놓인다.
constexpr LinearColor SampleThemeColors[] = {{0, 0.8f, 0.9f, 1},
                                             {40, 0.8f, 0.9f, 1},
                                             {120, 0.7f, 0.8f, 1},
                                             {200, 0.7f, 0.9f, 1},
                                             {280, 0.6f, 0.9f, 1}};
// 테마 막대 크기(16칸 한 줄 폭 × 두 칸 높이 — 칸 사이는 기본 테마 값)다.
Vec2 ThemeBarSampleSize() noexcept {
    const float gap = DefaultColorPickerStyle().themeSwatchGap;
    return {ThemeBarCellSize * ThemeBarColumns + gap * (ThemeBarColumns - 1), ThemeBarCellSize * 2};
}

Result<void> FillSampleThemes(ColorThemeStore& themes) noexcept {
    auto created = themes.CreateTheme();
    if (!created) {
        return Result<void>::Failure(created.Error());
    }

    auto ready = themes.RenameTheme(created.Value(), SampleThemeName);
    for (const LinearColor& color : SampleThemeColors) {
        if (ready) {
            auto added = themes.AddColor(color);
            ready = added ? Result<void>::Success() : Result<void>::Failure(added.Error());
        }
    }

    return ready;
}

} // namespace

Result<DragDropPage> BuildDragDropPage(GalleryContext& context) noexcept {
    Allocator& allocator = context.allocator;
    DragDropPage page;
    auto grid = UniquePtr<GalleryGrid>::TryMake(allocator, context);
    auto themes = UniquePtr<ColorThemeStore>::TryMake(allocator, allocator);
    auto sample = SharedPtr<DragDropSample>::TryMake(allocator);
    auto status = SharedPtr<DragDropStatus>::TryMake(allocator, context);
    auto shaper = SharedPtr<FontTextShaper>::TryMake(allocator, allocator, context.text);
    if (const ErrorCode error = FirstError(grid, themes, sample, status, shaper);
        error != ErrorCode::None) {
        return Result<DragDropPage>::Failure(error);
    }

    page.grid = Move(grid.Value());
    page.themes = Move(themes.Value());
    page.sample = sample.Value();
    DragDropSample& parts = *page.sample;
    parts.status = status.Value();
    GalleryGrid& rows = *page.grid;
    BuildStatus build;
    auto statusReady = parts.status->Initialize();
    build.Take(statusReady, "drag status");

    // 색 칩 셋과 Reset 버튼이다.
    {
        SharedPtr<Element> widgets[DragChipCount + 1];
        for (usize i = 0; i < DragChipCount && build.Ok(); ++i) {
            auto chip =
                SharedPtr<DragChip>::TryMake(allocator, context, shaper.Value(), parts.status);
            if (build.Take(chip, "drag chip")) {
                auto ready = chip.Value()->Initialize(ChipNames[i], ChipColors[i]);
                if (build.Take(ready, "drag chip")) {
                    parts.chips[i] = chip.Value();
                    widgets[i] = chip.Value();
                }
            }
        }

        auto reset = MakeTextButton(context, "Reset", DefaultButtonStyle());
        if (build.Take(reset, "reset button")) {
            reset.Value()->SetOnClicked(Delegate<void()>::CreateLambda(
                [sample = page.sample]() noexcept { sample->Reset(); }));
            widgets[DragChipCount] = reset.Value();
            if (build.Ok()) {
                rows.AddRow("Drag Chips", "drag; Ctrl copies; release before 5 px clicks", widgets);
            }
        }
    }

    // 놓을 곳 둘이다.
    {
        auto colors = SharedPtr<DropZone>::TryMake(allocator, context, parts.status, true);
        auto anything = SharedPtr<DropZone>::TryMake(allocator, context, parts.status, false);
        if (build.Take(colors, "drop zone") && build.Take(anything, "drop zone")) {
            auto ready = colors.Value()->Initialize("Colors only");
            if (ready) {
                ready = anything.Value()->Initialize("Anything");
            }

            if (build.Take(ready, "drop zone")) {
                parts.colorZone = colors.Value();
                parts.anyZone = anything.Value();
                const SharedPtr<Element> widgets[] = {colors.Value(), anything.Value()};
                rows.AddRow("Drop Zones", "OnDragEnter/Over/Leave/Drop + DragOperationCast",
                            widgets);
            }
        }
    }

    // 순서 바꾸기 목록이다.
    {
        auto list =
            SharedPtr<ReorderList>::TryMake(allocator, context, shaper.Value(), parts.status);
        if (build.Take(list, "reorder list")) {
            auto ready = list.Value()->Initialize(ListNames);
            if (build.Take(ready, "reorder list")) {
                parts.list = list.Value();
                rows.AddRow("Reorder List", "drag rows; Alt+Up, Alt+Down", list.Value());
            }
        }
    }

    // 테마 막대(자체 견본 저장소)다.
    {
        auto filled = FillSampleThemes(*page.themes);
        auto bar =
            SharedPtr<ColorThemeBar>::TryMake(allocator, allocator, shaper.Value(), Platform{});
        if (build.Take(filled, "sample themes") && build.Take(bar, "theme bar")) {
            auto ready =
                bar.Value()->Initialize({.store = page.themes.Get(),
                                         .fontSize = SmallFontSize,
                                         .onSelect = Delegate<void(LinearColor)>::CreateLambda(
                                             [status = parts.status](LinearColor) noexcept {
                                                 status->Report("Picked a theme color");
                                             })});
            auto sized = ready ? Sized(context, bar.Value(), ThemeBarSampleSize())
                               : Result<SharedPtr<Element>>::Failure(ready.Error());
            if (build.Take(sized, "theme bar")) {
                page.themeBar = bar.Value();
                rows.AddRow("Theme Bar", "drag swatches; drop outside deletes; Escape restores",
                            sized.Value());
            }
        }
    }

    {
        auto fileZone = SharedPtr<DropZone>::TryMake(allocator, context, parts.status, false, true);
        if (build.Take(fileZone, "file drop zone")) {
            auto ready = fileZone.Value()->Initialize("Drop files here");
            if (build.Take(ready, "file drop zone")) {
                parts.fileZone = fileZone.Value();
                rows.AddRow("External Files", "Drop files from the desktop", fileZone.Value());
            }
        }
    }

    if (build.Ok()) {
        rows.AddRow("Status", "last result", parts.status->Label());
    }

    if (!build.Ok()) {
        return Result<DragDropPage>::Failure(build.Error());
    }

    auto root = rows.Finish();
    if (!root) {
        return Result<DragDropPage>::Failure(root.Error());
    }

    page.root = root.Value();
    return Result<DragDropPage>::Success(Move(page));
}

} // namespace rocks::ui::gallery
