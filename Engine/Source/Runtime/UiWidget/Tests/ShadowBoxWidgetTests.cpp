#include "WarningCapture.h"

#include <Core/Memory/SystemAllocator.h>
#include <Object/PropertyPath.h>
#include <TestSupport/Test.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiWidget/Effects/ShadowBoxWidget.generated.h>

// ShadowBoxWidget 시험이다(Docs/Design/UiToolkit 45.6절 12항 — SH-W): 속성이 만든 요소로 가고
// 다시 만들어도 지켜지며, 잘못된 값(테마 색, Content + spread)은 거부해 그대로 둔다.

namespace rocks::ui {

namespace {

constexpr Vec4 WidgetShadowRadius{6, 6, 10, 10};
constexpr BoxShadow WidgetShadow{
    .offset = {2, 3},
    .blur = 8,
    .color = {ColorSource::Specified, ThemeSlot::White, LinearColor{0, 0, 0, 0.5f}}};

} // namespace

TEST(UiWidget_ShadowBoxPropertiesReachElement) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration modules(types, allocator);
    REQUIRE(RegisterWidgetTypes(modules));
    ObjectRegistry objects(allocator, types, {0x534842, 1});
    const auto access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    auto object = objects.NewObject<ShadowBoxWidget>(access, GeneratedType<ShadowBoxWidget>::Id());
    REQUIRE(object);
    auto borrowed = objects.ResolveForWrite<ShadowBoxWidget>(access, object.Value().Handle());
    REQUIRE(borrowed);
    auto* widget = borrowed.Value().Get().Value();
    REQUIRE(widget->SetShadow(WidgetShadow));
    REQUIRE(widget->SetCornerRadius(WidgetShadowRadius));
    REQUIRE(widget->SetShape(ShadowShape::Content));
    CHECK(widget->GetShadow() == WidgetShadow);

    auto element = widget->TakeElement(objects);
    REQUIRE(element);
    auto& native = StaticElementCast<ShadowBox>(*element.Value());
    CHECK(native.GetShadow() == WidgetShadow);
    CHECK(native.GetCornerRadius() == WidgetShadowRadius);
    CHECK(native.GetShape() == ShadowShape::Content);

    // 테마 색·Content의 spread·음수 반경은 거부하고 위젯과 요소 모두 그대로다.
    BoxShadow themed = WidgetShadow;
    themed.color = ColorRef::FromTheme(ThemeSlot::AccentBlue);
    CHECK(widget->SetShadow(themed).Error() == ErrorCode::InvalidArgument);
    BoxShadow spread = WidgetShadow;
    spread.spread = 2;
    CHECK(widget->SetShadow(spread).Error() == ErrorCode::InvalidArgument);
    CHECK(widget->SetCornerRadius({-1, 0, 0, 0}).Error() == ErrorCode::InvalidArgument);
    CHECK(widget->GetShadow() == WidgetShadow);
    CHECK(native.GetShadow() == WidgetShadow);
    CHECK(native.GetCornerRadius() == WidgetShadowRadius);

    // 실행 중 변경은 살아 있는 요소로 바로 간다. Box로 바꾸면 spread를 넣을 수 있다.
    REQUIRE(widget->SetShape(ShadowShape::Box));
    REQUIRE(widget->SetShadow(spread));
    CHECK(native.GetShape() == ShadowShape::Box);
    CHECK(native.GetShadow() == spread);
    CHECK(widget->SetShape(ShadowShape::Content).Error() == ErrorCode::InvalidArgument);
    CHECK(native.GetShape() == ShadowShape::Box);

    widget->ReleaseElements();
    auto rebuilt = widget->TakeElement(objects);
    REQUIRE(rebuilt);
    auto& again = StaticElementCast<ShadowBox>(*rebuilt.Value());
    CHECK(again.GetShadow() == spread);
    CHECK(again.GetShape() == ShadowShape::Box);
    CHECK(again.GetCornerRadius() == WidgetShadowRadius);
}

// 손으로 고친 애셋 값(경로 쓰기로 흉내 낸다)은 요소 상태와 상관없이 같은 규칙이다: Content의
// spread는 0, 모르는 모양은 Box. 잘못된 상태로 들어갈 때마다 Warning 한 번이다.
TEST(UiWidget_ShadowBoxAssetValuesFollowOneRule) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration modules(types, allocator);
    REQUIRE(RegisterWidgetTypes(modules));
    ObjectRegistry objects(allocator, types, {0x534843, 1});
    const auto access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    auto object = objects.NewObject<ShadowBoxWidget>(access, GeneratedType<ShadowBoxWidget>::Id());
    REQUIRE(object);
    const ObjectHandle handle = object.Value().Handle();
    auto borrowed = objects.ResolveForWrite<ShadowBoxWidget>(access, handle);
    REQUIRE(borrowed);
    auto* widget = borrowed.Value().Get().Value();
    BoxShadow spread = WidgetShadow;
    spread.spread = 2;
    REQUIRE(widget->SetShadow(spread));
    PropertyPathBuffer path;
    REQUIRE(ParsePropertyPath(objects, access, handle, "shape", path));
    FieldValue value(allocator);
    value.kind = ValueKind::Enum;
    value.type = GeneratedType<WidgetShadowShape>::Id();
    const auto writeShape = [&](int64 shape) noexcept {
        value.signedInteger = shape;
        return static_cast<bool>(PathWrite(objects, access, handle, path.View(), value));
    };

    test::WarningCapture warnings;
    REQUIRE(warnings.started);
    // Content + spread: 새 요소도, 다시 만든 요소도 Content·spread 0이다.
    REQUIRE(writeShape(static_cast<int64>(WidgetShadowShape::Content)));
    for (int round = 0; round < 2; ++round) {
        widget->ReleaseElements();
        auto element = widget->TakeElement(objects);
        REQUIRE(element);
        auto& native = StaticElementCast<ShadowBox>(*element.Value());
        CHECK(native.GetShape() == ShadowShape::Content);
        CHECK(native.GetShadow() == WidgetShadow);
    }

    CHECK(warnings.UiWarnings() == 1);
    // 선언되지 않은 모양 값은 리플렉션이 받지 않는다(46.2절 — 값이 그대로다).
    CHECK(!writeShape(7));
    CHECK(widget->GetShape() == ShadowShape::Content);
    // Box는 spread 그림자를 그대로 쓰고, 바로잡힌 뒤 다시 잘못되면 다시 알린다.
    REQUIRE(writeShape(static_cast<int64>(WidgetShadowShape::Box)));
    widget->ReleaseElements();
    auto corrected = widget->TakeElement(objects);
    REQUIRE(corrected);
    CHECK(StaticElementCast<ShadowBox>(*corrected.Value()).GetShape() == ShadowShape::Box);
    CHECK(StaticElementCast<ShadowBox>(*corrected.Value()).GetShadow() == spread);
    CHECK(warnings.UiWarnings() == 1);
    REQUIRE(writeShape(static_cast<int64>(WidgetShadowShape::Content)));
    widget->ReleaseElements();
    REQUIRE(widget->TakeElement(objects));
    CHECK(warnings.UiWarnings() == 2);
}

} // namespace rocks::ui
