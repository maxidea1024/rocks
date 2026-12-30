#pragma once

#include "SkyAir.h"
#include "SkyCloud.h"
#include "SkyLayer.h"

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <IgnisCore/Scene/BakeLight.h>
#include <IgnisCore/Sky/BakeSkyMedium.h>

namespace rocks::bake_extract {

struct ExtractState;

// sky light 자리에서 본 대기·높이 안개·볼륨 구름이다(Docs/Design/Ignis 14.12.5·14.13.5절). 하늘은
// 면 순서대로 읽는다: 구름 기둥은 한 면의 것만 들고 있다.
//
// 예:
//   SkyMedium medium(state, resolution);
//   if (auto prepared = medium.Prepare(); !prepared) { return prepared; }
//   if (auto begun = medium.BeginFace(face, hasTargets); !begun) { return begun; }
//   const Vec3d sky = medium.Background(direction);   // face 쪽 방향
//   const Vec3d dome = medium.CoverSky(direction, emission);   // 하늘이 sky 재질인 곳
//
// 스레드: Prepare·BindLights·BeginFace는 게임 스레드에서, 나머지는 그 사이에 여러 스레드에서
// 부른다.
class SkyMedium final : public ignis::BakeSkyMedium {
public:
    // state의 고른 하늘·매질·태양과 머티리얼 조합을 읽는다. state가 더 오래 살아야 한다.
    // resolution은 하늘 cube 한 변이다.
    SkyMedium(ExtractState& state, uint32 resolution) noexcept;

    // 구름이 드는 가장 큰 byte다(SkyCloud::WorkingBytes, 구름이 없으면 0).
    uint64 WorkingBytes(bool hasTargets) const noexcept;

    // 대기의 테이블, 안개 상수, 구름의 맵, sky 재질이 읽는 대기 자료를 만든다. 구름 머티리얼의
    // 실패는 Error 진단이고 성공을 돌려준다. 오류: 할당 실패, 취소.
    Result<void> Prepare() noexcept;

    // LightTransmittance가 받을 번호를 태양과 잇는다. lights는 하늘을 찍는 동안의 광원 목록,
    // sceneOrigin은 그 장면의 원점(world cm)이다.
    void BindLights(Span<const BakeLight> lights, const Vec3d& sceneOrigin) noexcept;

    // 이 뒤의 Background와 Evaluate는 이 면 쪽 방향만 받는다. hasTargets면 Evaluate도 부른다.
    Result<void> BeginFace(uint32 face, bool hasTargets) noexcept;

    // 먼 표면이 없는 방향의 하늘이다. 태양 원반은 없다. direction은 단위 벡터다.
    Vec3d Background(const Vec3d& direction) const noexcept;

    // 휘도가 luminance인 하늘을 안개와 구름으로 덮은 것이다. sky 재질은 대기를 받지 않고, 물체의
    // 거리가 아니라 하늘의 거리로 덮인다(UE sky pass는 깊이를 쓰지 않는다).
    Vec3d CoverSky(const Vec3d& direction, const Vec3d& luminance) const noexcept;

    // sky 재질이 읽는 대기와, BeginFace의 면을 보는 카메라다.
    const SkyAir& Air() const noexcept {
        return air_;
    }

    ignis::BakeMediumSample Evaluate(const Vec3& direction, float distance) const noexcept override;
    bool IsBackdrop(uint32 materialCombo) const noexcept override;
    float LightTransmittance(uint32 light, const Vec3& position) const noexcept override;

private:
    // back 앞에 distance(cm)까지의 구름을 놓는다.
    SkyLayer CoverWithCloud(const Vec3d& direction, double distance,
                            const SkyLayer& back) const noexcept;

    const ExtractState* state_;
    SkyAir air_;
    // state의 구름이 있을 때만 쓴다.
    SkyCloud cloud_;
    // 대기 광원마다의 광원 번호다(없으면 가장 큰 값).
    uint32 lights_[render::RenderAtmosphereLightCount];
    Vec3d sceneOrigin_;
};

} // namespace rocks::bake_extract
