#include "ViewportTextBox.h"

#include <Core/Math/Vector4.h>
#include <Core/Move.h>
#include <Localization/Text.h>
#include <UiCore/Brush.h>
#include <UiCore/ColorRef.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Text/PlainLabel.h>

namespace rocks::editor {

namespace {

// UE SGizmoElementValue의 값 상자다(Docs/Design/RocksStrata 42.8절 8).
constexpr float TextBoxRadius = 4.0f;
constexpr LinearColor TextBoxColor{0.141f, 0.141f, 0.141f, 0.65f};
constexpr LinearColor TextBoxTextColor{1.0f, 1.0f, 1.0f, 1.0f};
constexpr Vec4 TextBoxPadding{8.0f, 0.0f, 8.0f, 0.0f};

} // namespace

Result<ViewportTextBox> MakeViewportTextBox(Allocator& allocator,
                                            const SharedPtr<ui::TextShaper>& shaper,
                                            Vec2 minimum) noexcept {
    auto label =
        ui::MakePlainLabel(allocator, shaper, Text::FromValue(StringView()), ui::NormalFontSize);
    if (!label) {
        return Result<ViewportTextBox>::Failure(label.Error());
    }

    label.Value()->SetColor(ui::ColorRef::Specified(TextBoxTextColor));
    auto box = SharedPtr<ui::Frame>::TryMake(allocator, allocator);
    if (!box) {
        return Result<ViewportTextBox>::Failure(box.Error());
    }

    auto built =
        box.Value()->Construct({.content = label.Value(),
                                .brush = ui::Brush::RoundedBox(TextBoxColor, TextBoxRadius),
                                .padding = TextBoxPadding,
                                .desiredSize = minimum,
                                .horizontalAlignment = ui::StackAlignment::Center,
                                .verticalAlignment = ui::StackAlignment::Center});
    if (!built) {
        return Result<ViewportTextBox>::Failure(built.Error());
    }

    box.Value()->SetVisibility(ui::Visibility::Collapsed);
    return Result<ViewportTextBox>::Success({Move(box.Value()), Move(label.Value())});
}

} // namespace rocks::editor
