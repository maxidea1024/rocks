#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiFramework/Application/Application.h>
#include <UiScreens/HardwareVisibilityWidget.generated.h>
#include <UiScreens/Screen.generated.h>
#include <UiWidget/Controls/ButtonWidget.generated.h>
#include <UiWidget/Core/WidgetTree.generated.h>
#include <UiWidget/Layout/OverlayWidget.generated.h>

namespace rocks::ui {

namespace {

// 시험 화면 크기와 누르는 점이다.
constexpr Vec2 HintScreenSize{80, 40};
constexpr Vec2 HintPressPoint{40, 20};

bool PressHint(Application& app) noexcept {
    return app.UpdatePaintCache(Geometry::Root(HintScreenSize, {}), 1) &&
           app.RoutePointer({PointerEventType::Down, HintPressPoint, 0}) &&
           app.RoutePointer({PointerEventType::Up, HintPressPoint, 0});
}

} // namespace

// 46.2절 2항: 장치 힌트 틀은 보일 때 자기 visibility(기본 SelfHitTestInvisible — UE
// CommonHardwareVisibilityBorder VisibleType)를 써서 아래 클릭을 막지 않는다. SetVisibility는 장치
// 판정을 거쳐 들어가고, 장치가 바뀌면 hiddenMode로 숨는다.
TEST(UiScreens_HardwareVisibilityShowsWithItsOwnVisibility) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration modules(types, allocator);
    REQUIRE(RegisterScreenTypes(modules));
    ObjectRegistry objects(allocator, types, {0x485648, 1});
    const auto access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    auto treeRoot = objects.NewObject<WidgetTree>(access, GeneratedType<WidgetTree>::Id());
    REQUIRE(treeRoot);
    RootRef<Widget> keep[3];
    {
        auto tree = objects.ResolveForWrite<WidgetTree>(access, treeRoot.Value().Handle());
        REQUIRE(tree);
        auto root = tree.Value().Get().Value()->ConstructWidget(
            objects, GeneratedType<OverlayWidget>::Id(), "Root");
        auto button = tree.Value().Get().Value()->ConstructWidget(
            objects, GeneratedType<ButtonWidget>::Id(), "Button");
        auto hint = tree.Value().Get().Value()->ConstructWidget(
            objects, GeneratedType<HardwareVisibilityWidget>::Id(), "Hint");
        REQUIRE(root && button && hint);
        keep[0] = Move(root.Value());
        keep[1] = Move(button.Value());
        keep[2] = Move(hint.Value());
    }

    const ObjectHandle rootId = keep[0].Handle(), buttonId = keep[1].Handle(),
                       hintId = keep[2].Handle();
    auto state = SharedPtr<ScreenDeviceState>::TryMake(allocator, allocator,
                                                       ScreenInputDevice::KeyboardMouse);
    REQUIRE(state);
    uint32 clicks = 0;
    {
        auto button = objects.ResolveForWrite<ButtonWidget>(access, buttonId);
        REQUIRE(button);
        REQUIRE(button.Value().Get().Value()->OnClicked().TryAddLambda(
            [&clicks]() noexcept { ++clicks; }));
    }

    {
        auto hint = objects.ResolveForWrite<HardwareVisibilityWidget>(access, hintId);
        REQUIRE(hint);
        CHECK(hint.Value().Get().Value()->GetVisibility() == Visibility::SelfHitTestInvisible);
        REQUIRE(hint.Value().Get().Value()->SetDeviceMask(
            static_cast<uint8>(WidgetInputDeviceMask::KeyboardMouse)));
        REQUIRE(hint.Value().Get().Value()->SetDeviceState(state.Value()));
    }

    SharedPtr<Element> live;
    {
        auto root = objects.ResolveForWrite<OverlayWidget>(access, rootId);
        REQUIRE(root);
        REQUIRE(root.Value().Get().Value()->AddAlignedChild(objects, buttonId, {}));
        REQUIRE(root.Value().Get().Value()->AddAlignedChild(objects, hintId, {}));
        auto taken = root.Value().Get().Value()->TakeElement(objects);
        REQUIRE(taken);
        live = taken.Value();
    }

    Element* hintView = live->ChildAt(1);
    REQUIRE(hintView);
    CHECK(hintView->GetVisibility() == Visibility::SelfHitTestInvisible);
    Application app(allocator);
    app.SetRoot(live);
    REQUIRE(PressHint(app));
    CHECK(clicks == 1);

    // Visible로 바꾸면 힌트 틀이 클릭을 받는다(장치가 맞으므로 저장 값이 그대로 들어간다).
    {
        auto hint = objects.ResolveForWrite<HardwareVisibilityWidget>(access, hintId);
        REQUIRE(hint);
        REQUIRE(hint.Value().Get().Value()->SetVisibility(Visibility::Visible));
    }

    CHECK(hintView->GetVisibility() == Visibility::Visible);
    REQUIRE(PressHint(app));
    CHECK(clicks == 1);
    // 장치가 바뀌면 숨고(기본 Collapsed) 버튼이 다시 눌린다. 돌아오면 바뀐 저장 값으로 보인다.
    state.Value()->SetDevice(ScreenInputDevice::Gamepad);
    CHECK(hintView->GetVisibility() == Visibility::Collapsed);
    REQUIRE(PressHint(app));
    CHECK(clicks == 2);
    state.Value()->SetDevice(ScreenInputDevice::KeyboardMouse);
    CHECK(hintView->GetVisibility() == Visibility::Visible);
    // 장치가 맞지 않을 때 SetVisibility를 불러도 숨은 채로 남는다.
    state.Value()->SetDevice(ScreenInputDevice::Touch);
    {
        auto hint = objects.ResolveForWrite<HardwareVisibilityWidget>(access, hintId);
        REQUIRE(hint);
        REQUIRE(hint.Value().Get().Value()->SetVisibility(Visibility::SelfHitTestInvisible));
    }

    CHECK(hintView->GetVisibility() == Visibility::Collapsed);
    state.Value()->SetDevice(ScreenInputDevice::KeyboardMouse);
    CHECK(hintView->GetVisibility() == Visibility::SelfHitTestInvisible);
    app.SetRoot({});
    auto root = objects.ResolveForWrite<OverlayWidget>(access, rootId);
    REQUIRE(root);
    root.Value().Get().Value()->ReleaseElements();
}

} // namespace rocks::ui
