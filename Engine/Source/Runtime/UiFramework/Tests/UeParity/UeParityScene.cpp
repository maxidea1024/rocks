#include "UeParityScene.h"

#include <Base/NumericLimits.h>
#include <Core/Diagnostics/Log.h>
#include <UiFramework/Layout/StackPanel.h>

namespace rocks::ui::ue_parity {

namespace ue_parity_scene_file {

constexpr LogCategory LogUeParityScene{"UiFramework.UeParity"};

// UE 덤프와 같은 포인터 번호다(마우스 하나).
constexpr uint32 ParityPointerId = 0;

input::MouseButton ToMouseButton(ParityButton button) noexcept {
    switch (button) {
    case ParityButton::Left:
        return input::MouseButton::Left;
    case ParityButton::Right:
        return input::MouseButton::Right;
    case ParityButton::Middle:
        return input::MouseButton::Middle;
    }

    return input::MouseButton::Left;
}

ParityFocusCause ToParityCause(FocusCause cause) noexcept {
    switch (cause) {
    case FocusCause::Pointer:
        return ParityFocusCause::Pointer;
    case FocusCause::Navigation:
        return ParityFocusCause::Navigation;
    case FocusCause::Direct:
        return ParityFocusCause::Direct;
    }

    return ParityFocusCause::None;
}

StackSlot ToStackSlot(const NodeDesc& node) noexcept {
    StackSlot slot;
    switch (node.rule) {
    case SlotRule::Auto:
        slot.rule = StackSizeRule::Auto;
        break;
    case SlotRule::Fill:
        slot.rule = StackSizeRule::Fill;
        break;
    case SlotRule::FillContent:
        slot.rule = StackSizeRule::FillContent;
        break;
    }

    slot.weight = node.weight;
    slot.minSize = node.minSize;
    // UE SBoxPanel MaxSize 0은 제한 없음이다.
    slot.maxSize = node.maxSize > 0 ? node.maxSize : NumericLimits<float>::Max();
    return slot;
}

} // namespace ue_parity_scene_file

UeParityScene::UeParityScene(Allocator& allocator, const SceneDesc& scene) noexcept
    : allocator_(allocator), scene_(scene), recorder_(allocator), app_(allocator),
      elements_(allocator), layout_(allocator), users_(allocator) {
}

UeParityScene::~UeParityScene() noexcept {
    app_.Shutdown();
}

uint16 UeParityScene::IndexOf(const Element* element) const noexcept {
    if (element == nullptr) {
        return NoIndex;
    }

    for (usize i = 0; i < elements_.Size(); ++i) {
        if (elements_[i].Get() == element) {
            return static_cast<uint16>(i);
        }
    }

    return NoIndex;
}

Result<void> UeParityScene::Build() noexcept {
    for (usize i = 0; i < scene_.nodes.Size(); ++i) {
        const NodeDesc& node = scene_.nodes[i];
        SharedPtr<Element> element;
        if (node.type == NodeType::Probe) {
            auto probe = SharedPtr<ParityProbe>::TryMake(allocator_, allocator_, node,
                                                         static_cast<uint16>(i), recorder_);
            if (!probe) {
                return Result<void>::Failure(probe.Error());
            }

            element = probe.Value();
        } else {
            const StackDirection direction = node.type == NodeType::VStack
                                                 ? StackDirection::Vertical
                                                 : StackDirection::Horizontal;
            auto stack = SharedPtr<StackPanel>::TryMake(allocator_, allocator_, direction);
            if (!stack) {
                return Result<void>::Failure(stack.Error());
            }

            element = stack.Value();
        }

        if (auto pushed = elements_.TryPushBack(element); !pushed) {
            return pushed;
        }

        if (node.parent == NoIndex) {
            continue;
        }

        Element& parent = *elements_[node.parent];
        const NodeType parentType = scene_.nodes[node.parent].type;
        Result<void> added = parentType == NodeType::Probe
                                 ? parent.TryAddChild(element)
                                 : StaticElementCast<StackPanel>(parent).TryAddSlot(
                                       element, ue_parity_scene_file::ToStackSlot(node));
        if (!added) {
            Log::Error(ue_parity_scene_file::LogUeParityScene,
                       "Scene {Scene}: cannot add node {Node} to its parent", scene_.id, node.id);
            return added;
        }
    }

    if (elements_.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    app_.SetRoot(elements_[0]);
    return Result<void>::Success();
}

Result<void> UeParityScene::Draw() noexcept {
    auto updated =
        app_.UpdatePaintCache(Geometry::Root({scene_.windowX, scene_.windowY}, {}), scene_.dpi);
    if (!updated) {
        return Result<void>::Failure(updated.Error());
    }

    return Result<void>::Success();
}

Result<void> UeParityScene::RunStep(const StepDesc& step) noexcept {
    PointerEvent event{PointerEventType::Move, {step.x, step.y}};
    event.pointerId = ue_parity_scene_file::ParityPointerId;
    event.userId = step.user;
    event.button = ue_parity_scene_file::ToMouseButton(step.button);
    switch (step.kind) {
    case StepKind::Down:
        event.type = PointerEventType::Down;
        break;
    case StepKind::Up:
        event.type = PointerEventType::Up;
        break;
    case StepKind::Move:
        break;
    case StepKind::Focus:
        return app_.SetFocus(step.user, elements_[step.node], FocusCause::Direct);
    case StepKind::KeyDown:
    case StepKind::KeyUp:
        Log::Error(ue_parity_scene_file::LogUeParityScene,
                   "Scene {Scene} step {Step}: key steps are not supported yet (UP2)", scene_.id,
                   step.id);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto routed = app_.RoutePointer(event);
    if (!routed) {
        return Result<void>::Failure(routed.Error());
    }

    return Result<void>::Success();
}

Result<void> UeParityScene::RecordState() noexcept {
    for (uint8 user = 0; user < scene_.users; ++user) {
        uint16 capture = NoIndex;
        for (usize i = 0; i < elements_.Size() && capture == NoIndex; ++i) {
            if (app_.HasMouseCapture(*elements_[i], user, ue_parity_scene_file::ParityPointerId)) {
                capture = static_cast<uint16>(i);
            }
        }

        const SharedPtr<Element> focused = app_.GetFocus(user);
        const uint16 node = IndexOf(focused.Get());
        const ParityFocusCause cause =
            node == NoIndex ? ParityFocusCause::None
                            : ue_parity_scene_file::ToParityCause(app_.GetFocusCause(user));
        if (auto pushed = users_.TryPushBack({user, capture, node, cause}); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> UeParityScene::RecordLayout() noexcept {
    for (usize i = 0; i < elements_.Size(); ++i) {
        const Geometry& geometry = elements_[i]->GetGeometry();
        const LayoutLine line{static_cast<uint16>(i), geometry.layout.tx, geometry.layout.ty,
                              geometry.size.x,        geometry.size.y,    geometry.layout.m00};
        if (auto pushed = layout_.TryPushBack(line); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> UeParityScene::Execute() noexcept {
    if (scene_.dpi != 1.0f) {
        Log::Error(ue_parity_scene_file::LogUeParityScene,
                   "Scene {Scene}: window DPI other than 1 is not supported yet (UP1)", scene_.id);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto built = Build(); !built) {
        return built;
    }

    if (auto drawn = Draw(); !drawn) {
        return drawn;
    }

    // 창 준비 사건은 기록하지 않는다(47.3절).
    recorder_.Begin();
    for (usize i = 0; i < scene_.steps.Size(); ++i) {
        recorder_.SetStep(static_cast<uint16>(i));
        if (auto ran = RunStep(scene_.steps[i]); !ran) {
            recorder_.End();
            return ran;
        }

        if (auto drawn = Draw(); !drawn) {
            recorder_.End();
            return drawn;
        }

        if (auto recorded = RecordState(); !recorded) {
            recorder_.End();
            return recorded;
        }
    }

    recorder_.End();
    if (recorder_.Overflowed()) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    return RecordLayout();
}

} // namespace rocks::ui::ue_parity
