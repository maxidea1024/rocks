#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <TestSupport/Test.h>
#include <UiWidget/Controls/ProgressBarWidget.generated.h>
#include <UiWidget/Core/UserWidget.generated.h>
#include <UiWidget/Core/Widget.generated.h>
#include <UiWidget/Core/WidgetPixelSnapping.generated.h>
#include <UiWidget/Core/WidgetTree.generated.h>

// Widget 픽셀 맞춤은 UE EWidgetPixelSnapping 3종이고 UiCore PixelSnapping으로 그대로 넘어간다
// (Docs/Design/UiToolkit 52.2절 7항, 52.3절 PS2).
//   - 반사 enum의 열거자 이름·값이 UE와 같다.
//   - SetPixelSnapping은 만들기 전 값으로 남았다가 Element를 만들 때 넘어가고, 만든 뒤에는 바로
//     넘어간다.
//   - pixelSnapping은 저장·읽기로 왕복한다.

namespace rocks::ui {

namespace widget_pixel_snapping_tests_file {

constexpr uint32 SourceRegistrySeed = 92;
constexpr uint32 TargetRegistrySeed = 93;

TEST(UiWidget_PixelSnappingReflectsTheThreeUeModes) {
    struct Expected {
        StringView name;
        WidgetPixelSnapping value;
    };
    const Expected expected[] = {
        {"Inherit", WidgetPixelSnapping::Inherit},
        {"Disabled", WidgetPixelSnapping::Disabled},
        {"SnapToPixel", WidgetPixelSnapping::SnapToPixel},
    };
    const EnumSchema& schema = GeneratedType<WidgetPixelSnapping>::Schema();
    REQUIRE(schema.values.Size() == sizeof(expected) / sizeof(expected[0]));
    for (usize i = 0; i < schema.values.Size(); ++i) {
        const EnumeratorSchema& item = schema.values[i];
        CHECK(StringView(item.name.Data(), item.name.Size()) == expected[i].name);
        CHECK(item.value == static_cast<int64>(expected[i].value));
        CHECK(ToElement(expected[i].value) ==
              static_cast<PixelSnapping>(static_cast<uint8>(expected[i].value)));
    }
}

TEST(UiWidget_PixelSnappingReachesTheElement) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration registration(types, allocator);
    REQUIRE(RegisterWidgetTypes(registration));
    ObjectRegistry objects(allocator, types, {0x554957, SourceRegistrySeed});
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

    // 기본값은 Inherit이고, 만들기 전 값은 Element를 만들 때 넘어간다.
    CHECK(progress.GetPixelSnapping() == WidgetPixelSnapping::Inherit);
    progress.SetPixelSnapping(WidgetPixelSnapping::Disabled);
    CHECK(progress.GetPixelSnapping() == WidgetPixelSnapping::Disabled);
    auto built = progress.TakeElement(objects);
    REQUIRE(built);
    Element& element = *built.Value();
    CHECK(element.GetPixelSnapping() == PixelSnapping::Disabled);

    // 만든 뒤에는 바로 넘어간다.
    progress.SetPixelSnapping(WidgetPixelSnapping::SnapToPixel);
    CHECK(element.GetPixelSnapping() == PixelSnapping::SnapToPixel);
    progress.SetPixelSnapping(WidgetPixelSnapping::Inherit);
    CHECK(element.GetPixelSnapping() == PixelSnapping::Inherit);
}

TEST(UiWidget_PixelSnappingRoundTrips) {
    SystemAllocator allocator;
    NamePool sourceNames(allocator);
    NamePool targetNames(allocator);
    REQUIRE(sourceNames.Initialize());
    REQUIRE(targetNames.Initialize());
    TypeRegistry types(allocator);
    ModuleRegistration registration(types, allocator);
    REQUIRE(RegisterWidgetTypes(registration));
    RegistryOptions sourceOptions;
    sourceOptions.names = &sourceNames;
    RegistryOptions targetOptions;
    targetOptions.names = &targetNames;
    ObjectRegistry source(allocator, types, {0x554957, SourceRegistrySeed}, sourceOptions);
    ObjectRegistry target(allocator, types, {0x554957, TargetRegistrySeed}, targetOptions);
    Array<uint8> bytes(allocator);
    {
        const auto access = source.OwnerAccess();
        ObjectAccessScope scope(access);
        auto made =
            source.NewObject<ProgressBarWidget>(access, GeneratedType<ProgressBarWidget>::Id());
        REQUIRE(made);
        auto progress = source.ResolveForWrite<Widget>(access, made.Value().Handle());
        REQUIRE(progress);
        progress.Value().Get().Value()->SetPixelSnapping(WidgetPixelSnapping::Disabled);
        auto saved = SaveObjectGraph(allocator, source, access, made.Value().Handle());
        REQUIRE(saved);
        bytes = Move(saved.Value());
    }

    const auto access = target.OwnerAccess();
    ObjectAccessScope scope(access);
    auto loaded = LoadObjectGraph(allocator, target, types, access, bytes.View());
    REQUIRE(loaded);
    auto progress = target.Resolve<Widget>(access, loaded.Value().Handle());
    REQUIRE(progress);
    CHECK(progress.Value().Get().Value()->GetPixelSnapping() == WidgetPixelSnapping::Disabled);
}

} // namespace widget_pixel_snapping_tests_file

} // namespace rocks::ui
