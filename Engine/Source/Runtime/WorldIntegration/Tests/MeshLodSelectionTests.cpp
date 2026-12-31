#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <WorldIntegration/Meshes/MeshLodSelection.h>
#include <WorldIntegration/Rendering/MeshLodTable.h>

// 화면 크기로 메시 LOD를 고르는 식과 정적 메시 표의 시험이다(Docs/Design/EngineRuntime 30.9절 ML1):
// 화면 크기 손계산, 문턱의 양쪽, 배율, 여러 view, hysteresis, 표의 넣기·빼기다.
namespace rocks::test::mesh_lod_selection_tests_file {

constexpr double Tolerance = 1.0e-9;
constexpr double Radius = 100.0;
constexpr float StaticSizes[] = {1.0f, 0.5f, 0.25f};
constexpr SkinnedMeshLodThreshold SkinnedSizes[] = {{1.0f, 0.0f}, {0.5f, 0.1f}, {0.25f, 0.1f}};

bool Near(double value, double expected) noexcept {
    return math::Abs(value - expected) <= Tolerance;
}

// 원점에 있는 수평 90도 view다.
render::ViewDesc SquareView(int32 width, int32 height) noexcept {
    render::ViewDesc view;
    view.horizontalFov = math::Pi<double> * 0.5;
    view.renderSize = IntVec2(width, height);
    return view;
}

// 배율이 0.5인 view다. 화면 크기는 반지름 ÷ 거리다.
MeshLodView HalfView(const Vec3d& origin = Vec3d::Zero()) noexcept {
    MeshLodView view;
    view.origin = origin;
    return view;
}

// 화면 크기가 screenSize가 되는 자리다.
Vec3d At(double screenSize) noexcept {
    return Vec3d(Radius / screenSize, 0.0, 0.0);
}

int32 StaticLod(double screenSize, int32 minLod = 0, float scale = 1.0f,
                double distanceFactor = 1.0) noexcept {
    MeshLodView view = HalfView();
    view.lodDistanceFactor = distanceFactor;
    return SelectStaticMeshLod(Span<const MeshLodView>(&view, 1), At(screenSize), Radius,
                               StaticSizes, minLod, scale);
}

int32 SkinnedLod(double screenSize, int32 currentLod, float scale = 1.0f) noexcept {
    const MeshLodView view = HalfView();
    return SelectSkinnedMeshLod(Span<const MeshLodView>(&view, 1), At(screenSize), Radius,
                                SkinnedSizes, currentLod, scale);
}

// 목표 이상인 LOD 가운데 가장 거친 것이고, 없으면 처음 LOD다. 문턱의 차례가 뒤집혀도 번호로 고른다.
TEST(MeshLodSelection_IndirectMesh) {
    CHECK(SelectIndirectMeshLod(StaticSizes, 0, 3, 0.15f) == 2);
    CHECK(SelectIndirectMeshLod(StaticSizes, 0, 3, 0.25f) == 2);
    CHECK(SelectIndirectMeshLod(StaticSizes, 0, 3, 0.3f) == 1);
    CHECK(SelectIndirectMeshLod(StaticSizes, 0, 3, 1.0f) == 0);
    CHECK(SelectIndirectMeshLod(StaticSizes, 0, 3, 2.0f) == 0);
    // 처음 LOD보다 자세한 LOD는 고르지 않는다.
    CHECK(SelectIndirectMeshLod(StaticSizes, 1, 3, 1.0f) == 1);
    CHECK(SelectIndirectMeshLod(StaticSizes, 2, 3, 0.3f) == 2);
    // 앞에서부터 LOD 둘만 있다.
    CHECK(SelectIndirectMeshLod(StaticSizes, 0, 2, 0.15f) == 1);
    const float reversed[] = {0.1f, 0.05f, 0.5f, 0.02f};
    CHECK(SelectIndirectMeshLod(reversed, 0, 4, 0.15f) == 2);
    // 문턱이 없는 LOD는 0이다.
    CHECK(SelectIndirectMeshLod({}, 0, 3, 0.15f) == 0);
    CHECK(SelectIndirectMeshLod(Span<const float>(StaticSizes, 1), 0, 3, 0.15f) == 0);
}

TEST(MeshLodSelection_ScreenSize) {
    const Vec3d center(1000.0, 0.0, 0.0);
    // 90도면 가로 배율이 1이고, 넓은 화면은 세로 배율이 폭 ÷ 높이다. 큰 쪽의 절반이다.
    CHECK(Near(MeshScreenSize(MeshLodViewOf(SquareView(1000, 1000)), center, Radius), 0.1));
    CHECK(Near(MeshScreenSize(MeshLodViewOf(SquareView(2000, 1000)), center, Radius), 0.2));
    CHECK(Near(MeshScreenSize(MeshLodViewOf(SquareView(1000, 2000)), center, Radius), 0.1));
    CHECK(Near(MeshScreenSize(MeshLodViewOf(SquareView(0, 0)), center, Radius), 0.1));

    // 화각이 좁으면 커진다(60도 = √3배).
    render::ViewDesc narrow = SquareView(1000, 1000);
    narrow.horizontalFov = math::Pi<double> / 3.0;
    CHECK(Near(MeshScreenSize(MeshLodViewOf(narrow), center, Radius), 0.1 * math::Sqrt(3.0)));

    // 1 cm보다 가까우면 1 cm다.
    const MeshLodView square = MeshLodViewOf(SquareView(1000, 1000));
    CHECK(Near(MeshScreenSize(square, Vec3d::Zero(), Radius), Radius));
    CHECK(Near(MeshScreenSize(square, Vec3d(0.5, 0.0, 0.0), Radius), Radius));

    // 직교 투영은 거리와 상관없이 지름 ÷ 보이는 폭이다.
    render::ViewDesc flat = SquareView(1000, 1000);
    flat.projection = render::ViewProjection::Orthographic;
    flat.orthoWidth = 800.0;
    CHECK(Near(MeshScreenSize(MeshLodViewOf(flat), center, Radius), 0.25));
    CHECK(Near(MeshScreenSize(MeshLodViewOf(flat), center * 50.0, Radius), 0.25));
}

// 옆면은 구가 살짝 걸칠 때까지 안으로 본다. 90도 view에서 옆면은 대각선이다.
TEST(MeshLodSelection_MightShowMesh) {
    const MeshLodView square = MeshLodViewOf(SquareView(1000, 1000));
    const double touching = 1000.0 + Radius * math::Sqrt(2.0);
    CHECK(MightShowMesh(square, Vec3d(1000.0, 0.0, 0.0), Radius, 0.0));
    CHECK(MightShowMesh(square, Vec3d(1000.0, touching - 1.0, 0.0), Radius, 0.0));
    CHECK(!MightShowMesh(square, Vec3d(1000.0, touching + 1.0, 0.0), Radius, 0.0));
    CHECK(!MightShowMesh(square, Vec3d(1000.0, 0.0, -touching - 1.0), Radius, 0.0));
    CHECK(MightShowMesh(square, Vec3d(1000.0, 0.0, -touching - 1.0), Radius, 1.0));
    CHECK(!MightShowMesh(square, Vec3d(-1000.0, 0.0, 0.0), Radius, 0.0));
    CHECK(MightShowMesh(square, Vec3d(-10.0, 0.0, 0.0), Radius, 0.0));

    // 넓은 화면은 위아래가 좁다.
    const MeshLodView wide = MeshLodViewOf(SquareView(2000, 1000));
    CHECK(MightShowMesh(wide, Vec3d(1000.0, 900.0, 0.0), Radius, 0.0));
    CHECK(!MightShowMesh(wide, Vec3d(1000.0, 0.0, 900.0), Radius, 0.0));

    // 카메라를 돌리면 옆면도 돈다.
    render::ViewDesc turned = SquareView(1000, 1000);
    turned.cameraRotation = Rotator<double>(0.0, 90.0, 0.0);
    CHECK(MightShowMesh(MeshLodViewOf(turned), Vec3d(0.0, 1000.0, 0.0), Radius, 0.0));
    CHECK(!MightShowMesh(MeshLodViewOf(turned), Vec3d(1000.0, 0.0, 0.0), Radius, 0.0));

    render::ViewDesc flat = SquareView(2000, 1000);
    flat.projection = render::ViewProjection::Orthographic;
    flat.orthoWidth = 800.0;
    const MeshLodView ortho = MeshLodViewOf(flat);
    CHECK(MightShowMesh(ortho, Vec3d(5000.0, 499.0, 0.0), Radius, 0.0));
    CHECK(!MightShowMesh(ortho, Vec3d(5000.0, 501.0, 0.0), Radius, 0.0));
    CHECK(MightShowMesh(ortho, Vec3d(5000.0, 0.0, 299.0), Radius, 0.0));
    CHECK(!MightShowMesh(ortho, Vec3d(5000.0, 0.0, 301.0), Radius, 0.0));

    // 옆면을 모르는 view는 늘 든다고 한다.
    CHECK(MightShowMesh(HalfView(), Vec3d(-1000.0, 9000.0, 0.0), Radius, 0.0));
}

// 화면에 든 view 가운데 가장 큰 크기다. 더 가까워도 옆을 보는 view는 세지 않는다.
TEST(MeshLodSelection_ShownScreenSize) {
    const Vec3d center(1000.0, 0.0, 0.0);
    render::ViewDesc close = SquareView(1000, 1000);
    close.cameraLocation = Vec3d(900.0, 0.0, 0.0);
    close.cameraRotation = Rotator<double>(0.0, 180.0, 0.0);
    const MeshLodView views[] = {MeshLodViewOf(SquareView(1000, 1000)), MeshLodViewOf(close)};
    constexpr double SmallRadius = 10.0;
    CHECK(Near(ShownMeshScreenSize(views, center, SmallRadius, 0.0), 0.01));
    CHECK(Near(ShownMeshScreenSize(views, center, SmallRadius, 500.0), 0.1));
    CHECK(ShownMeshScreenSize(views, Vec3d(500.0, 5000.0, 0.0), SmallRadius, 0.0) < 0.0);
    CHECK(ShownMeshScreenSize({}, center, SmallRadius, 0.0) < 0.0);
}

TEST(MeshLodSelection_Static) {
    // 문턱보다 작아야 그 LOD다.
    CHECK(StaticLod(4.0) == 0 && StaticLod(0.501) == 0);
    CHECK(StaticLod(0.499) == 1 && StaticLod(0.251) == 1);
    CHECK(StaticLod(0.249) == 2 && StaticLod(0.001) == 2);

    // 최소 LOD보다 자세한 것은 고르지 않는다.
    CHECK(StaticLod(4.0, 1) == 1 && StaticLod(0.4, 1) == 1 && StaticLod(0.1, 1) == 2);
    CHECK(StaticLod(4.0, 2) == 2);

    // 문턱 배율: 2면 두 배 큰 화면 크기에서 바뀐다. view의 거리 배율도 같은 자리에 곱한다.
    CHECK(StaticLod(0.999, 0, 2.0f) == 1 && StaticLod(1.001, 0, 2.0f) == 0);
    CHECK(StaticLod(0.999, 0, 1.0f, 2.0) == 1 && StaticLod(0.499, 0, 2.0f, 0.25) == 0);

    // LOD가 하나거나 없으면 최소 LOD다.
    const MeshLodView view = HalfView();
    CHECK(SelectStaticMeshLod(Span<const MeshLodView>(&view, 1), At(0.001), Radius,
                              Span<const float>(StaticSizes, 1), 0, 1.0f) == 0);
    CHECK(SelectStaticMeshLod(Span<const MeshLodView>(&view, 1), At(0.001), Radius, {}, 0, 1.0f) ==
          0);
}

TEST(MeshLodSelection_FinestOfViews) {
    const Vec3d center = At(0.1);
    // 둘째 view에서는 화면 크기가 1이다.
    const MeshLodView views[] = {HalfView(), HalfView(center - Vec3d(Radius, 0.0, 0.0))};
    const Span<const MeshLodView> both(views, 2);
    const Span<const MeshLodView> away(views, 1);
    CHECK(SelectStaticMeshLod(away, center, Radius, StaticSizes, 0, 1.0f) == 2);
    CHECK(SelectStaticMeshLod(both, center, Radius, StaticSizes, 0, 1.0f) == 0);
    CHECK(SelectStaticMeshLod(both, center, Radius, StaticSizes, 1, 1.0f) == 1);
    CHECK(SelectSkinnedMeshLod(away, center, Radius, SkinnedSizes, 0, 1.0f) == 2);
    CHECK(SelectSkinnedMeshLod(both, center, Radius, SkinnedSizes, 0, 1.0f) == 0);

    CHECK(SelectStaticMeshLod({}, center, Radius, StaticSizes, 1, 1.0f) == NoMeshLod);
    CHECK(SelectSkinnedMeshLod({}, center, Radius, SkinnedSizes, 1, 1.0f) == NoMeshLod);
}

TEST(MeshLodSelection_SkinnedHysteresis) {
    // LOD 0에서 멀어질 때는 문턱 그대로다.
    CHECK(SkinnedLod(0.55, 0) == 0 && SkinnedLod(0.499, 0) == 1);
    // LOD 1로 바뀐 뒤에는 문턱에 0.1을 더한 곳까지 머문다.
    CHECK(SkinnedLod(0.55, 1) == 1 && SkinnedLod(0.599, 1) == 1 && SkinnedLod(0.601, 1) == 0);
    // LOD 1에서 LOD 2로 갈 때는 더하지 않고, LOD 2에서 돌아올 때 더한다.
    CHECK(SkinnedLod(0.3, 1) == 1 && SkinnedLod(0.249, 1) == 2);
    CHECK(SkinnedLod(0.3, 2) == 2 && SkinnedLod(0.351, 2) == 1);
    // LOD 2에서 한 번에 LOD 0으로도 간다.
    CHECK(SkinnedLod(0.601, 2) == 0);
}

TEST(MeshLodSelection_SkinnedRadiusScale) {
    // 반지름을 절반으로 보면 두 배 큰 화면 크기에서 바뀐다. 범위는 [0.25, 1]이다.
    CHECK(SkinnedLod(0.999, 0, 0.5f) == 1 && SkinnedLod(1.001, 0, 0.5f) == 0);
    CHECK(SkinnedLod(1.999, 0, 0.0f) == 1 && SkinnedLod(2.001, 0, 0.0f) == 0);
    CHECK(SkinnedLod(0.499, 0, 8.0f) == 1 && SkinnedLod(0.501, 0, 8.0f) == 0);

    // LOD 0의 문턱은 보지 않는다. LOD가 하나면 늘 0이다.
    const MeshLodView view = HalfView();
    CHECK(SelectSkinnedMeshLod(Span<const MeshLodView>(&view, 1), At(0.001), Radius,
                               Span<const SkinnedMeshLodThreshold>(SkinnedSizes, 1), 0, 1.0f) == 0);
}

MeshLodTableEntry Entry(double screenSize) noexcept {
    MeshLodTableEntry entry;
    entry.center = At(screenSize);
    entry.radius = Radius;
    entry.lodCount = 3;
    for (uint32 lod = 0; lod < entry.lodCount; ++lod) {
        entry.screenSizes[lod] = StaticSizes[lod];
    }

    return entry;
}

TEST(MeshLodTable_ReportsOnlyChanges) {
    SystemAllocator allocator;
    MeshLodTable table(allocator);
    REQUIRE(table.Set(5, Entry(2.0)) && table.Set(1, Entry(0.3)) && table.Set(9, Entry(0.1)));
    CHECK(table.Count() == 3);

    int32 lods[10] = {};
    int32 changes = 0;
    const MeshLodView view = HalfView();
    const auto select = [&](Span<const MeshLodView> views) noexcept {
        changes = 0;
        table.Select(views, 1.0f, [&](uint32 primitive, int32 lod) noexcept {
            lods[primitive] = lod;
            ++changes;
        });
    };
    select({});
    CHECK(changes == 0);
    select(Span<const MeshLodView>(&view, 1));
    CHECK(changes == 2 && lods[5] == 0 && lods[1] == 1 && lods[9] == 2);
    select(Span<const MeshLodView>(&view, 1));
    CHECK(changes == 0);
    // view가 없어지면 앞 값이 남는다.
    select({});
    CHECK(changes == 0);

    // 가운데 항목을 빼도 나머지가 제 번호로 남는다. 없는 번호를 빼는 것은 무동작이다.
    table.Remove(1);
    table.Remove(1);
    table.Remove(400);
    CHECK(table.Count() == 2);
    REQUIRE(table.Set(9, Entry(2.0)));
    MeshLodTableEntry away = Entry(0.1);
    away.lod = 1;
    REQUIRE(table.Set(5, away));
    CHECK(table.Count() == 2);
    select(Span<const MeshLodView>(&view, 1));
    CHECK(changes == 1 && lods[5] == 2);

    REQUIRE(table.Set(1, Entry(0.1)));
    select(Span<const MeshLodView>(&view, 1));
    CHECK(changes == 1 && lods[1] == 2);
}

// 할당에 실패한 항목은 없는 채로 남고 앞 항목은 그대로다.
TEST(MeshLodTable_AllocationFailures) {
    SystemAllocator system;
    const MeshLodView view = HalfView();
    bool succeeded = false;
    for (uint64 attempt = 1; !succeeded && attempt < 32; ++attempt) {
        NFailAllocator allocator(system);
        MeshLodTable table(allocator);
        REQUIRE(table.Set(0, Entry(0.1)));
        const uint32 before = table.Count();
        allocator.FailOnAttempt(attempt);
        succeeded = true;
        for (uint32 primitive = 1; succeeded && primitive < 40; ++primitive) {
            const uint32 count = table.Count();
            if (!table.Set(primitive, Entry(0.1))) {
                CHECK(table.Count() == count);
                table.Remove(primitive);
                CHECK(table.Count() == count);
                succeeded = false;
            }
        }

        allocator.DisableFailure();
        const uint32 left = table.Count();
        CHECK(left >= before);
        uint32 changes = 0;
        table.Select(Span<const MeshLodView>(&view, 1), 1.0f,
                     [&](uint32, int32 lod) noexcept { changes += lod == 2 ? 1u : 0u; });
        CHECK(changes == left);
        REQUIRE(table.Set(39, Entry(0.1)));
    }

    CHECK(succeeded);
}

} // namespace rocks::test::mesh_lod_selection_tests_file
