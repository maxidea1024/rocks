#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <TestSupport/Test.h>
#include <UiFramework/Effects/OffscreenLayer.h>
#include <UiWidget/Effects/OffscreenLayerWidget.generated.h>

// OffscreenLayerWidget의 보관·다시 그리기 규칙 속성이 만든 요소로 가고 다시 만들어도 지켜지는지
// 본다(Docs/Design/UiToolkit 53.10.3절 — UE URetainerBox Render Rules).

namespace rocks::ui {

TEST(UiWidget_OffscreenLayerRulesReachElement) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration modules(types, allocator);
    REQUIRE(RegisterWidgetTypes(modules));
    ObjectRegistry objects(allocator, types, {0x4F4657, 1});
    const auto access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    auto object =
        objects.NewObject<OffscreenLayerWidget>(access, GeneratedType<OffscreenLayerWidget>::Id());
    REQUIRE(object);
    auto borrowed = objects.ResolveForWrite<OffscreenLayerWidget>(access, object.Value().Handle());
    REQUIRE(borrowed);
    auto* widget = borrowed.Value().Get().Value();
    CHECK(widget->IsRetainRendering());
    CHECK(widget->RendersOnPhase());
    CHECK(!widget->RendersOnInvalidation());

    auto element = widget->TakeElement(objects);
    REQUIRE(element);
    auto& native = StaticElementCast<OffscreenLayer>(*element.Value());
    CHECK(native.IsRetainRendering());
    CHECK(native.RendersOnPhase());
    CHECK(!native.RendersOnInvalidation());
    widget->SetRenderRules(false, true);
    widget->SetRetainRendering(false);
    CHECK(!native.IsRetainRendering());
    CHECK(!native.RendersOnPhase());
    CHECK(native.RendersOnInvalidation());

    widget->ReleaseElements();
    auto rebuilt = widget->TakeElement(objects);
    REQUIRE(rebuilt);
    auto& again = StaticElementCast<OffscreenLayer>(*rebuilt.Value());
    CHECK(!again.IsRetainRendering());
    CHECK(!again.RendersOnPhase());
    CHECK(again.RendersOnInvalidation());
}

// 기본값과 다른 규칙은 저장하고 읽어도 남는다.
TEST(UiWidget_OffscreenLayerRulesRoundTrip) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration modules(types, allocator);
    REQUIRE(RegisterWidgetTypes(modules));
    ObjectRegistry source(allocator, types, {0x4F4657, 2});
    ObjectRegistry target(allocator, types, {0x4F4657, 3});
    Array<uint8> bytes(allocator);
    {
        const auto access = source.OwnerAccess();
        ObjectAccessScope scope(access);
        auto made = source.NewObject<OffscreenLayerWidget>(
            access, GeneratedType<OffscreenLayerWidget>::Id());
        REQUIRE(made);
        auto widget = source.ResolveForWrite<OffscreenLayerWidget>(access, made.Value().Handle());
        REQUIRE(widget);
        widget.Value().Get().Value()->SetRetainRendering(false);
        widget.Value().Get().Value()->SetRenderRules(false, true);
        auto saved = SaveObjectGraph(allocator, source, access, made.Value().Handle());
        REQUIRE(saved);
        bytes = Move(saved.Value());
    }

    const auto access = target.OwnerAccess();
    ObjectAccessScope scope(access);
    auto loaded = LoadObjectGraph(allocator, target, types, access, bytes.View());
    REQUIRE(loaded);
    auto widget = target.Resolve<OffscreenLayerWidget>(access, loaded.Value().Handle());
    REQUIRE(widget);
    const OffscreenLayerWidget& layer = *widget.Value().Get().Value();
    CHECK(!layer.IsRetainRendering());
    CHECK(!layer.RendersOnPhase());
    CHECK(layer.RendersOnInvalidation());
}

} // namespace rocks::ui
