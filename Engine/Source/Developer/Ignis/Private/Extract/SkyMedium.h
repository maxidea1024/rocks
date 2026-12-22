#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <IgnisCore/Sky/BakeSkyMedium.h>
#include <RenderData/RenderLightDesc.h>
#include <Renderer/HeightFog.h>
#include <Renderer/SkyAtmosphere.h>

namespace rocks::bake_extract {

struct ExtractState;

// sky light 자리에서 본 대기와 높이 안개다(Docs/Design/Ignis 14.12.4·14.12.5절). 식은 모두 렌더러의
// CPU 참조다. 만든 뒤에는 바뀌지 않아 여러 스레드가 함께 읽는다.
//
// 예:
//   SkyMedium medium(state);
//   if (auto prepared = medium.Prepare(); !prepared) { return prepared; }
//   const Vec3d sky = medium.Background(direction);
class SkyMedium final : public ignis::BakeSkyMedium {
public:
    // state의 고른 하늘·매질·태양과 머티리얼 조합을 읽는다. state가 더 오래 살아야 한다.
    explicit SkyMedium(const ExtractState& state) noexcept;

    // 대기의 테이블과 안개 상수를 만든다. 실패: OutOfMemory.
    Result<void> Prepare() noexcept;

    // 먼 표면이 없는 방향의 하늘이다. 태양 원반은 없다. direction은 단위 벡터다.
    Vec3d Background(const Vec3d& direction) const noexcept;

    ignis::BakeMediumSample Evaluate(const Vec3& direction, float distance,
                                     uint32 materialCombo) const noexcept override;

private:
    struct Segment {
        Vec3d scattering;
        double transmittance = 1.0;
    };

    // 안개 뒤에 back이 있을 때다.
    Segment CoverWithFog(const Vec3d& direction, double distance,
                         const Segment& back) const noexcept;
    // 시작점에서 distance(cm)까지의 대기다.
    Segment Aerial(const Vec3d& direction, double distance) const noexcept;

    const ExtractState* state_;
    render::SkyAtmosphereViewData view_;
    render::SkyAtmosphereLight lights_[render::RenderAtmosphereLightCount];
    render::SkyAtmosphereLuts luts_;
    Vec3d distantLight_;
    render::HeightFogConstants fog_ = render::NoHeightFogConstants();
};

} // namespace rocks::bake_extract
