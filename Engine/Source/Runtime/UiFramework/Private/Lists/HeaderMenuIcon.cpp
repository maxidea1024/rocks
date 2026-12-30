#include "HeaderMenuIcon.h"

#include <Core/Move.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiFramework/Controls/Image.h>

namespace rocks::ui {

namespace header_menu_icon_file {

namespace {

// UE STableColumnHeader의 SSpacer 폭이다.
constexpr float ButtonWidth = 14.0f;

} // namespace

} // namespace header_menu_icon_file

using namespace header_menu_icon_file;

HeaderMenuIcon::HeaderMenuIcon(Allocator& allocator) noexcept
    : Element(allocator), allocator_(allocator) {
}

Result<void> HeaderMenuIcon::Initialize() noexcept {
    if (image_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto image = SharedPtr<Image>::TryMake(allocator_, allocator_);
    if (!image) {
        return Result<void>::Failure(image.Error());
    }

    Brush brush;
    brush.mode = BrushMode::Image;
    brush.vectorImage = icons::EllipsisVerticalNarrow;
    brush.imageSize = icons::EllipsisVerticalNarrowSize;
    auto ready = image.Value()->SetBrush(brush);
    if (ready) {
        ready = TryAddChild(image.Value());
    }

    if (ready) {
        image_ = Move(image.Value());
    }

    return ready;
}

Vec2 HeaderMenuIcon::ComputeDesiredSize(float) const noexcept {
    return {ButtonWidth, 0};
}

Result<void> HeaderMenuIcon::Arrange(const Geometry& geometry) noexcept {
    SetGeometry(geometry);
    constexpr Vec2 Size = icons::EllipsisVerticalNarrowSize;
    return image_ ? image_->ArrangeIfNeeded(
                        geometry.MakeChild(Size,
                                           {1, 0, 0, 1, (geometry.size.x - Size.x) * 0.5f,
                                            (geometry.size.y - Size.y) * 0.5f},
                                           {}, {}))
                  : Result<void>::Success();
}

} // namespace rocks::ui
