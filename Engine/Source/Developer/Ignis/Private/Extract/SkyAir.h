#pragma once

#include "SkyLayer.h"

#include <Core/Result.h>
#include <RenderData/RenderLightDesc.h>
#include <Renderer/HeightFog.h>
#include <Renderer/SkyAtmosphere.h>

namespace rocks::bake_extract {

struct ExtractState;

// sky light 자리에서 본 대기와 높이 안개다(Docs/Design/Ignis 14.12.4절). 식은 모두 렌더러의 CPU
// 참조다. 없는 매질은 빈 층이다.
//
// 예:
//   SkyAir air(state);
//   if (auto prepared = air.Prepare(); !prepared) { return prepared; }
//   air.SetCloudShadow(cloud.Shadow());
//   const SkyLayer front = CoverSkyLayer(air.Fog(ray, distance), air.Aerial(ray, distance));
//
// 스레드: Prepare와 SetCloudShadow 뒤에는 바뀌지 않아 여러 스레드가 함께 읽는다.
class SkyAir {
public:
    // state의 고른 하늘·매질·태양을 읽는다. state가 더 오래 살아야 한다.
    explicit SkyAir(const ExtractState& state) noexcept;

    // 대기의 테이블과 안개 상수를 만든다. 실패: OutOfMemory.
    Result<void> Prepare() noexcept;

    // 이 뒤의 하늘과 공중 원근에 구름 그림자를 넣는다. 함수가 모두 null이면 없는 것과 같다.
    void SetCloudShadow(const render::SkyCloudShadowSampler& shadow) noexcept {
        cloudShadow_ = shadow;
    }

    // 대기 끝까지다(태양 원반 없음). direction은 단위 벡터다. 아래도 같다.
    SkyLayer Sky(const Vec3d& direction) const noexcept;

    // 시작점에서 distance(cm)까지의 대기다.
    SkyLayer Aerial(const Vec3d& direction, double distance) const noexcept;

    // 구름을 덮는 대기다. 구름이 Mie나 Rayleigh의 시작 거리를 따로 두면 나눠 계산한다(14.13.5절).
    SkyLayer CloudAerial(const Vec3d& direction, double distance) const noexcept;

    // distance(cm)까지의 높이 안개다.
    SkyLayer Fog(const Vec3d& direction, double distance) const noexcept;

    // 대기가 구름에 주는 고른 하늘빛이다. 대기가 없으면 0이다.
    const Vec3d& DistantLight() const noexcept {
        return distantLight_;
    }

    // 행성 중심 기준 위치(km)에서 대기 광원 쪽의 투과율이다. 대기가 있을 때만 부른다.
    Vec3d TransmittanceToLight(uint32 light, const Vec3d& planetPositionKm) const noexcept;

private:
    const ExtractState* state_;
    render::SkyAtmosphereViewData view_;
    render::SkyAtmosphereLight lights_[render::RenderAtmosphereLightCount];
    render::SkyAtmosphereLuts luts_;
    Vec3d distantLight_;
    render::HeightFogConstants fog_ = render::NoHeightFogConstants();
    render::SkyCloudShadowSampler cloudShadow_;
};

} // namespace rocks::bake_extract
