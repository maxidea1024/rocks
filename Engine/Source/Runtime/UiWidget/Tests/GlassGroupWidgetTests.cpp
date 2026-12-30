#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiFramework/Effects/GlassGroup.h>
#include <UiWidget/Effects/GlassGroupWidget.generated.h>

// GlassGroupWidget 시험이다(Docs/Design/UiToolkit 43.7절 5 — LQ3c): 명시 스타일이 만든 요소로 가고
// 다시 만들어도 지켜지며, 잘못된 스타일은 거부하고, UseThemeStyle로 테마에 돌아간다.

namespace rocks::ui {

TEST(UiWidget_GlassGroupStyleReachesElement) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration modules(types, allocator);
    REQUIRE(RegisterWidgetTypes(modules));
    ObjectRegistry objects(allocator, types, {0x474C47, 1});
    const auto access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    auto object =
        objects.NewObject<GlassGroupWidget>(access, GeneratedType<GlassGroupWidget>::Id());
    REQUIRE(object);
    auto borrowed = objects.ResolveForWrite<GlassGroupWidget>(access, object.Value().Handle());
    REQUIRE(borrowed);
    auto* widget = borrowed.Value().Get().Value();
    GlassStyle style;
    style.mergeDistance = 32;
    REQUIRE(widget->SetStyle(style));

    auto element = widget->TakeElement(objects);
    REQUIRE(element);
    auto& native = StaticElementCast<GlassGroup>(*element.Value());
    CHECK(native.GetStyle() == style && !native.IsThemeStyle());
    GlassStyle bad;
    bad.mergeDistance = MaxGlassMergeDistance * 2;
    CHECK(widget->SetStyle(bad).Error() == ErrorCode::InvalidArgument);
    CHECK(native.GetStyle() == style);

    widget->ReleaseElements();
    auto rebuilt = widget->TakeElement(objects);
    REQUIRE(rebuilt);
    CHECK(StaticElementCast<GlassGroup>(*rebuilt.Value()).GetStyle() == style);
    widget->UseThemeStyle();
    CHECK(StaticElementCast<GlassGroup>(*rebuilt.Value()).IsThemeStyle());
}

} // namespace rocks::ui
