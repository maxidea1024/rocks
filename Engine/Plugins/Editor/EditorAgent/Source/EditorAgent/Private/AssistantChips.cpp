#include "AssistantChips.h"

#include "AssistantPictureButton.h"
#include "AssistantStyle.h"
#include "AssistantText.h"

#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Layout/WrapStack.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

constexpr Vec2 ChipSpacing{5, 5};
constexpr float ChipGap = 5.0f;
constexpr Vec4 ChipPadding{6, 0, 6, 0};
constexpr Vec4 RemovablePadding{6, 0, 2, 0};
constexpr float ChipIcon = 12.0f;
constexpr float ChipHeight = 22.0f;
constexpr float RemoveSize = 18.0f;
constexpr float RemoveIcon = 14.0f;
constexpr float MaxNameWidth = 180.0f;
constexpr Vec2 PictureSize{150, 84};
constexpr Vec4 PicturePadding{4, 4, 4, 0};

} // namespace

AssistantChips::AssistantChips(Allocator& allocator, AssistantParts& parts,
                               Remove&& onRemove) noexcept
    : Frame(allocator), parts_(parts), onRemove_(Move(onRemove)), names_(allocator),
      pictures_(allocator) {
}

AssistantChips::~AssistantChips() noexcept = default;

Result<void> AssistantChips::Build() noexcept {
    list_ = parts_.Make<ui::WrapStack>();
    if (list_) {
        list_->SetUseAllottedSize(true);
        parts_.Check(list_->SetSpacing(ChipSpacing));
        parts_.Check(SetStyleBrush(ui::StyleBrush::None()));
        parts_.Check(TryAddChild(list_));
        SetVisibility(ui::Visibility::Collapsed);
    }

    return parts_.Take();
}

SharedPtr<ui::Element> AssistantChips::MakeChip(const AgentChatAttachment& attachment,
                                                usize index) noexcept {
    const Text name = Text::FromValue(attachment.name.View());
    const ui::StackSlot middle{.alignment = ui::StackAlignment::Center};
    auto row = parts_.Row(ChipGap);
    parts_.Add(row,
               parts_.Icon(AssistantText::AttachmentIcon(attachment.kind), ChipIcon,
                           AssistantStyle::Dim()),
               middle);
    ui::StackSlot nameSlot = middle;
    nameSlot.maxSize = MaxNameWidth;
    parts_.Add(
        row, parts_.Label(name, AssistantStyle::Small(), ui::ColorRef{ui::ColorSource::Foreground}),
        nameSlot);
    const bool removable = onRemove_.IsBound();
    if (removable) {
        parts_.Add(row,
                   parts_.IconButton(assistant_icons::Remove, RemoveIcon, RemoveSize,
                                     Text::Format(Loc("EditorAgent.Chip.Remove", "Remove {Name}"),
                                                  {{"Name", name}}),
                                     Delegate<void()>::CreateLambda([this, index]() noexcept {
                                         onRemove_.ExecuteIfBound(index);
                                     })),
                   middle);
    }

    // 그림은 무엇인지 보고 알 수 있게 칩 위에 작게 보인다.
    if (auto picture = attachment.kind == AgentChatAttachmentKind::Image
                           ? parts_.Picture(attachment.image.View(), PictureSize)
                           : SharedPtr<AssistantPictureButton>()) {
        auto column = parts_.Column();
        ui::StackSlot start;
        start.alignment = ui::StackAlignment::Start;
        parts_.Add(column, picture, start);
        parts_.Add(column, parts_.Sized(0, ChipHeight, row));
        return parts_.Box(
            ui::StyleBrush::RoundedBox(ui::ThemeSlot::Dropdown, AssistantStyle::ChipRadius),
            PicturePadding, column);
    }

    return parts_.Box(
        ui::StyleBrush::RoundedBox(ui::ThemeSlot::Dropdown, AssistantStyle::ChipRadius),
        removable ? RemovablePadding : ChipPadding, parts_.Sized(0, ChipHeight, row));
}

Result<void> AssistantChips::Show(Span<const AgentChatAttachment> first,
                                  Span<const AgentChatAttachment> second) noexcept {
    const usize count = first.Size() + second.Size();
    const auto at = [&](usize index) noexcept -> const AgentChatAttachment& {
        return index < first.Size() ? first[index] : second[index - first.Size()];
    };
    bool isSame = count == names_.Size();
    for (usize index = 0; index < count && isSame; ++index) {
        isSame = names_[index].View() == at(index).name.View() &&
                 pictures_[index] == at(index).image.Size();
    }

    if (isSame) {
        return Result<void>::Success();
    }

    while (list_->ChildCount() > 0) {
        list_->RemoveChild(*list_->ChildAt(list_->ChildCount() - 1));
    }

    names_.Clear();
    pictures_.Clear();
    for (usize index = 0; index < count && parts_.IsGood(); ++index) {
        String name(parts_.GetAllocator());
        parts_.Check(name.TryAssign(at(index).name.View()));
        parts_.Check(names_.TryPushBack(Move(name)));
        parts_.Check(pictures_.TryPushBack(at(index).image.Size()));
        if (auto chip = MakeChip(at(index), index); chip) {
            parts_.Check(list_->TryAddSlot(chip, {}));
        }
    }

    SetVisibility(count == 0 ? ui::Visibility::Collapsed : ui::Visibility::Visible);
    return parts_.Take();
}

} // namespace rocks::editor
