#include "AssistantPictureButton.h"

#include "AssistantPicture.h"
#include "AssistantStyle.h"

#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Layout/Frame.h>

namespace rocks::editor {

namespace {

// 큰 그림의 상한과 창에서 차지할 몫이다. 창 둘레가 조금 보여야 바깥을 눌러 닫을 수 있다.
constexpr Vec2 LargeSize{1280, 960};
constexpr float WindowShare = 0.85f;
constexpr Vec4 LargePadding{4, 4, 4, 4};

} // namespace

AssistantPictureButton::AssistantPictureButton(Allocator& allocator,
                                               ui::UiRenderer& renderer) noexcept
    : MenuAnchor(allocator), allocator_(allocator), renderer_(renderer), file_(allocator) {
}

AssistantPictureButton::~AssistantPictureButton() noexcept = default;

Result<void> AssistantPictureButton::Build(Span<const uint8> file, Vec2 maxSize) noexcept {
    auto small = SharedPtr<AssistantPicture>::TryMake(allocator_, allocator_, renderer_);
    if (!small) {
        return Result<void>::Failure(small.Error());
    }

    Result<void> made = small.Value()->Build(file, maxSize);
    if (made) {
        size_ = small.Value()->Size();
        made = file_.TryAppend(file);
    }

    if (made) {
        made =
            Construct({.content = SharedPtr<ui::Element>(small.Value()),
                       .makeMenu = MenuFactory::CreateRaw(this, &AssistantPictureButton::MakeLarge),
                       .placement = ui::MenuPlacement::Center});
    }

    if (made) {
        made = SetStyle(AssistantStyle::PlainButton(AssistantStyle::ChipRadius));
    }

    // 큰 그림이 초점을 받아야 Escape와 Enter가 그것을 닫는다.
    SetFocusMenuOnOpen(true);
    return made;
}

Vec2 AssistantPictureButton::LargestSize() const noexcept {
    const ui::Application* const application = ui::Application::Find(*this);
    const ui::Element* const root =
        application != nullptr ? application->GetContentRoot() : nullptr;
    if (root == nullptr) {
        return LargeSize;
    }

    const Vec2 window = root->GetGeometry().size * WindowShare;
    return {math::Min(LargeSize.x, window.x), math::Min(LargeSize.y, window.y)};
}

Result<SharedPtr<ui::Element>> AssistantPictureButton::MakeLarge() noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    auto large = SharedPtr<AssistantPicture>::TryMake(allocator_, allocator_, renderer_);
    auto button = SharedPtr<ui::Button>::TryMake(allocator_, allocator_);
    auto frame = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    if (!large || !button || !frame) {
        return Made::Failure(ErrorCode::OutOfMemory);
    }

    Result<void> made = large.Value()->Build(file_.View(), LargestSize());
    if (made) {
        made = button.Value()->Construct(
            {.content = SharedPtr<ui::Element>(large.Value()),
             .onClicked = Delegate<void()>::CreateRaw(this, &AssistantPictureButton::Close)});
    }

    if (made) {
        ui::ButtonStyle plain = AssistantStyle::PlainButton(AssistantStyle::ChipRadius);
        plain.hovered = plain.normal;
        plain.pressed = plain.normal;
        made = button.Value()->SetStyle(plain);
    }

    if (made) {
        made = frame.Value()->SetStyleBrush(
            ui::StyleBrush::RoundedBox(ui::ThemeSlot::Dropdown, AssistantStyle::ChipRadius,
                                       ui::ThemeSlot::DropdownOutline, 1.0f));
    }

    if (made) {
        made = frame.Value()->SetPadding(LargePadding);
    }

    if (made) {
        made = frame.Value()->TryAddChild(SharedPtr<ui::Element>(button.Value()));
    }

    return made ? Made::Success(SharedPtr<ui::Element>(Move(frame.Value())))
                : Made::Failure(made.Error());
}

} // namespace rocks::editor
