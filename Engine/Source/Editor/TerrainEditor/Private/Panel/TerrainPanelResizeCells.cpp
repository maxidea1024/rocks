// 지형 패널의 Resize 칸(Docs/Design/Terrain 8.9.8절): 지금 크기와 새 크기, 방식, 적용 단추.
#include "TerrainPanelLayout.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Mode/TerrainEditMode.h"
#include "TerrainSectionText.h"

#include <Base/InitializerList.h>
#include <Core/Error.h>
#include <Localization/Loc.h>
#include <TerrainEditor/Tools/TerrainToolSettings.h>
#include <UiCore/Element.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/NumericEntryBox.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks {

namespace {

// 두 칸 사이와, 단추와 알림 사이의 간격이다.
constexpr float ResizeCellGap = 4;

constexpr StringView ResizeCategory("Change Component Size");
constexpr TextLiteral ResizeCategoryText =
    Loc("TerrainEditor.Panel.Category.Resize", "Change Component Size");
constexpr TextLiteral ResizeOriginalText = Loc("TerrainEditor.Panel.Resize.Original", "Original");
constexpr TextLiteral ResizeOriginalTip =
    Loc("TerrainEditor.Panel.Resize.Original.ToolTip",
        "The properties of the terrain as it currently exists.");
constexpr TextLiteral ResizeNewText = Loc("TerrainEditor.Panel.Resize.New", "New");
constexpr TextLiteral ResizeNewTip =
    Loc("TerrainEditor.Panel.Resize.New.ToolTip",
        "The properties the terrain will have after the resize operation is completed.");
constexpr TextLiteral ResizeSectionSizeText =
    Loc("TerrainEditor.Panel.Resize.SectionSize", "Section Size");
constexpr TextLiteral ResizeSectionSizeTip =
    Loc("TerrainEditor.Panel.Resize.SectionSize.ToolTip", "Number of quads per terrain section.");
constexpr TextLiteral ResizeSectionCountText =
    Loc("TerrainEditor.Panel.Resize.SectionCount", "Sections Per Component");
constexpr TextLiteral ResizeSectionCountTip = Loc("TerrainEditor.Panel.Resize.SectionCount.ToolTip",
                                                  "Number of sections per terrain component.");
constexpr TextLiteral ResizeGridText = Loc("TerrainEditor.Panel.Resize.Grid", "Region Grid Size");
constexpr TextLiteral ResizeGridTip =
    Loc("TerrainEditor.Panel.Resize.Grid.ToolTip",
        "Number of components per terrain region along each side. World streaming loads and "
        "unloads a region as a whole. 0 keeps the whole terrain in one actor.");
constexpr TextLiteral ResizeNoGridText = Loc("TerrainEditor.Panel.Resize.NoGrid", "None");
constexpr TextLiteral ResizeCountText =
    Loc("TerrainEditor.Panel.Resize.Count", "Number of Components");
constexpr TextLiteral ResizeCountTip =
    Loc("TerrainEditor.Panel.Resize.Count.ToolTip", "Number of components in resulting terrain.");
constexpr TextLiteral ResizeResolutionText =
    Loc("TerrainEditor.Panel.Resize.Resolution", "Overall Resolution");
constexpr TextLiteral ResizeResolutionTip =
    Loc("TerrainEditor.Panel.Resize.Resolution.ToolTip",
        "Overall resolution of the entire terrain in vertices.");
constexpr TextLiteral ResizeTotalText = Loc("TerrainEditor.Panel.Resize.Total", "Total Components");
constexpr TextLiteral ResizeTotalTip = Loc("TerrainEditor.Panel.Resize.Total.ToolTip",
                                           "The total number of components in the terrain.");
constexpr TextLiteral ResizeSizeFormat =
    Loc("TerrainEditor.Panel.Resize.Size", "{Width}\u00D7{Height}");
constexpr TextLiteral ResizeApplyText = Loc("TerrainEditor.Panel.Resize.Apply", "Apply");
constexpr TextLiteral ResizeApplyTip =
    Loc("TerrainEditor.Panel.Resize.Apply.ToolTip",
        "Replace the terrain with one that has the new component size. The heights, paint layers "
        "and edit layers are kept.");

// 도구 설정의 undo 메뉴에 보이는 이름이다.
constexpr StringView ResizeSectionSizeTitle("Change Resize Section Size");
constexpr StringView ResizeSectionCountTitle("Change Resize Sections Per Component");
constexpr StringView ResizeGridTitle("Change Resize Region Grid Size");

// --- 크기 하나의 글

Text ResizeSectionSizeOf(const TerrainSizing& sizing) noexcept {
    return TerrainSectionSizeText(sizing.subsectionSizeQuads);
}

Text ResizeSectionCountOf(const TerrainSizing& sizing) noexcept {
    return TerrainSectionCountText(sizing.numSubsections);
}

Text ResizeCountOf(const TerrainSizing& sizing) noexcept {
    return ResizeSizeFormat.Format(
        {{"Width", sizing.componentCountX}, {"Height", sizing.componentCountY}});
}

Text ResizeResolutionOf(const TerrainSizing& sizing) noexcept {
    return ResizeSizeFormat.Format(
        {{"Width", sizing.VertexCountX()}, {"Height", sizing.VertexCountY()}});
}

Text ResizeTotalOf(const TerrainSizing& sizing) noexcept {
    return Text::Integer(static_cast<int64>(sizing.componentCountX) * sizing.componentCountY);
}

} // namespace

// 차례는 UE FLandscapeEditorDetailCustomization_ResizeLandscape와 같다. region 격자의 줄은 UE에
// 없다(9.8.5절).
Result<void> TerrainPanelLayout::AddResizeRows(editor::InspectorLayoutBuilder& layout) noexcept {
    auto added = layout.EditCategory(ResizeCategory, editor::InspectorCategoryPriority::Default,
                                     Text(ResizeCategoryText));
    // null인 make는 resizeMode 필드의 보통 줄이다. 방식은 새 크기에만 있어 칸을 나누지 않는다.
    Row rows[] = {
        // 지금과 새 값의 헤더만 보인다. 이름 칸은 비지만 이름이 무효면 줄을 만들지 못한다.
        {.tag = "ResizeHeader",
         .name = ui::BlankIfEmpty(Text()),
         .toolTip = {},
         .make = &TerrainPanelLayout::MakeResizeHeader},
        {.tag = "ResizeSectionSize",
         .name = Text(ResizeSectionSizeText),
         .toolTip = Text(ResizeSectionSizeTip),
         .make = &TerrainPanelLayout::MakeResizeSectionSizeCell},
        {.tag = "ResizeSectionsPerComponent",
         .name = Text(ResizeSectionCountText),
         .toolTip = Text(ResizeSectionCountTip),
         .make = &TerrainPanelLayout::MakeResizeSectionCountCell},
        {.tag = "ResizeRegionGridSize",
         .name = Text(ResizeGridText),
         .toolTip = Text(ResizeGridTip),
         .make = &TerrainPanelLayout::MakeResizeGridCell},
        {.tag = "resizeMode", .name = {}, .toolTip = {}},
        {.tag = "ResizeNumberOfComponents",
         .name = Text(ResizeCountText),
         .toolTip = Text(ResizeCountTip),
         .make = &TerrainPanelLayout::MakeResizeCountCell},
        {.tag = "ResizeOverallResolution",
         .name = Text(ResizeResolutionText),
         .toolTip = Text(ResizeResolutionTip),
         .make = &TerrainPanelLayout::MakeResizeResolutionCell},
        {.tag = "ResizeTotalComponents",
         .name = Text(ResizeTotalText),
         .toolTip = Text(ResizeTotalTip),
         .make = &TerrainPanelLayout::MakeResizeTotalCell},
        {.tag = "ResizeApply",
         .name = Text(ResizeApplyText),
         .toolTip = {},
         .make = &TerrainPanelLayout::MakeResizeButtons,
         .isWhole = true},
    };
    for (Row& row : rows) {
        if (added) {
            added = row.make == nullptr ? AddField(layout, ResizeCategory, row.tag)
                                        : AddRow(layout, ResizeCategory, Move(row));
        }
    }

    return added;
}

// --- 칸

TerrainPanelLayout::ElementResult TerrainPanelLayout::MakeHalves(Allocator& allocator,
                                                                 ElementResult&& left,
                                                                 ElementResult&& right) noexcept {
    auto row = SharedPtr<ui::HorizontalStack>::TryMake(allocator, allocator);
    if (!row || !left || !right) {
        return ElementResult::Failure(!row ? row.Error() : !left ? left.Error() : right.Error());
    }

    auto made = row.Value()->TryAddSlot(left.Value(), {.rule = ui::StackSizeRule::Fill,
                                                       .after = ResizeCellGap,
                                                       .alignment = ui::StackAlignment::Center});
    if (made) {
        made = row.Value()->TryAddSlot(right.Value(), {.rule = ui::StackSizeRule::Fill,
                                                       .alignment = ui::StackAlignment::Center});
    }

    return made ? ElementResult::Success(row.Value()) : ElementResult::Failure(made.Error());
}

TerrainPanelLayout::ElementResult
TerrainPanelLayout::MakeResizeHeader(Allocator& allocator) noexcept {
    const auto make = [&](TextLiteral text, TextLiteral toolTip) noexcept {
        auto label = ui::MakePlainLabel(allocator, rowUi_.shaper, Text(text), rowUi_.fontSize);
        if (!label) {
            return ElementResult::Failure(label.Error());
        }

        auto made = ui::SetTextToolTip(*label.Value(), allocator, rowUi_.shaper, Text(toolTip));
        return made ? ElementResult::Success(label.Value()) : ElementResult::Failure(made.Error());
    };
    return MakeHalves(allocator, make(ResizeOriginalText, ResizeOriginalTip),
                      make(ResizeNewText, ResizeNewTip));
}

TerrainPanelLayout::ElementResult
TerrainPanelLayout::MakeResizeText(Allocator& allocator, bool isNext,
                                   Text (*text)(const TerrainSizing&) noexcept) noexcept {
    auto label =
        ui::MakePlainLabel(allocator, rowUi_.shaper, ui::BlankIfEmpty(Text()), rowUi_.fontSize);
    if (!label) {
        return ElementResult::Failure(label.Error());
    }

    return Keep(label.Value(),
                Delegate<void(const TerrainToolSettings&)>::CreateLambda(
                    [this, isNext, text,
                     target = label.Value().Get()](const TerrainToolSettings& settings) noexcept {
                        const Optional<TerrainSizing> current = mode_->CurrentSizing();
                        const bool isKnown = current && current->componentCountX > 0;
                        LogSync(ui::BindPlainLabel(
                            *target, rowUi_.shaper,
                            !isKnown ? ui::BlankIfEmpty(Text())
                                     : text(isNext ? settings.Resize().Apply(*current) : *current),
                            rowUi_.fontSize));
                    }));
}

TerrainPanelLayout::ElementResult
TerrainPanelLayout::MakeResizeTexts(Allocator& allocator,
                                    Text (*text)(const TerrainSizing&) noexcept) noexcept {
    return MakeHalves(allocator, MakeResizeText(allocator, false, text),
                      MakeResizeText(allocator, true, text));
}

TerrainPanelLayout::ElementResult
TerrainPanelLayout::MakeResizeSectionSizeCell(Allocator& allocator) noexcept {
    static constexpr SizingChoice Choice{.values = Span<const int32>(TerrainSectionSizes),
                                         .label = &TerrainSectionSizeText,
                                         .field = &TerrainToolSettings::resizeQuadsPerSection,
                                         .apply = &TerrainPanelLayout::ApplyResizeSectionSize};
    return MakeHalves(allocator, MakeResizeText(allocator, false, &ResizeSectionSizeOf),
                      MakeSizingCombo(allocator, Choice));
}

TerrainPanelLayout::ElementResult
TerrainPanelLayout::MakeResizeSectionCountCell(Allocator& allocator) noexcept {
    static constexpr SizingChoice Choice{.values = Span<const int32>(TerrainSectionCounts),
                                         .label = &TerrainSectionCountText,
                                         .field = &TerrainToolSettings::resizeSectionsPerComponent,
                                         .apply = &TerrainPanelLayout::ApplyResizeSectionCount};
    return MakeHalves(allocator, MakeResizeText(allocator, false, &ResizeSectionCountOf),
                      MakeSizingCombo(allocator, Choice));
}

TerrainPanelLayout::ElementResult
TerrainPanelLayout::MakeResizeGridCell(Allocator& allocator) noexcept {
    auto label =
        ui::MakePlainLabel(allocator, rowUi_.shaper, ui::BlankIfEmpty(Text()), rowUi_.fontSize);
    auto box = SharedPtr<ui::NumericEntryBox>::TryMake(allocator, allocator, rowUi_.shaper,
                                                       rowUi_.platform);
    if (!label || !box) {
        return ElementResult::Failure(!label ? label.Error() : box.Error());
    }

    ui::NumericEntryBox& entry = *box.Value();
    auto made = entry.Initialize(rowUi_.fontSize, true);
    if (made) {
        made = entry.SetNumericKind(ui::NumericKind::Int32);
    }

    if (made) {
        made = entry.SetValueRange(0.0, static_cast<double>(TerrainRegionGrid::MaxSize));
    }

    if (made) {
        made = entry.SetSliderRange(0.0, static_cast<double>(TerrainRegionGrid::MaxSize));
    }

    if (!made) {
        return ElementResult::Failure(made.Error());
    }

    HookNumber(box.Value(), ResizeGridTitle, [](TerrainPanelLayout& self, double value) noexcept {
        // 실패는 문서가 로그로 남긴다.
        (void)self.mode_->Settings().SetResizeGrid(static_cast<int32>(value), ResizeGridTitle);
    });
    return MakeHalves(
        allocator,
        Keep(label.Value(),
             Delegate<void(const TerrainToolSettings&)>::CreateLambda(
                 [this, target = label.Value().Get()](const TerrainToolSettings&) noexcept {
                     const Optional<int32> size = mode_->CurrentGridSize();
                     LogSync(ui::BindPlainLabel(*target, rowUi_.shaper,
                                                !size        ? ui::BlankIfEmpty(Text())
                                                : *size == 0 ? Text(ResizeNoGridText)
                                                             : Text::Integer(*size),
                                                rowUi_.fontSize));
                 })),
        Keep(box.Value(),
             Delegate<void(const TerrainToolSettings&)>::CreateLambda(
                 [target = box.Value().Get()](const TerrainToolSettings& settings) noexcept {
                     LogSync(ShowNumber(*target, settings.resizeGridSize));
                 })));
}

TerrainPanelLayout::ElementResult
TerrainPanelLayout::MakeResizeCountCell(Allocator& allocator) noexcept {
    return MakeResizeTexts(allocator, &ResizeCountOf);
}

TerrainPanelLayout::ElementResult
TerrainPanelLayout::MakeResizeResolutionCell(Allocator& allocator) noexcept {
    return MakeResizeTexts(allocator, &ResizeResolutionOf);
}

TerrainPanelLayout::ElementResult
TerrainPanelLayout::MakeResizeTotalCell(Allocator& allocator) noexcept {
    return MakeResizeTexts(allocator, &ResizeTotalOf);
}

TerrainPanelLayout::ElementResult
TerrainPanelLayout::MakeResizeButtons(Allocator& allocator) noexcept {
    auto stack = SharedPtr<ui::VerticalStack>::TryMake(allocator, allocator);
    auto row = SharedPtr<ui::HorizontalStack>::TryMake(allocator, allocator);
    auto spacer = SharedPtr<ui::SizeBox>::TryMake(allocator, allocator);
    auto notice = MakeNotice(allocator);
    auto apply = MakeButton(allocator, Text(ResizeApplyText), Text(ResizeApplyTip), true,
                            &TerrainPanelLayout::PressResize);
    if (!stack || !row || !spacer || !notice || !apply) {
        return ElementResult::Failure(!stack    ? stack.Error()
                                      : !row    ? row.Error()
                                      : !spacer ? spacer.Error()
                                      : !notice ? notice.Error()
                                                : apply.Error());
    }

    auto made = row.Value()->TryAddSlot(spacer.Value(), ui::Fill(1));
    if (made) {
        made = row.Value()->TryAddSlot(apply.Value(), {});
    }

    if (made) {
        made = stack.Value()->TryAddSlot(row.Value(), {});
    }

    if (made) {
        made = stack.Value()->TryAddSlot(notice.Value(), {.before = ResizeCellGap});
    }

    if (!made) {
        return ElementResult::Failure(made.Error());
    }

    return Keep(stack.Value(),
                Delegate<void(const TerrainToolSettings&)>::CreateLambda(
                    [this, button = apply.Value().Get()](const TerrainToolSettings&) noexcept {
                        button->SetEnabled(mode_->CanApplyResize());
                    }));
}

// --- 바꾸기

void TerrainPanelLayout::ApplyResizeSectionSize(int32 quads) noexcept {
    int32 sections = 0;
    Read([&](const TerrainToolSettings& settings) noexcept {
        sections = settings.resizeSectionsPerComponent;
    });
    // 실패는 문서가 로그로 남긴다.
    (void)mode_->Settings().SetResizeSections(quads, sections, ResizeSectionSizeTitle);
}

void TerrainPanelLayout::ApplyResizeSectionCount(int32 count) noexcept {
    int32 quads = 0;
    Read([&](const TerrainToolSettings& settings) noexcept {
        quads = settings.resizeQuadsPerSection;
    });
    (void)mode_->Settings().SetResizeSections(quads, count, ResizeSectionCountTitle);
}

void TerrainPanelLayout::PressResize() noexcept {
    mode_->ApplyResize();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
