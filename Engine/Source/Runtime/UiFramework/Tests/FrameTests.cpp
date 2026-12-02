#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/DrawBatch.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Frame.h>

using namespace rocks;
using namespace rocks::ui;

TEST(UiFramework_FramePaintsInTreeOrderAndSkipsHiddenChildren) {
    SystemAllocator allocator;
    auto rootResult = SharedPtr<Frame>::TryMake(allocator, allocator);
    auto childResult = SharedPtr<Frame>::TryMake(allocator, allocator);
    REQUIRE(rootResult && childResult);
    auto root = rootResult.Value();
    auto child = childResult.Value();
    root->SetColor({1, 0, 0, 1});
    child->SetColor({0, 1, 0, 1});
    REQUIRE(root->TryAddChild(child));

    REQUIRE(root->Arrange(Geometry::Root({100, 50}, {})));
    PaintList list(allocator);
    REQUIRE(root->Paint(list, 7));
    REQUIRE(list.Boxes().Size() == 2);
    CHECK(list.Boxes()[0].color.r == 1 && list.Boxes()[1].color.g == 1);
    CHECK(list.Boxes()[0].layer == 7 && list.Boxes()[1].layer == 7);

    child->SetVisibility(Visibility::Hidden);
    list.Clear();
    REQUIRE(root->Paint(list, 0));
    CHECK(list.Boxes().Size() == 1);
}

TEST(UiFramework_CachedPaintSkipsIdleAndUpdatesOnlyChangedVertices) {
    SystemAllocator allocator;
    auto root = SharedPtr<Frame>::TryMake(allocator, allocator);
    auto child = SharedPtr<Frame>::TryMake(allocator, allocator);
    REQUIRE(root && child);
    REQUIRE(root.Value()->TryAddChild(child.Value()));
    Application application(allocator);
    application.SetRoot(root.Value());
    const Geometry viewport = Geometry::Root({80, 40}, {});
    auto frame = application.UpdatePaintCache(viewport, 1);
    REQUIRE(frame);
    const CacheRoot& cache = *frame.Value();
    DrawBatch batch(allocator);
    REQUIRE(batch.Update(cache));
    REQUIRE(batch.Vertices().Size() == 8);
    const uint64 initial = cache.Revision();
    const uint64 topology = batch.TopologyRevision();

    REQUIRE(application.UpdatePaintCache(viewport, 1));
    CHECK(cache.Revision() == initial);
    CHECK(cache.LastUpdate().paintCalls == 0);
    child.Value()->SetColor({0, 1, 0, 1});
    REQUIRE(application.UpdatePaintCache(viewport, 1));
    CHECK(cache.LastUpdate().paintCalls == 1);
    REQUIRE(batch.Update(cache));
    CHECK(batch.TopologyRevision() == topology);
    REQUIRE(batch.ChangedVertices().Size() == 1);
    CHECK(batch.ChangedVertices()[0].first == 4);
    CHECK(batch.ChangedVertices()[0].count == 4);
    CHECK(batch.Vertices()[4].color.r == 0);

    child.Value()->SetVolatile(true);
    REQUIRE(application.UpdatePaintCache(viewport, 1));
    const uint64 unchanged = cache.Revision();
    REQUIRE(application.UpdatePaintCache(viewport, 1));
    CHECK(cache.LastUpdate().paintCalls == 1);
    CHECK(cache.Revision() == unchanged);
    child.Value()->SetVisibility(Visibility::Collapsed);
    REQUIRE(application.UpdatePaintCache(viewport, 1));
    REQUIRE(batch.Update(cache));
    CHECK(batch.Vertices().Size() == 4);
    REQUIRE(application.UpdatePaintCache(viewport, 1));
    CHECK(cache.LastUpdate().paintCalls == 0);
}
