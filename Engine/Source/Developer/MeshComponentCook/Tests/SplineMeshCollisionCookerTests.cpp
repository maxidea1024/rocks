#include "SplineMeshCookTestSupport.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <LevelAssets/LevelAsset.generated.h>
#include <LevelAssets/LevelComponentTable.h>
#include <LevelAssetsEditor/LevelCook.h>
#include <LevelAssetsEditor/LevelEditing.h>
#include <MeshTools/MeshTypeHooks.h>
#include <Object/CookedLevelData.h>
#include <Physics/PhysicsShapeCook.h>
#include <Texture/Texture.generated.h>
#include <World/Physics/BodyGeometry.h>
#include <World/Physics/ConvexHullPoints.h>
#include <WorldIntegration/Components/SplineMeshCollision.h>
#include <WorldIntegration/Components/SplineMeshCookedCollision.h>

// 휘는 메시 충돌 쿠커 시험이다(Docs/Design/EngineRuntime 46.10절 시험 8): 쿠킹한 행을 실행 중
// 컴포넌트가 쓰고, 메시의 충돌 LOD와 복잡 충돌 메시를 따르고, 행이 없는 경우와 거부된 껍질, 키의
// 입력, 메시 소스의 재사용, 레벨 쿠킹의 끝단이다.
namespace spline_mesh_collision_cooker_tests_file {

using namespace rocks;

namespace {

using namespace rocks::test::spline_mesh_cook;

constexpr uint64 RoadId = 5611;
constexpr uint64 OtherRoadId = 5612;
constexpr uint64 ComplexId = 5613;
constexpr uint64 HeightsId = 5614;
constexpr uint64 PlainId = 5615;
// 충돌 LOD나 복잡 충돌 메시만 덮는 y다. 다른 메시는 y 0–100이다.
constexpr double WideY = 150.0;
constexpr double WideScale = 2.0;
constexpr double HeightTolerance = 0.5;

SplineCookMesh RoadMesh(uint64 id = RoadId) noexcept {
    SplineCookMesh mesh;
    mesh.id = id;
    return mesh;
}

// 비탈의 x에서 메시 원래 높이 0인 점의 높이다.
double SlopeAt(double x) noexcept {
    return x * SlopeHeight / SlopeLength;
}

// 행을 컴포넌트에 주고 쿠킹한 메시를 읽힌다(레벨 로드와 메시 로드의 순서).
bool UseRow(SplineCookScene& scene, ObjectHandle node, uint64 mesh,
            Span<const uint8> bytes) noexcept {
    StaticMeshLoadInfo info(scene.env.allocator);
    if (!scene.LoadCookedMesh(mesh, info)) {
        return false;
    }

    bool applied = false;
    return scene.WithSpline(node,
                            [&](SplineMeshComponent& component) noexcept {
                                CookedLevelDataReader reader(bytes);
                                applied = component.ReadCookedLevelData(reader).IsOk() &&
                                          component.ApplyLoadedMeshInfo(FixedId(mesh), info).IsOk();
                            }) &&
           applied && scene.runtime.world->Tick(1.0 / 60.0).IsOk();
}

} // namespace

// 쿠킹한 행의 키가 실행 중 컴포넌트의 곡선과 같고, 껍질은 실행 중에 휜 것과 같으며, 쿠킹 형상만
// 있는 메시로도 단순 충돌과 복잡 충돌이 비탈을 따른다. 같은 입력은 같은 byte다.
TEST(SplineMeshCook_RowMatchesRuntime) {
    SplineCookScene scene("spline-mesh-cook-row");
    const SplineCookMesh meshes[] = {RoadMesh()};
    REQUIRE(scene.Start(meshes));
    const ObjectHandle node = scene.AddSpline(RoadId);
    REQUIRE(!node.IsNull());
    Array<uint8> bytes(scene.env.allocator);
    REQUIRE(scene.Cook(node, bytes));
    REQUIRE(!bytes.IsEmpty());
    CHECK(scene.warnings.IsEmpty());
    Array<uint8> again(scene.env.allocator);
    REQUIRE(scene.Cook(node, again));
    REQUIRE(again.Size() == bytes.Size());
    CHECK(memcmp(again.Data(), bytes.Data(), bytes.Size()) == 0);

    auto row = SplineMeshCookedCollision::TryRead(bytes.View(), scene.env.allocator);
    REQUIRE(row);
    REQUIRE(row.Value()->elements.Size() == 1u && row.Value()->elements[0].cooked);
    REQUIRE(row.Value()->triangles);
    REQUIRE(UseRow(scene, node, RoadId, bytes.View()));
    REQUIRE(scene.WithSpline(node, [&](SplineMeshComponent& component) noexcept {
        CHECK(row.Value()->key ==
              SplineMeshCookedCollision::KeyOf(component.Curve(), FixedId(RoadId)));
        BodyShapeElement box =
            BodyShapeElement::Box(Vec3d(QuadSide * 0.5, QuadSide * 0.5, QuadBoxHalfHeight));
        box.center = Vec3d(QuadSide * 0.5, QuadSide * 0.5, 0.0);
        Array<BodyShapeElement> bent(scene.env.allocator);
        usize skipped = 0;
        REQUIRE(BendCollisionElements(component.Curve(), Span<const BodyShapeElement>(&box, 1),
                                      true, bent, skipped));
        REQUIRE(bent.Size() == 1u && bent[0].convex);
        CookedShape expected(scene.env.allocator);
        REQUIRE(CookConvexShape(bent[0].convex->points.View(), PhysicsSettings{}, expected));
        CHECK(row.Value()->elements[0].cooked->hash == expected.hash);
        const PrimitiveComponent& primitive = component;
        BodyGeometry geometry(scene.env.allocator);
        CHECK(primitive.BuildBodyGeometry(geometry));
        usize cooked = 0;
        for (const BodyShapeElement& element : geometry.View()) {
            cooked += element.cooked ? 1u : 0u;
        }

        CHECK(cooked == 2u);
    }));

    for (const double x : {250.0, 500.0, 750.0}) {
        double height = 0.0;
        REQUIRE(scene.HeightAt(x, QuadSide * 0.5, true, height));
        CHECK(fabs(height - SlopeAt(x)) < HeightTolerance);
        REQUIRE(scene.HeightAt(x, QuadSide * 0.5, false, height));
        // 상자의 윗면이다. 비탈에 세운 두께라 5 cm보다 조금 높다.
        CHECK(height > SlopeAt(x) + 4.5 && height < SlopeAt(x) + 6.5);
    }

    double height = 0.0;
    CHECK(!scene.HeightAt(500.0, WideY, true, height));
}

// 거울상으로 휘는 메시의 행은 실행 중에 찾는 것과 같은 번호를 싣는다. 뒤집히지 않으면 비어 있다.
TEST(SplineMeshCook_RowKeepsMirroredTriangles) {
    SplineCookScene scene("spline-mesh-cook-mirrored");
    const SplineCookMesh meshes[] = {RoadMesh()};
    REQUIRE(scene.Start(meshes));
    const ObjectHandle node = scene.AddSpline(RoadId);
    REQUIRE(!node.IsNull());
    // 그래픽 장치가 없는 프로파일은 소스 삼각형을 읽을 LOD 스트림을 비운다.
    String backend(scene.env.allocator);
    REQUIRE(backend.TryAssign("D3D12") &&
            scene.profile.graphicsBackends.TryPushBack(Move(backend)));
    StaticMeshLoadInfo info(scene.env.allocator);
    REQUIRE(scene.LoadCookedMesh(RoadId, info));
    if constexpr (ROCKS_BUILD_RELEASE != 0) {
        // Release는 소스 삼각형을 읽지 않아 견줄 번호가 없다.
        return;
    }

    REQUIRE(info.triangles);
    for (const bool mirrored : {false, true}) {
        SplineMeshParams params = SlopeParams();
        params.startScale = params.endScale = Vec2d(mirrored ? -1.0 : 1.0, 1.0);
        Array<uint32> expected(scene.env.allocator);
        REQUIRE(scene.WithSpline(node, [&](SplineMeshComponent& component) noexcept {
            CHECK(component.SetSpline(params));
            CHECK(FindMirroredTriangles(component.Curve(), *info.triangles, expected));
        }));
        CHECK(expected.IsEmpty() == !mirrored);
        Array<uint8> bytes(scene.env.allocator);
        REQUIRE(scene.Cook(node, bytes));
        auto row = SplineMeshCookedCollision::TryRead(bytes.View(), scene.env.allocator);
        REQUIRE(row && row.Value()->triangles);
        REQUIRE(row.Value()->mirroredTriangles.Size() == expected.Size());
        for (usize index = 0; index < expected.Size(); ++index) {
            CHECK(row.Value()->mirroredTriangles[index] == expected[index]);
        }
    }
}

// 삼각형은 메시의 충돌 LOD에서, 복잡 충돌 메시가 있으면 그 메시에서 온다. 키의 상자는 늘 자기
// 메시의 LOD 0이다.
TEST(SplineMeshCook_TrianglesFollowCollisionSource) {
    SplineCookScene scene("spline-mesh-cook-source");
    SplineCookMesh complex = RoadMesh(ComplexId);
    complex.scaleY[0] = WideScale;
    SplineCookMesh byLod = RoadMesh(RoadId);
    byLod.scaleY[1] = WideScale;
    byLod.lodForCollision = 1;
    SplineCookMesh byMesh = RoadMesh(OtherRoadId);
    byMesh.complex = ComplexId;
    const SplineCookMesh meshes[] = {complex, byLod, byMesh};
    REQUIRE(scene.Start(meshes));
    for (const uint64 mesh : {RoadId, OtherRoadId}) {
        const ObjectHandle node = scene.AddSpline(mesh);
        REQUIRE(!node.IsNull());
        Array<uint8> bytes(scene.env.allocator);
        REQUIRE(scene.Cook(node, bytes));
        REQUIRE(UseRow(scene, node, mesh, bytes.View()));
        double height = 0.0;
        REQUIRE(scene.HeightAt(500.0, WideY, true, height));
        CHECK(fabs(height - SlopeAt(500.0)) < HeightTolerance);
        CHECK(!scene.HeightAt(500.0, WideY, false, height));
        REQUIRE(scene.WithSpline(node, [](SplineMeshComponent& component) noexcept {
            CHECK(component.SetCollisionProfileName(StringView("NoCollision")));
        }));
        REQUIRE(scene.runtime.world->Tick(1.0 / 60.0));
    }
}

// 높이 그림으로 미는 메시의 행은 쿠킹한 메시와 같은 민 모양을 휜다. 미는 메시를 복잡 충돌로 쓰는
// 메시도 같다. 민 두께가 진행 축에 드는 곡선도 실행 중 컴포넌트가 행을 쓴다(상자가 다르면 키가
// 어긋난다).
TEST(SplineMeshCook_DisplacedMeshBendsItsCookedShape) {
    SplineCookScene scene("spline-mesh-cook-displaced");
    SplineCookMesh pushed = RoadMesh(RoadId);
    pushed.heights = HeightsId;
    SplineCookMesh byMesh = RoadMesh(OtherRoadId);
    byMesh.complex = RoadId;
    const SplineCookMesh meshes[] = {pushed, byMesh};
    REQUIRE(scene.Start(meshes));
    for (const uint64 mesh : {RoadId, OtherRoadId}) {
        const ObjectHandle node = scene.AddSpline(mesh);
        REQUIRE(!node.IsNull());
        Array<uint8> bytes(scene.env.allocator);
        REQUIRE(scene.Cook(node, bytes));
        CHECK(scene.warnings.IsEmpty());
        REQUIRE(UseRow(scene, node, mesh, bytes.View()));
        for (const double x : {250.0, 500.0, 750.0}) {
            double height = 0.0;
            REQUIRE(scene.HeightAt(x, QuadSide * 0.5, true, height));
            // 비탈에 수직으로 민 거리라 세로로는 조금 더 멀다.
            const double push = SlopeAt(x) - height;
            CHECK(push > QuadPush - HeightTolerance && push < QuadPush * 1.1);
        }

        REQUIRE(scene.WithSpline(node, [](SplineMeshComponent& component) noexcept {
            component.SetForwardAxis(SplineMeshAxis::Z);
        }));
        REQUIRE(scene.Cook(node, bytes));
        auto row = SplineMeshCookedCollision::TryRead(bytes.View(), scene.env.allocator);
        REQUIRE(row && row.Value()->triangles);
        REQUIRE(scene.WithSpline(node, [&](SplineMeshComponent& component) noexcept {
            CHECK(row.Value()->key ==
                  SplineMeshCookedCollision::KeyOf(component.Curve(), FixedId(mesh)));
            CHECK(component.SetCollisionProfileName(StringView("NoCollision")));
        }));
        REQUIRE(scene.runtime.world->Tick(1.0 / 60.0));
    }
}

// 쓸 일이 없는 행은 만들지 않는다. 메시를 읽지 않아도 아는 경우에는 읽지 않는다.
TEST(SplineMeshCook_SkipsUnusedRows) {
    SplineCookScene scene("spline-mesh-cook-skip");
    SplineCookMesh off = RoadMesh(OtherRoadId);
    off.profile = "NoCollision";
    SplineCookMesh bare = RoadMesh(ComplexId);
    bare.hasBox = false;
    bare.complexity = CollisionComplexity::SimpleAsComplex;
    const SplineCookMesh meshes[] = {RoadMesh(), off, bare};
    REQUIRE(scene.Start(meshes));
    const ObjectHandle node = scene.AddSpline(RoadId);
    REQUIRE(!node.IsNull());
    Array<uint8> bytes(scene.env.allocator);
    const auto cooksNothing = [&](ObjectHandle spline) noexcept {
        return scene.Cook(spline, bytes).IsOk() && bytes.IsEmpty();
    };
    REQUIRE(scene.WithSpline(node, [](SplineMeshComponent& component) noexcept {
        component.SetNeverNeedsCookedCollisionData(true);
    }));
    CHECK(cooksNothing(node));
    REQUIRE(scene.WithSpline(node, [](SplineMeshComponent& component) noexcept {
        component.SetNeverNeedsCookedCollisionData(false);
        CHECK(component.SetCollisionProfileName(StringView("NoCollision")));
    }));
    CHECK(cooksNothing(node));
    REQUIRE(scene.WithSpline(node, [&](SplineMeshComponent& component) noexcept {
        CHECK(component.SetCollisionProfileName(StringView("BlockAll")));
        CHECK(component.SetStaticMesh(SoftObjectRef<StaticMesh>(scene.env.allocator)));
    }));
    CHECK(cooksNothing(node));
    CHECK(scene.cooker.SourceBuildCount() == 0u);

    // 메시의 기본 충돌을 쓰면 메시의 profile이 정한다.
    const ObjectHandle inherits = scene.AddSpline(OtherRoadId);
    REQUIRE(!inherits.IsNull());
    REQUIRE(scene.Cook(inherits, bytes));
    CHECK(!bytes.IsEmpty());
    REQUIRE(scene.WithSpline(inherits, [](SplineMeshComponent& component) noexcept {
        component.SetUseDefaultCollision(true);
    }));
    CHECK(cooksNothing(inherits));

    // navmesh에 늘 형상을 내는 컴포넌트는 충돌이 꺼져 있어도 굽는다. 영향을 끄면 굽지 않는다.
    const ObjectHandle exported = scene.AddSpline(RoadId);
    REQUIRE(!exported.IsNull());
    REQUIRE(scene.WithSpline(exported, [](SplineMeshComponent& component) noexcept {
        CHECK(component.SetCollisionProfileName(StringView("NoCollision")));
    }));
    CHECK(cooksNothing(exported));
    const ObjectHandle offSplines[] = {exported, inherits};
    for (const ObjectHandle spline : offSplines) {
        const ContentHash quiet = scene.Key(spline);
        REQUIRE(scene.WithSpline(spline, [](SplineMeshComponent& component) noexcept {
            CHECK(component.SetNavigationGeometryExport(NavigationGeometryExport::Always));
        }));
        CHECK(scene.Key(spline) != quiet);
        REQUIRE(scene.Cook(spline, bytes));
        CHECK(!bytes.IsEmpty());
        REQUIRE(scene.WithSpline(spline, [](SplineMeshComponent& component) noexcept {
            component.SetCanEverAffectNavigation(false);
        }));
        CHECK(scene.Key(spline) == quiet);
        CHECK(cooksNothing(spline));
    }

    // 휠 형상도 삼각형도 없는 메시다. SimpleAsComplex는 단순 형상이 있어야 삼각형을 뺀다.
    const ObjectHandle empty = scene.AddSpline(ComplexId);
    REQUIRE(!empty.IsNull());
    REQUIRE(scene.EditMesh(ComplexId, [](StaticMesh& mesh) noexcept {
        CollisionSphere sphere;
        sphere.radius = 10.0f;
        CHECK(mesh.simpleCollision.spheres.TryPushBack(sphere));
    }));
    CHECK(cooksNothing(empty));

    // 없는 메시는 오류이고 그 메시를 알린다.
    const ObjectHandle missing = scene.AddSpline(NowhereId);
    REQUIRE(!missing.IsNull());
    CHECK(!scene.Cook(missing, bytes));
    CHECK(scene.failure.related == FixedId(NowhereId));
}

// 물리가 거부한 껍질은 빈 자리로 두고 경고한다. 나머지 형상은 그대로 굽는다.
TEST(SplineMeshCook_RefusedHullIsWarned) {
    SplineCookScene scene("spline-mesh-cook-refused");
    SplineCookMesh road = RoadMesh();
    road.hasBadHull = true;
    const SplineCookMesh meshes[] = {road};
    REQUIRE(scene.Start(meshes));
    const ObjectHandle node = scene.AddSpline(RoadId);
    REQUIRE(!node.IsNull());
    Array<uint8> bytes(scene.env.allocator);
    REQUIRE(scene.Cook(node, bytes));
    REQUIRE(scene.warnings.Size() == 1u);
    const CookDiagnostic& warning = scene.warnings[0];
    CHECK(warning.warning && warning.code == AssetDiagnosticCode::InvalidSource);
    CHECK(warning.asset == FixedId(SplineCookLevelId) && warning.related == FixedId(RoadId));
    CHECK(warning.setting == 1u);
    auto row = SplineMeshCookedCollision::TryRead(bytes.View(), scene.env.allocator);
    REQUIRE(row);
    REQUIRE(row.Value()->elements.Size() == 2u);
    CHECK(row.Value()->elements[0].cooked && !row.Value()->elements[1].cooked);
    CHECK(row.Value()->triangles);

    // 다시 굽지 않는 쿠킹도 같은 경고를 낸다.
    REQUIRE(scene.Report(node, bytes.View()));
    REQUIRE(scene.warnings.Size() == 1u);
    CHECK(scene.warnings[0].related == FixedId(RoadId) && scene.warnings[0].setting == 1u);
    // 거부된 껍질 하나가 남은 충돌을 없애지 않는다.
    REQUIRE(UseRow(scene, node, RoadId, bytes.View()));
    for (const bool complex : {true, false}) {
        double height = 0.0;
        REQUIRE(scene.HeightAt(500.0, QuadSide * 0.5, complex, height));
        CHECK(fabs(height - SlopeAt(500.0)) < 7.0);
    }
}

// 스플라인 값이 너무 커서 넘친 형상은 빼고 알린다. 레벨 쿠킹은 실패하지 않는다.
TEST(SplineMeshCook_OverflowingShapesAreWarned) {
    SplineCookScene scene("spline-mesh-cook-overflow");
    const SplineCookMesh meshes[] = {RoadMesh()};
    REQUIRE(scene.Start(meshes));
    const ObjectHandle node = scene.AddSpline(RoadId);
    REQUIRE(!node.IsNull());
    REQUIRE(scene.WithSpline(node, [](SplineMeshComponent& component) noexcept {
        SplineMeshParams params = SlopeParams();
        // 스플라인 값으로는 받지만 상자의 y(100)를 곱하면 물리의 한도를 넘는다.
        params.startScale = params.endScale = Vec2d(MaxBentCollisionCoordinate * 0.1, 1.0);
        CHECK(component.SetSpline(params));
    }));
    Array<uint8> bytes(scene.env.allocator);
    REQUIRE(scene.Cook(node, bytes));
    auto row = SplineMeshCookedCollision::TryRead(bytes.View(), scene.env.allocator);
    REQUIRE(row);
    CHECK(row.Value()->elements.IsEmpty() && row.Value()->skippedElements == 1u);
    CHECK(!row.Value()->triangles && row.Value()->hasRefusedTriangles);
    REQUIRE(scene.warnings.Size() == 2u);
    CHECK(scene.warnings[0].setting == StaticMeshCookedTriangleWarningSetting);
    CHECK(scene.warnings[1].setting == SplineMeshSkippedWarningSetting);
}

// 키는 결과를 바꾸는 값마다 바뀌고 되돌리면 돌아온다. 메시를 고치면 메시와 복잡 충돌 메시 어느
// 쪽이든 바뀐다.
TEST(SplineMeshCook_KeyFollowsInputs) {
    SplineCookScene scene("spline-mesh-cook-key");
    SplineCookMesh road = RoadMesh();
    road.complex = ComplexId;
    const SplineCookMesh meshes[] = {RoadMesh(ComplexId), road, RoadMesh(OtherRoadId)};
    REQUIRE(scene.Start(meshes));
    const ObjectHandle node = scene.AddSpline(RoadId);
    REQUIRE(!node.IsNull());
    const ContentHash base = scene.Key(node);
    CHECK(base == scene.Key(node));
    REQUIRE(scene.WithSpline(node, [](SplineMeshComponent& component) noexcept {
        SplineMeshParams params = SlopeParams();
        params.endPos.y = 1.0;
        CHECK(component.SetSpline(params));
    }));
    CHECK(scene.Key(node) != base);
    REQUIRE(scene.WithSpline(node, [](SplineMeshComponent& component) noexcept {
        CHECK(component.SetSpline(SlopeParams()));
        component.SetNeverNeedsCookedCollisionData(true);
    }));
    CHECK(scene.Key(node) != base);
    REQUIRE(scene.WithSpline(node, [](SplineMeshComponent& component) noexcept {
        component.SetNeverNeedsCookedCollisionData(false);
        component.SetUseDefaultCollision(true);
    }));
    CHECK(scene.Key(node) != base);
    REQUIRE(scene.WithSpline(node, [](SplineMeshComponent& component) noexcept {
        component.SetUseDefaultCollision(false);
        CHECK(component.SetCollisionProfileName(StringView("BlockAll")));
    }));
    CHECK(scene.Key(node) == base);

    const auto lift = [](StaticMesh& mesh) noexcept {
        mesh.simpleCollision.boxes[0].center.z += 1.0;
    };
    REQUIRE(scene.EditMesh(OtherRoadId, lift));
    CHECK(scene.Key(node) == base);
    REQUIRE(scene.EditMesh(ComplexId, lift));
    const ContentHash complexEdited = scene.Key(node);
    CHECK(complexEdited != base);
    REQUIRE(scene.EditMesh(RoadId, lift));
    CHECK(scene.Key(node) != complexEdited);

    // 레벨 키는 물리 설정을 따른다.
    const auto levelKey = [&]() noexcept {
        NuggetKeyWriter writer;
        CHECK(scene.cooker.WriteLevelKey(writer, scene.level, scene.project.index));
        auto key = writer.Finish();
        CHECK(key);
        return key ? key.Value() : ContentHash{};
    };
    const ContentHash level = levelKey();
    PhysicsSettings settings;
    settings.collisionMarginMax += 1.0f;
    REQUIRE(scene.cooker.SetPhysicsSettings(settings));
    CHECK(levelKey() != level);
    PhysicsSettings invalid;
    invalid.collisionMarginMax = -1.0f;
    const ContentHash changed = levelKey();
    CHECK(!scene.cooker.SetPhysicsSettings(invalid));
    CHECK(levelKey() == changed);
}

// 메시를 만들 때 원본을 읽는 에셋이 바뀌어도 키가 바뀐다: 복잡 충돌 메시와 그것을 미는 높이 그림.
// 메시와 관계없는 에셋은 바꾸지 않는다.
TEST(SplineMeshCook_KeyFollowsHeightMaps) {
    SplineCookScene scene("spline-mesh-cook-key-heights");
    // 높이 그림을 Build 의존으로 적는 hook이다.
    Array<AssetTypeHookRegistration> meshHooks(scene.env.allocator);
    REQUIRE(RegisterMeshTypeHooks(nullptr, scene.hooks, meshHooks));
    SplineCookMesh pushed = RoadMesh(ComplexId);
    pushed.heights = HeightsId;
    SplineCookMesh road = RoadMesh(RoadId);
    road.complex = ComplexId;
    const SplineCookMesh meshes[] = {pushed, road, RoadMesh(PlainId)};
    REQUIRE(scene.Start(meshes));
    // 저장이 의존의 종류를 정한다.
    const auto keep = [](StaticMesh&) noexcept {};
    REQUIRE((scene.EditMesh(ComplexId, keep) && scene.EditMesh(RoadId, keep)));
    const ObjectHandle node = scene.AddSpline(RoadId);
    const ObjectHandle direct = scene.AddSpline(ComplexId);
    const ObjectHandle plain = scene.AddSpline(PlainId);
    REQUIRE(!node.IsNull() && !direct.IsNull() && !plain.IsNull());
    const ContentHash before = scene.Key(node);
    const ContentHash directBefore = scene.Key(direct);
    const ContentHash plainBefore = scene.Key(plain);
    REQUIRE(scene.EditAsset<Texture2D>(
        HeightsId, [](Texture2D& texture) noexcept { texture.addressX = TextureAddress::Clamp; }));
    CHECK(scene.Key(node) != before);
    CHECK(scene.Key(direct) != directBefore);
    CHECK(scene.Key(plain) == plainBefore);
}

// 이어지는 같은 메시는 소스를 한 번만 만든다. 메시를 고치거나 다른 메시가 오면 다시 만든다.
TEST(SplineMeshCook_ReusesLastSource) {
    SplineCookScene scene("spline-mesh-cook-reuse");
    const SplineCookMesh meshes[] = {RoadMesh(), RoadMesh(OtherRoadId)};
    REQUIRE(scene.Start(meshes));
    const ObjectHandle first = scene.AddSpline(RoadId);
    const ObjectHandle second = scene.AddSpline(RoadId);
    const ObjectHandle other = scene.AddSpline(OtherRoadId);
    REQUIRE(!first.IsNull() && !second.IsNull() && !other.IsNull());
    Array<uint8> bytes(scene.env.allocator);
    REQUIRE(scene.Cook(first, bytes));
    REQUIRE(scene.Cook(second, bytes));
    CHECK(scene.cooker.SourceBuildCount() == 1u);
    REQUIRE(scene.Cook(other, bytes));
    CHECK(scene.cooker.SourceBuildCount() == 2u);
    REQUIRE(scene.Cook(first, bytes));
    CHECK(scene.cooker.SourceBuildCount() == 3u);
    Array<uint8> before(scene.env.allocator);
    REQUIRE(before.TryAppend(bytes.View()));
    REQUIRE(scene.EditMesh(
        RoadId, [](StaticMesh& mesh) noexcept { mesh.simpleCollision.boxes[0].size.z = 50.0; }));
    REQUIRE(scene.Cook(first, bytes));
    CHECK(scene.cooker.SourceBuildCount() == 4u);
    CHECK(bytes.Size() != before.Size() || memcmp(bytes.Data(), before.Data(), before.Size()) != 0);
}

// 레벨 쿠킹의 끝단: 저장한 레벨의 휘는 메시마다 편집 행 없이 행 하나가 쿠킹 패키지에 들고, 다른
// 정적 메시와 충돌이 꺼진 휘는 메시에는 없다. 안쪽 레벨로 구울 때의 키는 메시의 지문을 따른다.
TEST(SplineMeshCook_LevelCarriesRows) {
    SplineCookScene scene("spline-mesh-cook-level");
    const SplineCookMesh meshes[] = {RoadMesh()};
    REQUIRE(scene.Start(meshes));
    auto path = ParseLogicalPath(scene.env.allocator, "/Game/Maps/Road");
    REQUIRE(path);
    REQUIRE(NewLevelAsset(scene.env.allocator, *scene.set, scene.env.types, path.Value(),
                          FixedId(SplineCookLevelId)));
    ContentHash runtimeKey{};
    {
        WorldDesc desc;
        desc.name = "SplineMeshCookLevel";
        desc.kind = WorldKind::Editor;
        desc.context = {0x53504c43ull, 1};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        World world(scene.env.allocator, scene.env.types, desc);
        REQUIRE(world.Initialize());
        auto opened = OpenLevel(scene.env.allocator, *scene.set, world, FixedId(SplineCookLevelId));
        REQUIRE(opened);
        SpawnParams params;
        params.level = opened.Value().level;
        auto holder = world.SpawnActorDeferred<StaticMeshActor>(params);
        REQUIRE(holder);
        auto road = world.AddComponent<SplineMeshComponent>(holder.Value());
        auto silent = world.AddComponent<SplineMeshComponent>(holder.Value());
        auto straight = world.AddComponent<StaticMeshComponent>(holder.Value());
        REQUIRE(road && silent && straight);
        SoftObjectRef<StaticMesh> reference(scene.env.allocator);
        REQUIRE(reference.TryAssign(FixedId(RoadId), {}));
        for (const ObjectHandle node : {road.Value(), silent.Value()}) {
            REQUIRE(
                world.With<SplineMeshComponent>(node, [&](SplineMeshComponent& component) noexcept {
                    CHECK(component.SetStaticMesh(reference));
                    CHECK(component.SetSpline(SlopeParams()));
                    CHECK(component.SetCollisionProfileName(
                        StringView(node == road.Value() ? "BlockAll" : "NoCollision")));
                }));
        }

        REQUIRE(world.With<StaticMeshComponent>(straight.Value(),
                                                [&](StaticMeshComponent& component) noexcept {
                                                    CHECK(component.SetStaticMesh(reference));
                                                }));
        REQUIRE(world.FinishSpawning(holder.Value()));
        REQUIRE(SaveLevel(scene.env.allocator, *scene.set, scene.lock, world, opened.Value().level,
                          FixedId(SplineCookLevelId)));
        StaticMeshLoadInfo info(scene.env.allocator);
        REQUIRE(scene.LoadCookedMesh(RoadId, info));
        REQUIRE(world.With<SplineMeshComponent>(
            road.Value(), [&](SplineMeshComponent& component) noexcept {
                CHECK(component.ApplyLoadedMeshInfo(FixedId(RoadId), info));
                runtimeKey = SplineMeshCookedCollision::KeyOf(component.Curve(), FixedId(RoadId));
            }));
        REQUIRE(world.Shutdown());
    }

    const EditorPackageInfo* opened = scene.set->Find(FixedId(SplineCookLevelId));
    auto entry = scene.project.index.FindById(FixedId(SplineCookLevelId));
    REQUIRE(opened != nullptr && entry);
    uint64 opens = 0;
    EditorDependencyOpener opener(*scene.set, opens);
    MemoryPackageSink sink(scene.env.allocator);
    CookContext context;
    context.allocator = &scene.env.allocator;
    context.registry = &scene.set->Registry();
    context.access = scene.set->Registry().OwnerAccess();
    context.package = opened->package;
    context.entry = entry.Value();
    context.index = &scene.project.index;
    context.hooks = &scene.hooks;
    context.profile = &scene.profile;
    context.cookerVersion = 1;
    context.bulkSource = opened->store;
    context.sink = &sink;
    context.failure = &scene.failure;
    context.warnings = &scene.warnings;
    context.dependencies = &opener;
    LevelCookProcessor processor(scene.env.allocator);
    REQUIRE(
        processor.AddComponentDataCooker(GeneratedType<SplineMeshComponent>::Id(), scene.cooker));
    REQUIRE(processor.Cook(context));
    CHECK(scene.warnings.IsEmpty());

    UniquePtr<ObjectRegistry> registry = MakeLoadRegistry(scene.env, ++scene.loads);
    REQUIRE(registry.Get() != nullptr);
    LoadedCookedLevel loaded;
    REQUIRE(LoadCooked(scene.env, *registry, sink.Bytes(), loaded));
    const LevelAsset* cooked = Pointer<LevelAsset>(*registry, loaded.asset);
    REQUIRE(cooked != nullptr && cooked->componentData.Size() == 1u);
    const LevelComponentData& row = cooked->componentData[0];
    CHECK(row.type == GeneratedType<SplineMeshComponent>::Id());
    Array<uint8> bytes(scene.env.allocator);
    bool inPackage = false;
    REQUIRE(CookedBulkBytes(scene.env, *registry, loaded, sink.Bytes(), {}, row.data, row.codec,
                            row.rawBytes, bytes, inPackage));
    auto collision = SplineMeshCookedCollision::TryRead(bytes.View(), scene.env.allocator);
    REQUIRE(collision);
    CHECK(collision.Value()->key == runtimeKey);

    const auto embeddedKey = [&]() noexcept {
        NuggetKeyWriter writer;
        auto level = scene.project.index.FindById(FixedId(SplineCookLevelId));
        CHECK(level &&
              scene.cooker.WriteEmbeddedLevelKey(writer, *level.Value(), scene.project.index));
        auto key = writer.Finish();
        CHECK(key);
        return key ? key.Value() : ContentHash{};
    };
    const ContentHash before = embeddedKey();
    REQUIRE(scene.EditMesh(
        RoadId, [](StaticMesh& mesh) noexcept { mesh.simpleCollision.boxes[0].size.z = 50.0; }));
    CHECK(embeddedKey() != before);
}

} // namespace spline_mesh_collision_cooker_tests_file
