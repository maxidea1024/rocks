#include "TerrainDrawBench.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Renderer/TerrainLod.h>
#include <Renderer/VirtualShadowTerrainLod.h>
#include <TestSupport/Test.h>

// 지형의 LOD가 바뀌어 가상 그림자를 다시 그릴지 정하는 식의 시험이다(Docs/Design/VirtualShadows
// 9.7절). 기댓값은 손으로 구했다.
using namespace rocks;
using namespace rocks::render;

namespace virtual_shadow_terrain_lod_tests_file {

using terrain_draw_bench::MaxLod;
using terrain_draw_bench::TerrainAt;

constexpr int32 LodCount = MaxLod + 1;
constexpr usize PairCount = static_cast<usize>(LodCount) * static_cast<usize>(LodCount - 1) / 2;

// LOD의 짝마다 값이 다른 높이 차다. (0, 1)은 200, (0, 3)은 800이고 나머지는 모두 다르다.
struct Deltas {
    Deltas() noexcept {
        usize index = 0;
        for (int32 source = 0; source < LodCount; ++source) {
            for (int32 target = source + 1; target < LodCount; ++target) {
                values[index++] = static_cast<float>(1000 * (source + 1) + 7 * target);
            }
        }

        values[0] = 200.0f;
        values[2] = 800.0f;
    }

    float values[PairCount];
};

// 화면에서 작아도 덜 엄격해지지 않는 지형이다(상한 LOD가 0이다).
TerrainRenderDesc Strict(const Deltas& deltas) noexcept {
    TerrainRenderDesc desc = TerrainAt(0.0);
    desc.mipToMipMaxDeltas = deltas.values;
    desc.lod0ScreenSizeSquared = 0.03f;
    desc.lod1ScreenSizeSquared = 0.02f;
    return desc;
}

bool Differ(const TerrainRenderDesc& desc, float first, float second) noexcept {
    const bool forward = VirtualShadowTerrainLodsDiffer(desc, first, second);
    CHECK(VirtualShadowTerrainLodsDiffer(desc, second, first) == forward);
    return forward;
}

// Δ = |D(0, 3) · 2.25 / 3 − D(0, 1) · 0.5| = |600 − 100| = 500이다.
TEST(VirtualShadowTerrainLod_HeightError) {
    const Deltas deltas;
    TerrainRenderDesc desc = Strict(deltas);
    CHECK(Differ(desc, 0.5f, 2.25f));
    CHECK(!Differ(desc, 0.5f, 0.5f));

    // Z 배율이 높이 차에 곱해진다: 0.49면 245, 0.51이면 255다. 가로 배율은 상관없다.
    desc.localToWorld = Mat4d::Scale(Vec3d(8.0, 8.0, 0.49));
    CHECK(!Differ(desc, 0.5f, 2.25f));
    desc.localToWorld = Mat4d::Scale(Vec3d(0.1, 0.1, 0.51));
    CHECK(Differ(desc, 0.5f, 2.25f));

    // 같은 LOD 안에서는 D(1, 2) = 2014의 비율이다: 0.12면 242, 0.13이면 262다.
    desc.localToWorld = Mat4d::Identity();
    CHECK(!Differ(desc, 1.25f, 1.37f));
    CHECK(Differ(desc, 1.25f, 1.38f));
}

// 화면 크기 0.2(제곱 0.04)가 놓이는 LOD는 1 + ln(0.16 / 0.04) / ln 9 = 1.631이다. 작은 쪽 LOD가
// 0.5이면 (1 − 0.5 / 1.631)² = 0.4808을 곱해 500이 240이 된다.
TEST(VirtualShadowTerrainLod_FadesWithTheScreenSize) {
    const Deltas deltas;
    TerrainRenderDesc desc = Strict(deltas);
    desc.lod0ScreenSizeSquared = 0.25f;
    desc.lod1ScreenSizeSquared = 0.16f;
    const float limit = ComputeTerrainLodFromScreenSize(desc, 0.04f);
    CHECK(limit > 1.63f && limit < 1.632f);
    CHECK(!Differ(desc, 0.5f, 2.25f));
    desc.localToWorld = Mat4d::Scale(Vec3d(1.0, 1.0, 1.05));
    CHECK(Differ(desc, 0.5f, 2.25f));

    // 상한보다 성긴 LOD끼리는 아무리 달라도 그대로 둔다.
    desc.localToWorld = Mat4d::Scale(Vec3d(1.0, 1.0, 1000.0));
    CHECK(!Differ(desc, 1.7f, 4.5f));
    CHECK(Differ(desc, 1.5f, 4.5f));
}

// 마지막 LOD를 넘는 값은 마지막 LOD로 본다. 표가 없거나 LOD가 하나뿐이면 다를 수 없다.
TEST(VirtualShadowTerrainLod_StopsAtTheLastLod) {
    const Deltas deltas;
    TerrainRenderDesc desc = Strict(deltas);
    desc.localToWorld = Mat4d::Scale(Vec3d(1.0, 1.0, 100.0));
    CHECK(!Differ(desc, 5.0f, 9.0f));
    CHECK(Differ(desc, 4.0f, 9.0f));
    desc.lastLodIndex = 2;
    CHECK(!Differ(desc, 2.0f, 9.0f));
    CHECK(Differ(desc, 1.5f, 9.0f));
    desc.lastLodIndex = 0;
    CHECK(!Differ(desc, 0.0f, 9.0f));
    desc.lastLodIndex = MaxLod;
    desc.mipToMipMaxDeltas = {};
    CHECK(!Differ(desc, 0.0f, 5.0f));
}

// 그린 LOD의 양 끝과 견준다. 마지막 것과만 견주면 조금씩 옮겨 가는 변화를 놓친다.
TEST(VirtualShadowTerrainLod_RemembersTheRange) {
    Deltas deltas;
    // LOD 0과 1 사이가 1000이라 0.25보다 크게 달라지면 다시 그린다.
    deltas.values[0] = 1000.0f;
    const TerrainRenderDesc desc = Strict(deltas);
    VirtualShadowTerrainLods drawn;
    CHECK(drawn.IsEmpty());
    const float quiet[] = {0.4f, 0.5f, 0.6f, 0.45f};
    for (const float lod : quiet) {
        CHECK(!AddVirtualShadowTerrainLod(desc, lod, drawn));
    }

    CHECK(drawn.low == 0.4f && drawn.high == 0.6f);
    CHECK(AddVirtualShadowTerrainLod(desc, 0.3f, drawn));
    CHECK(drawn.low == 0.3f && drawn.high == 0.3f);
    CHECK(!AddVirtualShadowTerrainLod(desc, 0.5f, drawn));
    CHECK(AddVirtualShadowTerrainLod(desc, 0.6f, drawn));
    CHECK(drawn.low == 0.6f && drawn.high == 0.6f);
}

} // namespace virtual_shadow_terrain_lod_tests_file
