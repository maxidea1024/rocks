#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <TestSupport/Test.h>
#include <UiFramework/Effects/CachePanel.h>
#include <UiWidget/Effects/CachePanelWidget.generated.h>

// CachePanelWidget의 canCache가 만든 요소로 가고 다시 만들어도 지켜지는지 본다(Docs/Design/
// UiToolkit 53.10.2절 — UE UInvalidationBox bCanCache).

namespace rocks::ui {

TEST(UiWidget_CachePanelCanCacheReachesElement) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration modules(types, allocator);
    REQUIRE(RegisterWidgetTypes(modules));
    ObjectRegistry objects(allocator, types, {0x434143, 1});
    const auto access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    auto object =
        objects.NewObject<CachePanelWidget>(access, GeneratedType<CachePanelWidget>::Id());
    REQUIRE(object);
    auto borrowed = objects.ResolveForWrite<CachePanelWidget>(access, object.Value().Handle());
    REQUIRE(borrowed);
    auto* widget = borrowed.Value().Get().Value();
    CHECK(widget->CanCache());

    auto element = widget->TakeElement(objects);
    REQUIRE(element);
    auto& native = StaticElementCast<CachePanel>(*element.Value());
    CHECK(native.CanCache());
    widget->SetCanCache(false);
    CHECK(!widget->CanCache());
    CHECK(!native.CanCache());

    widget->ReleaseElements();
    auto rebuilt = widget->TakeElement(objects);
    REQUIRE(rebuilt);
    CHECK(!StaticElementCast<CachePanel>(*rebuilt.Value()).CanCache());
}

// 끈 값은 저장하고 읽어도 남는다.
TEST(UiWidget_CachePanelCanCacheRoundTrips) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration modules(types, allocator);
    REQUIRE(RegisterWidgetTypes(modules));
    ObjectRegistry source(allocator, types, {0x434143, 2});
    ObjectRegistry target(allocator, types, {0x434143, 3});
    Array<uint8> bytes(allocator);
    {
        const auto access = source.OwnerAccess();
        ObjectAccessScope scope(access);
        auto made =
            source.NewObject<CachePanelWidget>(access, GeneratedType<CachePanelWidget>::Id());
        REQUIRE(made);
        auto widget = source.ResolveForWrite<CachePanelWidget>(access, made.Value().Handle());
        REQUIRE(widget);
        widget.Value().Get().Value()->SetCanCache(false);
        auto saved = SaveObjectGraph(allocator, source, access, made.Value().Handle());
        REQUIRE(saved);
        bytes = Move(saved.Value());
    }

    const auto access = target.OwnerAccess();
    ObjectAccessScope scope(access);
    auto loaded = LoadObjectGraph(allocator, target, types, access, bytes.View());
    REQUIRE(loaded);
    auto widget = target.Resolve<CachePanelWidget>(access, loaded.Value().Handle());
    REQUIRE(widget);
    CHECK(!widget.Value().Get().Value()->CanCache());
}

} // namespace rocks::ui
