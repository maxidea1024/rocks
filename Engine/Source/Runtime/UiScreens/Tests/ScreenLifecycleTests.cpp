#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/NativeClass.h>
#include <TestSupport/Test.h>
#include <UiFramework/Text/TextShaper.h>
#include <UiScreens/Screen.generated.h>
#include <UiScreens/ScreenContainer.h>
#include <UiScreens/ScreenStackWidget.generated.h>
#include <UiWidget/Core/UserWidget.generated.h>
#include <UiWidget/Core/WidgetTree.generated.h>

// 화면 컨테이너 소멸 시험이다(Docs/Design/UiToolkit 21.4절 — UV7): 컨테이너가 버려지면 소멸자
// 안에서는 활성 화면의 OnDeactivated·OnDestruct가 돌지 않고, 다음 프레임에 그 순서로(UE는 비활성화
// 뒤 NativeDestruct) 한 번씩 돈다.

namespace rocks::ui {

namespace {

class LifecycleScreen final : public Screen {
    ROCKS_NATIVE_TYPE(LifecycleScreen, rocks::ui::Screen, 0xa43b4ab01e5b4e27ull,
                      0xab8fd0e49b29dee9ull)

public:
    explicit LifecycleScreen(Allocator& allocator) noexcept : Screen(allocator) {
    }

    void OnActivated() noexcept override {
        ++activations;
    }

    void OnDeactivated() noexcept override {
        ++deactivations;
        deactivatedBeforeDestruct = destructs == 0;
    }

    void OnDestruct() noexcept override {
        ++destructs;
    }

    uint32 activations = 0;
    uint32 deactivations = 0;
    uint32 destructs = 0;
    bool deactivatedBeforeDestruct = false;
};

// 찾기만 시험하므로 글자를 만들지 않는 글꼴 서비스다.
class LifecycleTextShaper final : public TextShaper {
public:
    Result<void> Shape(TextLabel&, const Text&, float) noexcept override {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }
};

// 루트가 화면 스택인 HUD를 만들어 hud에 두고 스택 Widget의 handle을 돌려준다.
Result<ObjectHandle> MakeLifecycleHud(ObjectRegistry& objects, const SharedPtr<TextShaper>& shaper,
                                      RootRef<UserWidget>& hud) noexcept {
    using Made = Result<ObjectHandle>;
    const auto access = objects.OwnerAccess();
    auto made = objects.NewObject<UserWidget>(access, GeneratedType<UserWidget>::Id());
    if (!made) {
        return Made::Failure(made.Error());
    }

    hud = Move(made.Value());
    auto widget = objects.ResolveForWrite<UserWidget>(access, hud.Handle());
    if (!widget) {
        return Made::Failure(widget.Error());
    }

    if (auto ready = widget.Value().Get().Value()->Initialize(objects); !ready) {
        return Made::Failure(ready.Error());
    }

    auto tree = objects.ResolveForWrite<WidgetTree>(access, widget.Value().Get().Value()->Tree());
    if (!tree) {
        return Made::Failure(tree.Error());
    }

    WidgetTree& widgets = *tree.Value().Get().Value();
    widgets.SetTextShaper(shaper);
    auto screens =
        widgets.ConstructWidget(objects, GeneratedType<ScreenStackWidget>::Id(), "Screens");
    if (!screens) {
        return Made::Failure(screens.Error());
    }

    const ObjectHandle handle = screens.Value().Handle();
    if (auto rooted = widgets.SetRoot(objects, handle); !rooted) {
        return Made::Failure(rooted.Error());
    }

    auto stack = objects.ResolveForWrite<ScreenStackWidget>(access, handle);
    if (!stack) {
        return Made::Failure(stack.Error());
    }

    if (auto bound = stack.Value().Get().Value()->BindPlayer(0); !bound) {
        return Made::Failure(bound.Error());
    }

    return Made::Success(handle);
}

} // namespace

TEST(UiScreens_DroppedContainerDefersDeactivationAndDestruct) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration modules(types, allocator);
    REQUIRE(RegisterScreenTypes(modules));
    auto token = RegisterNativeClass<LifecycleScreen>(types);
    REQUIRE(token);
    ObjectRegistry objects(allocator, types, {0x534352, 3});
    const auto access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    Application app(allocator);
    auto made = objects.NewObject<LifecycleScreen>(access, ObjectTypeIdOf<LifecycleScreen>());
    REQUIRE(made);
    const ObjectHandle handle = made.Value().Handle();
    const auto find = [&]() noexcept -> const LifecycleScreen* {
        auto screen = objects.Resolve<LifecycleScreen>(access, handle);
        return screen ? screen.Value().Get().Value() : nullptr;
    };
    {
        auto stack = SharedPtr<ScreenStack>::TryMake(allocator, objects, 0u);
        REQUIRE(stack);
        app.SetRoot(stack.Value());
        REQUIRE(stack.Value()->AddScreen(handle));
        REQUIRE(app.PrepareLayout(Geometry::Root({100, 60}, {}), 1));
        REQUIRE(find());
        CHECK(find()->activations == 1);
        app.SetRoot({});
    }

    // 컨테이너가 부서졌다 — 소멸자 안에서는 사용자 hook이 0회다.
    REQUIRE(find());
    CHECK(find()->deactivations == 0 && find()->destructs == 0);
    CHECK(!find()->IsActive());
    CHECK(app.PendingTeardownCount() == 2);
    app.BeginFrame();
    REQUIRE(find());
    CHECK(find()->deactivations == 1 && find()->destructs == 1);
    CHECK(find()->deactivatedBeforeDestruct);
}

TEST(UiScreens_InactivePagesStillGetDeferredDestruct) {
    // 회귀(21.4절 리뷰): 비활성 페이지는 측정되지 않는다. 묶음을 붙을 때 기억하므로 컨테이너를
    // 버려도 다음 프레임에 OnDestruct를 받는다(OnConstruct와 짝).
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration modules(types, allocator);
    REQUIRE(RegisterScreenTypes(modules));
    auto token = RegisterNativeClass<LifecycleScreen>(types);
    REQUIRE(token);
    ObjectRegistry objects(allocator, types, {0x534352, 4});
    const auto access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    Application app(allocator);
    auto first = objects.NewObject<LifecycleScreen>(access, ObjectTypeIdOf<LifecycleScreen>());
    auto second = objects.NewObject<LifecycleScreen>(access, ObjectTypeIdOf<LifecycleScreen>());
    REQUIRE(first && second);
    const ObjectHandle under = first.Value().Handle();
    const ObjectHandle top = second.Value().Handle();
    const auto find = [&](ObjectHandle handle) noexcept -> const LifecycleScreen* {
        auto screen = objects.Resolve<LifecycleScreen>(access, handle);
        return screen ? screen.Value().Get().Value() : nullptr;
    };
    {
        auto stack = SharedPtr<ScreenStack>::TryMake(allocator, objects, 0u);
        REQUIRE(stack);
        app.SetRoot(stack.Value());
        // 같은 프레임에 둘을 넣는다 — 아래 화면은 한 번도 측정되지 않는다.
        REQUIRE(stack.Value()->AddScreen(under));
        REQUIRE(stack.Value()->AddScreen(top));
        REQUIRE(app.PrepareLayout(Geometry::Root({100, 60}, {}), 1));
        REQUIRE(find(under) && find(top));
        CHECK(find(under)->deactivations == 1 && find(top)->activations == 1);
        app.SetRoot({});
    }

    CHECK(find(under)->destructs == 0 && find(top)->destructs == 0);
    app.BeginFrame();
    CHECK(find(under)->destructs == 1);
    CHECK(find(top)->deactivations == 1 && find(top)->destructs == 1);
}

// 클래스로 연 화면은 컨테이너 Widget 아래에 만들어져 바깥 트리의 글꼴 서비스를 찾는다. 그 outer
// 참조가 HUD를 붙잡지 않아, HUD Element를 놓으면 해체 통지 뒤 HUD와 화면이 함께 거두어진다(53장
// 개정 42).
TEST(UiScreens_ClassScreensFindOuterServicesAndReleaseTheirHud) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration modules(types, allocator);
    REQUIRE(RegisterScreenTypes(modules));
    auto token = RegisterNativeClass<LifecycleScreen>(types);
    REQUIRE(token);
    ObjectRegistry objects(allocator, types, {0x534352, 5});
    const auto access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    Application app(allocator);
    ObjectHandle hud;
    ObjectHandle first;
    ObjectHandle second;
    const auto find = [&](ObjectHandle handle) noexcept -> const LifecycleScreen* {
        auto screen = objects.Resolve<LifecycleScreen>(access, handle);
        return screen ? screen.Value().Get().Value() : nullptr;
    };
    {
        auto shaper = SharedPtr<LifecycleTextShaper>::TryMake(allocator);
        REQUIRE(shaper);
        RootRef<UserWidget> made;
        auto screens = MakeLifecycleHud(objects, shaper.Value(), made);
        REQUIRE(screens);
        hud = made.Handle();
        auto borrowed = objects.ResolveForWrite<UserWidget>(access, hud);
        auto stackRef = objects.ResolveForWrite<ScreenStackWidget>(access, screens.Value());
        REQUIRE(borrowed && stackRef);
        UserWidget& widget = *borrowed.Value().Get().Value();
        ScreenStackWidget& stack = *stackRef.Value().Get().Value();
        auto root = widget.TakeElement(objects);
        REQUIRE(root);
        app.SetRoot(root.Value());

        const ClassRef<Screen> type(ObjectTypeIdOf<LifecycleScreen>());
        auto under = stack.PushScreen(type);
        auto top = stack.PushScreen(type);
        REQUIRE(under && top);
        first = under.Value();
        second = top.Value();
        for (const ObjectHandle handle : {first, second}) {
            REQUIRE(find(handle));
            auto inner = objects.Resolve<WidgetTree>(access, find(handle)->Tree());
            REQUIRE(inner);
            CHECK(inner.Value().Get().Value()->FindTextShaper(objects).Get() ==
                  shaper.Value().Get());
        }

        REQUIRE(app.PrepareLayout(Geometry::Root({100, 60}, {}), 1));
    }

    REQUIRE(objects.Collect(access));
    REQUIRE(find(first) && find(second));
    app.SetRoot({});
    // 소멸자 안에서는 사용자 hook이 돌지 않고, 대기열이 화면을 붙잡고 있다.
    REQUIRE(objects.Collect(access));
    REQUIRE(find(first) && find(second));
    CHECK(find(first)->destructs == 0 && find(second)->destructs == 0);
    CHECK(find(second)->deactivations == 0);

    // 대기열을 돌리면 활성 화면은 비활성화 뒤 해체되고, 그 뒤 HUD까지 모두 거두어진다.
    auto held = objects.TryPin<LifecycleScreen>(access, second);
    REQUIRE(held);
    app.BeginFrame();
    REQUIRE(find(second));
    CHECK(find(second)->deactivations == 1 && find(second)->destructs == 1);
    CHECK(find(second)->deactivatedBeforeDestruct);
    held.Value().Reset();
    REQUIRE(objects.Collect(access));
    CHECK(!find(first) && !find(second));
    CHECK(!objects.Resolve<UserWidget>(access, hud));
}

// 화면 스택 Widget을 명시로 놓으면 열린 화면과 닫아서 풀에 남은 화면이 모두 그 자리에서 해체된다.
// 프레임을 더 돌리지 않아도 대기열에 남는 참조가 없어 저장소가 닫힌다(21.4절 — 53장 개정 42).
TEST(UiScreens_ReleasingAContainerWidgetDestructsItsPooledScreensAtOnce) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration modules(types, allocator);
    REQUIRE(RegisterScreenTypes(modules));
    auto token = RegisterNativeClass<LifecycleScreen>(types);
    REQUIRE(token);
    ObjectRegistry objects(allocator, types, {0x534352, 6});
    const auto access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    Application app(allocator);
    {
        auto shaper = SharedPtr<LifecycleTextShaper>::TryMake(allocator);
        REQUIRE(shaper);
        RootRef<UserWidget> hud;
        auto screens = MakeLifecycleHud(objects, shaper.Value(), hud);
        REQUIRE(screens);
        auto widget = objects.ResolveForWrite<UserWidget>(access, hud.Handle());
        auto stackRef = objects.ResolveForWrite<ScreenStackWidget>(access, screens.Value());
        REQUIRE(widget && stackRef);
        ScreenStackWidget& stack = *stackRef.Value().Get().Value();
        auto root = widget.Value().Get().Value()->TakeElement(objects);
        REQUIRE(root);
        app.SetRoot(root.Value());
        const ClassRef<Screen> type(ObjectTypeIdOf<LifecycleScreen>());
        auto open = stack.PushScreen(type);
        auto closed = stack.PushScreen(type);
        REQUIRE(open && closed);
        REQUIRE(app.PrepareLayout(Geometry::Root({100, 60}, {}), 1));
        REQUIRE(stack.RemoveScreen(closed.Value()));
        const auto find = [&](ObjectHandle handle) noexcept -> const LifecycleScreen* {
            auto screen = objects.Resolve<LifecycleScreen>(access, handle);
            return screen ? screen.Value().Get().Value() : nullptr;
        };
        REQUIRE(find(open.Value()) && find(closed.Value()));
        // 닫기만 한 화면은 풀이 다시 쓰려고 남긴다.
        CHECK(find(closed.Value())->destructs == 0);

        stack.ReleaseElements();
        REQUIRE(find(open.Value()) && find(closed.Value()));
        CHECK(find(open.Value())->destructs == 1 && find(closed.Value())->destructs == 1);
        CHECK(find(open.Value())->deactivatedBeforeDestruct);
        CHECK(app.PendingTeardownCount() == 0);

        widget.Value().Get().Value()->ReleaseElements();
        app.SetRoot({});
        CHECK(app.PendingTeardownCount() == 0);
    }

    CHECK(objects.Shutdown(access));
}

// HUD를 명시로 놓아도 안쪽 화면 스택이 같은 길을 탄다: 통지는 그 자리에서 한 번이고 HUD Element가
// 뒤에 부서져도 다시 돌지 않는다.
TEST(UiScreens_ReleasingAHudDestructsItsPooledScreensAtOnce) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration modules(types, allocator);
    REQUIRE(RegisterScreenTypes(modules));
    auto token = RegisterNativeClass<LifecycleScreen>(types);
    REQUIRE(token);
    ObjectRegistry objects(allocator, types, {0x534352, 7});
    const auto access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    Application app(allocator);
    {
        auto shaper = SharedPtr<LifecycleTextShaper>::TryMake(allocator);
        REQUIRE(shaper);
        RootRef<UserWidget> hud;
        auto screens = MakeLifecycleHud(objects, shaper.Value(), hud);
        REQUIRE(screens);
        auto widget = objects.ResolveForWrite<UserWidget>(access, hud.Handle());
        auto stackRef = objects.ResolveForWrite<ScreenStackWidget>(access, screens.Value());
        REQUIRE(widget && stackRef);
        ScreenStackWidget& stack = *stackRef.Value().Get().Value();
        auto root = widget.Value().Get().Value()->TakeElement(objects);
        REQUIRE(root);
        app.SetRoot(root.Value());
        const ClassRef<Screen> type(ObjectTypeIdOf<LifecycleScreen>());
        auto open = stack.PushScreen(type);
        auto closed = stack.PushScreen(type);
        REQUIRE(open && closed);
        REQUIRE(app.PrepareLayout(Geometry::Root({100, 60}, {}), 1));
        REQUIRE(stack.RemoveScreen(closed.Value()));
        const auto find = [&](ObjectHandle handle) noexcept -> const LifecycleScreen* {
            auto screen = objects.Resolve<LifecycleScreen>(access, handle);
            return screen ? screen.Value().Get().Value() : nullptr;
        };

        widget.Value().Get().Value()->ReleaseElements();
        REQUIRE(find(open.Value()) && find(closed.Value()));
        CHECK(find(open.Value())->destructs == 1 && find(closed.Value())->destructs == 1);
        CHECK(find(open.Value())->deactivatedBeforeDestruct);
        CHECK(app.PendingTeardownCount() == 0);

        app.SetRoot({});
        root.Value() = {};
        CHECK(app.PendingTeardownCount() == 0);
        CHECK(find(open.Value())->destructs == 1 && find(closed.Value())->destructs == 1);
    }

    CHECK(objects.Shutdown(access));
}

} // namespace rocks::ui
