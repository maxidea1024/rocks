// Polyte 묶음의 메시 만들기 시험이다(Docs/Design/Terrain 16.4절, 16.10절 TN15f2).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <MeshSource/MeshSource.h>
#include <MeshSource/MeshSourceValidation.h>
#include <MeshTools/StaticMeshBuilder.h>
#include <Terrain/Edit/TerrainComponentEditData.h>
#include <Terrain/Polyte/TerrainPolyteGroups.h>
#include <Terrain/TerrainEngineAssetIds.h>
#include <Terrain/TerrainHeightCodec.h>
#include <TerrainTools/Polyte/TerrainPolyteMesh.h>
#include <TerrainTools/RenderData/TerrainRenderData.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

namespace rocks::test::terrain_polyte_mesh_tests_file {

namespace {

constexpr int32 SmallQuads = 7;
constexpr int32 SplitQuads = 14;
constexpr uint64 MaxAttempts = 4096;

// 정점마다 다른 높이와 법선이다. x, y는 지형의 절대 quad 좌표라서 맞닿은 component의 값이 같다.
uint16 SampleHeight(int32 x, int32 y) noexcept {
    return static_cast<uint16>(32768 + (x * 37 + y * 91 + x * y * 5) % 1500);
}

TerrainPackedNormal SampleNormal(int32 x, int32 y) noexcept {
    return {static_cast<uint8>(100 + (x * 3 + 60) % 50),
            static_cast<uint8>(100 + (y * 7 + 140) % 50)};
}

struct TestComponent {
    IntVec2 cell{};
    TerrainComponentEditData data;

    int32 Quads() const noexcept {
        return data.componentSizeQuads;
    }

    bool Create(IntVec2 at, int32 quads) noexcept {
        auto made = TerrainComponentEditData::TryCreate(quads);
        if (!made) {
            return false;
        }

        cell = at;
        data = Move(made.Value());
        for (int32 y = 0; y <= quads; ++y) {
            for (int32 x = 0; x <= quads; ++x) {
                const IntVec2 place = cell * quads + IntVec2(x, y);
                const TerrainPackedNormal normal = SampleNormal(place.x, place.y);
                const usize vertex = Vertex(x, y);
                data.merged.heights[vertex] = SampleHeight(place.x, place.y);
                data.merged.normalX[vertex] = normal.x;
                data.merged.normalY[vertex] = normal.y;
            }
        }

        return true;
    }

    usize Vertex(int32 x, int32 y) const noexcept {
        return static_cast<usize>(y) * static_cast<usize>(Quads() + 1) + x;
    }

    // 구멍 weight를 weight(x, y)로 채운다.
    template <typename Weight>
    bool Paint(Weight&& weight) noexcept {
        TerrainMergedWeights holes;
        holes.layerInfo = EngineTerrainHoleLayerId;
        if (!holes.weights.TryResize(data.VertexCount())) {
            return false;
        }

        for (int32 y = 0; y <= Quads(); ++y) {
            for (int32 x = 0; x <= Quads(); ++x) {
                holes.weights[Vertex(x, y)] = weight(x, y);
            }
        }

        data.merged.weights.Clear();
        return data.merged.weights.TryPushBack(Move(holes)).IsOk();
    }

    TerrainPolyteSource Source() const noexcept {
        return {cell, &data};
    }
};

struct TestCorner {
    Vec3 position{};
    Vec3 normal{};
    Vec3 tangent{};
    Vec2 uvs[TerrainPolyteMesh::UvChannelCount] = {};
    float binormalSign = 0.0f;
};

TestCorner ReadCorner(const MeshSource& mesh, uint32 corner) noexcept {
    TestCorner out;
    out.position = mesh.Positions()[mesh.CornerVertices()[corner]];
    const auto find = [&](StringView name) noexcept {
        return mesh.FindAttribute(MeshElement::Corner, name);
    };
    out.normal = mesh.GetVec3(find(MeshAttributeName::Normal), 0, corner);
    out.tangent = mesh.GetVec3(find(MeshAttributeName::Tangent), 0, corner);
    out.binormalSign = mesh.GetFloat(find(MeshAttributeName::BinormalSign), 0, corner);
    for (uint32 channel = 0; channel < TerrainPolyteMesh::UvChannelCount; ++channel) {
        out.uvs[channel] = mesh.GetVec2(find(MeshAttributeName::TexCoord), channel, corner);
    }

    return out;
}

// 위에서 본 삼각형의 넓이 두 배다. 앞면이 위를 보면 양수다(시계 방향이 앞면이다).
double UpwardArea(const Vec3& a, const Vec3& b, const Vec3& c) noexcept {
    return (static_cast<double>(c.x) - a.x) * (static_cast<double>(b.y) - a.y) -
           (static_cast<double>(b.x) - a.x) * (static_cast<double>(c.y) - a.y);
}

double TriangleArea(const MeshSource& mesh, uint32 triangle, Vec3& center) noexcept {
    const MeshTriangleCorners& corners = mesh.TriangleCorners()[triangle];
    const Vec3 a = mesh.Positions()[mesh.CornerVertices()[corners.corners[0]]];
    const Vec3 b = mesh.Positions()[mesh.CornerVertices()[corners.corners[1]]];
    const Vec3 c = mesh.Positions()[mesh.CornerVertices()[corners.corners[2]]];
    center = (a + b + c) / 3.0f;
    return UpwardArea(a, b, c);
}

bool IsNear(double left, double right, double tolerance) noexcept {
    return math::Abs(left - right) <= tolerance;
}

bool IsNear(const Vec3& left, const Vec3& right) noexcept {
    return IsNear(left.x, right.x, 1e-6) && IsNear(left.y, right.y, 1e-6) &&
           IsNear(left.z, right.z, 1e-6);
}

// UE GenerateMarchingSquaresGeometry의 표다(L/Private/LandscapeEdit.cpp:3938–4020). 구현의 점
// 차례와 다르므로 남은 넓이만 견준다. 0–3은 모서리, 4–7은 변 0–3이다.
double UeCellArea(const float (&weights)[4]) noexcept {
    struct UeCase {
        int32 points[6];
        int32 pointCount;
        int32 triangles;
        int32 indices[12];
    };
    constexpr UeCase Cases[16] = {{{}, 0, 0, {}},
                                  {{0, 4, 7}, 3, 1, {0, 1, 2}},
                                  {{3, 7, 6}, 3, 1, {0, 1, 2}},
                                  {{0, 4, 6, 3}, 4, 2, {0, 1, 2, 0, 2, 3}},
                                  {{2, 6, 5}, 3, 1, {0, 1, 2}},
                                  {{0, 4, 5, 2, 6, 7}, 6, 4, {0, 1, 5, 1, 2, 5, 2, 4, 5, 2, 3, 4}},
                                  {{3, 7, 5, 2}, 4, 2, {0, 1, 2, 0, 2, 3}},
                                  {{0, 4, 5, 2, 3}, 5, 3, {0, 1, 2, 0, 2, 3, 0, 3, 4}},
                                  {{1, 5, 4}, 3, 1, {0, 1, 2}},
                                  {{0, 1, 5, 7}, 4, 2, {0, 1, 2, 0, 2, 3}},
                                  {{1, 5, 6, 3, 7, 4}, 6, 4, {0, 1, 5, 1, 2, 5, 2, 4, 5, 2, 3, 4}},
                                  {{1, 5, 6, 3, 0}, 5, 3, {0, 1, 2, 0, 2, 3, 0, 3, 4}},
                                  {{2, 6, 4, 1}, 4, 2, {0, 1, 2, 0, 2, 3}},
                                  {{2, 6, 7, 0, 1}, 5, 3, {0, 1, 2, 0, 2, 3, 0, 3, 4}},
                                  {{3, 7, 4, 1, 2}, 5, 3, {0, 1, 2, 0, 2, 3, 0, 3, 4}},
                                  {{0, 1, 2, 3}, 4, 2, {0, 1, 2, 0, 2, 3}}};
    const Vec3 corners[4] = {Vec3(0.0f, 0.0f, 0.0f), Vec3(0.0f, 1.0f, 0.0f), Vec3(1.0f, 1.0f, 0.0f),
                             Vec3(1.0f, 0.0f, 0.0f)};
    // UE는 170보다 작은 쪽이 남고 Rocks는 170까지 남는다. 170은 자른 자리가 모서리와 같아서 두 식의
    // 넓이가 모서리 하나일 때 0으로 같다. 170이 셋 이상이면 다르므로 부르는 쪽이 만들지 않는다.
    const auto isKept = [&](int32 corner) noexcept { return weights[corner] <= 170.0f ? 1 : 0; };
    const UeCase& found = Cases[(isKept(1) << 3) | (isKept(2) << 2) | (isKept(3) << 1) | isKept(0)];
    Vec3 points[6] = {};
    for (int32 index = 0; index < found.pointCount; ++index) {
        const int32 point = found.points[index];
        if (point < 4) {
            points[index] = corners[point];
            continue;
        }

        const float here = weights[point - 4];
        const float next = weights[(point - 3) % 4];
        const float alpha = math::Clamp((170.0f - here) / (next - here), 0.0f, 1.0f);
        points[index] = Lerp(corners[point - 4], corners[(point - 3) % 4], alpha);
    }

    double area = 0.0;
    for (int32 triangle = 0; triangle < found.triangles; ++triangle) {
        const int32* indices = found.indices + triangle * 3;
        area += UpwardArea(points[indices[0]], points[indices[1]], points[indices[2]]);
    }

    return area;
}

uint32 NextRandom(uint32& state) noexcept {
    state = state * 1664525u + 1013904223u;
    return state >> 16;
}

} // namespace

// LOD 0의 정점은 heightmap 경로의 정점과 같다: 높이는 bit까지, 대각선은 (0, 0)–(1, 1)이다.
TEST(TerrainTools_PolyteMeshMatchesTheHeightmap) {
    SystemAllocator allocator;
    for (const int32 subsections : {1, 2}) {
        const int32 quads = SmallQuads * subsections;
        TestComponent component;
        REQUIRE(component.Create({9, -1}, quads));
        TerrainPolyteSettings settings;
        settings.numSubsections = subsections;
        const TerrainPolyteSource sources[] = {component.Source()};
        MeshSource mesh(allocator);
        REQUIRE(TerrainPolyteMesh::Build(settings, sources, mesh));
        CHECK(ValidateMeshSource(mesh));

        // 정점은 자리마다 하나, 코너는 subsection의 texel마다 하나다.
        const uint32 places = static_cast<uint32>((quads + 1) * (quads + 1));
        const uint32 texels = static_cast<uint32>(subsections * (SmallQuads + 1));
        CHECK(mesh.Count(MeshElement::Vertex) == places);
        CHECK(mesh.Count(MeshElement::Corner) == texels * texels);
        CHECK(mesh.Count(MeshElement::Polygon) == static_cast<uint32>(quads * quads));
        REQUIRE(mesh.Count(MeshElement::Triangle) == static_cast<uint32>(2 * quads * quads));

        // 묶음의 원점은 칸 (8, -8)이다.
        const IntVec2 origin(8 * quads, -8 * quads);
        CHECK(TerrainPolyteGroups::OriginQuads(component.cell, quads) == origin);
        for (uint32 corner = 0; corner < mesh.Count(MeshElement::Corner); ++corner) {
            const TestCorner value = ReadCorner(mesh, corner);
            const IntVec2 place(static_cast<int32>(value.position.x) + origin.x,
                                static_cast<int32>(value.position.y) + origin.y);
            const IntVec2 local = place - component.cell * quads;
            REQUIRE(local.x >= 0 && local.x <= quads && local.y >= 0 && local.y <= quads);
            const float height = TerrainHeightCodec::ToLocalHeight(SampleHeight(place.x, place.y));
            CHECK(value.position.z == height);
            const Vec3d unpacked = TerrainHeightCodec::UnpackNormal(SampleNormal(place.x, place.y));
            const Vec3 normal(static_cast<float>(unpacked.x), static_cast<float>(unpacked.y),
                              static_cast<float>(unpacked.z));
            CHECK(IsNear(value.normal, normal));
            CHECK(IsNear(Dot(value.tangent, value.normal), 0.0, 1e-6));
            CHECK(value.tangent.y == 0.0f && value.tangent.x > 0.0f);
            CHECK(value.binormalSign == 1.0f);
            const float x = static_cast<float>(place.x);
            const float y = static_cast<float>(place.y);
            CHECK(value.uvs[TerrainPolyteMesh::LayerUvChannel] == Vec2(x, y));
            CHECK(value.uvs[TerrainPolyteMesh::LayerXzUvChannel] == Vec2(x, height));
            CHECK(value.uvs[TerrainPolyteMesh::LayerYzUvChannel] == Vec2(y, height));

            // weightmap 좌표는 texel의 가운데이고, 그 texel의 정점이 이 자리다.
            const Vec2 texel =
                value.uvs[TerrainPolyteMesh::WeightmapUvChannel] * static_cast<float>(texels);
            auto layout = TerrainComponentTexels::Create(SmallQuads, subsections);
            REQUIRE(layout);
            CHECK(IsNear(texel.x, math::Floor(texel.x) + 0.5, 1e-4));
            CHECK(IsNear(texel.y, math::Floor(texel.y) + 0.5, 1e-4));
            CHECK(layout.Value().TexelVertex(static_cast<int32>(texel.x)) == local.x);
            CHECK(layout.Value().TexelVertex(static_cast<int32>(texel.y)) == local.y);
        }

        for (uint32 triangle = 0; triangle < mesh.Count(MeshElement::Triangle); ++triangle) {
            Vec3 center;
            CHECK(TriangleArea(mesh, triangle, center) == 1.0);
            // 두 삼각형의 무게중심은 대각선 x == y의 양쪽이다.
            const Vec2 inside(center.x - math::Floor(center.x), center.y - math::Floor(center.y));
            CHECK(IsNear(math::Abs(inside.x - inside.y), 1.0 / 3.0, 1e-3));
        }
    }
}

// 낮은 LOD는 렌더 텍스처의 mip을 읽고 간격이 그만큼 넓다. 다른 묶음과 맞닿은 변이 bit까지 같은
// 자리다.
TEST(TerrainTools_PolyteMeshLods) {
    SystemAllocator allocator;
    for (const int32 lod : {1, 2}) {
        // 칸 7과 8은 다른 묶음이다.
        TestComponent left;
        TestComponent right;
        REQUIRE(left.Create({7, 3}, SplitQuads) && right.Create({8, 3}, SplitQuads));
        TerrainPolyteSettings settings;
        settings.numSubsections = 2;
        settings.lodIndex = lod;
        const TerrainPolyteSource leftSource[] = {left.Source()};
        const TerrainPolyteSource rightSource[] = {right.Source()};
        MeshSource leftMesh(allocator);
        MeshSource rightMesh(allocator);
        REQUIRE(TerrainPolyteMesh::Build(settings, leftSource, leftMesh));
        REQUIRE(TerrainPolyteMesh::Build(settings, rightSource, rightMesh));
        CHECK(ValidateMeshSource(leftMesh));

        auto layout = TerrainComponentTexels::Create(SmallQuads, 2);
        REQUIRE(layout);
        const TerrainComponentTexels& texels = layout.Value();
        const int32 cells = texels.MipSubsectionTexels(lod) - 1;
        const int32 side = 2 * cells + 1;
        CHECK(leftMesh.Count(MeshElement::Vertex) == static_cast<uint32>(side * side));
        CHECK(leftMesh.Count(MeshElement::Triangle) == static_cast<uint32>(8 * cells * cells));

        Array<uint8> mips(allocator);
        REQUIRE(mips.TryResize(texels.MipChainByteSize()));
        REQUIRE(TerrainRenderData::BuildHeightmapMips(
            texels, left.data.merged.heights.View(), left.data.merged.normalX.View(),
            left.data.merged.normalY.View(), mips.View()));
        const uint8* level = mips.Data() + texels.MipByteOffset(lod);
        for (uint32 corner = 0; corner < leftMesh.Count(MeshElement::Corner); ++corner) {
            const TestCorner value = ReadCorner(leftMesh, corner);
            const Vec2 uv = value.uvs[TerrainPolyteMesh::WeightmapUvChannel];
            const int32 x = static_cast<int32>(uv.x * texels.MipTexels(lod));
            const int32 y = static_cast<int32>(uv.y * texels.MipTexels(lod));
            const uint8* texel = level + (static_cast<usize>(y) * texels.MipTexels(lod) + x) *
                                             TerrainComponentTexels::BytesPerTexel;
            const uint32 height = texel[TerrainRenderData::HeightHighByte] * 256u +
                                  texel[TerrainRenderData::HeightLowByte];
            CHECK(value.position.z ==
                  TerrainHeightCodec::ToLocalHeight(static_cast<uint16>(height)));
        }

        // 왼쪽의 끝 변과 오른쪽의 첫 변을 지형 좌표로 견준다.
        const IntVec2 leftOrigin = TerrainPolyteGroups::OriginQuads(left.cell, SplitQuads);
        const IntVec2 rightOrigin = TerrainPolyteGroups::OriginQuads(right.cell, SplitQuads);
        CHECK(!(leftOrigin == rightOrigin));
        const double border = 8.0 * SplitQuads;
        int32 matched = 0;
        for (const Vec3& a : leftMesh.Positions()) {
            if (static_cast<double>(a.x) + leftOrigin.x != border) {
                continue;
            }

            for (const Vec3& b : rightMesh.Positions()) {
                matched += static_cast<double>(b.x) + rightOrigin.x == border &&
                                   static_cast<double>(a.y) + leftOrigin.y ==
                                       static_cast<double>(b.y) + rightOrigin.y &&
                                   a.z == b.z
                               ? 1
                               : 0;
            }
        }

        CHECK(matched == side);
    }
}

// 구멍이 지나는 quad마다 남은 넓이가 UE의 표와 같고, 뒤집히거나 넓이가 없는 삼각형이 없다.
TEST(TerrainTools_PolyteMeshCutsHolesLikeUe) {
    SystemAllocator allocator;
    constexpr uint8 Weights[] = {0, 1, 100, 169, 171, 200, 254, 255};
    uint32 random = 7;
    for (int32 round = 0; round < 48; ++round) {
        TestComponent component;
        REQUIRE(component.Create({0, 0}, SplitQuads));
        REQUIRE(component.Paint([&](int32, int32) noexcept {
            return Weights[NextRandom(random) % (sizeof(Weights) / sizeof(Weights[0]))];
        }));
        TerrainPolyteSettings settings;
        settings.numSubsections = 2;
        const TerrainPolyteSource sources[] = {component.Source()};
        MeshSource mesh(allocator);
        REQUIRE(TerrainPolyteMesh::Build(settings, sources, mesh));
        REQUIRE(ValidateMeshSource(mesh));

        double areas[SplitQuads][SplitQuads] = {};
        for (uint32 triangle = 0; triangle < mesh.Count(MeshElement::Triangle); ++triangle) {
            Vec3 center;
            const double area = TriangleArea(mesh, triangle, center);
            CHECK(area > 1e-6);
            areas[static_cast<int32>(center.y)][static_cast<int32>(center.x)] += area;
        }

        const Array<uint8>& weights = component.data.merged.weights[0].weights;
        double worst = 0.0;
        for (int32 y = 0; y < SplitQuads; ++y) {
            for (int32 x = 0; x < SplitQuads; ++x) {
                const float cell[4] = {static_cast<float>(weights[component.Vertex(x, y)]),
                                       static_cast<float>(weights[component.Vertex(x, y + 1)]),
                                       static_cast<float>(weights[component.Vertex(x + 1, y + 1)]),
                                       static_cast<float>(weights[component.Vertex(x + 1, y)])};
                worst = math::Max(worst, math::Abs(areas[y][x] - UeCellArea(cell)));
            }
        }

        CHECK(worst < 1e-3);
    }
}

// 문턱(170)과 같은 정점은 남는 쪽이다. 자른 자리가 그 정점이므로 점을 두 번 만들지 않는다.
TEST(TerrainTools_PolyteMeshHoleThreshold) {
    SystemAllocator allocator;
    const auto triangles = [&](uint8 corner0, uint8 corner1, uint8 corner2, uint8 corner3,
                               double& area) noexcept {
        TestComponent component;
        CHECK(component.Create({0, 0}, SmallQuads));
        // 재는 quad는 (2, 2)이고 나머지는 모두 구멍이다.
        CHECK(component.Paint([&](int32 x, int32 y) noexcept -> uint8 {
            if (x == 2 && y == 2) {
                return corner0;
            }

            if (x == 2 && y == 3) {
                return corner1;
            }

            if (x == 3 && y == 3) {
                return corner2;
            }

            return x == 3 && y == 2 ? corner3 : uint8{255};
        }));
        const TerrainPolyteSource sources[] = {component.Source()};
        MeshSource mesh(allocator);
        CHECK(TerrainPolyteMesh::Build({}, sources, mesh));
        CHECK(ValidateMeshSource(mesh));
        area = 0.0;
        int32 count = 0;
        for (uint32 triangle = 0; triangle < mesh.Count(MeshElement::Triangle); ++triangle) {
            Vec3 center;
            const double part = TriangleArea(mesh, triangle, center);
            CHECK(part > 0.0);
            const bool isMeasured =
                static_cast<int32>(center.x) == 2 && static_cast<int32>(center.y) == 2;
            area += isMeasured ? part : 0.0;
            count += isMeasured ? 1 : 0;
        }

        auto surface = TerrainPolyteMesh::HasSurface({}, sources);
        CHECK(surface && surface.Value() == (mesh.Count(MeshElement::Triangle) != 0));
        return count;
    };
    double area = 0.0;
    CHECK(triangles(170, 170, 170, 170, area) == 2 && area == 2.0);
    CHECK(triangles(171, 170, 170, 170, area) == 1 && area == 1.0);
    CHECK(triangles(170, 255, 170, 255, area) == 0);
    CHECK(triangles(170, 170, 255, 255, area) == 0);
    CHECK(triangles(170, 255, 255, 255, area) == 0);
    CHECK(triangles(255, 255, 255, 255, area) == 0);
    // 170과 0이 마주 보면 0 쪽의 변 둘만 자른다.
    CHECK(triangles(170, 255, 0, 255, area) == 2 && IsNear(area, 2.0 * 170.0 / 255.0, 1e-3));
}

// 맞닿은 component의 구멍 자리가 같다. 구멍뿐인 component도 섹션을 갖는다.
TEST(TerrainTools_PolyteMeshHolesAcrossComponents) {
    SystemAllocator allocator;
    TestComponent first;
    TestComponent second;
    TestComponent empty;
    REQUIRE(first.Create({0, 0}, SmallQuads) && second.Create({1, 0}, SmallQuads) &&
            empty.Create({0, 1}, SmallQuads));
    // 경계 x == 7의 줄에 구멍 하나를 둔다.
    const auto weight = [](int32 x, int32 y) noexcept -> uint8 {
        return x == 7 && y == 3 ? uint8{231} : static_cast<uint8>(x + y);
    };
    REQUIRE(first.Paint(weight));
    REQUIRE(second.Paint([&](int32 x, int32 y) noexcept { return weight(x + SmallQuads, y); }));
    REQUIRE(empty.Paint([](int32, int32) noexcept { return uint8{255}; }));
    const TerrainPolyteSource sources[] = {first.Source(), second.Source(), empty.Source()};
    MeshSource mesh(allocator);
    REQUIRE(TerrainPolyteMesh::Build({}, sources, mesh));
    CHECK(ValidateMeshSource(mesh));
    REQUIRE(mesh.Count(MeshElement::PolygonGroup) == 3);

    // 경계의 정점은 component마다 하나씩 짝이 있다.
    int32 border = 0;
    int32 pairs = 0;
    const Span<const Vec3> positions = mesh.Positions();
    for (usize a = 0; a < positions.Size(); ++a) {
        if (positions[a].x != 7.0f) {
            continue;
        }

        ++border;
        for (usize b = 0; b < positions.Size(); ++b) {
            pairs += a != b && positions[a] == positions[b] ? 1 : 0;
        }
    }

    // 정점 여덟에서 구멍 하나가 빠지고 자른 자리 둘이 든다.
    CHECK(border == 18 && pairs == 18);

    const uint32 slot =
        mesh.FindAttribute(MeshElement::PolygonGroup, MeshAttributeName::MaterialSlotName);
    REQUIRE(slot != MeshNoAttribute);
    CHECK(mesh.NameValue(slot, 0, 0) == "Component_0_0");
    CHECK(mesh.NameValue(slot, 0, 1) == "Component_1_0");
    CHECK(mesh.NameValue(slot, 0, 2) == "Component_0_1");
    for (const uint32 group : mesh.PolygonGroups()) {
        CHECK(group < 2);
    }

    // 정적 메시 빌드가 섹션 셋을 그대로 두고, 정점을 더 쪼개지도 경고하지도 않는다.
    const StringView slotNames[] = {"Component_0_0", "Component_1_0", "Component_0_1"};
    StaticMeshBuildInput input;
    input.source = &mesh;
    input.slotNames = slotNames;
    input.settings.recomputeNormals = false;
    input.settings.recomputeTangents = false;
    input.settings.generateLightmapUVs = false;
    input.settings.useFullPrecisionUVs = true;
    StaticMeshBuildResult built(allocator);
    REQUIRE(BuildStaticMeshLod(input, built));
    REQUIRE(built.sections.Size() == 3);
    CHECK(built.sections[0].triangleCount != 0 && built.sections[1].triangleCount != 0);
    CHECK(built.sections[2].triangleCount == 0 && built.sections[2].materialIndex == 2);
    CHECK(built.warnings.IsEmpty());
    CHECK(built.VertexCount() == mesh.Count(MeshElement::Corner));
    CHECK(built.indices.Size() == 3 * static_cast<usize>(mesh.Count(MeshElement::Triangle)));

    // 구멍뿐인 묶음은 두지 않는다.
    auto surface = TerrainPolyteMesh::HasSurface({}, sources);
    CHECK(surface && surface.Value());
    surface = TerrainPolyteMesh::HasSurface({}, Span<const TerrainPolyteSource>(sources + 2, 1));
    CHECK(surface && !surface.Value());
}

// 한 정점만 남은 조각은 LOD 1의 평균 weight에서 없어진다.
TEST(TerrainTools_PolyteMeshSurfaceFollowsTheLod) {
    SystemAllocator allocator;
    TestComponent component;
    REQUIRE(component.Create({0, 0}, SmallQuads));
    REQUIRE(component.Paint(
        [](int32 x, int32 y) noexcept { return x == 3 && y == 3 ? uint8{0} : uint8{255}; }));
    const TerrainPolyteSource sources[] = {component.Source()};
    TerrainPolyteSettings settings;
    auto surface = TerrainPolyteMesh::HasSurface(settings, sources);
    CHECK(surface && surface.Value());
    settings.lodIndex = 1;
    surface = TerrainPolyteMesh::HasSurface(settings, sources);
    CHECK(surface && !surface.Value());
    MeshSource mesh(allocator);
    REQUIRE(TerrainPolyteMesh::Build(settings, sources, mesh));
    CHECK(mesh.Count(MeshElement::Triangle) == 0 && mesh.Count(MeshElement::PolygonGroup) == 1);
    CHECK(ValidateMeshSource(mesh));
}

// skirt는 같은 묶음의 이웃이 없는 변에만 있다. 바깥으로 내려가는 비탈은 기울기를 이어 간다.
TEST(TerrainTools_PolyteMeshSkirt) {
    SystemAllocator allocator;
    TestComponent first;
    TestComponent second;
    REQUIRE(first.Create({0, 0}, SmallQuads) && second.Create({1, 0}, SmallQuads));
    // y를 따라 정점마다 128(로컬 높이 1)씩 오른다.
    for (TestComponent* component : {&first, &second}) {
        for (int32 y = 0; y <= SmallQuads; ++y) {
            for (int32 x = 0; x <= SmallQuads; ++x) {
                component->data.merged.heights[component->Vertex(x, y)] =
                    static_cast<uint16>(32768 + 128 * y);
            }
        }
    }

    TerrainPolyteSettings settings;
    settings.hasSkirt = true;
    settings.skirtDepth = 0.25f;
    const TerrainPolyteSource sources[] = {first.Source(), second.Source()};
    MeshSource mesh(allocator);
    REQUIRE(TerrainPolyteMesh::Build(settings, sources, mesh));
    CHECK(ValidateMeshSource(mesh));
    // component마다 바깥 변이 셋이므로 quad는 8 × 9이고 정점은 9 × 10이다.
    CHECK(mesh.Count(MeshElement::Polygon) == 2 * 8 * 9);
    CHECK(mesh.Count(MeshElement::Vertex) == 2 * 9 * 10);
    int32 skirtCorners = 0;
    for (uint32 corner = 0; corner < mesh.Count(MeshElement::Corner); ++corner) {
        const TestCorner value = ReadCorner(mesh, corner);
        const Vec3& position = value.position;
        CHECK(position.x >= -1.0f && position.x <= 15.0f);
        CHECK(position.y >= -1.0f && position.y <= 8.0f);
        const float edgeY = math::Clamp(position.y, 0.0f, 7.0f);
        const bool isSkirt = position.x < 0.0f || position.x > 14.0f || edgeY != position.y;
        if (!isSkirt) {
            CHECK(position.z == position.y);
            continue;
        }

        ++skirtCorners;
        // 아래쪽 변(y == -1)의 비탈은 바깥으로 1씩 내려간다. 위쪽 변은 올라가므로 깊이만 내린다.
        const float slope = position.y < 0.0f ? 1.0f : 0.0f;
        CHECK(position.z == edgeY - slope - 0.25f);
        // layer 좌표는 자리를 따라가고 weightmap 좌표는 가장자리에 머문다.
        CHECK(value.uvs[TerrainPolyteMesh::LayerUvChannel] == Vec2(position.x, position.y));
        const Vec2 weightmap = value.uvs[TerrainPolyteMesh::WeightmapUvChannel];
        CHECK(weightmap.x >= 0.5f / 8.0f && weightmap.x <= 7.5f / 8.0f);
        CHECK(weightmap.y >= 0.5f / 8.0f && weightmap.y <= 7.5f / 8.0f);
    }

    CHECK(skirtCorners == 2 * (9 * 10 - 8 * 8));

    settings.hasSkirt = false;
    settings.skirtDepth = 0.0f;
    MeshSource plain(allocator);
    REQUIRE(TerrainPolyteMesh::Build(settings, sources, plain));
    CHECK(plain.Count(MeshElement::Polygon) == 2 * 7 * 7);
}

TEST(TerrainTools_PolyteMeshRejects) {
    SystemAllocator allocator;
    TestComponent first;
    TestComponent far;
    REQUIRE(first.Create({7, 0}, SmallQuads) && far.Create({8, 0}, SmallQuads));
    const TerrainPolyteSource good[] = {first.Source()};
    const TerrainPolyteSource split[] = {first.Source(), far.Source()};
    const auto errors = [&](const TerrainPolyteSettings& settings,
                            Span<const TerrainPolyteSource> sources) noexcept {
        MeshSource mesh(allocator);
        const ErrorCode built = TerrainPolyteMesh::Build(settings, sources, mesh).Error();
        const ErrorCode surface = TerrainPolyteMesh::HasSurface(settings, sources).Error();
        return built == ErrorCode::InvalidArgument && surface == ErrorCode::InvalidArgument;
    };
    CHECK(errors({}, {}));
    CHECK(errors({}, split));
    TerrainPolyteSettings bad;
    bad.lodIndex = 3;
    CHECK(errors(bad, good));

    MeshSource used(allocator);
    REQUIRE(used.AddPolygonGroup());
    CHECK(TerrainPolyteMesh::Build({}, good, used).Error() == ErrorCode::InvalidArgument);
}

TEST(TerrainTools_PolyteMeshReportsAllocationFailure) {
    SystemAllocator allocator;
    TestComponent component;
    REQUIRE(component.Create({0, 0}, SmallQuads));
    REQUIRE(component.Paint([](int32 x, int32) noexcept { return static_cast<uint8>(x * 40); }));
    TerrainPolyteSettings settings;
    settings.hasSkirt = true;
    const TerrainPolyteSource sources[] = {component.Source()};
    NFailAllocator failing(allocator);
    uint64 attempt = 1;
    for (; attempt < MaxAttempts; ++attempt) {
        MeshSource mesh(failing);
        failing.FailOnAttempt(attempt);
        auto built = TerrainPolyteMesh::Build(settings, sources, mesh);
        const bool isReached = failing.Attempts() >= attempt;
        failing.DisableFailure();
        if (!isReached) {
            CHECK(built);
            break;
        }

        REQUIRE(built.Error() == ErrorCode::OutOfMemory);
    }

    CHECK(attempt > 10 && attempt < MaxAttempts);
}

} // namespace rocks::test::terrain_polyte_mesh_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
