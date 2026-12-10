#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiFramework/Effects/GlassSurface.h>
#include <UiWidget/Effects/GlassSurfaceWidget.generated.h>

// GlassSurfaceWidget 시험이다(Docs/Design/UiToolkit 43.6절 — LQ2): 속성·명시 스타일·대체 brush가
// 만든 요소로 가고, 다시 만들어도 지켜지며, 잘못된 값은 거부해 그대로 둔다.

namespace rocks::ui {

TEST(UiWidget_GlassSurfacePropertiesReachElement) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration modules(types, allocator);
    REQUIRE(RegisterWidgetTypes(modules));
    ObjectRegistry objects(allocator, types, {0x474C53, 1});
    const auto access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    auto object =
        objects.NewObject<GlassSurfaceWidget>(access, GeneratedType<GlassSurfaceWidget>::Id());
    REQUIRE(object);
    auto borrowed = objects.ResolveForWrite<GlassSurfaceWidget>(access, object.Value().Handle());
    REQUIRE(borrowed);
    auto* widget = borrowed.Value().Get().Value();
    constexpr Vec4 radius{8, 8, 20, 20};
    REQUIRE(widget->SetCornerRadius(radius));
    GlassStyle clear;
    clear.blurStrength = 0;
    REQUIRE(widget->SetStyle(clear));
    const Brush fallback = Brush::RoundedBox({0.2f, 0.2f, 0.25f, 0.8f}, 6);
    REQUIRE(widget->SetLowQualityFallbackBrush(fallback));
    widget->SetLowQuality(true);

    auto element = widget->TakeElement(objects);
    REQUIRE(element);
    auto& native = StaticElementCast<GlassSurface>(*element.Value());
    CHECK(native.GetCornerRadius() == radius);
    CHECK(native.GetStyle() == clear && !native.IsThemeStyle());

    // 실행 중 변경은 살아 있는 요소로 바로 간다. 잘못된 값은 둘 다 그대로다.
    CHECK(widget->SetCornerRadius({-1, 0, 0, 0}).Error() == ErrorCode::InvalidArgument);
    CHECK(native.GetCornerRadius() == radius);
    GlassStyle bad;
    bad.dispersion = 1;
    CHECK(widget->SetStyle(bad).Error() == ErrorCode::InvalidArgument);
    CHECK(native.GetStyle() == clear);
    widget->UseThemeStyle();
    CHECK(native.IsThemeStyle());

    widget->ReleaseElements();
    auto rebuilt = widget->TakeElement(objects);
    REQUIRE(rebuilt);
    auto& again = StaticElementCast<GlassSurface>(*rebuilt.Value());
    CHECK(again.GetCornerRadius() == radius);
    CHECK(again.IsThemeStyle());
}

// shapeImage는 경로로 보존되고 요소에는 그 경로의 키로 간다(43.8절 8). 빈 경로는 거부하고, 지우면
// 해석 모양이다.
TEST(UiWidget_GlassSurfaceShapeImageReachesElement) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration modules(types, allocator);
    REQUIRE(RegisterWidgetTypes(modules));
    ObjectRegistry objects(allocator, types, {0x474C54, 1});
    const auto access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    auto object =
        objects.NewObject<GlassSurfaceWidget>(access, GeneratedType<GlassSurfaceWidget>::Id());
    REQUIRE(object);
    auto borrowed = objects.ResolveForWrite<GlassSurfaceWidget>(access, object.Value().Handle());
    REQUIRE(borrowed);
    auto* widget = borrowed.Value().Get().Value();
    constexpr StringView star = "UiDemo/GlassStar";
    REQUIRE(widget->SetShapeImage(star));
    CHECK(widget->GetShapeImage() == star);
    CHECK(widget->SetShapeImage("").Error() == ErrorCode::InvalidArgument);
    CHECK(widget->GetShapeImage() == star);

    auto element = widget->TakeElement(objects);
    REQUIRE(element);
    auto& native = StaticElementCast<GlassSurface>(*element.Value());
    CHECK(native.GetShapeImage() == VectorImageKey::FromPath(star));

    constexpr StringView heart = "UiDemo/GlassHeart";
    REQUIRE(widget->SetShapeImage(heart));
    CHECK(native.GetShapeImage() == VectorImageKey::FromPath(heart));
    widget->ClearShapeImage();
    CHECK(native.GetShapeImage().IsNull() && widget->GetShapeImage().IsEmpty());

    REQUIRE(widget->SetShapeImage(star));
    widget->ReleaseElements();
    auto rebuilt = widget->TakeElement(objects);
    REQUIRE(rebuilt);
    CHECK(StaticElementCast<GlassSurface>(*rebuilt.Value()).GetShapeImage() ==
          VectorImageKey::FromPath(star));
}

} // namespace rocks::ui
