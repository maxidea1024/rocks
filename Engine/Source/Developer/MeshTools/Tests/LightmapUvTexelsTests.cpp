#include "../Private/LightmapUvScan.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/PlatformMath.h>
#include <MeshTools/LightmapUvTexels.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 라이트맵 UV의 잘못된 texel 찾기 시험이다(Docs/Design/Ignis 14.19.7·14.19.8절 IG7g5c). 생성한 UV는
// LightmapUvLayoutTests가 본다.
using namespace rocks;
namespace lightmap_uv_texels_tests_file {

// 안쪽이 64 × 64인 해상도다. UV 1/64이 한 texel이다.
constexpr uint32 Resolution = 66;
constexpr float Texel = 1.0f / 64.0f;

// 삼각형 표면이다. 사각형마다 정점을 따로 둔다.
struct Sheet {
    explicit Sheet(Allocator& allocator) noexcept
        : positions(allocator), uvs(allocator), indices(allocator) {
    }

    bool AddTriangle(const Vec3 (&at)[3], const Vec2 (&uv)[3]) noexcept {
        for (uint32 k = 0; k < 3; ++k) {
            if (!indices.TryPushBack(static_cast<uint32>(positions.Size())) ||
                !positions.TryPushBack(at[k]) || !uvs.TryPushBack(uv[k])) {
                return false;
            }
        }

        return true;
    }

    // 네 귀퉁이가 도는 차례인 사각형이다.
    bool AddQuad(const Vec3 (&at)[4], const Vec2 (&uv)[4]) noexcept {
        return AddTriangle({at[0], at[1], at[2]}, {uv[0], uv[1], uv[2]}) &&
               AddTriangle({at[0], at[2], at[3]}, {uv[0], uv[2], uv[3]});
    }

    // UV가 [low, high]이고, 위치는 UV를 100배 해 x로 shift만큼 옮긴 사각형이다. shift가 같으면
    // 맞닿은 변의 위치도 같다.
    bool AddRect(Vec2 low, Vec2 high, float shift) noexcept {
        const Vec2 uv[4] = {low, Vec2(high.x, low.y), high, Vec2(low.x, high.y)};
        const auto at = [shift](const Vec2& corner) noexcept {
            return Vec3(corner.x * 100.0f + shift, corner.y * 100.0f, 0.0f);
        };
        return AddQuad({at(uv[0]), at(uv[1]), at(uv[2]), at(uv[3])}, uv);
    }

    // 한 변 cells칸으로 나눈 사각형이다.
    bool AddGrid(uint32 cells, Vec2 low, float size, float shift) noexcept {
        const float step = size / static_cast<float>(cells);
        for (uint32 cell = 0; cell < cells * cells; ++cell) {
            const Vec2 corner(low.x + step * static_cast<float>(cell % cells),
                              low.y + step * static_cast<float>(cell / cells));
            if (!AddRect(corner, corner + Vec2(step, step), shift)) {
                return false;
            }
        }

        return true;
    }

    LightmapUvSurface Surface() const noexcept {
        return {positions.View(), uvs.View(), indices.View()};
    }

    Array<Vec3> positions;
    Array<Vec2> uvs;
    Array<uint32> indices;
};

struct Bench {
    Bench() noexcept : sheet(allocator), found(allocator) {
    }

    bool Find(uint32 resolution = Resolution) noexcept {
        return FindLightmapUvTexels(sheet.Surface(), resolution, found).IsOk() &&
               found.resolution == resolution &&
               found.texels.Size() == static_cast<usize>(resolution) * resolution && CountsMatch();
    }

    LightmapUvTexel At(uint32 row, uint32 column) const noexcept {
        return found.texels[static_cast<usize>(row) * found.resolution + column];
    }

    // 줄과 칸이 모두 [first, end)인 texel만 kind이고 나머지는 깨끗한지다.
    bool IsOnlySquare(uint32 first, uint32 end, LightmapUvTexel kind) const noexcept {
        for (uint32 row = 0; row < found.resolution; ++row) {
            for (uint32 column = 0; column < found.resolution; ++column) {
                const bool inside = row >= first && row < end && column >= first && column < end;
                if (At(row, column) != (inside ? kind : LightmapUvTexel::Clean)) {
                    return false;
                }
            }
        }

        return true;
    }

    bool IsClean() const noexcept {
        return found.overlappingCount == 0 && found.crowdedCount == 0;
    }

    bool CountsMatch() const noexcept {
        uint32 overlapping = 0;
        uint32 crowded = 0;
        for (const LightmapUvTexel texel : found.texels) {
            overlapping += texel == LightmapUvTexel::Overlapping ? 1 : 0;
            crowded += texel == LightmapUvTexel::Crowded ? 1 : 0;
        }

        return overlapping == found.overlappingCount && crowded == found.crowdedCount;
    }

    SystemAllocator allocator;
    Sheet sheet;
    LightmapUvTexels found;
};

// 겹침: 큰 사각형 위에 놓은 작은 사각형의 자리만 표시한다. 가장자리 한 texel은 여백이라 UV 1/4은
// 줄·칸 17이다. 두 사각형의 대각선이 texel 중심을 지나도 빠진 칸이 없다.
TEST(LightmapUvTexels_Overlap) {
    Bench bench;
    REQUIRE(bench.sheet.AddRect(Vec2(0, 0), Vec2(1, 1), 0.0f));
    REQUIRE(bench.Find());
    CHECK(bench.IsClean());

    REQUIRE(bench.sheet.AddRect(Vec2(0.25f, 0.25f), Vec2(0.5f, 0.5f), 500.0f));
    REQUIRE(bench.Find());
    CHECK(bench.found.overlappingCount == 16 * 16);
    for (uint32 row = 17; row < 33; ++row) {
        for (uint32 column = 17; column < 33; ++column) {
            CHECK(bench.At(row, column) == LightmapUvTexel::Overlapping);
        }
    }

    // 다른 chart이므로 둘레의 한 texel은 여백 모자람이다.
    CHECK(bench.found.crowdedCount == 18 * 18 - 16 * 16);
    CHECK(bench.At(16, 16) == LightmapUvTexel::Crowded &&
          bench.At(15, 16) == LightmapUvTexel::Clean);
}

// 문턱: 굽기의 검사가 알리지 않는 겹침(1% 아래)은 겹침으로 표시하지 않는다. 범위 밖 삼각형이 있으면
// 검사 없이 보이는 겹침을 모두 표시한다.
TEST(LightmapUvTexels_OverlapThreshold) {
    Bench bench;
    REQUIRE(bench.sheet.AddGrid(16, Vec2(0, 0), 1.0f, 0.0f));
    REQUIRE(bench.sheet.AddGrid(2, Vec2(0.5f, 0.5f), 4.0f * Texel, 500.0f));
    REQUIRE(bench.Find());
    CHECK(bench.found.overlappingCount == 0 && bench.found.crowdedCount > 0);

    REQUIRE(bench.sheet.AddRect(Vec2(1.5f, 0.0f), Vec2(1.75f, 0.25f), 0.0f));
    REQUIRE(bench.Find());
    CHECK(bench.found.overlappingCount == 4 * 4);
}

// 검사가 찾은 겹침이 이 해상도의 texel에 드러나지 않으면 겹친 삼각형의 무게중심을 표시한다.
TEST(LightmapUvTexels_HiddenOverlapMarksCentroids) {
    Bench bench;
    REQUIRE(bench.sheet.AddTriangle({Vec3(0, 0, 0), Vec3(100, 0, 0), Vec3(100, 100, 0)},
                                    {Vec2(0, 0), Vec2(1, 0), Vec2(1, 1)}));
    REQUIRE(bench.sheet.AddTriangle({Vec3(500, 0, 0), Vec3(510, 0, 0), Vec3(510, 10, 0)},
                                    {Vec2(0.6f, 0.2f), Vec2(0.7f, 0.2f), Vec2(0.7f, 0.3f)}));
    // 안쪽이 2 × 2라 작은 삼각형은 어느 중심도 덮지 않는다. 두 무게중심은 같은 texel이다.
    REQUIRE(bench.Find(4));
    CHECK(bench.found.overlappingCount == 1);
    CHECK(bench.At(1, 2) == LightmapUvTexel::Overlapping);
}

// 여백: 두 chart가 한 texel 떨어지면 사이의 texel을 둘 다 읽는다. 두 texel이면 저마다 읽는다.
// 옆으로 놓아도 위아래로 놓아도 같고, 여유가 상한에 닿는 해상도에서도 같다.
TEST(LightmapUvTexels_Padding) {
    struct Case {
        float gap;
        uint32 columns;
    };
    // 맞닿으면 경계 양쪽의 texel 하나씩, 두 texel보다 가까우면 사이의 하나를 함께 읽는다.
    const Case cases[] = {{0.0f, 2}, {0.5f, 1}, {1.0f, 1}, {2.0f, 0}, {5.0f, 0}};
    const uint32 resolutions[] = {Resolution, 2050};
    for (const uint32 resolution : resolutions) {
        const float step = 1.0f / static_cast<float>(resolution - 2);
        const float width = 16.0f * step;
        for (const Case& test : cases) {
            const float next = width + test.gap * step;
            const Vec2 starts[] = {Vec2(next, 0), Vec2(0, next)};
            for (const Vec2& start : starts) {
                Bench bench;
                REQUIRE(bench.sheet.AddRect(Vec2(0, 0), Vec2(width, width), 0.0f));
                REQUIRE(bench.sheet.AddRect(start, start + Vec2(width, width), 500.0f));
                REQUIRE(bench.Find(resolution));
                // 나란한 쪽으로 한 texel씩 더 읽는다(하나는 가장자리 여백이다).
                CHECK(bench.found.overlappingCount == 0);
                CHECK(bench.found.crowdedCount == test.columns * 18);
            }
        }
    }
}

// chart: 위치와 UV가 같은 꼭짓점으로 이어진 면은 한 chart라 맞닿아도 된다. 양쪽 UV가 반올림만큼
// 달라도 이어지고, 눈에 띄게 다르면 아니다.
TEST(LightmapUvTexels_SeamsJoinCharts) {
    struct Case {
        float drift;
        bool clean;
    };
    const Case cases[] = {{0.0f, true}, {1.0f / 4096.0f, true}, {0.25f * Texel, false}};
    for (const Case& test : cases) {
        Bench bench;
        const Vec2 high(16 * Texel, 16 * Texel);
        REQUIRE(bench.sheet.AddRect(Vec2(0, 0), high, 0.0f));
        REQUIRE(bench.sheet.AddRect(Vec2(16 * Texel, 0), Vec2(32 * Texel, 16 * Texel), 0.0f));
        for (usize vertex = 6; vertex < 12; ++vertex) {
            bench.sheet.uvs[vertex].x += test.drift;
        }

        REQUIRE(bench.Find());
        CHECK(bench.IsClean() == test.clean);
    }
}

// UV 넓이가 0인 띠가 이은 두 면은 한 chart다(위에서 투영한 계단). 띠가 없으면 위치가 다른 두
// chart다.
TEST(LightmapUvTexels_FlatStripJoinsCharts) {
    const bool cases[] = {true, false};
    for (const bool joined : cases) {
        Bench bench;
        const float edge = 16 * Texel;
        const float right = 32 * Texel;
        REQUIRE(
            bench.sheet.AddQuad({Vec3(0, 0, 0), Vec3(25, 0, 0), Vec3(25, 25, 0), Vec3(0, 25, 0)},
                                {Vec2(0, 0), Vec2(edge, 0), Vec2(edge, edge), Vec2(0, edge)}));
        REQUIRE(bench.sheet.AddQuad(
            {Vec3(25, 0, 10), Vec3(50, 0, 10), Vec3(50, 25, 10), Vec3(25, 25, 10)},
            {Vec2(edge, 0), Vec2(right, 0), Vec2(right, edge), Vec2(edge, edge)}));
        if (joined) {
            REQUIRE(bench.sheet.AddQuad(
                {Vec3(25, 0, 0), Vec3(25, 0, 10), Vec3(25, 25, 10), Vec3(25, 25, 0)},
                {Vec2(edge, 0), Vec2(edge, 0), Vec2(edge, edge), Vec2(edge, edge)}));
        }

        REQUIRE(bench.Find());
        CHECK(bench.IsClean() == joined);
    }
}

// 작은 해상도: 1·2는 여백 없이 전체가 안쪽이다.
TEST(LightmapUvTexels_SmallResolutions) {
    Bench bench;
    REQUIRE(bench.sheet.AddRect(Vec2(0, 0), Vec2(1, 1), 0.0f));
    REQUIRE(bench.sheet.AddRect(Vec2(0, 0), Vec2(1, 1), 500.0f));
    const uint32 resolutions[] = {1, 2};
    for (const uint32 resolution : resolutions) {
        REQUIRE(bench.Find(resolution));
        CHECK(bench.IsOnlySquare(0, resolution, LightmapUvTexel::Overlapping));
    }

    REQUIRE(bench.Find(3));
    CHECK(bench.found.overlappingCount == 1 && bench.At(1, 1) == LightmapUvTexel::Overlapping);
}

// 상한: 몹시 겹친 메시는 그때까지 찾은 것만 남기고 여백은 보지 않는다.
TEST(LightmapUvTexels_WorkLimit) {
    Bench bench;
    for (uint32 layer = 0; layer < 20; ++layer) {
        REQUIRE(bench.sheet.AddRect(Vec2(0.25f, 0.25f), Vec2(0.5f, 0.5f),
                                    500.0f * static_cast<float>(layer)));
    }

    REQUIRE(bench.Find());
    CHECK(bench.found.overlappingCount == 16 * 16 && bench.found.crowdedCount == 18 * 18 - 16 * 16);
    REQUIRE(lightmap_uv::FindTexelsWithin(bench.sheet.Surface(), Resolution, 1000, bench.found));
    CHECK(bench.found.overlappingCount == 16 * 16 && bench.found.crowdedCount == 0);
}

// 여백을 보다가 상한에 닿으면 그때까지 찾은 것이 남는다. 겹침은 덮은 칸이라 먼저 끝난다.
TEST(LightmapUvTexels_WorkLimitWhileCrowded) {
    Bench bench;
    REQUIRE(bench.sheet.AddRect(Vec2(0, 0), Vec2(8 * Texel, 8 * Texel), 0.0f));
    REQUIRE(bench.sheet.AddRect(Vec2(8 * Texel, 0), Vec2(16 * Texel, 8 * Texel), 500.0f));
    for (uint32 chart = 0; chart < 200; ++chart) {
        const float left = 20 * Texel + static_cast<float>(chart) * (Texel / 64.0f);
        REQUIRE(bench.sheet.AddRect(Vec2(left, 0), Vec2(left + Texel / 128.0f, Texel / 4.0f),
                                    1000.0f + 500.0f * static_cast<float>(chart)));
    }

    REQUIRE(bench.Find());
    const uint32 all = bench.found.crowdedCount;
    const uint32 first = 2 * 10;
    CHECK(all > first && bench.found.overlappingCount == 0);
    // 앞의 두 사각형은 넉넉히 끝나고 가는 chart들은 끝나지 않는다.
    REQUIRE(lightmap_uv::FindTexelsWithin(bench.sheet.Surface(), Resolution, 1400, bench.found));
    CHECK(bench.found.crowdedCount >= first && bench.found.crowdedCount < all);
    CHECK(bench.At(1, 8) == LightmapUvTexel::Crowded && bench.At(1, 9) == LightmapUvTexel::Crowded);
}

// 격자 옆으로 벗어난 삼각형은 줄을 훑지 않으므로 상한을 쓰지 않는다. 뒤의 겹침이 그대로 보인다.
TEST(LightmapUvTexels_TrianglesBesideTheGridAreFree) {
    Bench bench;
    for (uint32 tile = 0; tile < 500; ++tile) {
        const float left = 5.0f + static_cast<float>(tile);
        REQUIRE(bench.sheet.AddRect(Vec2(left, 0), Vec2(left + 1.0f, 1), 0.0f));
    }

    REQUIRE(bench.sheet.AddRect(Vec2(0, 0), Vec2(0.25f, 0.25f), 0.0f));
    REQUIRE(bench.sheet.AddRect(Vec2(0, 0), Vec2(0.25f, 0.25f), 500.0f));
    REQUIRE(lightmap_uv::FindTexelsWithin(bench.sheet.Surface(), Resolution, 5000, bench.found));
    CHECK(bench.found.overlappingCount == 16 * 16 && bench.found.crowdedCount == 18 * 18 - 16 * 16);
}

// 유한하지 않은 UV의 삼각형은 아무 texel도 덮거나 읽지 않는다.
TEST(LightmapUvTexels_NonFiniteUvs) {
    Bench bench;
    REQUIRE(bench.sheet.AddRect(Vec2(0, 0), Vec2(0.5f, 0.5f), 0.0f));
    REQUIRE(bench.sheet.AddRect(Vec2(0, 0), Vec2(0.5f, 0.5f), 500.0f));
    bench.sheet.uvs[6].x = platform::PlatformMath::QuietNaN<float>();
    bench.sheet.uvs[9].y = platform::PlatformMath::Infinity<float>();
    REQUIRE(bench.Find());
    CHECK(bench.IsClean());
}

// 모두 NaN이면 범위 밖으로 세지 않으므로 검사의 짝 판정까지 간다. 큰 삼각형으로 보면 삼각형 수의
// 제곱이 걸린다(여기서는 16억 짝).
TEST(LightmapUvTexels_AllNaNUvs) {
    Bench bench;
    REQUIRE(bench.sheet.AddGrid(141, Vec2(0, 0), 1.0f, 0.0f));
    for (Vec2& uv : bench.sheet.uvs) {
        uv.x = platform::PlatformMath::QuietNaN<float>();
    }

    REQUIRE(bench.Find());
    CHECK(bench.IsClean());
}

// 입력 오류와 빈 메시다. 실패하면 앞의 결과가 남지 않는다.
TEST(LightmapUvTexels_Input) {
    Bench bench;
    REQUIRE(bench.Find());
    CHECK(bench.IsClean());
    REQUIRE(bench.sheet.AddRect(Vec2(0, 0), Vec2(1, 1), 0.0f));
    REQUIRE(bench.Find(LightmapUvTexelsMaxResolution / 64));
    const auto fails = [&bench](const LightmapUvSurface& surface, uint32 resolution) noexcept {
        const auto done = FindLightmapUvTexels(surface, resolution, bench.found);
        return !done && done.Error() == ErrorCode::InvalidArgument &&
               bench.found.texels.IsEmpty() && bench.found.resolution == 0;
    };
    const LightmapUvSurface surface = bench.sheet.Surface();
    CHECK(fails(surface, 0));
    CHECK(fails(surface, LightmapUvTexelsMaxResolution + 1));
    CHECK(fails({surface.positions, surface.uvs.Slice(0, 5), surface.indices}, Resolution));
    CHECK(fails({surface.positions, surface.uvs, surface.indices.Slice(0, 5)}, Resolution));
    const uint32 outside[] = {0, 1, 6};
    CHECK(fails({surface.positions, surface.uvs, outside}, Resolution));
}

// 할당이 어디서 실패해도 오류를 주고 결과는 비어 있다.
TEST(LightmapUvTexels_AllocationFailures) {
    Bench bench;
    REQUIRE(bench.sheet.AddRect(Vec2(0, 0), Vec2(0.5f, 0.5f), 0.0f));
    REQUIRE(bench.sheet.AddRect(Vec2(0.5f, 0), Vec2(1.0f, 0.5f), 500.0f));
    test::NFailAllocator failing(bench.allocator);
    LightmapUvTexels found(failing);
    REQUIRE(FindLightmapUvTexels(bench.sheet.Surface(), Resolution, found));
    const uint64 attempts = failing.Attempts();
    CHECK(attempts > 3 && found.crowdedCount > 0);
    for (uint64 attempt = 1; attempt <= attempts; ++attempt) {
        LightmapUvTexels fresh(failing);
        failing.FailOnAttempt(attempt);
        const auto done = FindLightmapUvTexels(bench.sheet.Surface(), Resolution, fresh);
        CHECK(!done && done.Error() == ErrorCode::OutOfMemory);
        CHECK(fresh.texels.IsEmpty() && fresh.resolution == 0 && fresh.crowdedCount == 0);
    }

    failing.DisableFailure();
}

} // namespace lightmap_uv_texels_tests_file
