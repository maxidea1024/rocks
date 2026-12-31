// 정적 메시 LOD 축소 시험이다(Docs/Design/MeshAnimationAssets 5.7.1절): 삼각형·정점 목표, 최소 수,
// 섹션과 머티리얼 경계, 속성(법선·tangent·UV·색), 위치 합치기, 줄이지 않는 설정, 결정성, 오류.
#include <Base/InitializerList.h>
#include <Platform/PlatformMath.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Mesh/Common/MeshReductionSettings.h>
#include <MeshTools/StaticMeshReduction.h>
#include <Platform/Memory.h>
#include <TestSupport/Test.h>

using namespace rocks;

namespace static_mesh_reduction_tests_file {

namespace {

constexpr float CellSize = 10.0f;

float Length(const Vec3& value) noexcept {
    return math::Sqrt(value.x * value.x + value.y * value.y + value.z * value.z);
}

float Dot(const Vec3& a, const Vec3& b) noexcept {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

// 물결 높이다(0이면 평면).
float Height(uint32 x, uint32 y, float wave) noexcept {
    return wave * static_cast<float>((x * 7 + y * 13) % 5);
}

// cells × cells 격자다. 삼각형을 sections개 섹션으로 차례로 나눈다(섹션마다 정점을 따로 둔다 — 빌드
// 결과와 같다). UV 채널 0은 0–1, 채널 1은 0–tiling이다.
bool MakeGrid(uint32 cells, uint32 sections, float wave, float tiling,
              StaticMeshBuildResult& out) noexcept {
    const uint32 side = cells + 1;
    out.texCoordChannels = 2;
    Array<Vec2> second(out.texCoords.GetAllocator());
    for (uint32 section = 0; section < sections; ++section) {
        const uint32 firstVertex = out.VertexCount();
        const uint32 rows = cells / sections;
        const uint32 firstRow = section * rows;
        MeshBuildSection range;
        range.materialIndex = section + 3;
        range.castShadow = section != 1;
        range.firstIndex = static_cast<uint32>(out.indices.Size());
        for (uint32 y = firstRow; y <= firstRow + rows; ++y) {
            for (uint32 x = 0; x < side; ++x) {
                const Vec3 position(static_cast<float>(x) * CellSize,
                                    static_cast<float>(y) * CellSize, Height(x, y, wave));
                const Vec2 uv(static_cast<float>(x) / static_cast<float>(cells),
                              static_cast<float>(y) / static_cast<float>(cells));
                if (!out.positions.TryPushBack(position) ||
                    !out.normals.TryPushBack(Vec3(0.0f, 0.0f, 1.0f)) ||
                    !out.tangents.TryPushBack(Vec3(1.0f, 0.0f, 0.0f)) ||
                    !out.binormalSigns.TryPushBack(1.0f) || !out.texCoords.TryPushBack(uv) ||
                    !second.TryPushBack(Vec2(uv.x * tiling, uv.y * tiling)) ||
                    !out.colors.TryPushBack(Vec4(uv.x, 0.25f, 0.5f, 1.0f))) {
                    return false;
                }
            }
        }

        for (uint32 y = 0; y < rows; ++y) {
            for (uint32 x = 0; x < cells; ++x) {
                const uint32 corner = firstVertex + y * side + x;
                const uint32 quad[6] = {corner,     corner + 1,        corner + side,
                                        corner + 1, corner + side + 1, corner + side};
                for (const uint32 index : quad) {
                    if (!out.indices.TryPushBack(index)) {
                        return false;
                    }
                }
            }
        }

        range.triangleCount = (static_cast<uint32>(out.indices.Size()) - range.firstIndex) / 3;
        range.minVertex = firstVertex;
        range.maxVertex = out.VertexCount() - 1;
        if (!out.sections.TryPushBack(range)) {
            return false;
        }
    }

    return out.texCoords.TryAppend(second.View()).IsOk();
}

// 정점이 경도 이음매와 극점에서 나뉜 구다(UV가 끊기는 곳 — DCC 도구가 내보내는 모양).
bool MakeSphere(uint32 rings, uint32 segments, float radius, StaticMeshBuildResult& out) noexcept {
    out.texCoordChannels = 1;
    for (uint32 ring = 0; ring <= rings; ++ring) {
        const float v = static_cast<float>(ring) / static_cast<float>(rings);
        const float polar = v * math::Pi<float>;
        for (uint32 segment = 0; segment <= segments; ++segment) {
            const float u = static_cast<float>(segment) / static_cast<float>(segments);
            // 한 바퀴 돈 이음매와 아래 극점의 위치는 계산 오차만큼 어긋난다(도구가 만든 메시에
            // 흔하다).
            const float azimuth = u * 2.0f * math::Pi<float>;
            const Vec3 around(math::Cos(azimuth), math::Sin(azimuth), 0.0f);
            const float across = math::Sin(polar);
            const Vec3 normal(around.x * across, around.y * across, math::Cos(polar));
            if (!out.positions.TryPushBack(normal * radius) || !out.normals.TryPushBack(normal) ||
                !out.tangents.TryPushBack(Vec3(-around.y, around.x, 0.0f)) ||
                !out.binormalSigns.TryPushBack(1.0f) || !out.texCoords.TryPushBack(Vec2(u, v))) {
                return false;
            }
        }
    }

    const uint32 side = segments + 1;
    for (uint32 ring = 0; ring < rings; ++ring) {
        for (uint32 segment = 0; segment < segments; ++segment) {
            const uint32 a = ring * side + segment;
            const uint32 b = a + side;
            const uint32 lower[] = {a, b, b + 1};
            const uint32 upper[] = {a, b + 1, a + 1};
            if ((ring + 1 != rings && !out.indices.TryAppend(Span<const uint32>(lower, 3))) ||
                (ring != 0 && !out.indices.TryAppend(Span<const uint32>(upper, 3)))) {
                return false;
            }
        }
    }

    MeshBuildSection range;
    range.triangleCount = static_cast<uint32>(out.indices.Size() / 3);
    range.maxVertex = out.VertexCount() - 1;
    return out.sections.TryPushBack(range).IsOk();
}

uint32 Triangles(const StaticMeshBuildResult& mesh) noexcept {
    return static_cast<uint32>(mesh.indices.Size() / 3);
}

// 배열 크기·섹션 범위가 맞고 단위 벡터·부호가 바른지다.
bool IsConsistent(const StaticMeshBuildResult& mesh) noexcept {
    const usize vertices = mesh.positions.Size();
    if (mesh.normals.Size() != vertices || mesh.tangents.Size() != vertices ||
        mesh.binormalSigns.Size() != vertices ||
        mesh.texCoords.Size() != vertices * mesh.texCoordChannels ||
        (!mesh.colors.IsEmpty() && mesh.colors.Size() != vertices)) {
        return false;
    }

    uint32 next = 0;
    for (const MeshBuildSection& section : mesh.sections) {
        if (section.triangleCount == 0) {
            if (section.firstIndex != 0 || section.minVertex != 0 || section.maxVertex != 0) {
                return false;
            }

            continue;
        }

        if (section.firstIndex != next) {
            return false;
        }

        next += section.triangleCount * 3;
        for (uint32 index = section.firstIndex; index < next; ++index) {
            if (mesh.indices[index] < section.minVertex ||
                mesh.indices[index] > section.maxVertex || mesh.indices[index] >= vertices) {
                return false;
            }
        }
    }

    for (usize vertex = 0; vertex < vertices; ++vertex) {
        if (math::Abs(Length(mesh.normals[vertex]) - 1.0f) > 1.0e-4f ||
            math::Abs(Length(mesh.tangents[vertex]) - 1.0f) > 1.0e-4f ||
            math::Abs(Dot(mesh.normals[vertex], mesh.tangents[vertex])) > 1.0e-4f ||
            math::Abs(mesh.binormalSigns[vertex]) != 1.0f) {
            return false;
        }
    }

    return next == mesh.indices.Size();
}

template <class T>
bool SameArray(const Array<T>& a, const Array<T>& b) noexcept {
    return a.Size() == b.Size() && platform::MemoryEquals(a.Data(), b.Data(), a.Size() * sizeof(T));
}

bool SameMesh(const StaticMeshBuildResult& a, const StaticMeshBuildResult& b) noexcept {
    return SameArray(a.positions, b.positions) && SameArray(a.normals, b.normals) &&
           SameArray(a.tangents, b.tangents) && SameArray(a.binormalSigns, b.binormalSigns) &&
           SameArray(a.texCoords, b.texCoords) && SameArray(a.colors, b.colors) &&
           SameArray(a.indices, b.indices) && a.sections.Size() == b.sections.Size() &&
           a.maxDeviation == b.maxDeviation;
}

} // namespace

TEST(StaticMeshReduction_TriangleTargets) {
    SystemAllocator allocator;
    StaticMeshBuildResult base(allocator);
    REQUIRE(MakeGrid(32, 1, 1.0f, 1.0f, base));
    MeshReductionSettings settings;
    settings.percentTriangles = 0.5f;
    StaticMeshBuildResult half(allocator);
    REQUIRE(ReduceStaticMeshLod(base, settings, half));
    CHECK(Triangles(half) <= 1024 && Triangles(half) >= 1000);
    CHECK(half.maxDeviation > 0.0f && half.maxDeviation < 5.0f);
    CHECK(IsConsistent(half));
    CHECK(half.VertexCount() < base.VertexCount());

    settings.maxTriangles = 200;
    StaticMeshBuildResult limited(allocator);
    REQUIRE(ReduceStaticMeshLod(base, settings, limited));
    CHECK(Triangles(limited) <= 200 && Triangles(limited) >= 190);
    CHECK(limited.maxDeviation >= half.maxDeviation);

    // 최소 64개는 남긴다.
    settings.percentTriangles = 0.0f;
    settings.maxTriangles = 2;
    StaticMeshBuildResult least(allocator);
    REQUIRE(ReduceStaticMeshLod(base, settings, least));
    CHECK(Triangles(least) <= StaticMeshReductionMinTriangles && Triangles(least) >= 60);
    CHECK(IsConsistent(least));
}

// 이음매와 아래 극점의 위치가 아주 조금 어긋난 구다. 떨어진 것으로 보면 극점 둘레가 열린 경계가
// 되어 120개쯤에서 막히고, 그보다 적게 바라면 기준 사본(가장 무거운 LOD)이 되었다. 붙은 것으로 보면
// 목표까지 고르게 줄어든다.
TEST(StaticMeshReduction_NearlyClosedSeamsReachTheTarget) {
    SystemAllocator allocator;
    StaticMeshBuildResult base(allocator);
    REQUIRE(MakeSphere(48, 96, 50.0f, base));
    REQUIRE(Triangles(base) == 9024);
    const Vec3& seam = base.positions[static_cast<usize>(24) * 97];
    const Vec3& turned = base.positions[static_cast<usize>(24) * 97 + 96];
    REQUIRE(seam.y != turned.y && math::Abs(seam.y - turned.y) < MeshPointsSameThreshold);
    MeshReductionSettings settings;
    for (const float percent : {0.08f, 0.02f, 0.012f, 0.008f, 0.0f}) {
        settings.percentTriangles = percent;
        StaticMeshBuildResult reduced(allocator);
        REQUIRE(ReduceStaticMeshLod(base, settings, reduced));
        const uint32 target = math::Max(static_cast<uint32>(math::Ceil(9024.0f * percent)),
                                        StaticMeshReductionMinTriangles);
        CHECK(Triangles(reduced) <= target && Triangles(reduced) + 8 >= target);
        CHECK(reduced.maxDeviation > 0.0f && reduced.maxDeviation < 10.0f);
        CHECK(IsConsistent(reduced));
    }
}

TEST(StaticMeshReduction_VertexTargets) {
    SystemAllocator allocator;
    StaticMeshBuildResult base(allocator);
    REQUIRE(MakeGrid(32, 1, 1.0f, 1.0f, base));
    MeshReductionSettings settings;
    settings.terminationCriterion = MeshReductionTermination::Vertices;
    settings.percentVertices = 0.25f;
    // 고르지 않은 기준은 보지 않는다.
    settings.percentTriangles = 0.01f;
    StaticMeshBuildResult quarter(allocator);
    REQUIRE(ReduceStaticMeshLod(base, settings, quarter));
    CHECK(quarter.VertexCount() <= 273 && quarter.VertexCount() >= 200);
    CHECK(IsConsistent(quarter));

    // Any는 두 목표를 모두 맞춘다.
    settings.terminationCriterion = MeshReductionTermination::Any;
    settings.percentTriangles = 0.5f;
    StaticMeshBuildResult both(allocator);
    REQUIRE(ReduceStaticMeshLod(base, settings, both));
    CHECK(both.VertexCount() <= 273 && Triangles(both) <= 1024);
}

TEST(StaticMeshReduction_KeepsSectionsAndAttributes) {
    SystemAllocator allocator;
    StaticMeshBuildResult base(allocator);
    REQUIRE(MakeGrid(32, 4, 0.0f, 8.0f, base));
    MeshReductionSettings settings;
    settings.percentTriangles = 0.1f;
    StaticMeshBuildResult reduced(allocator);
    REQUIRE(ReduceStaticMeshLod(base, settings, reduced));
    CHECK(Triangles(reduced) <= 205);
    CHECK(IsConsistent(reduced));
    REQUIRE(reduced.sections.Size() == 4);
    const uint32 vertices = reduced.VertexCount();
    const float height = 32.0f * CellSize;
    for (uint32 section = 0; section < 4; ++section) {
        const MeshBuildSection& range = reduced.sections[section];
        CHECK(range.materialIndex == section + 3 && range.castShadow == (section != 1));
        CHECK(range.triangleCount != 0);
        // 머티리얼 경계(가로 띠의 두 변)는 그 자리에 남는다.
        const float low = height * static_cast<float>(section) / 4.0f;
        const float high = height * static_cast<float>(section + 1) / 4.0f;
        float area = 0.0f;
        for (uint32 at = 0; at < range.triangleCount; ++at) {
            const uint32* const corners = &reduced.indices[range.firstIndex + at * 3];
            const Vec3& a = reduced.positions[corners[0]];
            const Vec3& b = reduced.positions[corners[1]];
            const Vec3& c = reduced.positions[corners[2]];
            CHECK(a.y > low - 0.5f && a.y < high + 0.5f);
            // 감는 방향이 그대로면 부호 있는 넓이가 양수다.
            area += 0.5f * ((b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y));
        }

        CHECK(math::Abs(area / (height * height / 4.0f) - 1.0f) < 0.02f);
    }

    // 평면의 UV와 색은 위치에서 정해지는 값 그대로다.
    CHECK(reduced.texCoordChannels == 2 && reduced.colors.Size() == vertices);
    for (uint32 vertex = 0; vertex < vertices; ++vertex) {
        const Vec3& position = reduced.positions[vertex];
        const Vec2& uv = reduced.texCoords[vertex];
        const Vec2& tiled = reduced.texCoords[vertices + vertex];
        CHECK(math::Abs(uv.x - position.x / height) < 0.01f &&
              math::Abs(uv.y - position.y / height) < 0.01f);
        CHECK(math::Abs(tiled.x - uv.x * 8.0f) < 0.08f);
        CHECK(math::Abs(reduced.colors[vertex].x - uv.x) < 0.02f &&
              math::Abs(reduced.colors[vertex].y - 0.25f) < 0.01f);
    }

    CHECK(math::Abs(reduced.bounds.boxMax.x - static_cast<double>(height)) < 0.5);
}

TEST(StaticMeshReduction_InactiveSettingsCopyTheBase) {
    SystemAllocator allocator;
    StaticMeshBuildResult base(allocator);
    REQUIRE(MakeGrid(4, 2, 1.0f, 1.0f, base));
    base.maxDeviation = 3.0f;
    MeshDiagnostic warning;
    REQUIRE(base.warnings.TryPushBack(warning));
    StaticMeshBuildResult copy(allocator);
    copy.maxDeviation = 9.0f;
    REQUIRE(ReduceStaticMeshLod(base, MeshReductionSettings{}, copy));
    CHECK(copy.maxDeviation == 0.0f && copy.warnings.IsEmpty());
    copy.maxDeviation = 3.0f;
    CHECK(SameMesh(base, copy));

    // 삼각형 32개는 최소 수보다 적어 줄지 않는다.
    MeshReductionSettings half;
    half.percentTriangles = 0.5f;
    StaticMeshBuildResult small(allocator);
    REQUIRE(ReduceStaticMeshLod(base, half, small));
    CHECK(Triangles(small) == 32 && small.maxDeviation == 0.0f);

    // 빈 메시도 받는다.
    StaticMeshBuildResult nothing(allocator);
    StaticMeshBuildResult out(allocator);
    REQUIRE(ReduceStaticMeshLod(nothing, half, out));
    CHECK(out.indices.IsEmpty() && out.sections.IsEmpty());
}

TEST(StaticMeshReduction_WeldsNearPositions) {
    SystemAllocator allocator;
    // 섹션 하나를 위아래 두 조각으로 나눠, 맞닿는 줄이 0.05cm 벌어진 메시를 만든다.
    StaticMeshBuildResult base(allocator);
    REQUIRE(MakeGrid(16, 2, 0.0f, 1.0f, base));
    const uint32 second = base.sections[1].minVertex;
    for (uint32 vertex = second; vertex < base.VertexCount(); ++vertex) {
        base.positions[vertex].y += 0.05f;
    }

    base.sections[0].triangleCount += base.sections[1].triangleCount;
    base.sections[0].maxVertex = base.sections[1].maxVertex;
    REQUIRE(base.sections.TryPopBack());
    MeshReductionSettings settings;
    settings.percentTriangles = 0.25f;
    settings.weldingThreshold = 0.1f;
    StaticMeshBuildResult welded(allocator);
    REQUIRE(ReduceStaticMeshLod(base, settings, welded));
    CHECK(IsConsistent(welded));
    // 합친 메시는 틈이 없다: 짝 없는 모서리가 바깥 둘레에만 있다.
    const float edge = 16.0f * CellSize;
    uint32 inner = 0;
    const uint32 count = static_cast<uint32>(welded.indices.Size());
    for (uint32 at = 0; at < count; ++at) {
        const uint32 next = at % 3 == 2 ? at - 2 : at + 1;
        const Vec3& a = welded.positions[welded.indices[at]];
        const Vec3& b = welded.positions[welded.indices[next]];
        uint32 paired = 0;
        for (uint32 other = 0; other < count; ++other) {
            const uint32 otherNext = other % 3 == 2 ? other - 2 : other + 1;
            const Vec3& c = welded.positions[welded.indices[other]];
            const Vec3& d = welded.positions[welded.indices[otherNext]];
            paired += c == b && d == a ? 1 : 0;
        }

        const bool rim = (math::Abs(a.x - b.x) < 0.5f && (a.x < 0.5f || a.x > edge - 0.5f)) ||
                         (math::Abs(a.y - b.y) < 0.5f && (a.y < 0.5f || a.y > edge - 0.5f));
        inner += paired == 0 && !rim ? 1 : 0;
    }

    CHECK(inner == 0);
}

TEST(StaticMeshReduction_IsDeterministic) {
    SystemAllocator allocator;
    StaticMeshBuildResult base(allocator);
    REQUIRE(MakeGrid(24, 3, 2.0f, 4.0f, base));
    MeshReductionSettings settings;
    settings.percentTriangles = 0.3f;
    StaticMeshBuildResult first(allocator);
    StaticMeshBuildResult second(allocator);
    REQUIRE(ReduceStaticMeshLod(base, settings, first));
    REQUIRE(ReduceStaticMeshLod(base, settings, second));
    CHECK(SameMesh(first, second));
}

TEST(StaticMeshReduction_RejectsBadInput) {
    SystemAllocator allocator;
    StaticMeshBuildResult base(allocator);
    REQUIRE(MakeGrid(16, 1, 0.0f, 1.0f, base));
    MeshReductionSettings settings;
    settings.percentTriangles = 0.5f;
    StaticMeshBuildResult out(allocator);
    out.maxDeviation = 7.0f;
    const auto rejected = [&]() noexcept {
        const auto reduced = ReduceStaticMeshLod(base, settings, out);
        return !reduced && reduced.Error() == ErrorCode::InvalidArgument &&
               out.maxDeviation == 7.0f;
    };
    CHECK(ReduceStaticMeshLod(base, settings, base).Error() == ErrorCode::InvalidArgument);
    settings.weldingThreshold = -1.0f;
    CHECK(rejected());
    settings.weldingThreshold = 0.0f;
    const uint32 index = base.indices[5];
    base.indices[5] = base.VertexCount();
    CHECK(rejected());
    base.indices[5] = index;
    base.positions[3].x = platform::PlatformMath::QuietNaN<float>();
    CHECK(rejected());
    base.positions[3].x = 30.0f;
    base.sections[0].triangleCount += 1;
    CHECK(rejected());
    base.sections[0].triangleCount -= 1;
    REQUIRE(base.normals.TryPopBack());
    CHECK(rejected());
}

} // namespace static_mesh_reduction_tests_file
