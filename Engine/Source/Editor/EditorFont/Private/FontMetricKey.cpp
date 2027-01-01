#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "FontMetricKey.h"

#include "FontMetricShape.h"

#include <Localization/Loc.h>
#include <Localization/Text.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

namespace font_metric_key_file {

struct KeyRow {
    FontMetricKind kind;
    TextLiteral text;
};

// 차례는 UE와 같다.
constexpr KeyRow KeyRows[] = {
    {FontMetricKind::Baseline, Loc("FontEditor.Preview.BaselineKey", "Baseline")},
    {FontMetricKind::Line, Loc("FontEditor.Preview.LineBoundsKey", "Line Bounds")},
    {FontMetricKind::Cluster,
     Loc("FontEditor.Preview.GraphemeClusterBoundsKey", "Grapheme Cluster Bounds")},
    {FontMetricKind::Glyph, Loc("FontEditor.Preview.GlyphBoundsKey", "Glyph Bounds")},
};

// 색 칸의 크기다(UE KeyBoxSize).
constexpr float KeyBoxSize = 14.0f;

} // namespace font_metric_key_file

} // namespace

using namespace font_metric_key_file;

Result<SharedPtr<ui::Element>> MakeFontMetricKey(Allocator& allocator,
                                                 const SharedPtr<ui::TextShaper>& shaper) noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    const auto& spacing = ui::DefaultStyleMetrics().spacing;
    auto row = SharedPtr<ui::HorizontalStack>::TryMake(allocator, allocator);
    if (!row) {
        return Made::Failure(row.Error());
    }

    bool isFirst = true;
    for (const KeyRow& entry : KeyRows) {
        auto box = SharedPtr<ui::Frame>::TryMake(allocator, allocator);
        auto label = ui::MakePlainLabel(allocator, shaper, Text(entry.text), ui::NormalFontSize);
        if (!box || !label) {
            return Made::Failure(!box ? box.Error() : label.Error());
        }

        box.Value()->SetDesiredSize({KeyBoxSize, KeyBoxSize});
        Result<void> built =
            box.Value()->SetStyleBrush(ui::StyleBrush::Color(FontMetricColor(entry.kind)));
        if (built) {
            built = row.Value()->TryAddSlot(SharedPtr<ui::Element>(box.Value()),
                                            {.before = isFirst ? 0.0f : spacing.medium,
                                             .after = spacing.small,
                                             .alignment = ui::StackAlignment::Center});
        }

        if (built) {
            built = row.Value()->TryAddSlot(SharedPtr<ui::Element>(label.Value()),
                                            {.alignment = ui::StackAlignment::Center});
        }

        if (!built) {
            return Made::Failure(built.Error());
        }

        isFirst = false;
    }

    row.Value()->SetVisibility(ui::Visibility::HitTestInvisible);
    return Made::Success(SharedPtr<ui::Element>(row.Value()));
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
