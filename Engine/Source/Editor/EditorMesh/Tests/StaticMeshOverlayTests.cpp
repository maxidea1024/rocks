#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Viewport/StaticMeshOverlay.h"
#include "../Private/Viewport/StaticMeshViewTexts.h"
#include "../../../Developer/ToolElements/Tests/ToolElementsTestShaper.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/NamePool.h>
#include <Localization/TextContext.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/PaintList.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Text/TextLabel.h>

// 정적 메시 viewport의 화면 글과 UV 상자 시험이다(Docs/Design/MeshEditor 16.6절 7·8): 줄과 경고,
// 소켓 이름의 자리, UV 상자의 자리와 색마다의 기록.
namespace static_mesh_overlay_tests_file {

using namespace rocks;
using editor::StaticMeshLayer;
using editor::StaticMeshOverlay;
using editor::StaticMeshStats;
using editor::StaticMeshUvEdge;
using editor::ViewportNameLabel;

namespace {

constexpr Vec2 ScreenSize{800.0f, 600.0f};

bool Reads(const Text& text, StringView expected) noexcept {
    const auto shown = ResolveText(text, TextContextSnapshot::Source());
    return shown && shown.Value().value.View() == expected;
}

// root 아래에 보이는 레이블 가운데 index번째다. 지나간 수만큼 index를 줄인다.
const ui::Element* FindLabel(const ui::Element& root, usize& index) noexcept {
    for (usize at = 0; at < root.ChildCount(); ++at) {
        const ui::Element* child = root.ChildAt(at);
        if (child->GetVisibility() == ui::Visibility::Collapsed) {
            continue;
        }

        if (ui::ElementCast<ui::TextLabel>(child) != nullptr) {
            if (index-- == 0) {
                return child;
            }
        } else if (const ui::Element* found = FindLabel(*child, index); found != nullptr) {
            return found;
        }
    }

    return nullptr;
}

struct OverlayBench {
    OverlayBench() noexcept : names(allocator), app(allocator) {
        auto shaper = SharedPtr<ui::test::ToolElementsTestShaper>::TryMake(allocator, allocator);
        if (!names.Initialize(NamePoolConfig{}) || !shaper) {
            return;
        }

        auto made = SharedPtr<StaticMeshOverlay>::TryMake(allocator, allocator, shaper.Value());
        if (made) {
            overlay = made.Value();
            app.SetRoot(overlay);
            ready = true;
        }
    }

    ~OverlayBench() noexcept {
        app.SetRoot({});
        app.Shutdown();
    }

    bool Frame() noexcept {
        app.BeginFrame();
        return app.UpdatePaintCache(ui::Geometry::Root(ScreenSize, {}), 1).IsOk();
    }

    Name Intern(StringView text) noexcept {
        auto made = names.TryIntern(text);
        CHECK(made);
        return made ? made.Value() : Name{};
    }

    // 보이는 레이블 가운데 index번째다.
    const ui::Element* Label(usize index) const noexcept {
        return FindLabel(*overlay, index);
    }

    // UV 상자를 그려 기록의 수를 준다. 상자가 없으면 0이다.
    usize Painted() noexcept {
        const SharedPtr<editor::StaticMeshUvBox>& box = overlay->UvBox();
        if (!box || box->GetVisibility() == ui::Visibility::Collapsed) {
            return 0;
        }

        ui::PaintList list(allocator);
        CHECK(box->OnPaint(list, 0));
        return list.Boxes().Size();
    }

    SystemAllocator allocator;
    NamePool names;
    ui::Application app;
    SharedPtr<StaticMeshOverlay> overlay;
    bool ready = false;
};

} // namespace

// 값마다 한 줄이고 차례가 정해져 있다. 없는 값의 줄은 빠지고 레이블도 감춘다.
TEST(StaticMeshOverlay_Lines) {
    OverlayBench bench;
    REQUIRE(bench.ready);
    StaticMeshStats stats;
    stats.lod = 1;
    stats.violatedMinimumLod = Optional<int32>(2);
    stats.screenSize = 0.125;
    stats.triangleCount = 1200;
    stats.vertexCount = 8;
    stats.uvChannels = 2;
    stats.size = IntVec3(10, 20, 30);
    stats.collisionPrimitives = 3;
    stats.sectionsHidden = true;
    stats.skippedLayers = (1u << static_cast<uint32>(StaticMeshLayer::Normals)) |
                          (1u << static_cast<uint32>(StaticMeshLayer::UvEdges));
    stats.uvChannel = Optional<uint32>(1);
    bench.overlay->SetStats(Optional<StaticMeshStats>(stats));
    const StringView expected[] = {"LOD: 1",
                                   "Selected LOD is below the minimum of 2",
                                   "Current Screen Size: 0.125",
                                   "Triangles: 1,200",
                                   "Vertices: 8",
                                   "UV Channels: 2",
                                   "Approx Size: 10x20x30",
                                   "Num Collision Primitives: 3",
                                   "Mesh Sections Hidden",
                                   "Too many elements to draw: Normals",
                                   "Too many elements to draw: UV",
                                   "Showing UV channel 1 for LOD 1"};
    constexpr usize Count = 12;
    REQUIRE(bench.overlay->Lines().Size() == Count);
    for (usize index = 0; index < Count; ++index) {
        CHECK(Reads(bench.overlay->Lines()[index], expected[index]));
    }

    REQUIRE(bench.Frame());
    CHECK(bench.Label(Count - 1) != nullptr && bench.Label(Count) == nullptr);
    // 위에서 아래로 놓인다.
    for (usize index = 1; index < Count; ++index) {
        const auto above = bench.Label(index - 1)->GetGeometry().WindowBounds();
        const auto below = bench.Label(index)->GetGeometry().WindowBounds();
        REQUIRE(above && below);
        CHECK(below.Value().min.y >= above.Value().max.y &&
              below.Value().min.x == above.Value().min.x);
    }

    bench.overlay->SetStats(Optional<StaticMeshStats>(StaticMeshStats{}));
    REQUIRE(bench.Frame());
    CHECK(bench.overlay->Lines().Size() == 7u && bench.Label(7) == nullptr);
    bench.overlay->SetStats({});
    CHECK(bench.overlay->Lines().IsEmpty() && bench.Label(0) == nullptr);
}

// Polyte 메시면 LOD 줄과 최소 LOD 경고 대신 Polyte 줄이 놓이고, 수는 Polyte와 대체 메시로 나뉜다.
TEST(StaticMeshOverlay_PolyteLines) {
    OverlayBench bench;
    REQUIRE(bench.ready);
    StaticMeshStats stats;
    stats.violatedMinimumLod = Optional<int32>(2);
    stats.screenSize = 0.5;
    stats.triangleCount = 120;
    stats.vertexCount = 80;
    stats.uvChannels = 1;
    stats.size = IntVec3(10, 20, 30);
    stats.polyte = Optional<editor::MeshDrawPolyte>(
        editor::MeshDrawPolyte{.triangleCount = 1234567,
                               .clusterCount = 9876,
                               .positionPrecision = 4,
                               .normalBits = 8,
                               .residentBytes = 512ull * 1024,
                               .streamedBytes = 3ull * 1024 * 1024});
    bench.overlay->SetStats(Optional<StaticMeshStats>(stats));
    const StringView expected[] = {
        "Polyte Enabled",
        "Position Precision: 1/16cm (0.0625cm)",
        "Normal Precision: 8 bits",
        "GPU Memory: Always allocated 0.500 MB. Streaming 3.000 MB. Total 3.500 MB.",
        "Current Screen Size: 0.500",
        "Polyte Triangles: 1,234,567",
        "Polyte Clusters: 9,876",
        "Fallback Triangles: 120",
        "Fallback Vertices: 80",
        "UV Channels: 1",
        "Approx Size: 10x20x30"};
    REQUIRE(bench.overlay->Lines().Size() >= 11u);
    for (usize index = 0; index < 11; ++index) {
        CHECK(Reads(bench.overlay->Lines()[index], expected[index]));
    }

    // voxel cluster가 있으면 cluster 수 뒤에 한 줄이 더 놓인다.
    editor::MeshDrawPolyte voxels = stats.polyte.Value();
    voxels.voxelClusterCount = 21;
    voxels.brickCount = 1234;
    voxels.voxelCount = 56789;
    stats.polyte = Optional<editor::MeshDrawPolyte>(voxels);
    bench.overlay->SetStats(Optional<StaticMeshStats>(stats));
    CHECK(Reads(bench.overlay->Lines()[6], expected[6]));
    CHECK(
        Reads(bench.overlay->Lines()[7], "Polyte Voxels: 56,789 in 1,234 bricks and 21 clusters"));
    CHECK(Reads(bench.overlay->Lines()[8], expected[7]));
}

// 그리지 못하는 보기의 이름이다. Show 메뉴의 글과 같다.
TEST(StaticMeshOverlay_LayerNames) {
    const StringView names[] = {"Sockets",        "Simple Collision", "Complex Collision",
                                "Selected Edges", "Normals",          "Tangents",
                                "Binormals",      "Vertices",         "UV"};
    for (uint32 layer = 0; layer < editor::StaticMeshLayerCount; ++layer) {
        CHECK(
            Reads(editor::StaticMeshLayerName(static_cast<StaticMeshLayer>(layer)), names[layer]));
    }
}

// 이름은 소켓의 픽셀을 화면 배율로 나눈 자리에 놓인다. 줄어든 소켓의 레이블은 감춘다.
TEST(StaticMeshOverlay_SocketNames) {
    OverlayBench bench;
    REQUIRE(bench.ready);
    const ViewportNameLabel sockets[] = {{.name = bench.Intern("Muzzle"), .pixel = {200.0, 100.0}},
                                         {.name = {}, .pixel = {40.0, 60.0}}};
    bench.overlay->SetSockets(sockets, bench.names, 2.0f);
    REQUIRE(bench.Frame());
    CHECK(bench.overlay->Sockets().Size() == 2u);
    const ui::Element* first = bench.Label(0);
    const ui::Element* second = bench.Label(1);
    REQUIRE(first != nullptr && second != nullptr);
    const auto place = first->GetGeometry().WindowBounds();
    const auto other = second->GetGeometry().WindowBounds();
    REQUIRE(place && other);
    CHECK(place.Value().min == Vec2(100.0f, 50.0f) && other.Value().min == Vec2(20.0f, 30.0f));

    bench.overlay->SetSockets(Span<const ViewportNameLabel>(sockets, 1), bench.names, 2.0f);
    CHECK(bench.Label(0) == first && bench.Label(1) == nullptr);
    bench.overlay->ClearAll();
    CHECK(bench.overlay->Sockets().IsEmpty() && bench.Label(0) == nullptr);
}

// UV 상자는 글 아래 남는 자리의 짧은 변만 한 정사각형이다. 안쪽 변과 벗어난 변, 고른 변은 색마다
// 한 번에 그린다. 길이가 없는 변은 그리지 않는다.
TEST(StaticMeshOverlay_UvBox) {
    OverlayBench bench;
    REQUIRE(bench.ready);
    bench.overlay->SetStats(Optional<StaticMeshStats>(StaticMeshStats{}));
    REQUIRE(bench.Frame());
    CHECK(bench.overlay->UvBoxSize() == 0.0f && bench.Painted() == 0u);

    Array<StaticMeshUvEdge> edges(bench.allocator);
    Array<StaticMeshUvEdge> selected(bench.allocator);
    const StaticMeshUvEdge inside{{0.0f, 0.0f}, {1.0f, 1.0f}};
    const StaticMeshUvEdge outside{{0.5f, 0.5f}, {1.5f, 0.5f}};
    const StaticMeshUvEdge point{{0.5f, 0.5f}, {0.5f, 0.5f}};
    REQUIRE(edges.TryPushBack(inside) && edges.TryPushBack(outside) && edges.TryPushBack(point) &&
            selected.TryPushBack(inside));
    CHECK(bench.overlay->SetUvEdges(Move(edges), Move(selected), true));
    REQUIRE(bench.Frame());
    const Vec2 origin = bench.overlay->UvBoxOrigin();
    const float size = bench.overlay->UvBoxSize();
    const auto last = bench.Label(6)->GetGeometry().WindowBounds();
    REQUIRE(last);
    CHECK(origin.y > last.Value().max.y && size > 0.0f && origin.y + size < ScreenSize.y &&
          origin.x + size < ScreenSize.x);
    // 바탕, 안쪽 변, 벗어난 변, 고른 변이다.
    CHECK(bench.Painted() == 4u);

    // 고른 변만 바꾸면 나머지는 그대로다.
    bench.overlay->SetSelectedUvEdges(Array<StaticMeshUvEdge>(bench.allocator));
    CHECK(bench.overlay->UvEdges().Size() == 3u && bench.Painted() == 3u);

    bench.overlay->ClearAll();
    REQUIRE(bench.Frame());
    CHECK(bench.overlay->UvBoxSize() == 0.0f && bench.Painted() == 0u);
}

// 잘못된 라이트맵 texel의 줄은 있는 것만 UV 줄 뒤에 놓인다. 펼친 채널이 없으면 없다.
TEST(StaticMeshOverlay_LightmapLines) {
    OverlayBench bench;
    REQUIRE(bench.ready);
    StaticMeshStats stats;
    stats.lightmapResolution = 64;
    stats.overlappingTexels = 1200;
    stats.crowdedTexels = 7;
    bench.overlay->SetStats(Optional<StaticMeshStats>(stats));
    CHECK(bench.overlay->Lines().Size() == 7u);
    stats.uvChannel = Optional<uint32>(1);
    bench.overlay->SetStats(Optional<StaticMeshStats>(stats));
    REQUIRE(bench.overlay->Lines().Size() == 10u);
    CHECK(Reads(bench.overlay->Lines()[7], "Showing UV channel 1 for LOD 0") &&
          Reads(bench.overlay->Lines()[8], "Overlapping lightmap texels: 1,200 of 64x64") &&
          Reads(bench.overlay->Lines()[9], "Lightmap texels without enough padding: 7 of 64x64"));
    stats.overlappingTexels = 0;
    bench.overlay->SetStats(Optional<StaticMeshStats>(stats));
    REQUIRE(bench.overlay->Lines().Size() == 9u);
    CHECK(Reads(bench.overlay->Lines()[8], "Lightmap texels without enough padding: 7 of 64x64"));
}

// 칠할 자리는 바탕과 변 사이에 놓이고, 많으면 나눠 넘긴다. 상자가 없으면 받지 않는다.
TEST(StaticMeshOverlay_PaintsUvMarks) {
    OverlayBench bench;
    REQUIRE(bench.ready);
    const editor::LightmapUvMark mark{{0.25f, 0.5f}, {0.5f, 0.75f}};
    Array<editor::LightmapUvMark> early(bench.allocator);
    REQUIRE(early.TryPushBack(mark));
    CHECK(!bench.overlay->SetUvMarks(Move(early)) && bench.overlay->UvMarks().IsEmpty());

    Array<StaticMeshUvEdge> edges(bench.allocator);
    REQUIRE(edges.TryPushBack({{0.0f, 0.0f}, {1.0f, 1.0f}}));
    CHECK(bench.overlay->SetUvEdges(Move(edges), Array<StaticMeshUvEdge>(bench.allocator), true));
    REQUIRE(bench.Frame());
    const usize plain = bench.Painted();
    Array<editor::LightmapUvMark> one(bench.allocator);
    REQUIRE(one.TryPushBack(mark));
    CHECK(bench.overlay->SetUvMarks(Move(one)));
    REQUIRE(bench.overlay->UvMarks().Size() == 1u);
    CHECK(bench.overlay->UvMarks()[0] == mark && bench.Painted() == plain + 1);

    Array<editor::LightmapUvMark> many(bench.allocator);
    for (usize index = 0; index < 20001; ++index) {
        REQUIRE(many.TryPushBack(mark));
    }

    CHECK(bench.overlay->SetUvMarks(Move(many)) && bench.Painted() == plain + 3);
    // 감춰도 남는다.
    bench.overlay->ShowUvMarks(false);
    CHECK(bench.overlay->UvMarks().IsEmpty() && bench.Painted() == plain);
    bench.overlay->ShowUvMarks(true);
    CHECK(bench.overlay->UvMarks().Size() == 20001u && bench.Painted() == plain + 3);
    CHECK(bench.overlay->SetUvMarks(Array<editor::LightmapUvMark>(bench.allocator)) &&
          bench.Painted() == plain);
}

// 상자가 라이트맵보다 작아도 한 texel은 화면의 한 픽셀로 칠하고, 상자를 벗어나지 않는다.
TEST(StaticMeshUvBox_KeepsMarksVisible) {
    SystemAllocator allocator;
    auto made = SharedPtr<editor::StaticMeshUvBox>::TryMake(allocator, allocator);
    REQUIRE(made);
    editor::StaticMeshUvBox& box = *made.Value();
    constexpr float Side = 100.0f;
    constexpr float Texel = 1.0f / 512.0f;
    Array<editor::LightmapUvMark> marks(allocator);
    REQUIRE(marks.TryPushBack({{0.0f, 1.0f - Texel}, {Texel, 1.0f}}));
    box.SetMarks(Move(marks));
    const float scales[] = {1.0f, 2.0f};
    for (const float scale : scales) {
        const Vec2 outer{Side + 2.0f, Side + 2.0f};
        REQUIRE(box.Arrange(ui::Geometry::Root(outer, {.m00 = scale, .m11 = scale})));
        ui::PaintList list(allocator);
        REQUIRE(box.OnPaint(list, 0));
        REQUIRE(list.Points().Size() == 6u);
        Vec2 low = list.Points()[0].position;
        Vec2 high = low;
        for (const ui::PaintPoint& point : list.Points()) {
            low = Vec2(math::Min(low.x, point.position.x), math::Min(low.y, point.position.y));
            high = Vec2(math::Max(high.x, point.position.x), math::Max(high.y, point.position.y));
        }

        CHECK(math::Abs(high.x - low.x - 1.0f / scale) < 1.0e-3f &&
              math::Abs(high.y - low.y - 1.0f / scale) < 1.0e-3f);
        CHECK(low.x >= 1.0f - 1.0e-3f && high.y <= 1.0f + Side + 1.0e-3f);
    }
}

// 상자를 만들지 못하면 보이지 않는다고 알리고, 다음에 다시 만든다.
TEST(StaticMeshOverlay_ReportsMissingUvBox) {
    SystemAllocator allocator;
    rocks::test::NFailAllocator failing(allocator);
    auto shaper = SharedPtr<ui::test::ToolElementsTestShaper>::TryMake(allocator, allocator);
    REQUIRE(shaper);
    auto made = SharedPtr<StaticMeshOverlay>::TryMake(allocator, failing, shaper.Value());
    REQUIRE(made);
    StaticMeshOverlay& overlay = *made.Value();
    failing.FailFromAttempt(1);
    CHECK(!overlay.SetUvEdges(Array<StaticMeshUvEdge>(allocator),
                              Array<StaticMeshUvEdge>(allocator), true));
    CHECK(!overlay.UvBox() && !overlay.SetUvMarks(Array<editor::LightmapUvMark>(allocator)));
    failing.DisableFailure();
    CHECK(overlay.SetUvEdges(Array<StaticMeshUvEdge>(allocator), Array<StaticMeshUvEdge>(allocator),
                             true));
    CHECK(overlay.UvBox() && overlay.SetUvMarks(Array<editor::LightmapUvMark>(allocator)));
    CHECK(!overlay.SetUvEdges(Array<StaticMeshUvEdge>(allocator),
                              Array<StaticMeshUvEdge>(allocator), false));
}

} // namespace static_mesh_overlay_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
