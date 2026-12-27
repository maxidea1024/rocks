#include "PolyteTestMeshes.h"

#include <Core/Algorithms.h>
#include <Core/Math/MathUtility.h>
#include <MeshReduction/MeshVertexOrder.h>
#include <TestSupport/Test.h>

namespace rocks::polyte_test {

namespace {

constexpr float SphereRadius = 100.0f;
constexpr float TorusMajor = 100.0f;
constexpr float TorusMinor = 30.0f;
constexpr float BoxHalf = 100.0f;

void AddVertex(TestMesh& mesh, const Vec3& position, const Vec3& normal, const Vec2& uv) {
    CHECK(mesh.positions.TryPushBack(position));
    CHECK(mesh.normals.TryPushBack(normal));
    CHECK(mesh.texCoords.TryPushBack(uv));
}

void AddTriangle(TestMesh& mesh, uint32 a, uint32 b, uint32 c, uint32 section) {
    CHECK(mesh.indices.TryPushBack(a));
    CHECK(mesh.indices.TryPushBack(b));
    CHECK(mesh.indices.TryPushBack(c));
    CHECK(mesh.sections.TryPushBack(static_cast<uint16>(section)));
}

// 가로 columns칸, 세로 rows칸 격자의 삼각형이다. 정점은 first부터 가로 줄 차례다.
template <class SectionOf>
void AddGrid(TestMesh& mesh, uint32 first, uint32 rows, uint32 columns, SectionOf&& sectionOf) {
    const uint32 stride = columns + 1;
    for (uint32 row = 0; row < rows; ++row) {
        for (uint32 column = 0; column < columns; ++column) {
            const uint32 at = first + row * stride + column;
            const uint32 section = sectionOf(row, column);
            AddTriangle(mesh, at, at + stride, at + 1, section);
            AddTriangle(mesh, at + 1, at + stride, at + stride + 1, section);
        }
    }
}

// firstIndex부터의 삼각형을 뒤집는다. 앞면은 UE처럼 (c − a) × (b − a) 쪽이다.
void FlipTriangles(TestMesh& mesh, usize firstIndex) {
    for (usize index = firstIndex; index < mesh.indices.Size(); index += 3) {
        const uint32 kept = mesh.indices[index + 1];
        mesh.indices[index + 1] = mesh.indices[index + 2];
        mesh.indices[index + 2] = kept;
    }
}

float Angle(uint32 index, uint32 count) {
    // 끝 정점이 첫 정점과 bit까지 같은 자리에 놓인다.
    return static_cast<float>(index % count) / static_cast<float>(count) * 2.0f * math::Pi<float>;
}

} // namespace

void TestSkin::Fill(const TestMesh& mesh, uint32 influenceCount, uint32 bonesInMesh) {
    influences = influenceCount;
    boneCount = bonesInMesh;
    const auto highest = static_cast<float>(boneCount - 1);
    const uint32 lastFirst = boneCount > influences ? boneCount - influences : 0u;
    for (const Vec3& position : mesh.positions) {
        const float along =
            math::Min(math::Max((position.z + 100.0f) / 200.0f * highest, 0.0f), highest);
        const uint32 first = math::Min(static_cast<uint32>(along), lastFirst);
        const float share = 0.3f + 0.4f * (along - math::Floor(along));
        uint32 left = 65535;
        for (uint32 index = 0; index < influences; ++index) {
            const bool last = index + 1 == influences || first + index + 1 >= boneCount;
            const uint32 weight =
                last ? left : static_cast<uint32>(static_cast<float>(left) * share);
            CHECK(bones.TryPushBack(static_cast<uint16>(math::Min(first + index, boneCount - 1))));
            CHECK(weights.TryPushBack(static_cast<uint16>(weight)));
            left -= weight;
        }
    }
}

PolyteDagInput TestSkin::InputOf(const TestMesh& mesh) const noexcept {
    PolyteDagInput input = mesh.Input();
    input.vertices.influencesPerVertex = influences;
    input.vertices.boneCount = boneCount;
    input.vertices.bones = bones.View();
    input.vertices.boneWeights = weights.View();
    return input;
}

PolyteDagInput TestMesh::Input() const noexcept {
    PolyteDagInput input;
    input.vertices.positions = positions.View();
    input.vertices.normals = normals.View();
    input.vertices.texCoordChannels = texCoords.IsEmpty() ? 0 : 1;
    input.vertices.texCoords = texCoords.View();
    input.vertices.colors = colors.View();
    input.indices = indices.View();
    input.triangleSections = sections.View();
    return input;
}

void MakeSphere(TestMesh& mesh, uint32 rings, uint32 slices, uint32 sectionCount) {
    for (uint32 ring = 0; ring <= rings; ++ring) {
        const float v = static_cast<float>(ring) / static_cast<float>(rings);
        const bool pole = ring == 0 || ring == rings;
        const float polar = v * math::Pi<float>;
        const float height = pole ? (ring == 0 ? 1.0f : -1.0f) : math::Cos(polar);
        const float width = pole ? 0.0f : math::Sin(polar);
        for (uint32 slice = 0; slice <= slices; ++slice) {
            const float angle = Angle(slice, slices);
            const Vec3 normal(math::Cos(angle) * width, math::Sin(angle) * width, height);
            AddVertex(mesh, normal * SphereRadius, normal,
                      Vec2(static_cast<float>(slice) / static_cast<float>(slices), v));
        }
    }

    AddGrid(mesh, 0, rings, slices,
            [&](uint32, uint32 column) noexcept { return column * sectionCount / slices; });
    FlipTriangles(mesh, 0);
}

void MakeTorus(TestMesh& mesh, uint32 rings, uint32 slices) {
    for (uint32 ring = 0; ring <= rings; ++ring) {
        const float around = Angle(ring, rings);
        for (uint32 slice = 0; slice <= slices; ++slice) {
            const float tube = Angle(slice, slices);
            const Vec3 normal(math::Cos(around) * math::Cos(tube),
                              math::Sin(around) * math::Cos(tube), math::Sin(tube));
            const float reach = TorusMajor + TorusMinor * math::Cos(tube);
            AddVertex(mesh,
                      Vec3(math::Cos(around) * reach, math::Sin(around) * reach,
                           math::Sin(tube) * TorusMinor),
                      normal,
                      Vec2(static_cast<float>(ring) / static_cast<float>(rings) * 4.0f,
                           static_cast<float>(slice) / static_cast<float>(slices)));
        }
    }

    AddGrid(mesh, 0, rings, slices, [](uint32, uint32) noexcept { return 0u; });
    FlipTriangles(mesh, 0);
}

void MakeSectionBox(TestMesh& mesh, uint32 cells) {
    for (uint32 face = 0; face < 6; ++face) {
        const uint32 axis = face / 2;
        const float side = face % 2 == 0 ? 1.0f : -1.0f;
        const auto first = static_cast<uint32>(mesh.positions.Size());
        for (uint32 row = 0; row <= cells; ++row) {
            for (uint32 column = 0; column <= cells; ++column) {
                const float u = static_cast<float>(column) / static_cast<float>(cells);
                const float v = static_cast<float>(row) / static_cast<float>(cells);
                float position[3] = {};
                float normal[3] = {};
                position[axis] = side * BoxHalf;
                position[(axis + 1) % 3] = (u * 2.0f - 1.0f) * BoxHalf;
                position[(axis + 2) % 3] = (v * 2.0f - 1.0f) * BoxHalf;
                normal[axis] = side;
                AddVertex(mesh, Vec3(position[0], position[1], position[2]),
                          Vec3(normal[0], normal[1], normal[2]), Vec2(u, v));
            }
        }

        const auto firstIndex = mesh.indices.Size();
        AddGrid(mesh, first, cells, cells, [face](uint32, uint32) noexcept { return face; });
        // 두 방향의 면이 모두 바깥을 보게 한다.
        if (side < 0.0f) {
            FlipTriangles(mesh, firstIndex);
        }
    }
}

void MakeTerrain(TestMesh& mesh, uint32 cells, float size, float height) {
    const float step = size / static_cast<float>(cells);
    const auto heightAt = [&](float x, float y) noexcept {
        return height * (math::Sin(x * 0.013f) * math::Cos(y * 0.017f) +
                         0.3f * math::Sin(x * 0.071f + y * 0.053f));
    };
    for (uint32 row = 0; row <= cells; ++row) {
        for (uint32 column = 0; column <= cells; ++column) {
            const float x = static_cast<float>(column) * step;
            const float y = static_cast<float>(row) * step;
            const Vec3 slope(heightAt(x - step, y) - heightAt(x + step, y),
                             heightAt(x, y - step) - heightAt(x, y + step), 2.0f * step);
            AddVertex(mesh, Vec3(x, y, heightAt(x, y)), slope / slope.Length(),
                      Vec2(x / size, y / size));
        }
    }

    AddGrid(mesh, 0, cells, cells, [](uint32, uint32) noexcept { return 0u; });
}

void MakeCards(TestMesh& mesh, uint32 count) {
    for (uint32 card = 0; card < count; ++card) {
        const float angle = static_cast<float>(card) * 2.4f;
        const float reach = 6.0f * math::Sqrt(static_cast<float>(card) + 0.5f);
        const Vec3 center(math::Cos(angle) * reach, math::Sin(angle) * reach,
                          static_cast<float>(card % 7) * 4.0f);
        const Vec3 right(math::Cos(angle * 3.0f) * 3.0f, math::Sin(angle * 3.0f) * 3.0f, 0.0f);
        const Vec3 up(0.0f, 0.0f, 3.0f);
        const Vec3 normal = Cross(right, up) / 9.0f;
        const auto first = static_cast<uint32>(mesh.positions.Size());
        AddVertex(mesh, center - right - up, normal, Vec2(0.0f, 0.0f));
        AddVertex(mesh, center + right - up, normal, Vec2(1.0f, 0.0f));
        AddVertex(mesh, center - right + up, normal, Vec2(0.0f, 1.0f));
        AddVertex(mesh, center + right + up, normal, Vec2(1.0f, 1.0f));
        AddTriangle(mesh, first, first + 2, first + 1, 0);
        AddTriangle(mesh, first + 2, first + 3, first + 1, 0);
    }
}

void CheckShape(const PolyteFallbackMesh& mesh) {
    CHECK(mesh.attributes.Size() == mesh.positions.Size() * mesh.format.AttributeCount());
    uint32 next = 0;
    for (usize index = 0; index < mesh.sections.Size(); ++index) {
        const PolyteFallbackSection& section = mesh.sections[index];
        CHECK(section.firstIndex == next);
        CHECK(section.triangleCount > 0);
        CHECK(index == 0 || section.section > mesh.sections[index - 1].section);
        next += section.triangleCount * 3;
    }

    CHECK(next == mesh.indices.Size());
    for (const uint32 index : mesh.indices) {
        CHECK(index < mesh.positions.Size());
    }
}

usize OpenEdges(const PolyteFallbackMesh& mesh, Allocator& allocator) {
    Array<uint32> places(allocator);
    CHECK(places.TryResize(mesh.positions.Size()));
    CHECK(FindSharedPositions(mesh.positions.View(), places.View()));
    Array<uint64> edges(allocator);
    for (usize first = 0; first < mesh.indices.Size(); first += 3) {
        for (usize corner = 0; corner < 3; ++corner) {
            const uint32 from = places[mesh.indices[first + corner]];
            const uint32 to = places[mesh.indices[first + (corner + 1) % 3]];
            // 같은 두 점을 잇는 모서리는 방향을 버리고 끝 bit에 적는다.
            const uint64 low = math::Min(from, to);
            const uint64 high = math::Max(from, to);
            CHECK(edges.TryPushBack(low << 33 | high << 1 | (from < to ? 1 : 0)));
        }
    }

    algo::Sort(edges.View());
    usize open = 0;
    for (usize begin = 0; begin < edges.Size();) {
        usize end = begin;
        int32 balance = 0;
        for (; end < edges.Size() && edges[end] >> 1 == edges[begin] >> 1; ++end) {
            balance += (edges[end] & 1) != 0 ? 1 : -1;
        }

        open += balance != 0 ? 1 : 0;
        begin = end;
    }

    return open;
}

} // namespace rocks::polyte_test
