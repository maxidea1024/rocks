#include "ExtractState.h"

#include <Core/Algorithms.h>
#include <Renderer/HeightFog.h>
#include <Renderer/SkyAtmosphere.h>

// 대기·높이 안개·구름 고르기와 대기를 지난 햇빛이다(Docs/Design/Ignis 14.10.3·14.12.4절, 결정
// IGD79).
namespace rocks::bake_extract {

namespace extract_sky_media {

namespace {

// IGN037 detail이다.
constexpr uint64 AtmosphereMedium = 1;
constexpr uint64 FogMedium = 2;
constexpr uint64 CloudMedium = 3;

// 키가 가장 작은 것이다. 비었으면 null이다. 나머지마다 IGN037을 낸다(렌더러는 등록 순서로 고르지만
// 그 순서는 결정적이지 않다 — 결정 IGD35와 같은 규칙).
template <typename Record>
Result<const Record*> SelectMedium(ExtractState& state, const Array<Record>& records,
                                   uint64 detail) noexcept {
    const Record* chosen = nullptr;
    for (const Record& record : records) {
        if (chosen == nullptr || LightBakeKeyLess(record.key, chosen->key)) {
            chosen = &record;
        }
    }

    for (const Record& record : records) {
        if (&record == chosen) {
            continue;
        }

        if (auto added = AddDiagnostic(state, IgnisDiagnosticCode::MultipleSkyMedia,
                                       IgnisDiagnosticSeverity::Warning, record.component,
                                       record.key, detail);
            !added) {
            return Result<const Record*>::Failure(added.Error());
        }
    }

    return Result<const Record*>::Success(chosen);
}

Vec3d GroundIlluminance(const render::RenderSkyAtmosphereDesc& atmosphere,
                        const render::RenderLightDesc& sun) noexcept {
    const Vec3d transmittance = render::ComputeSkyTransmittanceAtGround(atmosphere, sun.direction);
    return Vec3d(sun.color.x * transmittance.x, sun.color.y * transmittance.y,
                 sun.color.z * transmittance.z);
}

// sky 재질이 읽는 주 directional이다: 우선순위가 큰 것, 같으면 밝은 것이다(UE
// LightGridInjection.cpp:1514). directional은 키 순이라 그것도 같으면 키가 작은 것이다. Static sky
// light는 Movable 광원을 보지 않는다(LightSceneInfo.cpp:183).
const DirectionalRecord* SelectMainDirectional(const ExtractState& state) noexcept {
    const bool isStatic = state.skies[0].sky.mobility == BakeLightMobility::Static;
    const DirectionalRecord* chosen = nullptr;
    for (const DirectionalRecord& record : state.directionals) {
        if (isStatic && record.isMovable) {
            continue;
        }

        const int32 priority = record.desc.forwardShadingPriority;
        const bool isHigher = chosen != nullptr && priority > chosen->desc.forwardShadingPriority;
        const bool isBrighter =
            chosen != nullptr && priority == chosen->desc.forwardShadingPriority &&
            record.groundIlluminance.LengthSquared() > chosen->groundIlluminance.LengthSquared();
        if (chosen == nullptr || isHigher || isBrighter) {
            chosen = &record;
        }
    }

    return chosen;
}

// 대기 광원 둘과 안개의 방향광을 고른다. directional은 키 순이다: 같은 값이면 앞의 것을 고르므로
// 순회 순서가 결과를 바꾸지 않는다.
Result<void> SelectSuns(ExtractState& state) noexcept {
    algo::Sort(state.directionals.View(),
               [](const DirectionalRecord& left, const DirectionalRecord& right) noexcept {
                   return LightBakeKeyLess(left.key, right.key);
               });
    Array<const render::RenderLightDesc*> candidates(state.allocator);
    if (auto reserved = candidates.TryReserve(state.directionals.Size()); !reserved) {
        return reserved;
    }

    for (const DirectionalRecord& record : state.directionals) {
        (void)candidates.TryPushBack(&record.desc);
    }

    const render::RenderLightDesc* selected[render::RenderAtmosphereLightCount] = {};
    render::SelectSkyAtmosphereLights(candidates.View(), selected);
    const DirectionalRecord* first = nullptr;
    for (DirectionalRecord& record : state.directionals) {
        for (uint32 sun = 0; sun < render::RenderAtmosphereLightCount; ++sun) {
            if (selected[sun] == &record.desc) {
                state.atmosphereSuns[sun] = &record;
                if (state.atmosphere.present) {
                    record.groundIlluminance = GroundIlluminance(state.atmosphere, record.desc);
                }
            }
        }

        if (first == nullptr ||
            record.desc.forwardShadingPriority > first->desc.forwardShadingPriority) {
            first = &record;
        }
    }

    state.fogSun = state.atmosphereSuns[0] != nullptr ? state.atmosphereSuns[0] : first;
    return Result<void>::Success();
}

} // namespace

} // namespace extract_sky_media

Result<void> SelectSkyMedia(ExtractState& state) noexcept {
    using namespace extract_sky_media;
    auto atmosphere = SelectMedium(state, state.atmospheres, AtmosphereMedium);
    if (!atmosphere) {
        return Result<void>::Failure(atmosphere.Error());
    }

    if (atmosphere.Value() != nullptr) {
        state.atmosphere = atmosphere.Value()->desc;
    }

    if (auto suns = SelectSuns(state); !suns) {
        return suns;
    }

    // 안개와 구름은 하늘을 찍을 때만 쓴다.
    if (!state.CapturesSky()) {
        return Result<void>::Success();
    }

    state.mainDirectional = SelectMainDirectional(state);
    auto fog = SelectMedium(state, state.fogs, FogMedium);
    if (!fog) {
        return Result<void>::Failure(fog.Error());
    }

    // capture는 주 pass 플래그가 아니라 반사 capture 플래그를 본다.
    if (fog.Value() != nullptr && fog.Value()->desc.visibleInReflectionCaptures) {
        state.fog = fog.Value()->desc;
    }

    auto cloud = SelectMedium(state, state.clouds, CloudMedium);
    if (!cloud) {
        return Result<void>::Failure(cloud.Error());
    }

    const CloudRecord* chosen = cloud.Value();
    if (chosen != nullptr && !chosen->material.IsNull()) {
        state.cloud = chosen->desc;
        state.cloudMaterial.material = chosen->material;
        state.cloudMaterial.firstUser = chosen->component;
        state.cloudMaterial.firstUserKey = chosen->key;
    }

    return Result<void>::Success();
}

Result<void> ApplyAtmosphere(ExtractState& state) noexcept {
    if (!state.atmosphere.present) {
        return Result<void>::Success();
    }

    for (const DirectionalRecord* sun : state.atmosphereSuns) {
        if (sun == nullptr) {
            continue;
        }

        LightRecord* record = nullptr;
        if (sun->light != DirectionalRecord::NotUsed) {
            record = &state.lights[sun->light];
        } else if (sun->skyOnlyLight < state.skyOnlyLights.Size()) {
            record = &state.skyOnlyLights[sun->skyOnlyLight];
        }

        if (record == nullptr) {
            continue;
        }

        const Vec3d transmittance =
            render::ComputeSkyTransmittanceAtGround(state.atmosphere, sun->desc.direction);
        record->isAtmosphereSun = true;
        record->light.color.r *= static_cast<float>(transmittance.x);
        record->light.color.g *= static_cast<float>(transmittance.y);
        record->light.color.b *= static_cast<float>(transmittance.z);
    }

    return Result<void>::Success();
}

} // namespace rocks::bake_extract
