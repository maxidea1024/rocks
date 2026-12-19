#include <MeshTools/Import/BasicShapeMesh.h>

#include <Core/Containers/HashSet.h>
#include <Core/Math/MathUtility.h>
#include <MeshSource/MeshSourceValidation.h>

// 기본 도형 기하다(Docs/Design/RocksStrata 36.3절 24 STD228).
namespace rocks {

namespace {

constexpr StringView BasicShapeNames[BasicShapeCount] = {"Cube", "Sphere", "Cylinder", "Cone",
                                                         "Plane"};
// 원뿔 옆 법선의 z 성분(반지름 ÷ 높이 = 50 ÷ 100)이다.
constexpr float BasicShapeConeSlope = BasicShapeHalfSize / BasicShapeSize;
// 두께 0 상자의 두께다(UE 실행 상자 반폭 하한 UE_KINDA_SMALL_NUMBER의 두 배 — UnrealExchange 5장).
constexpr double BasicShapePlaneBoxThickness = 2.0e-4;
// 한 다각형의 최대 코너 수다(뚜껑 — 둘레 조각 수).
constexpr usize BasicShapeMaxPolygonCorners = BasicShapeSides;

// 코너 하나의 재료다(정점·법선·UV).
struct ShapeCorner {
    uint32 vertex = 0;
    Vec3 normal{};
    Vec2 uv{};
};

// 메시 짓기 도우미다(속성 번호·변 중복 제거).
class ShapeWriter {
public:
    explicit ShapeWriter(MeshSource& mesh) noexcept : mesh_(mesh), edges_(mesh.GetAllocator()) {
    }

    Result<void> Begin() noexcept {
        auto normal = mesh_.AddAttribute(MeshElement::Corner, MeshAttributeName::Normal,
                                         MeshValueType::Vec3, 1);
        if (!normal) {
            return Result<void>::Failure(normal.Error());
        }

        auto uv = mesh_.AddAttribute(MeshElement::Corner, MeshAttributeName::TexCoord,
                                     MeshValueType::Vec2, 1);
        if (!uv) {
            return Result<void>::Failure(uv.Error());
        }

        auto slot = mesh_.AddAttribute(MeshElement::PolygonGroup,
                                       MeshAttributeName::MaterialSlotName, MeshValueType::Name, 1);
        if (!slot) {
            return Result<void>::Failure(slot.Error());
        }

        normal_ = normal.Value();
        uv_ = uv.Value();
        auto group = mesh_.AddPolygonGroup();
        if (!group) {
            return Result<void>::Failure(group.Error());
        }

        return mesh_.SetNameValue(slot.Value(), 0, group.Value(), BasicShapeSlotName);
    }

    Result<uint32> Vertex(const Vec3& position) noexcept {
        return mesh_.AddVertex(position);
    }

    // 다각형 하나를 더한다. outward는 바깥 방향이다 — 첫 세 코너의 감김이 바깥에서 앞면이
    // 아니면(RenderBase 11.3절: cross(b − a, c − a)·n < 0이 앞면) 둘레를 거꾸로 돈다.
    Result<void> Polygon(Span<const ShapeCorner> corners, const Vec3& outward) noexcept {
        const usize count = corners.Size();
        if (count < 3 || count > BasicShapeMaxPolygonCorners) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        const Span<const Vec3> positions = mesh_.Positions();
        const Vec3 a = positions[corners[0].vertex];
        const Vec3 b = positions[corners[1].vertex];
        const Vec3 c = positions[corners[2].vertex];
        const bool reverse = Dot(Cross(b - a, c - a), outward) > 0.0f;
        uint32 made[BasicShapeMaxPolygonCorners] = {};
        uint32 vertices[BasicShapeMaxPolygonCorners] = {};
        for (usize side = 0; side < count; ++side) {
            const ShapeCorner& corner = corners[reverse ? count - 1 - side : side];
            auto added = mesh_.AddCorner(corner.vertex);
            if (!added) {
                return Result<void>::Failure(added.Error());
            }

            made[side] = added.Value();
            vertices[side] = corner.vertex;
            mesh_.SetVec3(normal_, 0, made[side], corner.normal);
            mesh_.SetVec2(uv_, 0, made[side], corner.uv);
        }

        for (usize side = 0; side < count; ++side) {
            if (auto edge = Edge(vertices[side], vertices[(side + 1) % count]); !edge) {
                return edge;
            }
        }

        auto polygon = mesh_.AddPolygon(Span<const uint32>(made, count), 0);
        if (!polygon) {
            return Result<void>::Failure(polygon.Error());
        }

        for (usize fan = 1; fan + 1 < count; ++fan) {
            if (auto triangle =
                    mesh_.AddTriangle(made[0], made[fan], made[fan + 1], polygon.Value());
                !triangle) {
                return Result<void>::Failure(triangle.Error());
            }
        }

        return Result<void>::Success();
    }

private:
    Result<void> Edge(uint32 a, uint32 b) noexcept {
        const uint32 low = a < b ? a : b;
        const uint32 high = a < b ? b : a;
        auto added = edges_.Add((static_cast<uint64>(low) << 32) | high);
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        if (added.Value() == InsertOutcome::AlreadyPresent) {
            return Result<void>::Success();
        }

        auto edge = mesh_.AddEdge(a, b);
        return edge ? Result<void>::Success() : Result<void>::Failure(edge.Error());
    }

    MeshSource& mesh_;
    HashSet<uint64> edges_;
    uint32 normal_ = MeshNoAttribute;
    uint32 uv_ = MeshNoAttribute;
};

// 둘레 각 i의 (cos, sin)이다(조각 수 BasicShapeSides — i = BasicShapeSides는 0과 같은 자리).
Vec2 ShapeRingDirection(uint32 index) noexcept {
    const float angle = math::TwoPi<float> * static_cast<float>(index % BasicShapeSides) /
                        static_cast<float>(BasicShapeSides);
    return Vec2(math::Cos(angle), math::Sin(angle));
}

// UV는 면을 바깥에서 Z 위로 볼 때 오른쪽이 +u, 아래가 +v다(UE 화면 UV — 그림이 뒤집히지 않는다).
// 바깥에서 볼 때 오른쪽은 각이 줄어드는 쪽이라 둘레 u는 1 − 각 ÷ 2π다(이음매 끝 i =
// BasicShapeSides가 0).
float ShapeRingU(uint32 index) noexcept {
    return 1.0f - static_cast<float>(index) / static_cast<float>(BasicShapeSides);
}

// 평면 면 UV다. 법선 normal 쪽에서 볼 때 오른쪽·위 축(UE 카메라 오른쪽·위 — 옆면은 (n.y, −n.x, 0)·
// +Z, +Z 면은 +Y·+X, −Z 면은 +Y·−X)으로 u = 오른쪽 ÷ 100 + 0.5, v = −위 ÷ 100 + 0.5다.
Vec2 ShapeFaceUv(const Vec3& position, const Vec3& normal) noexcept {
    Vec3 right(normal.y, -normal.x, 0.0f);
    Vec3 up(0.0f, 0.0f, 1.0f);
    if (normal.z > 0.5f) {
        right = Vec3(0.0f, 1.0f, 0.0f);
        up = Vec3(1.0f, 0.0f, 0.0f);
    } else if (normal.z < -0.5f) {
        right = Vec3(0.0f, 1.0f, 0.0f);
        up = Vec3(-1.0f, 0.0f, 0.0f);
    }

    return Vec2(Dot(position, right) / BasicShapeSize + 0.5f,
                -Dot(position, up) / BasicShapeSize + 0.5f);
}

Result<void> BuildCube(MeshSource& mesh, ShapeWriter& writer) noexcept {
    uint32 corners[8] = {};
    for (uint32 index = 0; index < 8; ++index) {
        const Vec3 position((index & 1) != 0 ? BasicShapeHalfSize : -BasicShapeHalfSize,
                            (index & 2) != 0 ? BasicShapeHalfSize : -BasicShapeHalfSize,
                            (index & 4) != 0 ? BasicShapeHalfSize : -BasicShapeHalfSize);
        auto vertex = writer.Vertex(position);
        if (!vertex) {
            return Result<void>::Failure(vertex.Error());
        }

        corners[index] = vertex.Value();
    }

    // 면마다 법선 축과 둘레 네 꼭짓점(번호 비트: x 1·y 2·z 4)이다. UV는 위치에서 푼다(ShapeFaceUv).
    struct CubeFace {
        Vec3 normal;
        uint32 quad[4];
    };

    const CubeFace faces[6] = {
        {Vec3(1.0f, 0.0f, 0.0f), {1, 3, 7, 5}}, {Vec3(-1.0f, 0.0f, 0.0f), {2, 0, 4, 6}},
        {Vec3(0.0f, 1.0f, 0.0f), {3, 2, 6, 7}}, {Vec3(0.0f, -1.0f, 0.0f), {0, 1, 5, 4}},
        {Vec3(0.0f, 0.0f, 1.0f), {4, 5, 7, 6}}, {Vec3(0.0f, 0.0f, -1.0f), {2, 3, 1, 0}}};
    for (const CubeFace& face : faces) {
        ShapeCorner quad[4];
        for (uint32 side = 0; side < 4; ++side) {
            const uint32 vertex = corners[face.quad[side]];
            quad[side] = {vertex, face.normal, ShapeFaceUv(mesh.Positions()[vertex], face.normal)};
        }

        if (auto added = writer.Polygon(Span<const ShapeCorner>(quad, 4), face.normal); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> BuildPlane(ShapeWriter& writer) noexcept {
    const Vec3 positions[4] = {Vec3(-BasicShapeHalfSize, -BasicShapeHalfSize, 0.0f),
                               Vec3(BasicShapeHalfSize, -BasicShapeHalfSize, 0.0f),
                               Vec3(BasicShapeHalfSize, BasicShapeHalfSize, 0.0f),
                               Vec3(-BasicShapeHalfSize, BasicShapeHalfSize, 0.0f)};
    const Vec3 up(0.0f, 0.0f, 1.0f);
    ShapeCorner quad[4];
    for (uint32 side = 0; side < 4; ++side) {
        auto vertex = writer.Vertex(positions[side]);
        if (!vertex) {
            return Result<void>::Failure(vertex.Error());
        }

        quad[side] = {vertex.Value(), up, ShapeFaceUv(positions[side], up)};
    }

    return writer.Polygon(Span<const ShapeCorner>(quad, 4), up);
}

Result<void> BuildSphere(ShapeWriter& writer) noexcept {
    // 극 둘과 위도 고리(BasicShapeSphereRings − 1개, 고리마다 BasicShapeSides 정점)다.
    auto top = writer.Vertex(Vec3(0.0f, 0.0f, BasicShapeHalfSize));
    auto bottom = writer.Vertex(Vec3(0.0f, 0.0f, -BasicShapeHalfSize));
    if (!top || !bottom) {
        return Result<void>::Failure(!top ? top.Error() : bottom.Error());
    }

    constexpr uint32 rings = BasicShapeSphereRings - 1;
    uint32 first = 0;
    for (uint32 ring = 0; ring < rings; ++ring) {
        const float polar = math::Pi<float> * static_cast<float>(ring + 1) /
                            static_cast<float>(BasicShapeSphereRings);
        const float z = math::Cos(polar) * BasicShapeHalfSize;
        const float radius = math::Sin(polar) * BasicShapeHalfSize;
        for (uint32 side = 0; side < BasicShapeSides; ++side) {
            const Vec2 direction = ShapeRingDirection(side);
            auto vertex = writer.Vertex(Vec3(direction.x * radius, direction.y * radius, z));
            if (!vertex) {
                return Result<void>::Failure(vertex.Error());
            }

            if (ring == 0 && side == 0) {
                first = vertex.Value();
            }
        }
    }

    const auto ringVertex = [first](uint32 ring, uint32 side) noexcept {
        return first + ring * BasicShapeSides + side % BasicShapeSides;
    };
    const auto corner = [](uint32 vertex, const Vec3& position, float u, float v) noexcept {
        return ShapeCorner{vertex, position / BasicShapeHalfSize, Vec2(u, v)};
    };
    const auto ringPosition = [](uint32 ring, uint32 side) noexcept {
        const float polar = math::Pi<float> * static_cast<float>(ring + 1) /
                            static_cast<float>(BasicShapeSphereRings);
        const Vec2 direction = ShapeRingDirection(side);
        const float radius = math::Sin(polar) * BasicShapeHalfSize;
        return Vec3(direction.x * radius, direction.y * radius,
                    math::Cos(polar) * BasicShapeHalfSize);
    };
    const auto ringV = [](uint32 ring) noexcept {
        return static_cast<float>(ring + 1) / static_cast<float>(BasicShapeSphereRings);
    };

    for (uint32 side = 0; side < BasicShapeSides; ++side) {
        const float u0 = ShapeRingU(side);
        const float u1 = ShapeRingU(side + 1);
        const float middle = (u0 + u1) * 0.5f;
        const Vec3 p0 = ringPosition(0, side);
        const Vec3 p1 = ringPosition(0, side + 1);
        // 위 극: 극 코너는 조각 가운데 u다.
        const ShapeCorner cap[3] = {
            corner(top.Value(), Vec3(0.0f, 0.0f, BasicShapeHalfSize), middle, 0.0f),
            corner(ringVertex(0, side), p0, u0, ringV(0)),
            corner(ringVertex(0, side + 1), p1, u1, ringV(0))};
        if (auto added = writer.Polygon(Span<const ShapeCorner>(cap, 3), (p0 + p1) * 0.5f);
            !added) {
            return added;
        }

        for (uint32 ring = 0; ring + 1 < rings; ++ring) {
            const Vec3 a = ringPosition(ring, side);
            const Vec3 b = ringPosition(ring, side + 1);
            const Vec3 c = ringPosition(ring + 1, side + 1);
            const Vec3 d = ringPosition(ring + 1, side);
            const ShapeCorner quad[4] = {
                corner(ringVertex(ring, side), a, u0, ringV(ring)),
                corner(ringVertex(ring, side + 1), b, u1, ringV(ring)),
                corner(ringVertex(ring + 1, side + 1), c, u1, ringV(ring + 1)),
                corner(ringVertex(ring + 1, side), d, u0, ringV(ring + 1))};
            if (auto added =
                    writer.Polygon(Span<const ShapeCorner>(quad, 4), (a + b + c + d) * 0.25f);
                !added) {
                return added;
            }
        }

        const Vec3 q0 = ringPosition(rings - 1, side);
        const Vec3 q1 = ringPosition(rings - 1, side + 1);
        const ShapeCorner base[3] = {
            corner(bottom.Value(), Vec3(0.0f, 0.0f, -BasicShapeHalfSize), middle, 1.0f),
            corner(ringVertex(rings - 1, side + 1), q1, u1, ringV(rings - 1)),
            corner(ringVertex(rings - 1, side), q0, u0, ringV(rings - 1))};
        if (auto added = writer.Polygon(Span<const ShapeCorner>(base, 3), (q0 + q1) * 0.5f);
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// 고리 정점 BasicShapeSides개를 z 높이·반지름 50으로 더하고 첫 번호를 돌려준다.
Result<uint32> AddShapeRing(ShapeWriter& writer, float z) noexcept {
    uint32 first = 0;
    for (uint32 side = 0; side < BasicShapeSides; ++side) {
        const Vec2 direction = ShapeRingDirection(side);
        auto vertex = writer.Vertex(
            Vec3(direction.x * BasicShapeHalfSize, direction.y * BasicShapeHalfSize, z));
        if (!vertex) {
            return vertex;
        }

        if (side == 0) {
            first = vertex.Value();
        }
    }

    return Result<uint32>::Success(first);
}

// 고리 first의 평면 뚜껑(법선 ±Z — normalZ)이다.
Result<void> AddShapeCap(MeshSource& mesh, ShapeWriter& writer, uint32 first,
                         float normalZ) noexcept {
    const Vec3 normal(0.0f, 0.0f, normalZ);
    ShapeCorner cap[BasicShapeSides];
    for (uint32 side = 0; side < BasicShapeSides; ++side) {
        const uint32 vertex = first + side;
        cap[side] = {vertex, normal, ShapeFaceUv(mesh.Positions()[vertex], normal)};
    }

    return writer.Polygon(Span<const ShapeCorner>(cap, BasicShapeSides), normal);
}

Result<void> BuildCylinder(MeshSource& mesh, ShapeWriter& writer) noexcept {
    auto lower = AddShapeRing(writer, -BasicShapeHalfSize);
    if (!lower) {
        return Result<void>::Failure(lower.Error());
    }

    auto upper = AddShapeRing(writer, BasicShapeHalfSize);
    if (!upper) {
        return Result<void>::Failure(upper.Error());
    }

    for (uint32 side = 0; side < BasicShapeSides; ++side) {
        const uint32 next = (side + 1) % BasicShapeSides;
        const Vec2 d0 = ShapeRingDirection(side);
        const Vec2 d1 = ShapeRingDirection(side + 1);
        const Vec3 n0(d0.x, d0.y, 0.0f);
        const Vec3 n1(d1.x, d1.y, 0.0f);
        const float u0 = ShapeRingU(side);
        const float u1 = ShapeRingU(side + 1);
        const ShapeCorner quad[4] = {{upper.Value() + side, n0, Vec2(u0, 0.0f)},
                                     {upper.Value() + next, n1, Vec2(u1, 0.0f)},
                                     {lower.Value() + next, n1, Vec2(u1, 1.0f)},
                                     {lower.Value() + side, n0, Vec2(u0, 1.0f)}};
        if (auto added = writer.Polygon(Span<const ShapeCorner>(quad, 4), n0 + n1); !added) {
            return added;
        }
    }

    if (auto top = AddShapeCap(mesh, writer, upper.Value(), 1.0f); !top) {
        return top;
    }

    return AddShapeCap(mesh, writer, lower.Value(), -1.0f);
}

Result<void> BuildCone(MeshSource& mesh, ShapeWriter& writer) noexcept {
    auto ring = AddShapeRing(writer, -BasicShapeHalfSize);
    if (!ring) {
        return Result<void>::Failure(ring.Error());
    }

    auto apex = writer.Vertex(Vec3(0.0f, 0.0f, BasicShapeHalfSize));
    if (!apex) {
        return Result<void>::Failure(apex.Error());
    }

    const auto slopeNormal = [](float angleIndex) noexcept {
        const float angle = math::TwoPi<float> * angleIndex / static_cast<float>(BasicShapeSides);
        return Vec3(math::Cos(angle), math::Sin(angle), BasicShapeConeSlope)
            .NormalizedOr(Vec3(0.0f, 0.0f, 1.0f));
    };

    for (uint32 side = 0; side < BasicShapeSides; ++side) {
        const uint32 next = (side + 1) % BasicShapeSides;
        const Vec3 n0 = slopeNormal(static_cast<float>(side));
        const Vec3 n1 = slopeNormal(static_cast<float>(side + 1));
        const Vec3 middle = slopeNormal(static_cast<float>(side) + 0.5f);
        const float u0 = ShapeRingU(side);
        const float u1 = ShapeRingU(side + 1);
        const ShapeCorner triangle[3] = {{apex.Value(), middle, Vec2((u0 + u1) * 0.5f, 0.0f)},
                                         {ring.Value() + next, n1, Vec2(u1, 1.0f)},
                                         {ring.Value() + side, n0, Vec2(u0, 1.0f)}};
        if (auto added = writer.Polygon(Span<const ShapeCorner>(triangle, 3), middle); !added) {
            return added;
        }
    }

    return AddShapeCap(mesh, writer, ring.Value(), -1.0f);
}

// 둘레 점 hull 삼각형을 바깥 감김으로 더한다(Polygon과 같은 부호 규칙).
Result<void> AddHullTriangle(ConvexGeometry& hull, uint32 a, uint32 b, uint32 c,
                             const Vec3d& outward) noexcept {
    const Vec3d pa = hull.vertices[a];
    const Vec3d pb = hull.vertices[b];
    const Vec3d pc = hull.vertices[c];
    const bool reverse = Dot(Cross(pb - pa, pc - pa), outward) > 0.0;
    const uint32 order[3] = {a, reverse ? c : b, reverse ? b : c};
    for (const uint32 index : order) {
        if (auto pushed = hull.indices.TryPushBack(index); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

// Cylinder(apex 없음)·Cone(apex 있음) hull이다: 아래 고리, 위 고리 또는 꼭짓점.
Result<void> BuildRoundHull(bool cone, ConvexGeometry& hull) noexcept {
    for (uint32 layer = 0; layer < (cone ? 1u : 2u); ++layer) {
        const double z = layer == 0 ? -BasicShapeHalfSize : BasicShapeHalfSize;
        for (uint32 side = 0; side < BasicShapeSides; ++side) {
            const Vec2 direction = ShapeRingDirection(side);
            if (auto pushed = hull.vertices.TryPushBack(
                    Vec3d(direction.x * BasicShapeHalfSize, direction.y * BasicShapeHalfSize, z));
                !pushed) {
                return pushed;
            }
        }
    }

    const uint32 lower = 0;
    const uint32 upper = BasicShapeSides;
    if (cone) {
        if (auto pushed = hull.vertices.TryPushBack(Vec3d(0.0, 0.0, BasicShapeHalfSize)); !pushed) {
            return pushed;
        }
    }

    for (uint32 side = 0; side < BasicShapeSides; ++side) {
        const uint32 next = (side + 1) % BasicShapeSides;
        const Vec2 d = ShapeRingDirection(side);
        const Vec3d out(d.x, d.y, 0.0);
        if (cone) {
            if (auto added = AddHullTriangle(hull, lower + side, lower + next, upper, out);
                !added) {
                return added;
            }

            continue;
        }

        if (auto added = AddHullTriangle(hull, lower + side, lower + next, upper + next, out);
            !added) {
            return added;
        }

        if (auto added = AddHullTriangle(hull, lower + side, upper + next, upper + side, out);
            !added) {
            return added;
        }
    }

    // 뚜껑은 고리 0번 부채꼴이다(아래 −Z, Cylinder는 위 +Z도).
    for (uint32 side = 1; side + 1 < BasicShapeSides; ++side) {
        if (auto added =
                AddHullTriangle(hull, lower, lower + side, lower + side + 1, Vec3d(0.0, 0.0, -1.0));
            !added) {
            return added;
        }

        if (cone) {
            continue;
        }

        if (auto added =
                AddHullTriangle(hull, upper, upper + side, upper + side + 1, Vec3d(0.0, 0.0, 1.0));
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace

StringView BasicShapeName(BasicShape shape) noexcept {
    const auto index = static_cast<uint32>(shape);
    return index < BasicShapeCount ? BasicShapeNames[index] : StringView();
}

bool FindBasicShape(StringView name, BasicShape& out) noexcept {
    for (uint32 index = 0; index < BasicShapeCount; ++index) {
        if (BasicShapeNames[index] == name) {
            out = static_cast<BasicShape>(index);
            return true;
        }
    }

    return false;
}

Result<void> BuildBasicShapeMesh(BasicShape shape, MeshSource& mesh) noexcept {
    if (mesh.Count(MeshElement::Vertex) != 0 || mesh.AttributeCount() != 0 ||
        mesh.Count(MeshElement::PolygonGroup) != 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ShapeWriter writer(mesh);
    if (auto begun = writer.Begin(); !begun) {
        return begun;
    }

    Result<void> built = Result<void>::Success();
    switch (shape) {
    case BasicShape::Cube:
        built = BuildCube(mesh, writer);
        break;
    case BasicShape::Sphere:
        built = BuildSphere(writer);
        break;
    case BasicShape::Cylinder:
        built = BuildCylinder(mesh, writer);
        break;
    case BasicShape::Cone:
        built = BuildCone(mesh, writer);
        break;
    case BasicShape::Plane:
        built = BuildPlane(writer);
        break;
    default:
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!built) {
        return built;
    }

    return ValidateMeshSource(mesh);
}

Result<void> BuildBasicShapeCollision(BasicShape shape, SimpleCollision& collision,
                                      Array<ConvexGeometry>& convexes) noexcept {
    if (collision.ElementCount() != 0 || !convexes.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    switch (shape) {
    case BasicShape::Cube: {
        CollisionBox box;
        box.size = Vec3d(BasicShapeSize, BasicShapeSize, BasicShapeSize);
        return collision.boxes.TryPushBack(box);
    }
    case BasicShape::Sphere: {
        CollisionSphere sphere;
        sphere.radius = BasicShapeHalfSize;
        return collision.spheres.TryPushBack(sphere);
    }
    case BasicShape::Plane: {
        CollisionBox box;
        box.size = Vec3d(BasicShapeSize, BasicShapeSize, BasicShapePlaneBoxThickness);
        return collision.boxes.TryPushBack(box);
    }
    case BasicShape::Cylinder:
    case BasicShape::Cone: {
        auto hull = convexes.TryEmplaceBack(convexes.GetAllocator());
        if (!hull) {
            return Result<void>::Failure(hull.Error());
        }

        if (auto built = BuildRoundHull(shape == BasicShape::Cone, *hull.Value()); !built) {
            return built;
        }

        return collision.convexes.TryPushBack(CollisionConvex{});
    }
    default:
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }
}

} // namespace rocks
