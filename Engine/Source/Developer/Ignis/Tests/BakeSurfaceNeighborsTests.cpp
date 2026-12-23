// 이웃 채우기 시험이다(Docs/Design/Ignis 14.9.5절 "이웃 채우기"): 네 겹까지만, 겹 안의 값을 읽지
// 않는 평균(Jacobi), 크기가 다른 채널, 빈 격자.
#include "../Private/Surface/BakeSurfaceNeighbors.h"
#include "../Private/Surface/BakeSurfaceTexel.h"

#include <Core/Math/Float16.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <IgnisCore/Scene/BakeSurfaceChannels.h>
#include <TestSupport/Test.h>

using namespace rocks;
namespace bake_surface_neighbors_tests_file {

using namespace rocks::bake_surface;

namespace {

constexpr uint32 Side = 16;
constexpr uint32 Texels = Side * Side;

// 주인을 손으로 정하는 격자와 opacity(성분 하나)·normal(성분 셋) 채널이다.
struct NeighborFixture {
    SystemAllocator allocator;
    BakeSurfaceGrid grid{allocator};
    BakeSurfaceChannels channels{allocator};
    bool ready = false;

    NeighborFixture() noexcept {
        grid.side = Side;
        ready = grid.owners.TryResize(Texels).IsOk() && Size(channels.opacity, Side, 1) &&
                Size(channels.normal, Side, 3);
        for (uint32& owner : grid.owners) {
            owner = NoBakeTexelOwner;
        }
    }

    static bool Size(BakeSurfaceImage& image, uint32 size, uint32 components) noexcept {
        image.size = size;
        image.components = components;
        return image.values.TryResize(static_cast<usize>(size) * size * components).IsOk();
    }

    void Own(uint32 x, uint32 y, float value) noexcept {
        const uint32 texel = y * Side + x;
        grid.owners[texel] = 0;
        channels.opacity.values[texel] = StoredBakeChannelValue(value);
        channels.normal.values[texel * 3 + 2] = StoredBakeChannelValue(value);
    }

    float Opacity(uint32 x, uint32 y) const noexcept {
        return Float16::FromBits(channels.opacity.values[y * Side + x]).ToFloat();
    }

    float NormalZ(uint32 x, uint32 y) const noexcept {
        return Float16::FromBits(channels.normal.values[(y * Side + x) * 3 + 2]).ToFloat();
    }
};

uint32 Distance(uint32 a, uint32 b) noexcept {
    return a > b ? a - b : b - a;
}

} // namespace

// texel 하나에서 네 겹(체비쇼프 거리 4)까지 같은 값이 퍼지고 그 밖은 빈 채다.
TEST(BakeSurfaceNeighbors_FourLayers) {
    constexpr uint32 X = 2;
    constexpr uint32 Y = 9;
    NeighborFixture f;
    REQUIRE(f.ready);
    f.Own(X, Y, 0.75f);
    REQUIRE(FillBakeSurfaceNeighbors(f.allocator, f.grid, f.channels).IsOk());
    for (uint32 y = 0; y < Side; ++y) {
        for (uint32 x = 0; x < Side; ++x) {
            const uint32 distance = math::Max(Distance(x, X), Distance(y, Y));
            const uint32 owner = f.grid.owners[y * Side + x];
            const bool filled = distance <= BakeSurfaceFillLayers;
            CHECK(f.Opacity(x, y) == (filled ? 0.75f : 0.0f));
            CHECK(f.NormalZ(x, y) == (filled ? 0.75f : 0.0f));
            if (distance == 0) {
                CHECK(owner == 0);
            } else {
                CHECK(owner == (filled ? FilledBakeTexelOwner : NoBakeTexelOwner));
            }
        }
    }
}

// 같은 겹에서 먼저 채운 texel은 평균에 들어가지 않는다.
TEST(BakeSurfaceNeighbors_LayerReadsPreviousLayers) {
    NeighborFixture f;
    REQUIRE(f.ready);
    f.Own(4, 4, 0.0f);
    f.Own(6, 4, 1.0f);
    REQUIRE(FillBakeSurfaceNeighbors(f.allocator, f.grid, f.channels).IsOk());
    // 첫 겹: 두 주인 사이는 절반이고, 한쪽 주인만 닿으면 그 값이다. 행 우선으로 앞서 채운 (4, 3)의
    // 0을 읽었다면 (5, 3)은 절반이 아니다.
    CHECK(f.Opacity(4, 3) == 0.0f && f.Opacity(6, 3) == 1.0f);
    CHECK(f.Opacity(5, 3) == 0.5f && f.Opacity(5, 4) == 0.5f && f.Opacity(5, 5) == 0.5f);
    // 둘째 겹: 첫 겹 셋(0, 0.5, 1)의 평균이다.
    CHECK(f.Opacity(5, 2) == 0.5f);
    CHECK(f.Opacity(4, 2) == Float16::FromBits(StoredBakeChannelValue(0.5f / 3.0f)).ToFloat());
    // 주인의 값은 바뀌지 않는다.
    CHECK(f.Opacity(4, 4) == 0.0f && f.Opacity(6, 4) == 1.0f);
}

// 한 변이 격자와 다른 채널은 건드리지 않는다. 주인이 없으면 아무것도 채우지 않는다.
TEST(BakeSurfaceNeighbors_SkipsOtherSizesAndEmpty) {
    NeighborFixture f;
    REQUIRE(f.ready);
    REQUIRE(NeighborFixture::Size(f.channels.albedo, Side * 2, 3));
    f.Own(8, 8, 1.0f);
    REQUIRE(FillBakeSurfaceNeighbors(f.allocator, f.grid, f.channels).IsOk());
    CHECK(f.Opacity(9, 9) == 1.0f);
    for (const uint16 value : f.channels.albedo.values) {
        CHECK(value == 0);
    }

    NeighborFixture empty;
    REQUIRE(empty.ready);
    REQUIRE(FillBakeSurfaceNeighbors(empty.allocator, empty.grid, empty.channels).IsOk());
    for (const uint32 owner : empty.grid.owners) {
        CHECK(owner == NoBakeTexelOwner);
    }
}

} // namespace bake_surface_neighbors_tests_file
