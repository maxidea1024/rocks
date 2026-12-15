#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiWidget/Controls/ProgressBarWidget.generated.h>
#include <UiWidget/Core/UserWidget.generated.h>
#include <UiWidget/Core/Widget.generated.h>
#include <UiWidget/Core/WidgetClipping.generated.h>
#include <UiWidget/Core/WidgetTree.generated.h>

// Widget 자르기 방식은 UE EWidgetClipping 5종이고 Element 층 ElementClipping으로 그대로 넘어간다
// (Docs/Design/UiToolkit 46.2절, 48.2.1절 UC1b).
//   - 반사 enum의 열거자 이름·값이 UE와 같다.
//   - SetClipping은 만들기 전 값으로 남았다가 Element를 만들 때 넘어가고, 만든 뒤에는 바로
//     넘어간다. SetClipToBounds는 줄임 setter다.

namespace rocks::ui {

namespace widget_clipping_tests_file {

TEST(UiWidget_ClippingReflectsTheFiveUeModes) {
    struct Expected {
        StringView name;
        WidgetClipping value;
    };
    const Expected expected[] = {
        {"Inherit", WidgetClipping::Inherit},
        {"ClipToBounds", WidgetClipping::ClipToBounds},
        {"ClipToBoundsWithoutIntersecting", WidgetClipping::ClipToBoundsWithoutIntersecting},
        {"ClipToBoundsAlways", WidgetClipping::ClipToBoundsAlways},
        {"OnDemand", WidgetClipping::OnDemand},
    };
    const EnumSchema& schema = GeneratedType<WidgetClipping>::Schema();
    REQUIRE(schema.values.Size() == sizeof(expected) / sizeof(expected[0]));
    for (usize i = 0; i < schema.values.Size(); ++i) {
        const EnumeratorSchema& item = schema.values[i];
        CHECK(StringView(item.name.Data(), item.name.Size()) == expected[i].name);
        CHECK(item.value == static_cast<int64>(expected[i].value));
        CHECK(ToElement(expected[i].value) ==
              static_cast<ElementClipping>(static_cast<uint8>(expected[i].value)));
    }
}

TEST(UiWidget_ClippingReachesTheElement) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration registration(types, allocator);
    REQUIRE(RegisterWidgetTypes(registration));
    ObjectRegistry objects(allocator, types, {0x554957, 91});
    auto access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    auto owner = objects.NewObject<UserWidget>(access, GeneratedType<UserWidget>::Id());
    REQUIRE(owner);
    auto borrow = objects.ResolveForWrite<UserWidget>(access, owner.Value().Handle());
    REQUIRE(borrow);
    auto& screen = *borrow.Value().Get().Value();
    REQUIRE(screen.Initialize(objects));
    auto tree = objects.ResolveForWrite<WidgetTree>(access, screen.Tree());
    REQUIRE(tree);
    auto leaf = tree.Value().Get().Value()->ConstructWidget(
        objects, GeneratedType<ProgressBarWidget>::Id(), "Progress");
    REQUIRE(leaf);
    auto widget = objects.ResolveForWrite<Widget>(access, leaf.Value().Handle());
    REQUIRE(widget);
    Widget& progress = *widget.Value().Get().Value();

    // 만들기 전: OnDemand는 배치가 없어 자르지 않는 것으로 본다.
    progress.SetClipping(WidgetClipping::OnDemand);
    CHECK(progress.GetClipping() == WidgetClipping::OnDemand);
    CHECK(!progress.ClipsToBounds());
    progress.SetClipping(WidgetClipping::ClipToBoundsWithoutIntersecting);
    CHECK(progress.ClipsToBounds());

    auto built = progress.TakeElement(objects);
    REQUIRE(built);
    Element& element = *built.Value();
    CHECK(element.GetClipping() == ElementClipping::ClipToBoundsWithoutIntersecting);

    // 만든 뒤에는 바로 넘어간다.
    progress.SetClipping(WidgetClipping::ClipToBoundsAlways);
    CHECK(element.GetClipping() == ElementClipping::ClipToBoundsAlways);
    progress.SetClipToBounds(false);
    CHECK(progress.GetClipping() == WidgetClipping::Inherit);
    CHECK(element.GetClipping() == ElementClipping::Inherit);
    CHECK(!progress.ClipsToBounds());
    progress.SetClipToBounds(true);
    CHECK(element.GetClipping() == ElementClipping::ClipToBounds);
    CHECK(progress.ClipsToBounds());
}

} // namespace widget_clipping_tests_file

} // namespace rocks::ui
