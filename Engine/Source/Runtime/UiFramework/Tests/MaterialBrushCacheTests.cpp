#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/DrawBatch.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Frame.h>

// 머티리얼 brush의 그리기 캐시 갱신 시험이다(Docs/Design/UiToolkit 41.4절 b2·41.10절). 머티리얼이
// 바뀌면 명령을 다시 만들고(CacheRoot 호환 검사), 크기만 바뀌면 정점의 로컬 uv·픽셀 크기가 새
// 값이다.

namespace material_brush_cache_tests_file {

namespace {

const rocks::ui::UiMaterialId MaterialA{1, 1};
const rocks::ui::UiMaterialId MaterialB{2, 1};

rocks::ui::Brush MaterialBrush(rocks::ui::UiMaterialId material) noexcept {
    rocks::ui::Brush brush;
    brush.mode = rocks::ui::BrushMode::Image;
    brush.material = material;
    return brush;
}

} // namespace

TEST(UiFramework_MaterialBrushCacheRebuildsOnMaterialChange) {
    rocks::SystemAllocator allocator;
    auto root = rocks::SharedPtr<rocks::ui::Frame>::TryMake(allocator, allocator);
    REQUIRE(root);
    REQUIRE(root.Value()->SetBrush(MaterialBrush(MaterialA)));
    rocks::ui::Application application(allocator);
    application.SetRoot(root.Value());
    const rocks::ui::Geometry viewport = rocks::ui::Geometry::Root({80, 40}, {});
    auto frame = application.UpdatePaintCache(viewport, 1);
    REQUIRE(frame);
    rocks::ui::DrawBatch batch(allocator);
    REQUIRE(batch.Update(*frame.Value()));
    REQUIRE(batch.Commands().Size() == 1);
    CHECK(batch.Commands()[0].material == MaterialA);
    const rocks::uint64 topology = batch.TopologyRevision();

    // 같은 기하에서 머티리얼만 바꾸면 정점만 바꾸지 않고 명령을 다시 만든다.
    REQUIRE(root.Value()->SetBrush(MaterialBrush(MaterialB)));
    REQUIRE(application.UpdatePaintCache(viewport, 1));
    REQUIRE(batch.Update(*frame.Value()));
    REQUIRE(batch.Commands().Size() == 1);
    CHECK(batch.Commands()[0].material == MaterialB);
    CHECK(batch.TopologyRevision() > topology);
}

TEST(UiFramework_MaterialBrushCacheUpdatesPixelSize) {
    rocks::SystemAllocator allocator;
    auto root = rocks::SharedPtr<rocks::ui::Frame>::TryMake(allocator, allocator);
    REQUIRE(root);
    REQUIRE(root.Value()->SetBrush(MaterialBrush(MaterialA)));
    rocks::ui::Application application(allocator);
    application.SetRoot(root.Value());
    auto frame = application.UpdatePaintCache(rocks::ui::Geometry::Root({80, 40}, {}), 1);
    REQUIRE(frame);
    rocks::ui::DrawBatch batch(allocator);
    REQUIRE(batch.Update(*frame.Value()));
    REQUIRE(batch.Vertices().Size() == 4);
    CHECK(batch.Vertices()[2].material == rocks::Vec4(1, 1, 80, 40));

    // 크기만 바뀌면 정점의 픽셀 크기(material.zw)가 새 크기이고 로컬 uv 모서리는 그대로 0..1이다.
    REQUIRE(application.UpdatePaintCache(rocks::ui::Geometry::Root({100, 40}, {}), 1));
    REQUIRE(batch.Update(*frame.Value()));
    REQUIRE(batch.Vertices().Size() == 4);
    CHECK(batch.Vertices()[0].material == rocks::Vec4(0, 0, 100, 40));
    CHECK(batch.Vertices()[2].material == rocks::Vec4(1, 1, 100, 40));
}

} // namespace material_brush_cache_tests_file
