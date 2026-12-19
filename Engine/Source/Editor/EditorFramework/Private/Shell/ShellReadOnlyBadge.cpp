#include "ShellReadOnlyBadge.h"

#include <Localization/Loc.h>
#include <UiCore/ColorRef.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiCore/Styles/ToolBarStyle.h>
#include <UiCore/ThemeColors.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {
namespace {

constexpr TextLiteral ReadOnlyBadgeText = Loc("AssetEditor.ReadOnly", "Read Only");
// UE ContentBrowserAssetDataCore.cpp 286행 거부 글("... is in a folder that does not allow
// edits")을 이유와 고치는 길로 다듬은 글이다.
constexpr TextLiteral ReadOnlyBadgeContentTip =
    Loc("AssetEditor.ReadOnlyContentTip",
        "This asset is in a folder that does not allow edits. Copy it into /Game to change it.");
constexpr TextLiteral ReadOnlyBadgePackageTip =
    Loc("AssetEditor.ReadOnlyPackageTip", "This asset was opened read-only and cannot be saved.");

// UE GenerateReadOnlyToolbar 치수다(AssetEditorToolkit.cpp 1468–1497행): 바깥 좌우 여백 20,
// 테두리 반경 10(StarshipStyle.cpp 1296행 `AssetEditor.ReadOnlyBorder`), 아이콘 16, 아이콘 왼쪽 8,
// 글 왼쪽 4·오른쪽 8.
constexpr float ReadOnlyBadgeOuterPadding = 20.0f;
constexpr float ReadOnlyBadgeRadius = 10.0f;
constexpr float ReadOnlyBadgeIconSize = 16.0f;
constexpr float ReadOnlyBadgeIconLeft = 8.0f;
constexpr float ReadOnlyBadgeTextLeft = 4.0f;
constexpr float ReadOnlyBadgeTextRight = 8.0f;

ui::StackSlot ReadOnlyBadgeSlot(float before, float after) noexcept {
    ui::StackSlot slot = ui::Auto;
    slot.before = before;
    slot.after = after;
    slot.alignment = ui::StackAlignment::Center;
    return slot;
}

} // namespace

Text ReadOnlyBadgeTip(ReadOnlyBadgeReason reason) noexcept {
    return Text(reason == ReadOnlyBadgeReason::Content ? ReadOnlyBadgeContentTip
                                                       : ReadOnlyBadgePackageTip);
}

Result<SharedPtr<ui::Element>> BuildReadOnlyBadge(Allocator& allocator,
                                                  const PanelLabelFactory& makeLabel,
                                                  const SharedPtr<ui::TextShaper>& shaper,
                                                  ReadOnlyBadgeReason reason) noexcept {
    using Out = Result<SharedPtr<ui::Element>>;
    if (!shaper) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    const ui::ToolBarStyle& style = ui::DefaultSlimToolBarStyle();
    auto cell = SharedPtr<ui::Frame>::TryMake(allocator, allocator);
    auto row = SharedPtr<ui::HorizontalStack>::TryMake(allocator, allocator);
    auto separator = SharedPtr<ui::Frame>::TryMake(allocator, allocator);
    auto pill = SharedPtr<ui::Frame>::TryMake(allocator, allocator);
    auto inner = SharedPtr<ui::HorizontalStack>::TryMake(allocator, allocator);
    auto icon = SharedPtr<ui::Frame>::TryMake(allocator, allocator);
    if (!cell || !row || !separator || !pill || !inner || !icon) {
        return Out::Failure(ErrorCode::OutOfMemory);
    }

    auto label = makeLabel.Execute(Text(ReadOnlyBadgeText), ui::FontStyle{});
    if (!label) {
        return Out::Failure(label.Error());
    }

    const ui::ColorRef ink = ui::ColorRef::FromTheme(ui::ThemeSlot::AccentBlack);
    label.Value()->SetColor(ink);
    // 툴바 바탕 칸이다(툴바 줄과 같은 바탕·세로 여백 — 툴바 끝에 이어 보인다).
    Result<void> built = cell.Value()->SetStyleBrush(style.background);
    if (built) {
        built = cell.Value()->SetPadding(style.backgroundPadding);
    }

    if (built) {
        built = separator.Value()->SetStyleBrush(style.separator);
        separator.Value()->SetDesiredSize({style.separatorThickness, 0.0f});
    }

    if (built) {
        built = pill.Value()->SetStyleBrush(
            ui::StyleBrush::RoundedBox(ui::ThemeSlot::Foreground, ReadOnlyBadgeRadius));
    }

    if (built) {
        built = icon.Value()->SetStyleBrush(
            ui::StyleBrush::Svg(ReadOnlyBadgeIcon, {ReadOnlyBadgeIconSize, ReadOnlyBadgeIconSize},
                                ui::ThemeSlot::AccentBlack));
        icon.Value()->SetDesiredSize({ReadOnlyBadgeIconSize, ReadOnlyBadgeIconSize});
    }

    if (built) {
        built =
            inner.Value()->TryAddSlot(icon.Value(), ReadOnlyBadgeSlot(ReadOnlyBadgeIconLeft, 0.0f));
    }

    if (built) {
        built = inner.Value()->TryAddSlot(
            label.Value(), ReadOnlyBadgeSlot(ReadOnlyBadgeTextLeft, ReadOnlyBadgeTextRight));
    }

    if (built) {
        built = pill.Value()->TryAddChild(inner.Value());
    }

    // 구분선은 칸 높이를 채운다(UE InSection.AddSeparator — 표시 앞).
    if (built) {
        built = row.Value()->TryAddSlot(separator.Value(), ui::Auto);
    }

    if (built) {
        built = row.Value()->TryAddSlot(
            pill.Value(), ReadOnlyBadgeSlot(ReadOnlyBadgeOuterPadding, ReadOnlyBadgeOuterPadding));
    }

    if (built) {
        built = cell.Value()->TryAddChild(row.Value());
    }

    if (built) {
        built = ui::SetTextToolTip(*pill.Value(), allocator, shaper, ReadOnlyBadgeTip(reason));
    }

    if (!built) {
        return Out::Failure(built.Error());
    }

    return Out::Success(Move(cell.Value()));
}

} // namespace rocks::editor
