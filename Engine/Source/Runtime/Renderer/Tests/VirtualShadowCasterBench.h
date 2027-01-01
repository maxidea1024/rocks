#pragma once

#include "PolyteSceneBench.h"
#include "VirtualShadowTestSettings.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <RenderData/RenderLightDesc.h>
#include <Renderer/PolyteRowSource.h>
#include <Renderer/VirtualShadowCasters.h>
#include <Renderer/VirtualShadowMapList.h>
#include <Renderer/VirtualShadowSceneState.h>
#include <Task/WorkerScheduler.h>

// 가상 그림자의 맵과 그 맵에 그릴 물체를 만드는 시험 도우미다. Polyte와 보통 메시의 시험이 함께
// 쓴다.
//
// 사용 예:
//   CasterBench bench;
//   REQUIRE(bench.scene.ready && bench.lights.ready);
//   REQUIRE(bench.scene.Add(0, DrawMaterialId) && bench.scene.Apply());
//   REQUIRE(bench.Collect(bench.lights.lamp, rows));
namespace rocks::virtual_shadow_test {

using namespace rocks::render;

inline RenderLightDesc LocalLight(RenderLightKind kind, const Vec3d& position,
                                  double radius) noexcept {
    RenderLightDesc light;
    light.kind = kind;
    light.position = position;
    light.direction = Vec3d(0.36, 0.48, 0.8);
    light.tangent = Vec3d(0.8, -0.6, 0.0);
    light.attenuationRadius = radius;
    light.castShadows = true;
    if (kind == RenderLightKind::Spot) {
        light.cosOuterCone = 0.8f;
        light.invCosConeDifference = 10.0f;
    }

    return light;
}

inline RenderLightDesc SunLight() noexcept {
    RenderLightDesc light;
    light.kind = RenderLightKind::Directional;
    light.direction = Vec3d(0.0, 0.6, -0.8);
    light.tangent = Vec3d(1.0, 0.0, 0.0);
    light.castShadows = true;
    return light;
}

inline VirtualShadowSettings ThreeLevels() noexcept {
    VirtualShadowSettings settings = PlainVirtualShadowSettings();
    settings.firstClipmapLevel = 8;
    settings.lastClipmapLevel = 10;
    return settings;
}

// 점광원 하나와 단계가 셋인 방향광의 맵이다.
struct MapBench {
    explicit MapBench(Allocator& allocator, double lampRadius = 800.0,
                      double finestMip = 0.0) noexcept
        : maps(allocator), lampRadius_(lampRadius), finestMip_(finestMip) {
        ready = Build();
    }

    // 다음 프레임의 목록을 만든다. 맵은 지난 프레임과 같다. changes면 광원 둘이 바뀐 것이다.
    bool Build(bool changes = false) noexcept {
        channels_ ^= changes ? 2u : 0u;
        RenderLightDesc lampLight = LocalLight(RenderLightKind::Point, Vec3d(), lampRadius_);
        RenderLightDesc sunLight = SunLight();
        lampLight.lightingChannels = channels_;
        sunLight.lightingChannels = channels_;
        maps.Begin(ThreeLevels());
        const auto addedLamp = maps.AddLocalLight(1, lampLight, finestMip_, 10.0);
        const auto addedSun = maps.AddClipmap(2, 0, 1, sunLight, Vec3d());
        const bool built = addedLamp && addedSun && maps.Finish();
        lamp = built ? addedLamp.Value() : 0;
        sun = built ? addedSun.Value() : 0;
        return built;
    }

    Span<const VirtualShadowMap> MapsOf(uint32 light) const noexcept {
        return maps.Maps().Slice(maps.FirstMap(light), maps.MapCount(light));
    }

    VirtualShadowMapList maps;
    uint32 lamp = 0;
    uint32 sun = 0;
    bool ready = false;

private:
    double lampRadius_;
    double finestMip_;
    uint32 channels_ = 1;
};

struct CasterBench {
    explicit CasterBench(uint32 growthRows = GpuSceneGrowthRows, double lampRadius = 800.0)
        : scene(growthRows), lights(scene.allocator, lampRadius), scheduler(scene.allocator),
          state(scene.allocator) {
    }

    // 렌더러처럼 프레임의 갱신이 끝난 뒤에 만든다. 섹션 표는 그때 정해진다.
    bool Collect(uint32 light, Span<const uint32> rows,
                 const VirtualShadowCasterRules& rules = {}) noexcept {
        casters.Reset();
        auto madeSource = UniquePtr<PolyteRowSource>::TryMake(
            scene.allocator, scene.scene, scene.gpu, scene.meshes, scene.polyte);
        if (!madeSource) {
            return false;
        }

        source = Move(madeSource.Value());
        VirtualShadowStateInputs current;
        current.scene = &scene.scene;
        current.polyte = source.Get();
        current.casterRows = rows;
        current.scheduler = &scheduler;
        if (!state.Update(current)) {
            return false;
        }

        auto madeCasters = UniquePtr<VirtualShadowCasters>::TryMake(
            scene.allocator, scene.allocator, scene.scene, *source, state);
        if (!madeCasters) {
            return false;
        }

        casters = Move(madeCasters.Value());
        return casters->Collect(lights.MapsOf(light), rules, rows, scheduler).IsOk();
    }

    uint32 BoundsMaps(uint32 light, uint32 row) const noexcept {
        const BoxSphereBounds<double>& bounds = scene.scene.WorldBounds(row);
        return VirtualShadowMapsTouching(lights.MapsOf(light), bounds.origin, bounds.sphereRadius);
    }

    polyte_scene_test::PolyteSceneBench scene;
    MapBench lights;
    WorkerScheduler scheduler;
    // 물체가 어느 층에 드는지다. Collect마다 갱신한다.
    VirtualShadowSceneState state;
    UniquePtr<PolyteRowSource> source;
    UniquePtr<VirtualShadowCasters> casters;
};

} // namespace rocks::virtual_shadow_test
