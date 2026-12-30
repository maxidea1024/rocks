#include <Core/Algorithms.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/RandomStream.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>
#include <PolyteBuild/PolyteDisplace.h>
#include <PolyteBuild/PolyteHeightMap.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/Test.h>

#include "PolyteTestMeshes.h"

// 높이 그림과, 그림으로 메시를 나누고 미는 일의 시험이다(Docs/Design/Polyte 9.8절).
using namespace rocks;
using namespace rocks::polyte_test;

namespace polyte_displace_tests_file {
namespace {

constexpr float PlaneSize = 200.0f;

template <class HeightOf>
void MakeMap(PolyteHeightMap& map, const PolyteHeightMapSettings& settings, Allocator& allocator,
             HeightOf&& heightOf) {
    Array<float> texels(allocator);
    for (uint32 y = 0; y < settings.height; ++y) {
        for (uint32 x = 0; x < settings.width; ++x) {
            REQUIRE(texels.TryPushBack(heightOf(x, y)));
        }
    }

    REQUIRE(map.Build(settings, Move(texels)));
}

// 물결 cycles개가 되풀이되는 높이 [0, 1]이다.
void MakeWaves(PolyteHeightMap& map, Allocator& allocator, uint32 size, float cycles,
               float magnitude) {
    PolyteHeightMapSettings settings;
    settings.width = size;
    settings.height = size;
    settings.center = 0.5f;
    settings.magnitude = magnitude;
    MakeMap(map, settings, allocator, [&](uint32 x, uint32 y) noexcept {
        const float scale = cycles * 2.0f * math::Pi<float> / static_cast<float>(size);
        return 0.5f + 0.25f * (math::Sin((static_cast<float>(x) + 0.5f) * scale) +
                               math::Sin((static_cast<float>(y) + 0.5f) * scale));
    });
}

PolyteDisplaceInput InputOf(const TestMesh& mesh, Span<const PolyteHeightMap* const> maps,
                            float relativeError) noexcept {
    const PolyteDagInput source = mesh.Input();
    PolyteDisplaceInput input;
    input.vertices = source.vertices;
    input.indices = source.indices;
    input.triangleSections = source.triangleSections;
    input.maps = maps;
    input.relativeError = relativeError;
    return input;
}

struct Corners {
    Vec3 places[3];
};

Corners CornersOf(const PolyteFallbackMesh& mesh, usize first) noexcept {
    return Corners{{mesh.positions[mesh.indices[first]], mesh.positions[mesh.indices[first + 1]],
                    mesh.positions[mesh.indices[first + 2]]}};
}

// 부호가 있는 부피의 여섯 배다. 닫힌 메시의 앞면이 바깥이면 양수다(앞면은 (c − a) × (b − a)).
double SignedVolume(const PolyteFallbackMesh& mesh) noexcept {
    double volume = 0.0;
    for (usize first = 0; first < mesh.indices.Size(); first += 3) {
        const Corners at = CornersOf(mesh, first);
        volume += Dot(Vec3d(at.places[0]), Cross(Vec3d(at.places[2]), Vec3d(at.places[1])));
    }

    return volume;
}

void CheckSameBytes(const PolyteFallbackMesh& a, const PolyteFallbackMesh& b) {
    REQUIRE(a.positions.Size() == b.positions.Size());
    REQUIRE(a.attributes.Size() == b.attributes.Size());
    REQUIRE(a.indices.Size() == b.indices.Size());
    REQUIRE(a.sections.Size() == b.sections.Size());
    CHECK(platform::MemoryEquals(a.positions.Data(), b.positions.Data(),
                                 a.positions.Size() * sizeof(Vec3)));
    CHECK(platform::MemoryEquals(a.attributes.Data(), b.attributes.Data(),
                                 a.attributes.Size() * sizeof(float)));
    CHECK(platform::MemoryEquals(a.indices.Data(), b.indices.Data(),
                                 a.indices.Size() * sizeof(uint32)));
}

// 바닥을 민 결과를 z축에서 본 것과, 진짜 높이에서 벗어난 만큼의 분포다.
struct PlaneReport {
    double area = 0.0;
    uint32 flipped = 0;
    uint32 samples = 0;
    uint32 outside = 0;
    float worst = 0.0f;
};

PlaneReport MeasurePlane(const PolyteFallbackMesh& mesh, const PolyteHeightMap& map,
                         float targetError) noexcept {
    constexpr uint32 Steps = 6;
    PlaneReport report;
    for (usize first = 0; first < mesh.indices.Size(); first += 3) {
        const Corners at = CornersOf(mesh, first);
        const Vec3 b = at.places[1] - at.places[0];
        const Vec3 c = at.places[2] - at.places[0];
        const double area = static_cast<double>(c.x) * b.y - static_cast<double>(c.y) * b.x;
        report.area += area * 0.5;
        report.flipped += area <= 0.0 ? 1 : 0;
        for (uint32 row = 0; row <= Steps; ++row) {
            for (uint32 column = 0; column + row <= Steps; ++column) {
                const Vec3 place = at.places[0] + b * (static_cast<float>(row) / Steps) +
                                   c * (static_cast<float>(column) / Steps);
                const float real = map.Displacement(Vec2(place.x / PlaneSize, place.y / PlaneSize));
                const float error = math::Abs(place.z - real);
                report.worst = math::Max(report.worst, error);
                report.outside += error > targetError ? 1 : 0;
                ++report.samples;
            }
        }
    }

    return report;
}

} // namespace

TEST(PolyteHeightMap_ReadsBetweenTexels) {
    SystemAllocator allocator;
    PolyteHeightMap map(allocator);
    PolyteHeightMapSettings settings;
    settings.width = 4;
    settings.height = 2;
    settings.center = 1.0f;
    settings.magnitude = 10.0f;
    settings.border = 7.0f;
    const auto heightOf = [](uint32 x, uint32 y) noexcept { return static_cast<float>(x + y * 4); };
    MakeMap(map, settings, allocator, heightOf);
    CHECK(map.Displacement(Vec2(0.125f, 0.25f)) == -10.0f);
    CHECK(map.Displacement(Vec2(0.25f, 0.25f)) == -5.0f);
    CHECK(map.Displacement(Vec2(0.375f, 0.5f)) == 20.0f);
    // 그림의 왼쪽 끝은 첫 texel과 마지막 texel의 가운데다.
    CHECK(map.Displacement(Vec2(0.0f, 0.25f)) == 5.0f);
    CHECK(map.Displacement(Vec2(1.125f, 1.25f)) == -10.0f);
    settings.addressX = PolyteHeightAddress::Clamp;
    settings.addressY = PolyteHeightAddress::Clamp;
    MakeMap(map, settings, allocator, heightOf);
    CHECK(map.Displacement(Vec2(-3.0f, 0.25f)) == -10.0f);
    CHECK(map.Displacement(Vec2(9.0f, 9.0f)) == 60.0f);
    settings.addressX = PolyteHeightAddress::Mirror;
    MakeMap(map, settings, allocator, heightOf);
    CHECK(map.Displacement(Vec2(-0.375f, 0.25f)) == 0.0f);
    CHECK(map.Displacement(Vec2(1.375f, 0.25f)) == 10.0f);
    settings.addressX = PolyteHeightAddress::Border;
    MakeMap(map, settings, allocator, heightOf);
    CHECK(map.Displacement(Vec2(-1.0f, 0.25f)) == 60.0f);
    CHECK(map.Displacement(Vec2(0.0f, 0.25f)) == 25.0f);
}

TEST(PolyteHeightMap_RejectsWrongInput) {
    SystemAllocator allocator;
    PolyteHeightMap map(allocator);
    PolyteHeightMapSettings settings;
    settings.width = 2;
    settings.height = 2;
    settings.magnitude = 1.0f;
    const auto build = [&](const PolyteHeightMapSettings& wanted, usize count,
                           float value) -> ErrorCode {
        Array<float> texels(allocator);
        for (usize index = 0; index < count; ++index) {
            CHECK(texels.TryPushBack(value));
        }

        const auto built = map.Build(wanted, Move(texels));
        return built ? ErrorCode::None : built.Error();
    };
    CHECK(build(settings, 4, 1.0f) == ErrorCode::None);
    CHECK(build(settings, 3, 2.0f) == ErrorCode::InvalidArgument);
    CHECK(build(settings, 4, platform::PlatformMath::Infinity<float>()) ==
          ErrorCode::InvalidArgument);
    PolyteHeightMapSettings wrong = settings;
    wrong.width = 0;
    CHECK(build(wrong, 0, 2.0f) == ErrorCode::InvalidArgument);
    wrong = settings;
    wrong.magnitude = platform::PlatformMath::QuietNaN<float>();
    CHECK(build(wrong, 4, 2.0f) == ErrorCode::InvalidArgument);
    // 실패하면 앞의 그림이 그대로다.
    CHECK(map.Displacement(Vec2(0.5f, 0.5f)) == 1.0f);
}

TEST(PolyteHeightMap_RangesHoldEveryValue) {
    SystemAllocator allocator;
    constexpr uint32 Sizes[][2] = {{1, 1}, {4, 4}, {7, 5}, {13, 1}, {16, 9}};
    constexpr PolyteHeightAddress Addresses[] = {
        PolyteHeightAddress::Wrap, PolyteHeightAddress::Clamp, PolyteHeightAddress::Mirror,
        PolyteHeightAddress::Border};
    RandomStream random(7);
    for (const auto& size : Sizes) {
        for (uint32 pair = 0; pair < 16; ++pair) {
            PolyteHeightMapSettings settings;
            settings.width = size[0];
            settings.height = size[1];
            settings.addressX = Addresses[pair % 4];
            settings.addressY = Addresses[pair / 4];
            settings.center = 0.5f;
            settings.border = 0.25f;
            // 음수면 최소와 최대가 바뀐다.
            settings.magnitude = pair % 2 == 0 ? 3.0f : -3.0f;
            PolyteHeightMap map(allocator);
            MakeMap(map, settings, allocator,
                    [&](uint32, uint32) noexcept { return random.NextFloat01(); });
            for (uint32 box = 0; box < 60; ++box) {
                const float reach = box % 3 == 0 ? 0.1f : (box % 3 == 1 ? 0.6f : 2.5f);
                const Vec2 low(random.NextFloat01() * 6.0f - 3.0f,
                               random.NextFloat01() * 6.0f - 3.0f);
                const Vec2 high = low + Vec2(random.NextFloat01(), random.NextFloat01()) * reach;
                const PolyteHeightRange range = map.DisplacementRange(low, high);
                CHECK(range.minimum <= range.maximum);
                CHECK(range.minimum >= -1.5f && range.maximum <= 1.5f);
                constexpr uint32 Steps = 16;
                for (uint32 at = 0; at <= Steps * (Steps + 2); ++at) {
                    const Vec2 along(static_cast<float>(at % (Steps + 1)) / Steps,
                                     static_cast<float>(at / (Steps + 1)) / Steps);
                    const Vec2 uv(math::Min(low.x + (high.x - low.x) * along.x, high.x),
                                  math::Min(low.y + (high.y - low.y) * along.y, high.y));
                    const float value = map.Displacement(uv);
                    CHECK(value >= range.minimum - 1.0e-5f && value <= range.maximum + 1.0e-5f);
                }
            }

            // 상자가 점이면 둘레의 네 texel만 본다. 범위가 헛되이 넓지 않다.
            const Vec2 middle(0.5f, 0.5f);
            const PolyteHeightRange point = map.DisplacementRange(middle, middle);
            const Vec2 texel(0.5f / static_cast<float>(size[0]),
                             0.5f / static_cast<float>(size[1]));
            if (size[0] % 2 == 0 && size[1] % 2 == 0) {
                const float corners[4] = {map.Displacement(middle - texel),
                                          map.Displacement(middle + texel),
                                          map.Displacement(middle + Vec2(texel.x, -texel.y)),
                                          map.Displacement(middle + Vec2(-texel.x, texel.y))};
                float low = corners[0];
                float high = corners[0];
                for (const float corner : corners) {
                    low = math::Min(low, corner);
                    high = math::Max(high, corner);
                }

                CHECK(math::Abs(point.minimum - low) < 1.0e-4f);
                CHECK(math::Abs(point.maximum - high) < 1.0e-4f);
            }
        }
    }
}

TEST(PolyteDisplace_RejectsWrongInput) {
    SystemAllocator allocator;
    TestMesh mesh(allocator);
    MakeTerrain(mesh, 2, PlaneSize, 0.0f);
    PolyteHeightMap map(allocator);
    MakeWaves(map, allocator, 16, 1.0f, 10.0f);
    const PolyteHeightMap* const maps[] = {&map};
    PolyteFallbackMesh out(allocator);
    REQUIRE(DisplacePolyteMesh(InputOf(mesh, maps, 1.0f), out));
    const usize kept = out.indices.Size();
    const auto fails = [&](const PolyteDisplaceInput& input) {
        const auto done = DisplacePolyteMesh(input, out);
        return !done && done.Error() == ErrorCode::InvalidArgument && out.indices.Size() == kept;
    };
    CHECK(fails(InputOf(mesh, maps, 0.0f)));
    CHECK(fails(InputOf(mesh, maps, -1.0f)));
    CHECK(fails(InputOf(mesh, maps, platform::PlatformMath::QuietNaN<float>())));
    PolyteDisplaceInput input = InputOf(mesh, maps, 1.0f);
    input.texCoordChannel = 1;
    CHECK(fails(input));
    input = InputOf(mesh, maps, 1.0f);
    input.indices = input.indices.Slice(0, input.indices.Size() - 1);
    CHECK(fails(input));
    mesh.positions[0].x = platform::PlatformMath::Infinity<float>();
    CHECK(fails(InputOf(mesh, maps, 1.0f)));
}

TEST(PolyteDisplace_FlatHeightsAddNoTriangles) {
    SystemAllocator allocator;
    TestMesh mesh(allocator);
    MakeTerrain(mesh, 4, PlaneSize, 0.0f);
    PolyteHeightMapSettings settings;
    settings.width = 8;
    settings.height = 8;
    settings.center = 0.25f;
    settings.magnitude = 20.0f;
    PolyteHeightMap map(allocator);
    MakeMap(map, settings, allocator, [](uint32, uint32) noexcept { return 0.75f; });
    const PolyteHeightMap* const maps[] = {&map};
    PolyteFallbackMesh out(allocator);
    PolyteDisplaceStats stats;
    REQUIRE(DisplacePolyteMesh(InputOf(mesh, maps, 0.1f), out, &stats));
    CheckShape(out);
    CHECK(out.indices.Size() == mesh.indices.Size());
    CHECK(!stats.truncated);
    for (const Vec3& position : out.positions) {
        CHECK(math::Abs(position.z - 10.0f) < 1.0e-4f);
    }

    // 그림이 없는 섹션은 그대로다.
    const PolyteHeightMap* const none[] = {nullptr};
    REQUIRE(DisplacePolyteMesh(InputOf(mesh, none, 0.1f), out));
    CHECK(out.indices.Size() == mesh.indices.Size());
    for (const Vec3& position : out.positions) {
        CHECK(position.z == 0.0f);
    }

    REQUIRE(DisplacePolyteMesh(InputOf(mesh, Span<const PolyteHeightMap* const>(), 0.1f), out));
    CHECK(out.indices.Size() == mesh.indices.Size());
}

TEST(PolyteDisplace_FollowsTheHeights) {
    SystemAllocator allocator;
    TestMesh mesh(allocator);
    MakeTerrain(mesh, 2, PlaneSize, 0.0f);
    PolyteHeightMap map(allocator);
    MakeWaves(map, allocator, 64, 2.0f, 20.0f);
    const PolyteHeightMap* const maps[] = {&map};
    usize before = 0;
    constexpr float Errors[] = {0.4f, 0.1f};
    for (const float relative : Errors) {
        PolyteFallbackMesh out(allocator);
        PolyteDisplaceStats stats;
        REQUIRE(DisplacePolyteMesh(InputOf(mesh, maps, relative), out, &stats));
        CheckShape(out);
        CHECK(!stats.truncated);
        const PlaneReport report = MeasurePlane(out, map, stats.targetError);
        CHECK(report.flipped == 0);
        CHECK(math::Abs(report.area - static_cast<double>(PlaneSize) * PlaneSize) < 0.1);
        CHECK(report.outside * 100 <= report.samples);
        CHECK(report.worst <= stats.targetError * 3.0f);
        CHECK(out.indices.Size() > before * 2);
        before = out.indices.Size();
    }
}

TEST(PolyteDisplace_SplitsOnlyWhereTheSurfaceBends) {
    SystemAllocator allocator;
    TestMesh mesh(allocator);
    MakeTerrain(mesh, 8, PlaneSize, 0.0f);
    PolyteHeightMapSettings settings;
    settings.width = 64;
    settings.height = 64;
    settings.addressX = PolyteHeightAddress::Clamp;
    settings.magnitude = 20.0f;
    PolyteHeightMap map(allocator);
    // 왼쪽 반은 평평하고 오른쪽 반에만 물결이 있다.
    MakeMap(map, settings, allocator, [](uint32 x, uint32) noexcept {
        return x < 32 ? 0.0f : 0.5f * math::Sin(static_cast<float>(x - 32) * 0.4f);
    });
    const PolyteHeightMap* const maps[] = {&map};
    PolyteFallbackMesh out(allocator);
    REQUIRE(DisplacePolyteMesh(InputOf(mesh, maps, 0.2f), out));
    usize flat = 0;
    for (usize first = 0; first < out.indices.Size(); first += 3) {
        const Corners at = CornersOf(out, first);
        const float right = math::Max(at.places[0].x, math::Max(at.places[1].x, at.places[2].x));
        flat += right < PlaneSize * 0.5f - 20.0f ? 1 : 0;
    }

    const usize triangles = out.indices.Size() / 3;
    CHECK(triangles > 500);
    CHECK(flat <= 64);
}

TEST(PolyteDisplace_KeepsClosedMeshesClosed) {
    SystemAllocator allocator;
    PolyteHeightMap map(allocator);
    MakeWaves(map, allocator, 32, 3.0f, 8.0f);
    const PolyteHeightMap* const maps[] = {&map, nullptr, &map, &map, nullptr, &map};
    for (uint32 shape = 0; shape < 3; ++shape) {
        TestMesh mesh(allocator);
        if (shape == 0) {
            MakeSphere(mesh, 12, 24, 3);
        } else if (shape == 1) {
            MakeTorus(mesh, 24, 12);
        } else {
            // 이웃한 섹션 가운데 밀지 않는 것이 있다.
            MakeSectionBox(mesh, 3);
        }

        PolyteFallbackMesh out(allocator);
        PolyteDisplaceStats stats;
        REQUIRE(DisplacePolyteMesh(InputOf(mesh, maps, 0.04f), out, &stats));
        CheckShape(out);
        CHECK(out.indices.Size() > mesh.indices.Size() * 2);
        CHECK(OpenEdges(out, allocator) == 0);
        CHECK(!stats.truncated);
        CHECK(SignedVolume(out) > 0.0);
        for (usize vertex = 0; vertex < out.positions.Size(); ++vertex) {
            const float* const normal = &out.attributes[vertex * out.format.Stride()];
            CHECK(math::Abs(Vec3(normal[0], normal[1], normal[2]).Length() - 1.0f) < 1.0e-3f);
        }
    }
}

TEST(PolyteDisplace_BytesDoNotDependOnThreads) {
    SystemAllocator allocator;
    TestMesh mesh(allocator);
    MakeTorus(mesh, 24, 12);
    PolyteHeightMap map(allocator);
    MakeWaves(map, allocator, 32, 3.0f, 8.0f);
    const PolyteHeightMap* const maps[] = {&map};
    PolyteDisplaceInput input = InputOf(mesh, maps, 0.2f);
    PolyteFallbackMesh serial(allocator);
    REQUIRE(DisplacePolyteMesh(input, serial));
    constexpr uint32 WorkerCounts[] = {1, 7};
    for (const uint32 workers : WorkerCounts) {
        WorkerScheduler scheduler(allocator);
        WorkerSchedulerConfig config;
        config.workerCount = workers;
        REQUIRE(scheduler.Start(config));
        input.scheduler = &scheduler;
        input.scratch = &allocator;
        PolyteFallbackMesh parallel(allocator);
        REQUIRE(DisplacePolyteMesh(input, parallel));
        REQUIRE(scheduler.Shutdown());
        CheckSameBytes(serial, parallel);
    }
}

TEST(PolyteDisplace_LeavesEdgesOfManyTrianglesAlone) {
    SystemAllocator allocator;
    // 세 날개가 변 하나(z축)를 함께 쓴다.
    TestMesh mesh(allocator);
    const auto add = [&](const Vec3& position, const Vec3& normal, const Vec2& uv) {
        REQUIRE(mesh.positions.TryPushBack(position));
        REQUIRE(mesh.normals.TryPushBack(normal));
        REQUIRE(mesh.texCoords.TryPushBack(uv));
    };
    for (uint32 wing = 0; wing < 3; ++wing) {
        const float angle = static_cast<float>(wing) * 2.0f * math::Pi<float> / 3.0f;
        const Vec3 out(math::Cos(angle), math::Sin(angle), 0.0f);
        const Vec3 normal(-out.y, out.x, 0.0f);
        const auto first = static_cast<uint32>(mesh.positions.Size());
        add(Vec3(0.0f, 0.0f, 0.0f), normal, Vec2(0.0f, 0.0f));
        add(Vec3(0.0f, 0.0f, 100.0f), normal, Vec2(0.0f, 1.0f));
        add(out * 100.0f, normal, Vec2(1.0f, 0.0f));
        for (uint32 corner = 0; corner < 3; ++corner) {
            REQUIRE(mesh.indices.TryPushBack(first + corner));
        }

        REQUIRE(mesh.sections.TryPushBack(uint16{0}));
    }

    PolyteHeightMap map(allocator);
    MakeWaves(map, allocator, 32, 2.0f, 6.0f);
    const PolyteHeightMap* const maps[] = {&map};
    PolyteFallbackMesh result(allocator);
    REQUIRE(DisplacePolyteMesh(InputOf(mesh, maps, 0.5f), result));
    CheckShape(result);
    CHECK(result.indices.Size() / 3 > 30);
    // 날개마다 변의 두 끝만 축에 있다. 가운데에 새 정점이 없다.
    uint32 onAxis = 0;
    for (usize vertex = 0; vertex < result.positions.Size(); ++vertex) {
        const float* const values = &result.attributes[vertex * result.format.Stride()];
        onAxis += values[result.format.UvAt(0)] == 0.0f ? 1 : 0;
    }

    CHECK(onAxis == 6);
}

TEST(PolyteDisplace_StopsAtTheTriangleLimit) {
    SystemAllocator allocator;
    TestMesh mesh(allocator);
    MakeSphere(mesh, 12, 24);
    PolyteHeightMap map(allocator);
    MakeWaves(map, allocator, 32, 3.0f, 8.0f);
    const PolyteHeightMap* const maps[] = {&map};
    PolyteDisplaceInput input = InputOf(mesh, maps, 0.03f);
    input.maxTriangles = 1000;
    PolyteFallbackMesh out(allocator);
    PolyteDisplaceStats stats;
    REQUIRE(DisplacePolyteMesh(input, out, &stats));
    CheckShape(out);
    CHECK(stats.truncated);
    CHECK(out.indices.Size() / 3 <= 1000);
    CHECK(out.indices.Size() / 3 > 900);
    CHECK(OpenEdges(out, allocator) == 0);
}

} // namespace polyte_displace_tests_file
