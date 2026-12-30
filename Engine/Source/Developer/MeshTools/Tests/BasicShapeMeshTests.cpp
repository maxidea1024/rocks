#include <Core/Math/IntVector.h>
#include <Core/Containers/HashMap.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <MeshSource/MeshSourceValidation.h>
#include <MeshTools/Import/BasicShapeMesh.h>
#include <MeshTools/LightmapUvCheck.h>
#include <MeshTools/StaticMeshBuilder.h>
#include <TestSupport/Test.h>

// 기본 도형 기하 시험이다(Docs/Design/RocksStrata 36.3절 24 STD228·36.4절): 이름 찾기, 도형마다
// 검증·크기·바깥 앞면 감김·단위 법선·UV 범위·이음매, 도형별 모양(Cube 코너 24, Sphere 법선 = 위치 ÷
// 50, Plane 법선 +Z), 빈 메시가 아니면 거절, 단순 충돌 종류와 hull 감김.

using namespace rocks;

namespace basic_shape_mesh_tests_file {

namespace {

constexpr float ShapeTolerance = 1.0e-4f;
// 면 법선(넓이의 두 배 길이)에 곱한 거리의 허용 오차다.
constexpr double HullPlaneTolerance = 1.0e-2;
constexpr BasicShape AllShapes[BasicShapeCount] = {BasicShape::Cube,     BasicShape::Sphere,
                                                   BasicShape::Cylinder, BasicShape::Cone,
                                                   BasicShape::Plane,    BasicShape::ShaderBall};

bool NearFloat(float a, float b, float tolerance = ShapeTolerance) noexcept {
    return math::Abs(a - b) <= tolerance;
}

// 삼각형마다 바깥 앞면인지(RenderBase 11.3절: 코너 법선 평균 n에 cross(b − a, c − a)·n < 0)다.
bool AllTrianglesFrontFacing(const MeshSource& mesh, uint32 normal) noexcept {
    const Span<const Vec3> positions = mesh.Positions();
    const Span<const uint32> cornerVertices = mesh.CornerVertices();
    for (const MeshTriangleCorners& triangle : mesh.TriangleCorners()) {
        const uint32 corners[3] = {triangle.corners[0], triangle.corners[1], triangle.corners[2]};
        const Vec3 a = positions[cornerVertices[corners[0]]];
        const Vec3 b = positions[cornerVertices[corners[1]]];
        const Vec3 c = positions[cornerVertices[corners[2]]];
        const Vec3 average = mesh.GetVec3(normal, 0, corners[0]) +
                             mesh.GetVec3(normal, 0, corners[1]) +
                             mesh.GetVec3(normal, 0, corners[2]);
        if (!(Dot(Cross(b - a, c - a), average) < 0.0f)) {
            return false;
        }
    }

    return true;
}

} // namespace

TEST(BasicShape_NamesRoundTrip) {
    for (const BasicShape shape : AllShapes) {
        BasicShape found = BasicShape::Plane;
        CHECK(FindBasicShape(BasicShapeName(shape), found));
        CHECK(found == shape);
    }

    BasicShape untouched = BasicShape::Cone;
    CHECK(!FindBasicShape("cube", untouched));
    CHECK(!FindBasicShape("Torus", untouched));
    CHECK(!FindBasicShape("", untouched));
    CHECK(untouched == BasicShape::Cone);
    CHECK(BasicShapeName(BasicShape::Cylinder) == StringView("Cylinder"));
}

TEST(BasicShape_MeshesAreValidFrontFacingAndSized) {
    SystemAllocator allocator;
    for (const BasicShape shape : AllShapes) {
        MeshSource mesh(allocator);
        REQUIRE(BuildBasicShapeMesh(shape, mesh));
        CHECK(ValidateMeshSource(mesh).IsOk());
        CHECK(mesh.Count(MeshElement::PolygonGroup) == 1);
        CHECK(!mesh.TriangleCorners().IsEmpty());

        // 크기: 원점 중심 100 cm(Plane은 z = 0).
        Vec3 low(1.0e9f, 1.0e9f, 1.0e9f);
        Vec3 high(-1.0e9f, -1.0e9f, -1.0e9f);
        for (const Vec3& position : mesh.Positions()) {
            low = Vec3(math::Min(low.x, position.x), math::Min(low.y, position.y),
                       math::Min(low.z, position.z));
            high = Vec3(math::Max(high.x, position.x), math::Max(high.y, position.y),
                        math::Max(high.z, position.z));
        }

        CHECK(NearFloat(low.x, -BasicShapeHalfSize) && NearFloat(high.x, BasicShapeHalfSize));
        CHECK(NearFloat(low.y, -BasicShapeHalfSize) && NearFloat(high.y, BasicShapeHalfSize));
        if (shape == BasicShape::Plane) {
            CHECK(low.z == 0.0f && high.z == 0.0f);
        } else {
            CHECK(NearFloat(low.z, -BasicShapeHalfSize) && NearFloat(high.z, BasicShapeHalfSize));
        }

        const uint32 normal = mesh.FindAttribute(MeshElement::Corner, MeshAttributeName::Normal);
        const uint32 uv = mesh.FindAttribute(MeshElement::Corner, MeshAttributeName::TexCoord);
        const uint32 slot =
            mesh.FindAttribute(MeshElement::PolygonGroup, MeshAttributeName::MaterialSlotName);
        REQUIRE(normal != MeshNoAttribute);
        REQUIRE(uv != MeshNoAttribute);
        REQUIRE(slot != MeshNoAttribute);
        CHECK(mesh.NameValue(slot, 0, 0) == BasicShapeSlotName);
        CHECK(AllTrianglesFrontFacing(mesh, normal));
        for (uint32 corner = 0; corner < mesh.Count(MeshElement::Corner); ++corner) {
            const Vec3 n = mesh.GetVec3(normal, 0, corner);
            CHECK(NearFloat(Dot(n, n), 1.0f));
            const Vec2 value = mesh.GetVec2(uv, 0, corner);
            CHECK(value.x >= -ShapeTolerance && value.x <= 1.0f + ShapeTolerance);
            CHECK(value.y >= -ShapeTolerance && value.y <= 1.0f + ShapeTolerance);
        }
    }
}

TEST(BasicShape_ShapeDetails) {
    SystemAllocator allocator;

    // Cube: 정점 8, 면마다 코너 4(각진 모서리), 면 6.
    MeshSource cube(allocator);
    REQUIRE(BuildBasicShapeMesh(BasicShape::Cube, cube));
    CHECK(cube.Count(MeshElement::Vertex) == 8);
    CHECK(cube.Count(MeshElement::Corner) == 24);
    CHECK(cube.Count(MeshElement::Polygon) == 6);
    CHECK(cube.TriangleCorners().Size() == 12);

    // Sphere: 코너 법선 = 위치 ÷ 50, 극 둘 + 고리 15 × 32.
    MeshSource sphere(allocator);
    REQUIRE(BuildBasicShapeMesh(BasicShape::Sphere, sphere));
    CHECK(sphere.Count(MeshElement::Vertex) == 2 + (BasicShapeSphereRings - 1) * BasicShapeSides);
    const uint32 sphereNormal =
        sphere.FindAttribute(MeshElement::Corner, MeshAttributeName::Normal);
    for (uint32 corner = 0; corner < sphere.Count(MeshElement::Corner); ++corner) {
        const Vec3 position = sphere.Positions()[sphere.CornerVertices()[corner]];
        const Vec3 n = sphere.GetVec3(sphereNormal, 0, corner);
        CHECK(NearFloat(n.x, position.x / BasicShapeHalfSize) &&
              NearFloat(n.y, position.y / BasicShapeHalfSize) &&
              NearFloat(n.z, position.z / BasicShapeHalfSize));
    }

    // Plane: 코너 4, 법선 +Z, UV는 오른쪽 +Y·아래 +X(위에서 볼 때 — STD228 평면 면).
    MeshSource plane(allocator);
    REQUIRE(BuildBasicShapeMesh(BasicShape::Plane, plane));
    CHECK(plane.Count(MeshElement::Corner) == 4);
    const uint32 planeNormal = plane.FindAttribute(MeshElement::Corner, MeshAttributeName::Normal);
    const uint32 planeUv = plane.FindAttribute(MeshElement::Corner, MeshAttributeName::TexCoord);
    for (uint32 corner = 0; corner < 4; ++corner) {
        const Vec3 position = plane.Positions()[plane.CornerVertices()[corner]];
        const Vec3 n = plane.GetVec3(planeNormal, 0, corner);
        CHECK(n.x == 0.0f && n.y == 0.0f && n.z == 1.0f);
        const Vec2 value = plane.GetVec2(planeUv, 0, corner);
        CHECK(NearFloat(value.x, position.y / BasicShapeSize + 0.5f));
        CHECK(NearFloat(value.y, -position.x / BasicShapeSize + 0.5f));
    }

    // Cylinder·Cone: 둘레 고리 + 뚜껑. Cone 꼭짓점 하나.
    MeshSource cylinder(allocator);
    REQUIRE(BuildBasicShapeMesh(BasicShape::Cylinder, cylinder));
    CHECK(cylinder.Count(MeshElement::Vertex) == BasicShapeSides * 2);
    CHECK(cylinder.Count(MeshElement::Polygon) == BasicShapeSides + 2);
    MeshSource cone(allocator);
    REQUIRE(BuildBasicShapeMesh(BasicShape::Cone, cone));
    CHECK(cone.Count(MeshElement::Vertex) == BasicShapeSides + 1);
    CHECK(cone.Count(MeshElement::Polygon) == BasicShapeSides + 1);
}

// ShaderBall: 닫힌 회전체다. 모든 변이 삼각형 둘을 나누고, 홈의 가장자리는 각지고 공과 받침은
// 매끄럽다.
TEST(BasicShape_ShaderBallIsClosedAndSmooth) {
    SystemAllocator allocator;
    MeshSource ball(allocator);
    REQUIRE(BuildBasicShapeMesh(BasicShape::ShaderBall, ball));
    // 닫힌 구면 위상이다(V − E + F = 2).
    CHECK(ball.Count(MeshElement::Vertex) + ball.Count(MeshElement::Polygon) ==
          ball.Count(MeshElement::Edge) + 2);
    // 모든 변을 삼각형 둘이 나누고(닫힌 면), 두 삼각형은 변을 반대로 지난다(감김이 같다).
    Array<IntVec2> uses(allocator);
    REQUIRE(uses.TryResize(ball.Count(MeshElement::Edge)));
    // 두 꼭짓점(작은 번호 먼저)으로 변 번호를 찾는다.
    const auto edgeKey = [](uint32 first, uint32 second) noexcept {
        return (static_cast<uint64>(math::Min(first, second)) << 32) | math::Max(first, second);
    };
    HashMap<uint64, usize> edges(allocator);
    REQUIRE(edges.Reserve(uses.Size()));
    for (usize edge = 0; edge < uses.Size(); ++edge) {
        REQUIRE(edges.Insert(edgeKey(ball.Edges()[edge].first, ball.Edges()[edge].second),
                             usize{edge}));
    }

    for (uint32 polygon = 0; polygon < ball.Count(MeshElement::Polygon); ++polygon) {
        const Span<const uint32> corners = ball.PolygonCorners(polygon);
        for (usize index = 0; index < corners.Size(); ++index) {
            const uint32 from = ball.CornerVertices()[corners[index]];
            const uint32 to = ball.CornerVertices()[corners[(index + 1) % corners.Size()]];
            const usize* edge = edges.Find(edgeKey(from, to));
            REQUIRE(edge != nullptr);
            ++(ball.Edges()[*edge].first == from ? uses[*edge].x : uses[*edge].y);
        }
    }

    for (const IntVec2& use : uses) {
        CHECK(use == IntVec2(1, 1));
    }

    const uint32 normal = ball.FindAttribute(MeshElement::Corner, MeshAttributeName::Normal);
    const Vec3 center(0.0f, 0.0f, 10.0f);
    uint32 onBall = 0;
    // 홈 위쪽 가장자리(위 극에서 98°)의 코너다. 공의 법선과 홈 벽의 법선으로 나뉜다.
    const float lipAngle = math::DegreesToRadians(98.0f);
    const float lipZ = 10.0f + 40.0f * math::Cos(lipAngle);
    uint32 lipBall = 0;
    uint32 lipWall = 0;
    for (uint32 corner = 0; corner < ball.Count(MeshElement::Corner); ++corner) {
        const Vec3 position = ball.Positions()[ball.CornerVertices()[corner]];
        const Vec3 fromCenter = position - center;
        const Vec3 n = ball.GetVec3(normal, 0, corner);
        // 위쪽 공은 홈 위에 있다. 법선이 중심에서 뻗는다.
        if (position.z > 10.0f) {
            ++onBall;
            CHECK(NearFloat(fromCenter.Length(), 40.0f, 1.0e-3f));
            CHECK(NearFloat(Dot(n, fromCenter), 40.0f, 1.0e-3f));
        }

        if (NearFloat(position.z, lipZ, 1.0e-3f) &&
            NearFloat(fromCenter.Length(), 40.0f, 1.0e-3f)) {
            const float outward = Dot(n, fromCenter) / 40.0f;
            CHECK(NearFloat(outward, 1.0f) || NearFloat(outward, 0.0f));
            ++(outward > 0.5f ? lipBall : lipWall);
        }

        // 바닥은 평평하다.
        if (position.x == 0.0f && position.y == 0.0f && position.z < 0.0f) {
            CHECK(NearFloat(n.z, -1.0f));
        }
    }

    CHECK(onBall > 0);
    CHECK(lipBall > 0 && lipWall == lipBall);
}

TEST(BasicShape_RejectsNonEmptyMesh) {
    SystemAllocator allocator;
    MeshSource mesh(allocator);
    REQUIRE(mesh.AddVertex(Vec3()));
    CHECK(BuildBasicShapeMesh(BasicShape::Cube, mesh).Error() == ErrorCode::InvalidArgument);
}

TEST(BasicShape_Collision) {
    SystemAllocator allocator;
    for (const BasicShape shape : AllShapes) {
        SimpleCollision collision(allocator);
        Array<ConvexGeometry> convexes(allocator);
        REQUIRE(BuildBasicShapeCollision(shape, collision, convexes));
        CHECK(collision.ElementCount() == 1);
        switch (shape) {
        case BasicShape::Cube:
            REQUIRE(collision.boxes.Size() == 1);
            CHECK(collision.boxes[0].size == Vec3d(100.0, 100.0, 100.0));
            break;
        case BasicShape::Sphere:
            REQUIRE(collision.spheres.Size() == 1);
            CHECK(collision.spheres[0].radius == 50.0f);
            break;
        case BasicShape::Plane:
            REQUIRE(collision.boxes.Size() == 1);
            CHECK(collision.boxes[0].size.x == 100.0 && collision.boxes[0].size.y == 100.0);
            CHECK(collision.boxes[0].size.z > 0.0 && collision.boxes[0].size.z < 1.0e-3);
            break;
        default: {
            // 볼록 hull: 삼각형이 모두 바깥을 본다(중심이 모든 면의 안쪽 — RenderBase 부호).
            REQUIRE(collision.convexes.Size() == 1);
            REQUIRE(convexes.Size() == 1);
            const ConvexGeometry& hull = convexes[0];
            if (shape != BasicShape::ShaderBall) {
                CHECK(hull.vertices.Size() ==
                      (shape == BasicShape::Cone ? BasicShapeSides + 1 : BasicShapeSides * 2));
            }

            REQUIRE(hull.indices.Size() % 3 == 0);
            for (usize index = 0; index < hull.indices.Size(); index += 3) {
                const Vec3d a = hull.vertices[hull.indices[index]];
                const Vec3d b = hull.vertices[hull.indices[index + 1]];
                const Vec3d c = hull.vertices[hull.indices[index + 2]];
                const Vec3d centroid = (a + b + c) / 3.0;
                // 바깥 방향 ≈ 삼각형 중심(원점이 도형 안) — cross·바깥 < 0이 바깥 앞면.
                CHECK(Dot(Cross(b - a, c - a), centroid) < 0.0);
                // 볼록이다: 어떤 정점도 면 바깥에 없다.
                const Vec3d outward = Cross(c - a, b - a);
                for (const Vec3d& vertex : hull.vertices) {
                    CHECK(Dot(outward, vertex - a) <= HullPlaneTolerance);
                }
            }
        }
        }
    }

    SimpleCollision used(allocator);
    Array<ConvexGeometry> convexes(allocator);
    REQUIRE(BuildBasicShapeCollision(BasicShape::Cube, used, convexes));
    CHECK(BuildBasicShapeCollision(BasicShape::Cube, used, convexes).Error() ==
          ErrorCode::InvalidArgument);
}

// 빌드가 짓는 채널 1은 라이트맵에 쓸 수 있다. UV 0은 Cube에서 면이 겹쳐 쓸 수 없다.
TEST(BasicShape_LightmapUvsDoNotOverlap) {
    SystemAllocator allocator;
    for (const BasicShape shape : AllShapes) {
        MeshSource mesh(allocator);
        REQUIRE(BuildBasicShapeMesh(shape, mesh));
        const StringView slot = BasicShapeSlotName;
        StaticMeshBuildInput input;
        input.source = &mesh;
        input.slotNames = Span<const StringView>(&slot, 1);
        input.settings.recomputeNormals = false;
        StaticMeshBuildResult built(allocator);
        REQUIRE(BuildStaticMeshLod(input, built));
        const auto lightmap =
            CheckLightmapUvs(built, static_cast<uint32>(input.settings.dstLightmapIndex));
        REQUIRE(lightmap);
        CHECK(lightmap.Value().status == LightmapUvCheckStatus::Ok);
        const auto surface = CheckLightmapUvs(built, 0);
        REQUIRE(surface);
        CHECK((shape != BasicShape::Cube || surface.Value().status == LightmapUvCheckStatus::Bad));
    }
}

} // namespace basic_shape_mesh_tests_file
