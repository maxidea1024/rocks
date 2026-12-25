#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <Plume/PlumeLightGatherSettings.h>
#include <Plume/PlumeLightRecord.h>

namespace rocks {

class PlumeLightRendererProperties;
struct PlumeLightGatherInput;
struct PlumeRenderDefaults;

// Light 렌더러 설정을 광원 모으기 설정으로 복사한다(Docs/Design/Plume/10-Renderers/
// 10.16-Pu7cLightGather.ko.md 10.16.3절). inverseExposureBlend는 overrideInverseExposureBlend면
// 렌더러 값, 아니면 renderDefaults.lightInverseExposureBlend다(UE NiagaraRendererLights.cpp:175).
//
// 사용 예:
//   runtime.gather = PlumeMakeLightGatherSettings(light, request.renderDefaults);
ROCKS_PLUME_API PlumeLightGatherSettings PlumeMakeLightGatherSettings(
    const PlumeLightRendererProperties& light, const PlumeRenderDefaults& renderDefaults) noexcept;

// 광원 위치의 sim → world 변환이다(10.16.4절 — UE NiagaraRendererLights.cpp:159–161). 로컬 공간이면
// 소유자 컴포넌트 transform, 아니면 이동 lwcTile × PlumeLwcTileSize만 있는 transform(UE
// GetLWCSimToWorld(false))이다.
//
// 사용 예:
//   input.simToWorld = PlumeLightSimToWorld(emitter.localSpace, component.transform,
//   frame.lwcTile);
ROCKS_PLUME_API Transform PlumeLightSimToWorld(bool localSpace, const Transform& ownerTransform,
                                               const Vec3& lwcTile) noexcept;

// 이번 프레임 광원 기록을 out에 다시 채운다(UE FNiagaraRendererLights::GenerateDynamicData
// — 10.16.4절, 식은 그 절). rendererEnabled가 거짓이거나 입자 버퍼가 없으면 0개다. Particles 모드는
// 입자마다 (입자 번호 차례) 켜짐·보이기 tag·반경 > 0인 것만, Emitter 모드는 매개변수·기본값으로
// 하나(lightId 0)다. 슬롯 값은 열 > 매개변수 값(Value·Zero·Default) > 슬롯 기본값 차례다.
//
// 사용 예:
//   PlumeLightGatherInput input(light.gather, light.layout);
//   input.particles = emitter.CurrentData();
//   if (auto gathered = PlumeGatherLights(input, lights); !gathered) { ... }
//
// 오류: InvalidArgument(Particles 모드에서 layout 열 번호가 버퍼 밖 — 다른 layout의 버퍼),
// OutOfMemory. 오류면 out은 빈 상태다. input.parameters 크기가 layout 매개변수 수와 다르면
// Fatal(호출자 계약).
ROCKS_PLUME_API Result<void> PlumeGatherLights(const PlumeLightGatherInput& input,
                                               Array<PlumeLightRecord>& out) noexcept;

} // namespace rocks
