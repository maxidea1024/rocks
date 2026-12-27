#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Renderer/PathTracingGlassEnergy.h>
#include <Shared/RaySceneLayout.h>
#include <TestSupport/Test.h>

// 경로 추적의 거친 유리가 한 번의 산란으로 내보내는 빛의 비율이다(Docs/Design/RayScene 12.6절).
// 기준값은 GGX의 법선 분포와 높이 상관 Smith를 따로 짠 프로그램으로 표본 16384개를 적분한 것이다.
using namespace rocks;

namespace path_tracing_glass_energy_tests_file {

namespace {

constexpr float GlassEnergyTolerance = 0.004f;
constexpr float GlassEnergyHalfUnorm = 0.6f / 65535.0f;

struct GlassEnergyCase {
    float noV;
    float roughness;
    float ior;
    float albedo;
};

struct MirrorEnergyCase {
    float noV;
    float roughness;
    float albedo;
};

bool IsNear(float value, float expected, float tolerance) noexcept {
    return math::Abs(value - expected) <= tolerance;
}

uint32 CellOf(uint32 column, uint32 row, uint32 layer) noexcept {
    return (layer * render::PathGlassEnergySide + row) * render::PathGlassEnergySide + column;
}

float LowOf(uint32 packed) noexcept {
    return static_cast<float>(packed & 0xFFFFu) / 65535.0f;
}

float HighOf(uint32 packed) noexcept {
    return static_cast<float>(packed >> 16u) / 65535.0f;
}

} // namespace

TEST(PathTracingGlassEnergy_MatchesTheReference) {
    const GlassEnergyCase glass[] = {
        {0.1f, 0.6f, 1.5f, 0.8895f},         {0.5f, 0.3f, 1.5f, 0.9937f},
        {0.5f, 0.6f, 1.5f, 0.9336f},         {0.5f, 1.0f, 1.5f, 0.7437f},
        {0.95f, 0.3f, 1.5f, 0.9990f},        {0.5f, 0.7f, 1.1f, 0.9048f},
        {0.5f, 0.6f, 1.0f / 1.5f, 0.7403f},  {0.5f, 1.0f, 1.0f / 1.5f, 0.5132f},
        {0.95f, 1.0f, 1.0f / 1.5f, 0.4341f}, {0.5f, 0.7f, 1.0f / 1.1f, 0.7303f}};
    for (const GlassEnergyCase& item : glass) {
        CHECK(IsNear(render::PathGlassAlbedoOf(item.noV, item.roughness, item.ior), item.albedo,
                     GlassEnergyTolerance));
    }

    const MirrorEnergyCase mirrors[] = {{0.1f, 0.6f, 0.8824f},  {0.5f, 0.3f, 0.9751f},
                                        {0.5f, 0.5f, 0.8572f},  {0.5f, 0.6f, 0.7821f},
                                        {0.2f, 0.7f, 0.7927f},  {0.8f, 0.9f, 0.4541f},
                                        {0.95f, 0.3f, 0.9900f}, {0.5f, 1.0f, 0.4507f}};
    for (const MirrorEnergyCase& item : mirrors) {
        CHECK(IsNear(render::PathMirrorAlbedoOf(item.noV, item.roughness), item.albedo,
                     GlassEnergyTolerance));
    }
}

// 칸의 순서와 두 방향의 자리다. 셰이더(PathTracingEnergy.rsh)가 같은 식으로 읽는다.
TEST(PathTracingGlassEnergy_TableHoldsTheFunctions) {
    SystemAllocator allocator;
    Array<uint32> table(allocator);
    REQUIRE(table.TryResize(render::PathGlassEnergyTexels));
    render::BuildPathGlassEnergy(table.View());

    // cos (10 / 15)², 거칠기 9 / 15, 굴절률 1 + 2 × (8 / 15)²의 칸이다.
    constexpr float NoV = 0.44444444f;
    constexpr float Roughness = 0.6f;
    constexpr float Ior = 1.56888889f;
    const uint32 cell = table[CellOf(10, 9, 8)];
    CHECK(IsNear(LowOf(cell), render::PathGlassAlbedoOf(NoV, Roughness, Ior), 1.0e-4f));
    CHECK(IsNear(HighOf(cell), render::PathGlassAlbedoOf(NoV, Roughness, 1.0f / Ior), 1.0e-4f));
    CHECK(IsNear(LowOf(cell), 0.9239f, GlassEnergyTolerance));
    CHECK(IsNear(HighOf(cell), 0.7403f, GlassEnergyTolerance));
    // 굴절률의 층 뒤에 반사만의 층이 있다.
    const uint32 mirror = table[CellOf(10, 9, render::PathGlassEnergySide)];
    CHECK(IsNear(LowOf(mirror), render::PathMirrorAlbedoOf(NoV, Roughness), 1.0e-4f));
    CHECK((mirror >> 16u) == 0u);

    // 가장 작은 값은 굴절률이 1에 가까운 거친 유리를 안에서 스쳐 볼 때의 0.046이다.
    constexpr float Smallest = 0.04f;
    bool filled = true;
    for (uint32 index = 0; index < render::PathGlassEnergyTexels; ++index) {
        const bool glass = index < CellOf(0, 0, render::PathGlassEnergySide);
        filled = filled && LowOf(table[index]) > Smallest &&
                 (!glass || HighOf(table[index]) > Smallest);
    }

    CHECK(filled);
    // 매끈하면 잃는 빛이 없다.
    CHECK(IsNear(LowOf(table[CellOf(15, 0, 8)]), 1.0f, 1.0e-3f + GlassEnergyHalfUnorm));
    CHECK(IsNear(LowOf(table[CellOf(15, 0, render::PathGlassEnergySide)]), 1.0f,
                 1.0e-3f + GlassEnergyHalfUnorm));
}

} // namespace path_tracing_glass_energy_tests_file
