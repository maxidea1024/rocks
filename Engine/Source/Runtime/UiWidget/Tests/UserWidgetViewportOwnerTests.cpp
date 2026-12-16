#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiWidget/Core/WidgetPool.h>

#include <UiWidget/Core/UserWidget.generated.h>
#include <UiWidget/Core/Widget.generated.h>
#include <UiWidget/Core/WidgetTree.generated.h>
#include <UiWidget/Layout/OverlayWidget.generated.h>

namespace rocks::ui {

namespace {

// 떨어짐 통지를 기록한다. readd가 있으면 첫 통지 안에서 그 화면을 소유자 없이 다시 붙인다.
class RecordingViewportOwner final : public ViewportWidgetOwner {
public:
    void OnViewportWidgetRemoved(ObjectHandle widget) noexcept override {
        ++count;
        last = widget;
        if (readd && count == 1) {
            readdResult = static_cast<bool>(readd->AddToViewport(*objects, layer, 0));
        }
    }

    int32 count = 0;
    ObjectHandle last{};
    UserWidget* readd = nullptr;
    ObjectRegistry* objects = nullptr;
    SharedPtr<AnchorCanvas> layer;
    bool readdResult = false;
};

} // namespace

TEST(UiWidget_ViewportOwnerNotifiedOnceOnEveryDetachPath) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration registration(types, allocator);
    REQUIRE(RegisterWidgetTypes(registration));
    ObjectRegistry objects(allocator, types, {0x554957, 201});
    const auto access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    auto created = objects.NewObject<UserWidget>(access, GeneratedType<UserWidget>::Id());
    REQUIRE(created);
    auto borrow = objects.ResolveForWrite<UserWidget>(access, created.Value().Handle());
    REQUIRE(borrow);
    auto& screen = *borrow.Value().Get().Value();
    REQUIRE(screen.Initialize(objects));
    auto layer = SharedPtr<AnchorCanvas>::TryMake(allocator, allocator);
    REQUIRE(layer);
    RecordingViewportOwner owner;

    // RemoveFromParent 길: 한 번 통지, 소유자 포인터가 지워진다. 다시 떼도 통지가 없다.
    REQUIRE(screen.AddToViewport(objects, layer.Value(), 0, &owner));
    CHECK(screen.ViewportOwner() == &owner);
    REQUIRE(screen.RemoveFromParent(objects));
    CHECK(owner.count == 1 && owner.last == screen.Handle());
    CHECK(screen.ViewportOwner() == nullptr && !screen.IsInViewport());
    REQUIRE(screen.RemoveFromParent(objects));
    CHECK(owner.count == 1);

    // ReleaseElements 길도 한 번이다.
    REQUIRE(screen.AddToViewport(objects, layer.Value(), 0, &owner));
    screen.ReleaseElements();
    CHECK(owner.count == 2 && layer.Value()->ChildCount() == 0);
    screen.ReleaseElements();
    CHECK(owner.count == 2);

    // 소유자 없이 붙이면 통지가 없다.
    REQUIRE(screen.AddToViewport(objects, layer.Value()));
    CHECK(screen.ViewportOwner() == nullptr);
    REQUIRE(screen.RemoveFromParent(objects));
    CHECK(owner.count == 2);

    // 이미 붙은 Widget은 다른 소유자로 다시 붙일 수 없고 소유자도 바뀌지 않는다.
    RecordingViewportOwner other;
    REQUIRE(screen.AddToViewport(objects, layer.Value(), 0, &owner));
    CHECK(!screen.AddToViewport(objects, layer.Value(), 0, &other));
    CHECK(screen.ViewportOwner() == &owner);
    REQUIRE(screen.RemoveFromParent(objects));
    CHECK(owner.count == 3 && other.count == 0);
}

TEST(UiWidget_ViewportOwnerMayReattachInsideNotification) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration registration(types, allocator);
    REQUIRE(RegisterWidgetTypes(registration));
    ObjectRegistry objects(allocator, types, {0x554957, 202});
    const auto access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    auto created = objects.NewObject<UserWidget>(access, GeneratedType<UserWidget>::Id());
    REQUIRE(created);
    auto borrow = objects.ResolveForWrite<UserWidget>(access, created.Value().Handle());
    REQUIRE(borrow);
    auto& screen = *borrow.Value().Get().Value();
    REQUIRE(screen.Initialize(objects));
    auto layer = SharedPtr<AnchorCanvas>::TryMake(allocator, allocator);
    REQUIRE(layer);
    RecordingViewportOwner owner;
    owner.readd = &screen;
    owner.objects = &objects;
    owner.layer = layer.Value();

    // 통지는 Element를 놓은 뒤라 통지 안에서 다시 붙이면 새 Element로 붙는다.
    REQUIRE(screen.AddToViewport(objects, layer.Value(), 0, &owner));
    REQUIRE(screen.RemoveFromParent(objects));
    CHECK(owner.count == 1 && owner.readdResult);
    CHECK(screen.IsInViewport() && layer.Value()->ChildCount() == 1);
    CHECK(screen.ViewportOwner() == nullptr);
    REQUIRE(screen.RemoveFromParent(objects));
    CHECK(owner.count == 1 && layer.Value()->ChildCount() == 0);
}

TEST(UiWidget_ViewportOwnerPlayerPropagatesToNestedScreens) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration registration(types, allocator);
    REQUIRE(RegisterWidgetTypes(registration));
    ObjectRegistry objects(allocator, types, {0x554957, 203});
    const auto access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    // LocalPlayer 대신 아무 객체 handle을 쓴다(UiWidget은 handle만 든다).
    auto playerObject =
        objects.NewObject<OverlayWidget>(access, GeneratedType<OverlayWidget>::Id());
    auto otherObject = objects.NewObject<OverlayWidget>(access, GeneratedType<OverlayWidget>::Id());
    REQUIRE(playerObject && otherObject);
    const auto player = playerObject.Value().Handle();
    const auto other = otherObject.Value().Handle();

    auto created = objects.NewObject<UserWidget>(access, GeneratedType<UserWidget>::Id());
    REQUIRE(created);
    auto borrow = objects.ResolveForWrite<UserWidget>(access, created.Value().Handle());
    REQUIRE(borrow);
    auto& screen = *borrow.Value().Get().Value();
    REQUIRE(screen.Initialize(objects));
    auto tree = objects.ResolveForWrite<WidgetTree>(access, screen.Tree());
    REQUIRE(tree);
    auto& content = *tree.Value().Get().Value();
    auto panel = content.ConstructWidget(objects, GeneratedType<OverlayWidget>::Id(), "Panel");
    auto early = content.ConstructWidget(objects, GeneratedType<UserWidget>::Id(), "Early");
    REQUIRE(panel && early && content.SetRoot(objects, panel.Value().Handle()));
    auto overlay = objects.ResolveForWrite<OverlayWidget>(access, panel.Value().Handle());
    REQUIRE(overlay);
    REQUIRE(overlay.Value().Get().Value()->AddChild(objects, early.Value().Handle()));

    // 설정은 트리 안 하위 화면을 덮어쓴다.
    REQUIRE(screen.SetOwningPlayer(objects, player));
    auto earlyScreen = objects.Resolve<UserWidget>(access, early.Value().Handle());
    REQUIRE(earlyScreen);
    CHECK(screen.OwningPlayer() == player);
    CHECK(earlyScreen.Value().Get().Value()->OwningPlayer() == player);

    auto layer = SharedPtr<AnchorCanvas>::TryMake(allocator, allocator);
    REQUIRE(layer);
    REQUIRE(screen.AddToViewport(objects, layer.Value()));

    // 부모를 다시 만들지 않고 붙인 하위 화면은 자기 Element를 만들 때 조상 값을 받는다.
    auto late = content.ConstructWidget(objects, GeneratedType<UserWidget>::Id(), "Late");
    REQUIRE(late);
    auto lateScreen = objects.ResolveForWrite<UserWidget>(access, late.Value().Handle());
    REQUIRE(lateScreen);
    CHECK(lateScreen.Value().Get().Value()->OwningPlayer().IsNull());
    REQUIRE(overlay.Value().Get().Value()->AddChild(objects, late.Value().Handle()));
    REQUIRE(lateScreen.Value().Get().Value()->TakeElement(objects));
    CHECK(lateScreen.Value().Get().Value()->OwningPlayer() == player);

    // 값이 이미 있는 하위는 받지 않는다(덮어쓰기는 SetOwningPlayer만 한다).
    auto own = content.ConstructWidget(objects, GeneratedType<UserWidget>::Id(), "Own");
    REQUIRE(own);
    auto ownScreen = objects.ResolveForWrite<UserWidget>(access, own.Value().Handle());
    REQUIRE(ownScreen);
    REQUIRE(ownScreen.Value().Get().Value()->SetOwningPlayer(objects, other));
    REQUIRE(overlay.Value().Get().Value()->AddChild(objects, own.Value().Handle()));
    REQUIRE(ownScreen.Value().Get().Value()->TakeElement(objects));
    CHECK(ownScreen.Value().Get().Value()->OwningPlayer() == other);

    // outer 없이 만든 Widget은 패널에 붙지 않는다(패널 자식은 모두 같은 WidgetTree가 outer). 그래서
    // 조상 찾기는 outer 사슬만 본다(51.5절 — UE NewObject 뒤 AddChild와 다른 점).
    auto strayObject = objects.NewObject<UserWidget>(access, GeneratedType<UserWidget>::Id());
    REQUIRE(strayObject);
    auto strayAdded =
        overlay.Value().Get().Value()->AddChild(objects, strayObject.Value().Handle());
    REQUIRE(!strayAdded);
    CHECK(strayAdded.Error() == ErrorCode::WrongContext);

    REQUIRE(screen.RemoveFromParent(objects));
}

// 떼기가 실패한 Widget을 소유자가 표에서 버릴 때 ForgetViewportOwner는 그 소유자일 때만 포인터를
// 지우고, 그 뒤 떼어도 통지가 없다.
TEST(UiWidget_ViewportOwnerForgetClearsOnlyMatchingOwner) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration registration(types, allocator);
    REQUIRE(RegisterWidgetTypes(registration));
    ObjectRegistry objects(allocator, types, {0x554957, 205});
    const auto access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    auto created = objects.NewObject<UserWidget>(access, GeneratedType<UserWidget>::Id());
    REQUIRE(created);
    auto borrow = objects.ResolveForWrite<UserWidget>(access, created.Value().Handle());
    REQUIRE(borrow);
    auto& screen = *borrow.Value().Get().Value();
    REQUIRE(screen.Initialize(objects));
    auto layer = SharedPtr<AnchorCanvas>::TryMake(allocator, allocator);
    REQUIRE(layer);
    RecordingViewportOwner owner;
    RecordingViewportOwner stranger;

    REQUIRE(screen.AddToViewport(objects, layer.Value(), 0, &owner));
    screen.ForgetViewportOwner(&stranger);
    CHECK(screen.ViewportOwner() == &owner);
    screen.ForgetViewportOwner(nullptr);
    CHECK(screen.ViewportOwner() == &owner);
    screen.ForgetViewportOwner(&owner);
    CHECK(screen.ViewportOwner() == nullptr);
    REQUIRE(screen.RemoveFromParent(objects));
    CHECK(owner.count == 0 && stranger.count == 0);
}

TEST(UiWidget_ViewportOwnerPoolEntriesTakeOwningWidgetPlayer) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration registration(types, allocator);
    REQUIRE(RegisterWidgetTypes(registration));
    ObjectRegistry objects(allocator, types, {0x554957, 204});
    const auto access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    auto playerObject =
        objects.NewObject<OverlayWidget>(access, GeneratedType<OverlayWidget>::Id());
    REQUIRE(playerObject);
    const auto player = playerObject.Value().Handle();
    auto created = objects.NewObject<UserWidget>(access, GeneratedType<UserWidget>::Id());
    REQUIRE(created);
    auto borrow = objects.ResolveForWrite<UserWidget>(access, created.Value().Handle());
    REQUIRE(borrow);
    REQUIRE(borrow.Value().Get().Value()->Initialize(objects));
    REQUIRE(borrow.Value().Get().Value()->SetOwningPlayer(objects, player));

    WidgetPool owned(objects, GeneratedType<UserWidget>::Id(), created.Value().Handle());
    WidgetPool loose(objects, GeneratedType<UserWidget>::Id());
    auto entry = owned.Acquire();
    auto stray = loose.Acquire();
    REQUIRE(entry && stray);
    auto entryScreen = objects.Resolve<UserWidget>(access, entry.Value().widget);
    auto strayScreen = objects.Resolve<UserWidget>(access, stray.Value().widget);
    REQUIRE(entryScreen && strayScreen);
    CHECK(entryScreen.Value().Get().Value()->OwningPlayer() == player);
    CHECK(strayScreen.Value().Get().Value()->OwningPlayer().IsNull());
    REQUIRE(owned.Reset());
    REQUIRE(loose.Reset());
}

} // namespace rocks::ui
