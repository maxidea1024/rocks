#include "UeParityScene.h"

#include <Base/NumericLimits.h>
#include <Core/Diagnostics/Log.h>
#include <Input/InputEvent.h>
#include <Input/InputTypes.h>
#include <UiFramework/Application/InputPreview.h>
#include <UiFramework/Layout/AnchorCanvas.h>
#include <UiFramework/Layout/FitBox.h>
#include <UiFramework/Layout/Grid.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Layout/ScaleLayer.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Layout/StackPanel.h>
#include <UiFramework/Layout/WrapStack.h>
#include <UiFramework/Popups/MenuAnchor.h>

namespace rocks::ui::ue_parity {

namespace ue_parity_scene_file {

constexpr LogCategory LogUeParityScene{"UiFramework.UeParity"};

// UE 덤프와 같은 포인터 번호다(마우스 하나).
constexpr uint32 ParityPointerId = 0;

// 배치가 안정될 때까지 그리는 횟수 상한이다(UE 덤프 MaxDraws와 같다 — 47.3절).
constexpr usize MaxDraws = 8;

// 장면 마디가 함께 쓰는 navigation domain이다(47.3.5절 — 값은 장면 밖과 겹치지 않으면 된다).
constexpr Guid NavigationDomain{0x5041524954594E41ull, 1};

// 마디 번호의 navigation identity다. 0은 "없음"이라 1부터 센다.
constexpr Guid NodeGuid(uint16 index) noexcept {
    return Guid{0, static_cast<uint64>(index) + 1};
}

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

// UE FKey 이름과 같은 이름의 Rocks 키다(KeyName). 없으면 Key::None이다.
input::Key ToParityKey(StringView name) noexcept {
    for (uint32 index = 1; index < input::KeyCount; ++index) {
        const auto key = static_cast<input::Key>(index);
        if (StringView(input::KeyName(key)) == name) {
            return key;
        }
    }

    return input::Key::None;
}

// 전처리기가 받은 입력의 기록 사건이다. 기록하지 않는 입력(휠·취소·글자 등)이면 거짓이다(47.3절).
bool ToPreprocessorEvent(const InputPreview& input, ParityEvent& event) noexcept {
    if (input.pointer) {
        switch (input.pointer->type) {
        case PointerEventType::Move:
            event = ParityEvent::PointerMove;
            return true;
        case PointerEventType::Down:
            event = ParityEvent::PointerDown;
            return true;
        case PointerEventType::Up:
            event = ParityEvent::PointerUp;
            return true;
        case PointerEventType::Wheel:
        case PointerEventType::Cancel:
            return false;
        }

        return false;
    }

    if (input.key && input.key->type == input::InputEventType::KeyDown) {
        event = ParityEvent::KeyDown;
        return true;
    }

    if (input.key && input.key->type == input::InputEventType::KeyUp) {
        event = ParityEvent::KeyUp;
        return true;
    }

    return false;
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

Visibility ToVisibility(ParityVisibility visibility) noexcept {
    switch (visibility) {
    case ParityVisibility::Visible:
        return Visibility::Visible;
    case ParityVisibility::Collapsed:
        return Visibility::Collapsed;
    case ParityVisibility::Hidden:
        return Visibility::Hidden;
    case ParityVisibility::HitTestInvisible:
        return Visibility::HitTestInvisible;
    case ParityVisibility::SelfHitTestInvisible:
        return Visibility::SelfHitTestInvisible;
    }

    return Visibility::Visible;
}

StackAlignment ToAlignment(ParityAlign align) noexcept {
    switch (align) {
    case ParityAlign::Fill:
        return StackAlignment::Fill;
    case ParityAlign::Start:
        return StackAlignment::Start;
    case ParityAlign::Center:
        return StackAlignment::Center;
    case ParityAlign::End:
        return StackAlignment::End;
    }

    return StackAlignment::Fill;
}

FlowDirectionPreference ToFlowPreference(ParityFlow flow) noexcept {
    switch (flow) {
    case ParityFlow::Inherit:
        return FlowDirectionPreference::Inherit;
    case ParityFlow::LeftToRight:
        return FlowDirectionPreference::LeftToRight;
    case ParityFlow::RightToLeft:
        return FlowDirectionPreference::RightToLeft;
    }

    return FlowDirectionPreference::Inherit;
}

SlotPlacement ToPlacement(const ParityMargin& padding, ParityAlign horizontal,
                          ParityAlign vertical) noexcept {
    SlotPlacement placement;
    placement.padding = {padding.left, padding.top, padding.right, padding.bottom};
    placement.horizontal = ToAlignment(horizontal);
    placement.vertical = ToAlignment(vertical);
    return placement;
}

// 47.3.1절 stack slot 대응이다. 여백은 주축 앞·뒤와 가로지르는 축 앞·뒤로, 정렬은 주축이
// mainAlignment, 가로지르는 축이 alignment다.
StackSlot ToStackSlot(const SlotDesc& desc, bool vertical) noexcept {
    StackSlot slot;
    switch (desc.rule) {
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

    slot.weight = desc.weight;
    slot.shrinkWeight = desc.shrink;
    slot.minSize = desc.minSize;
    // UE SBoxPanel MaxSize 0은 제한 없음이다.
    slot.maxSize = desc.maxSize > 0 ? desc.maxSize : NumericLimits<float>::Max();
    const ParityMargin& padding = desc.padding;
    slot.before = vertical ? padding.top : padding.left;
    slot.after = vertical ? padding.bottom : padding.right;
    slot.crossBefore = vertical ? padding.left : padding.top;
    slot.crossAfter = vertical ? padding.right : padding.bottom;
    slot.mainAlignment = ToAlignment(vertical ? desc.vAlign : desc.hAlign);
    slot.alignment = ToAlignment(vertical ? desc.hAlign : desc.vAlign);
    return slot;
}

// 지정 없음(NoSize)은 fallback이다.
float SizeOr(float value, float fallback) noexcept {
    return value == NoSize ? fallback : value;
}

// 47.3.1절 Canvas slot 대응이다. UE FAnchors 최소·최대는 anchorMin·anchorMax, FMargin offset은
// Vec4(왼쪽, 위, 오른쪽, 아래)다.
CanvasSlot ToCanvasSlot(const SlotDesc& desc) noexcept {
    CanvasSlot slot;
    slot.anchorMin = Vec2(desc.anchors.left, desc.anchors.top);
    slot.anchorMax = Vec2(desc.anchors.right, desc.anchors.bottom);
    slot.offset = Vec4(desc.offset.left, desc.offset.top, desc.offset.right, desc.offset.bottom);
    slot.alignment = Vec2(desc.alignment.x, desc.alignment.y);
    slot.zOrder = desc.canvasZOrder;
    slot.autoSize = desc.autoSize;
    return slot;
}

// 47.3.1절 Grid slot 대응이다. 생성기가 칸 번호·span 범위를 확인했다.
GridSlot ToGridSlot(const SlotDesc& desc) noexcept {
    GridSlot slot;
    slot.column = static_cast<uint32>(desc.column);
    slot.row = static_cast<uint32>(desc.row);
    slot.columnSpan = static_cast<uint32>(desc.columnSpan);
    slot.rowSpan = static_cast<uint32>(desc.rowSpan);
    slot.layer = desc.layer;
    const ParityMargin& padding = desc.padding;
    slot.padding = Vec4(padding.left, padding.top, padding.right, padding.bottom);
    slot.horizontal = ToAlignment(desc.hAlign);
    slot.vertical = ToAlignment(desc.vAlign);
    slot.nudge = Vec2(desc.nudge.x, desc.nudge.y);
    return slot;
}

// 47.3.1절 Wrap slot 대응이다. UE TOptional 지정 없음(NoSize)은 Rocks 0(쓰지 않음)이다.
WrapSlot ToWrapSlot(const SlotDesc& desc) noexcept {
    WrapSlot slot;
    slot.forceNewLine = desc.forceNewLine;
    slot.fillEmptySpace = desc.fillEmptySpace;
    slot.fillLineWhenSizeLessThan = SizeOr(desc.fillLineWhenSizeLessThan, 0);
    slot.placement = ToPlacement(desc.padding, desc.hAlign, desc.vAlign);
    return slot;
}

FitMode ToFitMode(ParityStretch stretch) noexcept {
    switch (stretch) {
    case ParityStretch::None:
        return FitMode::None;
    case ParityStretch::Fill:
        return FitMode::Fill;
    case ParityStretch::ScaleToFit:
        return FitMode::Fit;
    case ParityStretch::ScaleToFitX:
        return FitMode::FitWidth;
    case ParityStretch::ScaleToFitY:
        return FitMode::FitHeight;
    case ParityStretch::ScaleToFill:
        return FitMode::Cover;
    case ParityStretch::UserSpecified:
    case ParityStretch::UserSpecifiedWithClipping:
        // 잘림만 달라 기하는 같다(47.3.1절).
        return FitMode::User;
    }

    return FitMode::None;
}

FitDirection ToFitDirection(ParityStretchDirection direction) noexcept {
    switch (direction) {
    case ParityStretchDirection::Both:
        return FitDirection::Both;
    case ParityStretchDirection::DownOnly:
        return FitDirection::ShrinkOnly;
    case ParityStretchDirection::UpOnly:
        return FitDirection::GrowOnly;
    }

    return FitDirection::Both;
}

// 비중 0은 지정 없음과 같으므로 0이 아닌 칸만 준다(47.3.1절).
Result<void> ConfigureGrid(Grid& grid, const GridProps& props) noexcept {
    for (usize i = 0; i < MaxGridTracks; ++i) {
        if (props.columnFill[i] != 0) {
            if (auto set = grid.SetColumnFill(static_cast<uint32>(i), props.columnFill[i]); !set) {
                return set;
            }
        }

        if (props.rowFill[i] != 0) {
            if (auto set = grid.SetRowFill(static_cast<uint32>(i), props.rowFill[i]); !set) {
                return set;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> ConfigureBox(SizeBox& box, const BoxProps& props) noexcept {
    if (props.width != NoSize) {
        if (auto set = box.SetWidthOverride(props.width); !set) {
            return set;
        }
    }

    if (props.height != NoSize) {
        if (auto set = box.SetHeightOverride(props.height); !set) {
            return set;
        }
    }

    constexpr float Unlimited = NumericLimits<float>::Max();
    if (auto set = box.SetSizeRange(
            {SizeOr(props.minWidth, 0), SizeOr(props.minHeight, 0)},
            {SizeOr(props.maxWidth, Unlimited), SizeOr(props.maxHeight, Unlimited)});
        !set) {
        return set;
    }

    return box.SetAspectRatioRange(SizeOr(props.minAspect, 0), SizeOr(props.maxAspect, 0));
}

} // namespace ue_parity_scene_file

UeParityScene::UeParityScene(Allocator& allocator, const SceneDesc& scene) noexcept
    : allocator_(allocator), scene_(scene), recorder_(allocator), app_(allocator),
      elements_(allocator), layout_(allocator), users_(allocator), menus_(allocator),
      dpi_(scene.dpi) {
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

Result<SharedPtr<Element>> UeParityScene::MakeNode(const NodeDesc& node, uint16 index) noexcept {
    using Made = Result<SharedPtr<Element>>;
    switch (node.type) {
    case NodeType::Probe: {
        auto probe =
            SharedPtr<ParityProbe>::TryMake(allocator_, allocator_, node, index, recorder_);
        return probe ? Made::Success(probe.Value()) : Made::Failure(probe.Error());
    }
    case NodeType::Box: {
        auto box = SharedPtr<SizeBox>::TryMake(allocator_, allocator_);
        if (!box) {
            return Made::Failure(box.Error());
        }

        if (auto configured = ue_parity_scene_file::ConfigureBox(*box.Value(), node.box);
            !configured) {
            Log::Error(ue_parity_scene_file::LogUeParityScene,
                       "Scene {Scene}: box {Node} has invalid size properties", scene_.id, node.id);
            return Made::Failure(configured.Error());
        }

        return Made::Success(box.Value());
    }
    case NodeType::VStack:
    case NodeType::HStack: {
        const StackDirection direction =
            node.type == NodeType::VStack ? StackDirection::Vertical : StackDirection::Horizontal;
        auto stack = SharedPtr<StackPanel>::TryMake(allocator_, allocator_, direction);
        if (!stack) {
            return Made::Failure(stack.Error());
        }

        stack.Value()->SetFlowDirectionPreference(
            ue_parity_scene_file::ToFlowPreference(node.stack.flow));
        return Made::Success(stack.Value());
    }
    case NodeType::Overlay: {
        auto overlay = SharedPtr<Overlay>::TryMake(allocator_, allocator_);
        return overlay ? Made::Success(overlay.Value()) : Made::Failure(overlay.Error());
    }
    case NodeType::Canvas: {
        auto canvas = SharedPtr<AnchorCanvas>::TryMake(allocator_, allocator_);
        return canvas ? Made::Success(canvas.Value()) : Made::Failure(canvas.Error());
    }
    case NodeType::Wrap:
    case NodeType::VWrap: {
        const StackDirection direction =
            node.type == NodeType::VWrap ? StackDirection::Vertical : StackDirection::Horizontal;
        auto wrap = SharedPtr<WrapStack>::TryMake(allocator_, allocator_, direction);
        if (!wrap) {
            return Made::Failure(wrap.Error());
        }

        const WrapProps& props = node.wrap;
        if (auto set = wrap.Value()->SetPreferredExtent(props.preferredSize); !set) {
            return Made::Failure(set.Error());
        }

        if (auto set = wrap.Value()->SetSpacing({props.innerPadding.x, props.innerPadding.y});
            !set) {
            return Made::Failure(set.Error());
        }

        wrap.Value()->SetUseAllottedSize(props.useAllottedSize);
        wrap.Value()->SetLineAlignment(ue_parity_scene_file::ToAlignment(props.lineAlign));

        return Made::Success(wrap.Value());
    }
    case NodeType::Fit: {
        auto fit = SharedPtr<FitBox>::TryMake(allocator_, allocator_);
        if (!fit) {
            return Made::Failure(fit.Error());
        }

        const FitProps& props = node.fit;
        fit.Value()->SetFit(ue_parity_scene_file::ToFitMode(props.stretch),
                            ue_parity_scene_file::ToFitDirection(props.direction));
        if (auto set = fit.Value()->SetUserScale(props.userScale); !set) {
            return Made::Failure(set.Error());
        }

        fit.Value()->SetAlignment(ue_parity_scene_file::ToAlignment(props.hAlign),
                                  ue_parity_scene_file::ToAlignment(props.vAlign));
        fit.Value()->SetIgnoreInheritedScale(props.ignoreInheritedScale);

        return Made::Success(fit.Value());
    }
    case NodeType::Scale: {
        auto layer = SharedPtr<ScaleLayer>::TryMake(allocator_, allocator_);
        if (!layer) {
            return Made::Failure(layer.Error());
        }

        if (auto set = layer.Value()->SetScale(node.scale.scale); !set) {
            return Made::Failure(set.Error());
        }

        return Made::Success(layer.Value());
    }
    case NodeType::Menu: {
        // UE SMenuAnchor처럼 바탕·여백·초점이 없고, 아래(창 안 맞춤)로 연다(47.3.4절). 바깥 누름
        // 닫기는 기본(켬)이다. 메뉴 생성기는 둘째 자식을 붙일 때 정한다.
        auto anchor = SharedPtr<MenuAnchor>::TryMake(allocator_, allocator_);
        if (!anchor) {
            return Made::Failure(anchor.Error());
        }

        if (auto styled = anchor.Value()->SetStyle(ButtonStyle{}); !styled) {
            return Made::Failure(styled.Error());
        }

        anchor.Value()->SetFocusable(false);
        anchor.Value()->SetPlacement(MenuPlacement::Below);
        anchor.Value()->SetFitInWindow(true);
        return Made::Success(anchor.Value());
    }
    case NodeType::Grid: {
        auto grid = SharedPtr<Grid>::TryMake(allocator_, allocator_);
        if (!grid) {
            return Made::Failure(grid.Error());
        }

        if (auto configured = ue_parity_scene_file::ConfigureGrid(*grid.Value(), node.grid);
            !configured) {
            Log::Error(ue_parity_scene_file::LogUeParityScene,
                       "Scene {Scene}: grid {Node} has invalid fill weights", scene_.id, node.id);
            return Made::Failure(configured.Error());
        }

        return Made::Success(grid.Value());
    }
    }

    return Made::Failure(ErrorCode::InvalidArgument);
}

bool UeParityScene::IsMenuContent(uint16 index) const noexcept {
    const uint16 parent = scene_.nodes[index].parent;
    if (parent == NoIndex || scene_.nodes[parent].type != NodeType::Menu) {
        return false;
    }

    // 앞 순회라 형제는 앞에 있다. 앞선 형제가 하나면 둘째 자식이다.
    usize earlier = 0;
    for (uint16 i = 0; i < index; ++i) {
        earlier += scene_.nodes[i].parent == parent ? 1 : 0;
    }

    return earlier == 1;
}

Result<void> UeParityScene::AttachNode(const NodeDesc& node, uint16 index,
                                       const SharedPtr<Element>& element) noexcept {
    Element& parent = *elements_[node.parent];
    const NodeDesc& parentDesc = scene_.nodes[node.parent];
    const SlotDesc& slot = node.slot;
    switch (parentDesc.type) {
    case NodeType::Probe:
    case NodeType::Fit:
    case NodeType::Scale:
        return parent.TryAddChild(element);
    case NodeType::Box: {
        // UE SBox의 Padding·HAlign·VAlign은 자식 slot 배치다(47.3.1절).
        const BoxProps& box = parentDesc.box;
        if (auto placed = element->SetSlotPlacement(
                ue_parity_scene_file::ToPlacement(box.padding, box.hAlign, box.vAlign));
            !placed) {
            return placed;
        }

        return parent.TryAddChild(element);
    }
    case NodeType::VStack:
    case NodeType::HStack:
        return StaticElementCast<StackPanel>(parent).TryAddSlot(
            element, ue_parity_scene_file::ToStackSlot(slot, parentDesc.type == NodeType::VStack));
    case NodeType::Overlay: {
        if (auto placed = element->SetSlotPlacement(
                ue_parity_scene_file::ToPlacement(slot.padding, slot.hAlign, slot.vAlign));
            !placed) {
            return placed;
        }

        auto& overlay = StaticElementCast<Overlay>(parent);
        return slot.hasZOrder ? overlay.TryAddSlot(element, slot.zOrder)
                              : overlay.TryAddChild(element);
    }
    case NodeType::Canvas:
        return StaticElementCast<AnchorCanvas>(parent).TryAddSlot(
            element, ue_parity_scene_file::ToCanvasSlot(slot));
    case NodeType::Wrap:
    case NodeType::VWrap:
        return StaticElementCast<WrapStack>(parent).TryAddSlot(
            element, ue_parity_scene_file::ToWrapSlot(slot));
    case NodeType::Grid:
        return StaticElementCast<Grid>(parent).TryAddSlot(element,
                                                          ue_parity_scene_file::ToGridSlot(slot));
    case NodeType::Menu: {
        auto& anchor = StaticElementCast<MenuAnchor>(parent);
        if (!IsMenuContent(index)) {
            return anchor.TryAddChild(element);
        }

        // 메뉴 내용은 트리에 붙이지 않고 메뉴가 열릴 때 생성기가 돌려준다(47.3.4절).
        anchor.SetMenuFactory(MenuAnchor::MenuFactory::CreateLambda([content = element]() noexcept {
            return Result<SharedPtr<Element>>::Success(content);
        }));
        return Result<void>::Success();
    }
    }

    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

Result<void> UeParityScene::Build() noexcept {
    for (usize i = 0; i < scene_.nodes.Size(); ++i) {
        const NodeDesc& node = scene_.nodes[i];
        auto made = MakeNode(node, static_cast<uint16>(i));
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        const SharedPtr<Element> element = made.Value();
        element->SetVisibility(ue_parity_scene_file::ToVisibility(node.visibility));
        element->SetEnabled(node.enabled);
        if (auto pushed = elements_.TryPushBack(element); !pushed) {
            return pushed;
        }

        if (node.parent == NoIndex) {
            continue;
        }

        if (auto added = AttachNode(node, static_cast<uint16>(i), element); !added) {
            Log::Error(ue_parity_scene_file::LogUeParityScene,
                       "Scene {Scene}: cannot add node {Node} to its parent", scene_.id, node.id);
            return added;
        }
    }

    if (elements_.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto navigation = ApplyNavigation(); !navigation) {
        return navigation;
    }

    app_.SetRoot(elements_[0]);
    return Result<void>::Success();
}

Result<void> UeParityScene::ApplyNavigation() noexcept {
    // 모든 마디가 장면 공통 domain의 navigation identity를 가진다. Explicit·Custom 대상은 이
    // identity로 가리킨다(47.3.5절 — UE는 위젯을 직접 가리킨다).
    for (usize i = 0; i < elements_.Size(); ++i) {
        elements_[i]->SetNavigationIdentity(ue_parity_scene_file::NavigationDomain,
                                            ue_parity_scene_file::NodeGuid(static_cast<uint16>(i)));
    }

    for (usize i = 0; i < elements_.Size(); ++i) {
        const NodeDesc& node = scene_.nodes[i];
        if (node.type != NodeType::Probe) {
            continue;
        }

        bool custom = false;
        for (usize d = 0; d < ParityNavDirections; ++d) {
            const auto rule = static_cast<NavigationRule>(node.probe.navigationRule[d]);
            Guid target{};
            if (!node.probe.navigationTarget[d].IsEmpty()) {
                const uint16 index = FindNode(node.probe.navigationTarget[d]);
                if (index == NoIndex) {
                    Log::Error(ue_parity_scene_file::LogUeParityScene,
                               "Scene {Scene} node {Node}: unknown navigation target {Target}",
                               scene_.id, node.id, node.probe.navigationTarget[d]);
                    return Result<void>::Failure(ErrorCode::InvalidArgument);
                }

                target = ue_parity_scene_file::NodeGuid(index);
            }

            custom =
                custom || rule == NavigationRule::Custom || rule == NavigationRule::CustomBoundary;
            // Custom·CustomBoundary 대상은 처리기가 돌려준다(규칙의 target은 Explicit만 쓴다).
            const NavigationBoundary boundary{
                rule, rule == NavigationRule::Explicit ? target : Guid{}, false};
            if (auto set =
                    elements_[i]->SetNavigationRule(static_cast<FocusDirection>(d), boundary);
                !set) {
                return set;
            }
        }

        if (!custom) {
            continue;
        }

        // UE FNavigationDelegate처럼 방향마다 대상 위젯을 돌려준다(SetNavigationCustom).
        auto handled = elements_[i]->SetNavigationHandler(NavigationHandler::CreateLambda(
            [this, &node](uint32, FocusDirection direction) noexcept {
                const StringView target =
                    node.probe.navigationTarget[static_cast<usize>(direction)];
                const uint16 index = target.IsEmpty() ? NoIndex : FindNode(target);
                return index == NoIndex ? Guid{} : ue_parity_scene_file::NodeGuid(index);
            }));
        if (!handled) {
            return handled;
        }
    }

    return Result<void>::Success();
}

uint16 UeParityScene::FindNode(StringView id) const noexcept {
    for (usize i = 0; i < scene_.nodes.Size(); ++i) {
        if (scene_.nodes[i].id == id) {
            return static_cast<uint16>(i);
        }
    }

    return NoIndex;
}

Result<void> UeParityScene::Draw() noexcept {
    // 창 호스트와 같은 방법이다(UiWindowSet — 47.3절): 루트 크기는 창 크기 ÷ 앱 배율, 루트 변환과
    // prepass 배율은 dpi × 앱 배율이다.
    const float scale = dpi_ * scene_.appScale;
    AffineTransform2D transform;
    transform.m00 = scale;
    transform.m11 = scale;
    const Vec2 size{scene_.windowX / scene_.appScale, scene_.windowY / scene_.appScale};
    auto updated = app_.UpdatePaintCache(Geometry::Root(size, transform), scale);
    if (!updated) {
        return Result<void>::Failure(updated.Error());
    }

    return Result<void>::Success();
}

Result<void> UeParityScene::DrawUntilStable() noexcept {
    // UE 덤프와 같이 배치 걸음 결과가 두 번 연달아 같을 때까지 그린다(47.3절).
    for (usize count = 0; count < ue_parity_scene_file::MaxDraws; ++count) {
        if (auto drawn = Draw(); !drawn) {
            return drawn;
        }

        const usize previous = layout_.Size();
        if (auto walked = WalkLayout(); !walked) {
            return walked;
        }

        if (count > 0 && layout_.Size() == 2 * previous) {
            bool isSame = true;
            for (usize i = 0; i < previous && isSame; ++i) {
                const LayoutLine& a = layout_[i];
                const LayoutLine& b = layout_[previous + i];
                isSame = a.node == b.node && a.x == b.x && a.y == b.y && a.w == b.w && a.h == b.h &&
                         a.scale == b.scale;
            }

            if (isSame) {
                // 줄이기는 실패하지 않는다.
                return layout_.TryResize(previous);
            }
        }

        // 앞 걸음을 지우고 이번 걸음만 남긴다.
        if (auto removed = layout_.TryRemoveAt(0, previous); !removed) {
            return removed;
        }
    }

    Log::Error(ue_parity_scene_file::LogUeParityScene,
               "Scene {Scene}: layout did not settle after {Count} draws", scene_.id,
               ue_parity_scene_file::MaxDraws);
    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

Result<void> UeParityScene::RunStep(const StepDesc& step) noexcept {
    // 장면 좌표는 논리 단위다. dpi를 곱해 창 물리 픽셀로 넘긴다(47.3절).
    PointerEvent event{PointerEventType::Move, {step.x * dpi_, step.y * dpi_}};
    event.pointerId = ue_parity_scene_file::ParityPointerId;
    event.userId = step.user;
    event.button = ue_parity_scene_file::ToMouseButton(step.button);
    switch (step.kind) {
    case StepKind::Down:
        event.type = PointerEventType::Down;
        // Rocks Menu 마디는 누르면 여닫는 단추라 UE SMenuAnchor와 누름 동작이 다르다. anchor 누름
        // 장면은 거부한다(차이가 동작 차이로 잘못 고정되지 않게 — 47.3.4절).
        if (const Element* hit = app_.HitTest(event.position)) {
            for (usize i = 0; i < elements_.Size(); ++i) {
                if (scene_.nodes[i].type == NodeType::Menu && hit->IsWithin(*elements_[i])) {
                    Log::Error(ue_parity_scene_file::LogUeParityScene,
                               "Scene {Scene} step {Step}: presses inside menu anchor {Node}; "
                               "scenes must not press a Menu node (47.3.4)",
                               scene_.id, step.id, scene_.nodes[i].id);
                    return Result<void>::Failure(ErrorCode::InvalidArgument);
                }
            }
        }

        break;
    case StepKind::Up:
        event.type = PointerEventType::Up;
        break;
    case StepKind::Move:
        break;
    case StepKind::Focus: {
        // 받을 수 없는 대상(InvalidArgument)은 거절이라는 관찰값이다. 상태 줄이 초점이 그대로인
        // 것을 기록해 UE(SetUserFocus는 반환값을 보지 않는다)와 비교한다. 다른 오류는 실패다.
        auto focused = app_.SetFocus(step.user, elements_[step.node], FocusCause::Direct);
        if (!focused && focused.Error() != ErrorCode::InvalidArgument) {
            return focused;
        }

        return Result<void>::Success();
    }
    case StepKind::SetDpi:
        // Rocks는 루트 배율만 바꾼다(47.3절 — 창 물리 크기는 호스트 몫).
        dpi_ = step.dpi;
        return Result<void>::Success();
    case StepKind::KeyDown:
    case StepKind::KeyUp:
        return RouteKey(step);
    case StepKind::Preprocessor:
        return AddPreprocessor(step);
    case StepKind::SetVisibility:
        // 커서를 옮기지 않는다 — hover는 다음 frame 단계의 합성 이동까지 그대로다(47.3절).
        elements_[step.node]->SetVisibility(ue_parity_scene_file::ToVisibility(step.visibility));
        return Result<void>::Success();
    case StepKind::SetEnabled:
        elements_[step.node]->SetEnabled(step.enabled);
        return Result<void>::Success();
    case StepKind::OpenMenu: {
        // UE SetIsOpen(true, focus, user)다(47.3.4절). 초점을 넣으면 SetDirectly(Direct)다.
        auto& anchor = StaticElementCast<MenuAnchor>(*elements_[step.node]);
        auto opened =
            step.focus ? anchor.OpenFocused(step.user, FocusCause::Direct) : anchor.Open();
        if (!opened) {
            Log::Error(ue_parity_scene_file::LogUeParityScene,
                       "Scene {Scene} step {Step}: the menu did not open ({Error})", scene_.id,
                       step.id, ErrorCodeName(opened.Error()));
            return opened;
        }

        return Result<void>::Success();
    }
    case StepKind::Frame: {
        // 앞 단계 뒤 그리기가 hit grid를 고쳤다. UE 덤프는 사용자마다 마지막 이동 자리로 합성
        // 이동을 보낸다(47.3.3절, 20.14절).
        auto synthesized = app_.SynthesizePointerMoves();
        if (!synthesized) {
            return Result<void>::Failure(synthesized.Error());
        }

        return Result<void>::Success();
    }
    }

    auto routed = app_.RoutePointer(event);
    if (!routed) {
        return Result<void>::Failure(routed.Error());
    }

    return Result<void>::Success();
}

Result<void> UeParityScene::RouteKey(const StepDesc& step) noexcept {
    const input::Key key = ue_parity_scene_file::ToParityKey(step.key);
    if (key == input::Key::None) {
        Log::Error(ue_parity_scene_file::LogUeParityScene,
                   "Scene {Scene} step {Step}: UE key {Key} has no Rocks key of the same name",
                   scene_.id, step.id, step.key);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    input::InputEvent event;
    event.type = step.kind == StepKind::KeyDown ? input::InputEventType::KeyDown
                                                : input::InputEventType::KeyUp;
    event.key = key;
    event.userId = step.user;
    auto routed = app_.RouteKey(step.user, event);
    if (!routed) {
        return Result<void>::Failure(routed.Error());
    }

    return Result<void>::Success();
}

Result<void> UeParityScene::AddPreprocessor(const StepDesc& step) noexcept {
    // 장면이 끝나면 Application과 함께 사라진다(UE 덤프는 정리 사건 전에 뗀다 — 47.3절).
    const uint32 handles = step.handles;
    auto added = app_.AddInputPreprocessor(Application::InputPreprocessor::CreateLambda(
        [this, handles](const InputPreview& input) noexcept {
            ParityEvent event = ParityEvent::PointerMove;
            if (!ue_parity_scene_file::ToPreprocessorEvent(input, event)) {
                return false;
            }

            const bool isHandled = (handles & EventBit(event)) != 0;
            recorder_.Add(PreprocessorIndex, event, ParityPhase::Preview,
                          isHandled ? ParityResult::Handled : ParityResult::Unhandled);
            return isHandled;
        }));
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    return Result<void>::Success();
}

Result<void> UeParityScene::RecordState() noexcept {
    // 열린 Menu 마디는 장면에 하나까지다(47.3절 — 둘이면 장면 실패).
    uint16 menu = NoIndex;
    for (usize i = 0; i < elements_.Size(); ++i) {
        if (scene_.nodes[i].type != NodeType::Menu ||
            !StaticElementCast<MenuAnchor>(*elements_[i]).IsOpen()) {
            continue;
        }

        if (menu != NoIndex) {
            Log::Error(ue_parity_scene_file::LogUeParityScene,
                       "Scene {Scene}: menus {First} and {Second} are open at once", scene_.id,
                       scene_.nodes[menu].id, scene_.nodes[i].id);
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        menu = static_cast<uint16>(i);
    }

    if (auto pushed = menus_.TryPushBack(menu); !pushed) {
        return pushed;
    }

    for (uint8 user = 0; user < scene_.users; ++user) {
        uint16 capture = NoIndex;
        for (usize i = 0; i < elements_.Size() && capture == NoIndex; ++i) {
            if (app_.HasMouseCapture(*elements_[i], user, ue_parity_scene_file::ParityPointerId)) {
                capture = static_cast<uint16>(i);
            }
        }

        const SharedPtr<Element> focused = app_.GetFocus(user);
        // 창 초점은 UE의 SWindow 초점이다(20.7절 — 원인은 누름).
        const uint16 node = app_.HasWindowFocus(user) ? WindowIndex : IndexOf(focused.Get());
        const ParityFocusCause cause =
            node == NoIndex ? ParityFocusCause::None
                            : ue_parity_scene_file::ToParityCause(app_.GetFocusCause(user));
        if (auto pushed = users_.TryPushBack({user, capture, node, cause}); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> UeParityScene::WalkLayout() noexcept {
    // 마디는 앞 순회 순서라 부모가 먼저 온다. 자기나 조상이 접힌 마디는 줄이 없다(47.3절 —
    // 접힌 자식은 배치되지 않아 기하가 낡은 값이다).
    Array<uint8> absent(allocator_);
    if (auto sized = absent.TryResize(elements_.Size()); !sized) {
        return sized;
    }

    for (usize i = 0; i < elements_.Size(); ++i) {
        const NodeDesc& node = scene_.nodes[i];
        // 메뉴 내용(Menu 둘째 자식)과 그 자손도 줄이 없다(팝업 자리는 UV1 밖 — 47.3.4절).
        absent[i] = elements_[i]->GetVisibility() == Visibility::Collapsed ||
                    IsMenuContent(static_cast<uint16>(i)) ||
                    (node.parent != NoIndex && absent[node.parent] != 0);
        if (absent[i] != 0) {
            continue;
        }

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
    if (auto built = Build(); !built) {
        return built;
    }

    if (auto drawn = DrawUntilStable(); !drawn) {
        return drawn;
    }

    // 창 준비 사건은 기록하지 않는다(47.3절).
    recorder_.Begin();
    for (usize i = 0; i < scene_.steps.Size(); ++i) {
        recorder_.SetStep(static_cast<uint16>(i));
        layout_.Clear();
        if (auto ran = RunStep(scene_.steps[i]); !ran) {
            recorder_.End();
            return ran;
        }

        if (auto drawn = DrawUntilStable(); !drawn) {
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

    // 마지막 그리기의 걸음이 layout_에 남아 있다.
    return Result<void>::Success();
}

} // namespace rocks::ui::ue_parity
