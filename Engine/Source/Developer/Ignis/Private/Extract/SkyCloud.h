#pragma once

#include "SkyAir.h"
#include "SkyCloudColumns.h"
#include "SkyCloudMap.h"
#include "SkyCloudMaterial.h"

#include <Core/Result.h>
#include <Renderer/VolumetricCloud.h>
#include <Renderer/VolumetricCloudShadow.h>

namespace rocks::bake_extract {

// sky light 자리에서 본 볼륨 구름이다(Docs/Design/Ignis 14.13절). ExtractState::cloud가 present일
// 때만 만들어 쓴다. 설정은 렌더러의 기본값이다: 굽기 결과가 실행 중인 CVar에 따라 바뀌면 안 된다.
//
// 예:
//   SkyCloud cloud(state, air, resolution);
//   if (auto prepared = cloud.Prepare(); !prepared) { return prepared; }
//   air.SetCloudShadow(cloud.Shadow());
//   if (auto begun = cloud.BeginFace(face, hasTargets); !begun) { return begun; }
//   const SkyLayer front = cloud.Front(ray, distance);
//
// 스레드: Prepare와 BeginFace는 게임 스레드에서, 나머지는 그 사이에 여러 스레드에서 부른다.
class SkyCloud {
public:
    // air는 더 오래 살아야 하고, 옮기지 않는다(콜백이 이 객체를 가리킨다).
    SkyCloud(ExtractState& state, const SkyAir& air, uint32 resolution) noexcept;
    SkyCloud(const SkyCloud&) = delete;
    SkyCloud& operator=(const SkyCloud&) = delete;

    // 맵과 한 면의 기둥이 드는 가장 큰 byte다. 추적하기 전에 예산과 견준다.
    uint64 WorkingBytes(bool hasTargets) const noexcept;

    // 머티리얼을 준비하고 그림자 맵과 하늘 AO 맵을 만든다. air.Prepare 뒤에 부른다. 머티리얼 실패는
    // Error 진단이고 성공을 돌려준다. 오류: 할당 실패, 취소.
    Result<void> Prepare() noexcept;

    // 하늘과 공중 원근이 읽는 구름 그림자다. 맵이 없는 항은 null이다.
    render::SkyCloudShadowSampler Shadow() const noexcept;

    // 면 하나의 기둥을 추적한다(SkyCloudColumns::Trace).
    Result<void> BeginFace(uint32 face, bool hasTargets) noexcept;

    // 지금 면 쪽 direction으로 distance(cm) 앞의 구름이다. 하늘은 무한이다.
    SkyLayer Front(const Vec3d& direction, double distance) const noexcept {
        return columns_.Front(direction, distance);
    }

    // 대기 광원 sun이 world 위치(cm)의 표면을 비출 때 구름이 남기는 비율이다.
    double SurfaceTransmittance(uint32 sun, const Vec3d& worldCm) const noexcept;

private:
    // 맵을 만드는 대기 광원이면 그 값이고 아니면 null이다.
    const render::RenderLightDesc* ShadowLight(uint32 sun) const noexcept;
    void FillLights() noexcept;

    ExtractState& state_;
    const SkyAir& air_;
    render::VolumetricCloudSettings settings_;
    render::VolumetricCloudLayer layer_;
    Vec3d cameraCm_;
    render::VolumetricCloudTraceInput input_;
    SkyCloudMaterial material_;
    SkyCloudMap shadows_[render::VolumetricCloudShadowMaxLights];
    SkyCloudMap skyAo_;
    SkyCloudColumns columns_;
};

} // namespace rocks::bake_extract
