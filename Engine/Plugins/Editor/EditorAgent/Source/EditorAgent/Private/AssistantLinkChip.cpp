#include "AssistantLinkChip.h"

#include "AssistantStyle.h"

#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Localization/Loc.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

constexpr StringView ObjectScheme = "rocks:";
constexpr Vec4 ChipPadding{5, 0, 5, 0};
constexpr float ChipGap = 4.0f;
constexpr float ChipIcon = 12.0f;
constexpr float ChipEndIcon = 10.0f;

} // namespace

bool AssistantLinkChip::IsObjectLink(StringView href) noexcept {
    return href.StartsWith(ObjectScheme);
}

bool AssistantLinkChip::IsEditorLink(StringView href) noexcept {
    // "//host"는 바깥 주소다.
    return IsObjectLink(href) || (href.StartsWith("/") && !href.StartsWith("//"));
}

uint32 AssistantLinkChip::ObjectId(StringView href) noexcept {
    if (!IsObjectLink(href)) {
        return 0;
    }

    uint64 id = 0;
    for (usize index = ObjectScheme.ByteCount(); index < href.ByteCount(); ++index) {
        const char digit = href.Data()[index];
        if (digit < '0' || digit > '9') {
            return 0;
        }

        id = id * 10 + static_cast<uint64>(digit - '0');
        if (id > NumericLimits<uint32>::Max()) {
            return 0;
        }
    }

    return static_cast<uint32>(id);
}

Result<void> AssistantLinkChip::Build(StringView href, StringView name) noexcept {
    AssistantParts& parts = view_.parts;
    const bool isObject = IsObjectLink(href);
    auto row = parts.Row(ChipGap);
    const ui::StackSlot middle{.alignment = ui::StackAlignment::Center};
    parts.Add(row,
              parts.Icon(isObject ? assistant_icons::Object : assistant_icons::Asset, ChipIcon,
                         AssistantStyle::Dim()),
              middle);
    parts.Add(row,
              parts.Label(Text::FromValue(name), AssistantStyle::Small(),
                          AssistantStyle::Slot(ui::ThemeSlot::White)),
              middle);
    parts.Add(row, parts.Icon(assistant_icons::External, ChipEndIcon, AssistantStyle::Dim()),
              middle);
    if (parts.IsGood()) {
        parts.Check(href_.TryAssign(href));
        parts.Check(Construct({.content = row,
                               .style = AssistantStyle::FilledButton(ui::ThemeSlot::Dropdown,
                                                                     ui::ThemeSlot::Hover,
                                                                     AssistantStyle::ChipRadius),
                               .contentPadding = ChipPadding,
                               .horizontalAlignment = ui::StackAlignment::Center,
                               .verticalAlignment = ui::StackAlignment::Center,
                               .onClicked = Delegate<void()>::CreateLambda([this]() noexcept {
                                   view_.actions.OpenLink(href_.View());
                               })}));
        SetDesiredSize({0, AssistantStyle::ChipHeight});
        const Text tip =
            isObject ? Text(Loc("EditorAgent.Link.Object",
                                "Click to select this object. Click twice to move the camera to "
                                "it."))
                     : Text::Format(Loc("EditorAgent.Link.Asset",
                                        "{Path}\nClick to show this asset. Click twice to open it."),
                                    {{"Path", Text::FromValue(href)}});
        // 이 요소를 가리키는 SharedPtr이 아직 없어 parts.ToolTip을 쓰지 못한다.
        parts.Check(ui::SetTextToolTip(*this, parts.GetAllocator(), parts.Shaper(), tip));
        parts.Check(SetAccessibility(Text::FromValue(name), {}, ui::AccessibleBehavior::Custom,
                                     ui::AccessibleBehavior::Auto, false));
    }

    return parts.Take();
}

} // namespace rocks::editor
