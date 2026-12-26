#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <UiFramework/Controls/Image.h>
#include <UiScreens/VirtualJoystickElement.h>

namespace rocks::ui {

namespace {

// 가운데와 크기로 자식의 자리를 만든다. 음수 크기는 0이다.
Geometry VirtualJoystickBox(const Geometry& parent, Vec2 center, Vec2 size) noexcept {
    const Vec2 extent{math::Max(0.0f, size.x), math::Max(0.0f, size.y)};
    const Vec2 corner = center - extent * 0.5f;
    return parent.MakeChild(extent, AffineTransform2D{1, 0, 0, 1, corner.x, corner.y}, {}, {});
}

} // namespace

VirtualJoystickElement::VirtualJoystickElement(Allocator& allocator) noexcept
    : Element(allocator), allocator_(allocator), state_(allocator), parts_(allocator) {
    // 자신은 맞지 않고 상호작용 상자(zone)만 맞는다. 사건은 상자에서 올라온다.
    SetVisibility(Visibility::SelfHitTestInvisible);
}

VirtualJoystickElement::~VirtualJoystickElement() noexcept = default;

Result<void> VirtualJoystickElement::SetControls(Span<const VirtualJoystickControl> controls,
                                                 Span<const VirtualJoystickImages> images,
                                                 const VirtualJoystickSettings& settings) noexcept {
    if (images.Size() > controls.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Array<Part> parts(allocator_);
    if (auto reserved = parts.TryReserve(controls.Size()); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < controls.Size(); ++index) {
        Part part;
        if (auto made =
                MakePart(index < images.Size() ? images[index] : VirtualJoystickImages{}, part);
            !made) {
            return made;
        }

        (void)parts.TryPushBack(Move(part));
    }

    // 새 자식을 모두 붙이고 동작을 바꾼 뒤에 앞 자식을 뗀다. 도중에 실패하면 새것만 뗀다.
    Result<void> attached = Result<void>::Success();
    for (usize index = 0; index < parts.Size() && attached; ++index) {
        attached = AttachPart(parts[index]);
    }

    if (attached) {
        attached = state_.SetControls(controls, settings);
    }

    if (!attached) {
        for (const Part& part : parts) {
            DetachPart(part);
        }

        return attached;
    }

    for (const Part& part : parts_) {
        DetachPart(part);
    }

    parts_ = Move(parts);
    InvalidateLayout();
    SyncView();
    return Result<void>::Success();
}

Result<void> VirtualJoystickElement::MakePart(const VirtualJoystickImages& images,
                                              Part& part) noexcept {
    const auto makeImage = [this](UiAssetKey key, SharedPtr<Image>& out) noexcept {
        if (key == UiAssetKey{}) {
            return Result<void>::Success();
        }

        auto made = SharedPtr<Image>::TryMake(allocator_, allocator_);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        out = Move(made.Value());
        out->SetVisibility(Visibility::HitTestInvisible);
        out->SetAssetBrush(key);
        return Result<void>::Success();
    };

    if (auto background = makeImage(images.background, part.background); !background) {
        return background;
    }

    if (auto thumb = makeImage(images.thumb, part.thumb); !thumb) {
        return thumb;
    }

    auto zone = SharedPtr<Element>::TryMake(allocator_, allocator_);
    if (!zone) {
        return Result<void>::Failure(zone.Error());
    }

    part.zone = Move(zone.Value());
    return Result<void>::Success();
}

Result<void> VirtualJoystickElement::AttachPart(const Part& part) noexcept {
    const SharedPtr<Element> children[] = {part.background, part.thumb, part.zone};
    for (const SharedPtr<Element>& child : children) {
        if (!child) {
            continue;
        }

        if (auto added = Element::TryAddChild(child); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

void VirtualJoystickElement::DetachPart(const Part& part) noexcept {
    const SharedPtr<Element> children[] = {part.background, part.thumb, part.zone};
    for (const SharedPtr<Element>& child : children) {
        // 붙이다 실패한 묶음에는 아직 붙지 않은 자식이 있다. 그것은 아무 일도 없다.
        if (child) {
            (void)RemoveChild(*child);
        }
    }
}

void VirtualJoystickElement::SetShown(bool shown) noexcept {
    if (shown_ == shown) {
        return;
    }

    shown_ = shown;
    if (shown) {
        state_.SnapOpacity();
    } else {
        state_.ReleaseAll();
    }

    SetVisibility(shown ? Visibility::SelfHitTestInvisible : Visibility::Collapsed);
    SyncView();
}

void VirtualJoystickElement::SetMouseActsAsTouch(bool enabled) noexcept {
    if (mouseActsAsTouch_ == enabled) {
        return;
    }

    mouseActsAsTouch_ = enabled;
    if (!enabled) {
        (void)state_.TouchCancelled(VirtualJoystickState::MouseFinger);
        SyncView();
    }
}

void VirtualJoystickElement::Advance(float seconds) noexcept {
    state_.Advance(seconds);
    SyncView();
}

VirtualJoystickOutput VirtualJoystickElement::TakeOutput() noexcept {
    return state_.TakeOutput();
}

Result<void> VirtualJoystickElement::TryAddChild(const SharedPtr<Element>&) noexcept {
    return Result<void>::Failure(ErrorCode::Unsupported);
}

Vec2 VirtualJoystickElement::ComputeDesiredSize(float) const noexcept {
    // 놓인 자리를 채운다. 스스로 원하는 크기는 없다.
    return Vec2{};
}

Result<void> VirtualJoystickElement::Arrange(const Geometry& geometry) noexcept {
    SetGeometry(geometry);
    state_.SetSize(geometry.size);
    for (usize index = 0; index < parts_.Size(); ++index) {
        Part& part = parts_[index];
        part.arranged = state_.Shape(index);
        const VirtualJoystickShape& shape = part.arranged;
        const Geometry background =
            VirtualJoystickBox(geometry, shape.backgroundCenter, shape.backgroundSize);
        const Geometry thumb = VirtualJoystickBox(geometry, shape.thumbCenter, shape.thumbSize);
        const Geometry zone = VirtualJoystickBox(geometry, shape.touchCenter, shape.touchSize);
        if (part.background) {
            if (auto arranged = part.background->ArrangeIfNeeded(background); !arranged) {
                return arranged;
            }
        }

        if (part.thumb) {
            if (auto arranged = part.thumb->ArrangeIfNeeded(thumb); !arranged) {
                return arranged;
            }
        }

        if (auto arranged = part.zone->ArrangeIfNeeded(zone); !arranged) {
            return arranged;
        }
    }

    return Result<void>::Success();
}

PointerReply VirtualJoystickElement::OnPointerEvent(const PointerEvent& event) noexcept {
    PointerReply reply;
    const bool mouse = event.source == PointerSource::Mouse;
    if (!shown_ || event.type == PointerEventType::Wheel || (mouse && !mouseActsAsTouch_)) {
        return reply;
    }

    const bool button = event.type == PointerEventType::Down || event.type == PointerEventType::Up;
    if (mouse && button && event.button != input::MouseButton::Left) {
        return reply;
    }

    AffineTransform2D toLocal;
    if (!GetGeometry().render.TryInverse(toLocal)) {
        return reply;
    }

    const uint32 finger = mouse ? VirtualJoystickState::MouseFinger : event.pointerId;
    const Vec2 position = toLocal.Apply(event.position);
    switch (event.type) {
    case PointerEventType::Down:
        reply.handled = state_.TouchBegan(finger, position);
        // 시작 지연 중인 손가락도 잡아 둔다. 상자 밖으로 나가도 이동과 끝이 와야 한다.
        reply.capture = state_.IsHolding(finger);
        break;
    case PointerEventType::Move:
        reply.handled = state_.TouchMoved(finger, position);
        break;
    case PointerEventType::Up:
        reply.handled = state_.TouchEnded(finger);
        break;
    case PointerEventType::Cancel:
        reply.handled = state_.TouchCancelled(finger);
        break;
    case PointerEventType::Wheel:
        break;
    }

    SyncView();
    return reply;
}

void VirtualJoystickElement::OnPointerCaptureLost(PointerSource source, uint32,
                                                  uint32 pointer) noexcept {
    const uint32 finger =
        source == PointerSource::Mouse ? VirtualJoystickState::MouseFinger : pointer;
    // 손을 뗀 뒤에 오는 상실은 그 손가락을 가진 컨트롤이 없어 아무 일도 없다.
    (void)state_.TouchCancelled(finger);
    SyncView();
}

void VirtualJoystickElement::SyncView() noexcept {
    // 에셋 값은 0–1이지만 손으로 고친 파일을 믿지 않는다.
    const float opacity = state_.Opacity();
    (void)SetRenderOpacity(math::IsFinite(opacity) ? math::Clamp(opacity, 0.0f, 1.0f) : 0.0f);
    for (usize index = 0; index < parts_.Size(); ++index) {
        if (!(state_.Shape(index) == parts_[index].arranged)) {
            InvalidateArrangement();
            return;
        }
    }
}

} // namespace rocks::ui
