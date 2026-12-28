#include <Core/Memory/SystemAllocator.h>
#include <RenderData/RenderLightDesc.h>
#include <RenderData/SceneChangeList.h>
#include <Renderer/AtmosphereTransmittance.h>
#include <Renderer/LightFunctionAtlas.h>
#include <Renderer/LightGrid.h>
#include <Renderer/LightProfileAtlas.h>
#include <Renderer/RadiaLights.h>
#include <Renderer/RectLightAtlas.h>
#include <Renderer/RenderLightTable.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// surface cache를 비추는 광원 모으기(Docs/Design/Renderer 37.5h절 4.3)의 시험이다.
using namespace rocks;

namespace radia_lights_tests_file {

using render::BuildRadiaLights;
using render::ForwardLightAtlasSlots;
using render::ForwardLightFloat4Count;
using render::RadiaLights;
using render::RenderLightAdd;
using render::RenderLightDesc;
using render::RenderLightKind;
using render::RenderLightTable;

constexpr uint32 Unlimited = 1u << 20;

RenderLightDesc LocalLight(RenderLightKind kind, const Vec3d& position) noexcept {
    RenderLightDesc desc;
    desc.kind = kind;
    desc.position = position;
    desc.color = Vec3d(1.0, 2.0, 4.0);
    desc.attenuationRadius = 500.0;
    // 사각 광원의 반 크기다. 0이면 표가 받지 않는다.
    if (kind == RenderLightKind::Rect) {
        desc.sourceRadius = 20.0f;
        desc.sourceLength = 10.0f;
    }

    return desc;
}

RenderLightDesc SunLight(int32 atmosphereIndex) noexcept {
    RenderLightDesc desc;
    desc.kind = RenderLightKind::Directional;
    desc.direction = Vec3d(0.0, 0.0, 1.0);
    desc.color = Vec3d(8.0, 8.0, 8.0);
    desc.atmosphereSunLightIndex = atmosphereIndex;
    return desc;
}

bool AddLights(RenderLightTable& table, Span<const RenderLightDesc> descs,
               bool atmosphere = false) noexcept {
    SystemAllocator allocator;
    Array<RenderLightAdd> adds(allocator);
    for (uint32 index = 0; index < descs.Size(); ++index) {
        if (!adds.TryPushBack(
                RenderLightAdd{render::RenderLightId{SlotHandle{index, 1}}, descs[index]})) {
            return false;
        }
    }

    render::SceneChangeList changes;
    changes.lightAdds = adds.View();
    changes.skyAtmosphereChanged = atmosphere;
    changes.skyAtmosphere.present = atmosphere;
    if (!table.Reserve(changes)) {
        return false;
    }

    table.Apply(changes);
    return true;
}

TEST(RadiaLights_GathersEveryLightThatReachesSurfaces) {
    SystemAllocator allocator;
    RenderLightTable table(allocator);
    RenderLightDesc hidden = LocalLight(RenderLightKind::Point, Vec3d(0.0, 0.0, 0.0));
    hidden.diffuseScale = 0.0f;
    RenderLightDesc directOnly = LocalLight(RenderLightKind::Point, Vec3d(0.0, 0.0, 0.0));
    directOnly.indirectLightingScale = 0.0f;
    RenderLightDesc dark = LocalLight(RenderLightKind::Point, Vec3d(0.0, 0.0, 0.0));
    dark.color = Vec3d();
    RenderLightDesc boosted = LocalLight(RenderLightKind::Spot, Vec3d(300.0, 0.0, 50.0));
    boosted.indirectLightingScale = 2.0f;
    boosted.cosOuterCone = 0.5f;
    boosted.invCosConeDifference = 4.0f;
    // 카메라에서 아주 멀고 화면 거리로는 꺼진 광원도 넣는다.
    RenderLightDesc distant = LocalLight(RenderLightKind::Point, Vec3d(1.0e6, 0.0, 0.0));
    distant.maxDrawDistance = 100.0f;
    const RenderLightDesc descs[] = {SunLight(-1), hidden, directOnly, dark, boosted, distant};
    REQUIRE(AddLights(table, descs));

    RadiaLights lights(allocator);
    const uint32 directional[] = {0};
    const Vec3d camera(100.0, 0.0, 0.0);
    REQUIRE(
        BuildRadiaLights(table, ForwardLightAtlasSlots{}, directional, camera, Unlimited, lights));
    REQUIRE(lights.count == 3 && lights.local.Size() == 2);
    CHECK(lights.local[0] == 4 && lights.local[1] == 5 && lights.dropped == 0);
    REQUIRE(lights.data.Size() == 3 * ForwardLightFloat4Count);
    CHECK(lights.data[1].x == 8.0f);
    const shader::ShaderFloat4* spot = &lights.data[ForwardLightFloat4Count];
    CHECK(spot[0].x == 200.0f && spot[0].z == 50.0f);
    CHECK(spot[1].x == 2.0f && spot[1].y == 4.0f && spot[1].z == 8.0f);
    CHECK(lights.data[2 * ForwardLightFloat4Count + 1].z == 4.0f);
}

// surface cache에는 확산광만 담긴다. 히트에서 평가한 표면은 정반사도 하므로 정반사만 하는 광원도
// 비춘다(RayScene 8.4.4절).
TEST(RadiaLights_RayHitsAlsoTakeLightsThatOnlyReflect) {
    SystemAllocator allocator;
    RenderLightTable table(allocator);
    RenderLightDesc glossOnly = LocalLight(RenderLightKind::Point, Vec3d(100.0, 0.0, 0.0));
    glossOnly.diffuseScale = 0.0f;
    RenderLightDesc nothing = glossOnly;
    nothing.specularScale = 0.0f;
    RenderLightDesc directOnly = glossOnly;
    directOnly.indirectLightingScale = 0.0f;
    const RenderLightDesc descs[] = {nothing, glossOnly, directOnly,
                                     LocalLight(RenderLightKind::Point, Vec3d(200.0, 0.0, 0.0))};
    REQUIRE(AddLights(table, descs));

    RadiaLights lights(allocator);
    REQUIRE(BuildRadiaLights(table, ForwardLightAtlasSlots{}, {}, Vec3d(), Unlimited, lights));
    REQUIRE(lights.count == 1);
    CHECK(lights.local[0] == 3);
    REQUIRE(BuildRadiaLights(table, ForwardLightAtlasSlots{}, {}, Vec3d(), Unlimited, lights,
                             render::RadiaLightUse::RayHits));
    REQUIRE(lights.count == 2 && lights.local.Size() == 2);
    CHECK(lights.local[0] == 1 && lights.local[1] == 3);
}

// 경로 추적은 직접광도 같은 목록에서 고른다. 간접광 배율은 색에 곱하지 않고 따로 싣는다(RayScene
// 10.6절).
TEST(RadiaLights_PathTracingKeepsTheIndirectScaleApart) {
    SystemAllocator allocator;
    RenderLightTable table(allocator);
    RenderLightDesc directOnly = LocalLight(RenderLightKind::Point, Vec3d(100.0, 0.0, 0.0));
    directOnly.indirectLightingScale = 0.0f;
    RenderLightDesc boosted = LocalLight(RenderLightKind::Rect, Vec3d(200.0, 0.0, 0.0));
    boosted.indirectLightingScale = 3.0f;
    boosted.diffuseScale = 0.0f;
    RenderLightDesc nothing = boosted;
    nothing.specularScale = 0.0f;
    RenderLightDesc dark = directOnly;
    dark.color = Vec3d();
    const RenderLightDesc descs[] = {directOnly, boosted, nothing, dark};
    REQUIRE(AddLights(table, descs));

    RadiaLights lights(allocator);
    REQUIRE(BuildRadiaLights(table, ForwardLightAtlasSlots{}, {}, Vec3d(), Unlimited, lights,
                             render::RadiaLightUse::PathTracing));
    REQUIRE(lights.count == 2 && lights.local.Size() == 2);
    CHECK(lights.local[0] == 0 && lights.local[1] == 1);
    const shader::ShaderFloat4* const first = lights.data.Data();
    const shader::ShaderFloat4* const second = first + ForwardLightFloat4Count;
    CHECK(first[1].x == 1.0f && first[1].y == 2.0f && first[1].z == 4.0f);
    CHECK(second[1].x == 1.0f && second[1].y == 2.0f && second[1].z == 4.0f);
    CHECK(first[render::PathTracingLightScaleCell].z == 0.0f);
    CHECK(second[render::PathTracingLightScaleCell].z == 3.0f);
}

TEST(RadiaLights_KeepsTheDirectionalLightsWhenTheBufferIsSmall) {
    SystemAllocator allocator;
    RenderLightTable table(allocator);
    const RenderLightDesc descs[] = {LocalLight(RenderLightKind::Point, Vec3d(1.0, 0.0, 0.0)),
                                     SunLight(-1),
                                     LocalLight(RenderLightKind::Point, Vec3d(2.0, 0.0, 0.0)),
                                     LocalLight(RenderLightKind::Point, Vec3d(3.0, 0.0, 0.0))};
    REQUIRE(AddLights(table, descs));

    RadiaLights lights(allocator);
    const uint32 directional[] = {1};
    REQUIRE(BuildRadiaLights(table, ForwardLightAtlasSlots{}, directional, Vec3d(),
                             2 * ForwardLightFloat4Count + 3, lights));
    CHECK(lights.count == 2 && lights.dropped == 2);
    REQUIRE(lights.local.Size() == 1);
    CHECK(lights.local[0] == 0);
}

TEST(RadiaLights_CarriesProfilesFunctionsAndTheAtmosphere) {
    SystemAllocator allocator;
    RenderLightTable table(allocator);
    RenderLightDesc sun = SunLight(0);
    sun.perPixelAtmosphereTransmittance = true;
    sun.indirectLightingScale = 0.5f;
    const RenderLightDesc descs[] = {sun, LocalLight(RenderLightKind::Point, Vec3d(1.0, 0.0, 0.0))};
    REQUIRE(AddLights(table, descs, true));

    render::LightProfileAtlasLayout profiles(allocator);
    profiles.resolution = 128;
    profiles.lightFunctions = 1;
    const uint32 slices[] = {render::LightProfileAtlasNoSlice, 3};
    const uint32 functions[] = {render::LightFunctionNoSlot, 0};
    ForwardLightAtlasSlots slots;
    slots.profileAtlas = &profiles;
    slots.profileSliceOfRow = slices;
    slots.functionSlotOfRow = functions;

    RadiaLights lights(allocator);
    const uint32 directional[] = {0};
    REQUIRE(BuildRadiaLights(table, slots, directional, Vec3d(), Unlimited, lights));
    REQUIRE(lights.count == 2);
    const usize functionAt = 2 * ForwardLightFloat4Count;
    const usize atmosphereAt = functionAt + render::LightFunctionInfoFloat4Count;
    REQUIRE(lights.data.Size() == atmosphereAt + render::AtmosphereTransmittanceRecordFloat4Count);
    CHECK(lights.data[ForwardLightFloat4Count + 7].z == 3.0f);
    CHECK(lights.data[ForwardLightFloat4Count + 7].w == static_cast<float>(functionAt));
    CHECK(lights.data[render::AtmosphereTransmittanceRecordCell].y ==
          static_cast<float>(atmosphereAt));
    // 대기 밖의 색에도 간접광 배율을 곱한다.
    CHECK(lights.data[atmosphereAt].x == 4.0f);

    // 기록이 들어갈 자리가 없으면 광원만 남기고 센다.
    REQUIRE(
        BuildRadiaLights(table, slots, directional, Vec3d(), 2 * ForwardLightFloat4Count, lights));
    CHECK(lights.count == 2 && lights.data.Size() == 2 * ForwardLightFloat4Count);
    CHECK(lights.records.lightFunctions == 1 && lights.records.atmosphereTransmittance == 1);
}

// 대기를 지나는 경로의 해는 대기 밖의 색이고, 투과율의 기록이 없다(RayScene 13.4절).
TEST(RadiaLights_TracedAtmospheresKeepTheColorOutside) {
    SystemAllocator allocator;
    RenderLightTable table(allocator);
    RenderLightDesc sun = SunLight(0);
    sun.perPixelAtmosphereTransmittance = true;
    sun.indirectLightingScale = 0.5f;
    render::SceneChangeList changes;
    const RenderLightAdd adds[] = {{render::RenderLightId{SlotHandle{0, 1}}, sun}};
    changes.lightAdds = adds;
    changes.skyAtmosphereChanged = true;
    changes.skyAtmosphere.present = true;
    changes.skyAtmosphere.rayleighScattering = Vec3d(0.01, 0.02, 0.03);
    REQUIRE(table.Reserve(changes));
    table.Apply(changes);
    REQUIRE(table.LightingColor(0).z < 7.0);

    RadiaLights lights(allocator);
    const uint32 directional[] = {0};
    REQUIRE(BuildRadiaLights(table, ForwardLightAtlasSlots{}, directional, Vec3d(), Unlimited,
                             lights, render::RadiaLightUse::PathTracingInAtmosphere));
    REQUIRE(lights.count == 1 && lights.data.Size() == ForwardLightFloat4Count);
    CHECK(lights.data[1].x == 8.0f && lights.data[1].z == 8.0f);
    CHECK(lights.data[render::PathTracingLightScaleCell].z == 0.5f);

    REQUIRE(BuildRadiaLights(table, ForwardLightAtlasSlots{}, directional, Vec3d(), Unlimited,
                             lights, render::RadiaLightUse::PathTracing));
    CHECK(lights.data[1].z < 7.0f && lights.data.Size() > ForwardLightFloat4Count);
}

TEST(RadiaLights_StaysEmptyAfterAllocationFailure) {
    SystemAllocator system;
    RenderLightTable table(system);
    const RenderLightDesc descs[] = {LocalLight(RenderLightKind::Point, Vec3d(1.0, 0.0, 0.0))};
    REQUIRE(AddLights(table, descs));
    for (usize attempt = 1; attempt <= 2; ++attempt) {
        test::NFailAllocator failing(system);
        RadiaLights lights(failing);
        failing.FailOnAttempt(attempt);
        CHECK(!BuildRadiaLights(table, ForwardLightAtlasSlots{}, {}, Vec3d(), Unlimited, lights));
        CHECK(lights.count == 0 && lights.data.IsEmpty() && lights.local.IsEmpty());
        CHECK(BuildRadiaLights(table, ForwardLightAtlasSlots{}, {}, Vec3d(), Unlimited, lights));
        CHECK(lights.count == 1);
    }
}

} // namespace radia_lights_tests_file
