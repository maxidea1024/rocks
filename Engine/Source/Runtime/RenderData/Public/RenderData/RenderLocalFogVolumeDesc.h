#pragma once

#include <Base/Types.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>
#include <RenderData/RenderIds.h>

// 장면 지역 안개 볼륨 기술이다(Docs/Design/Renderer 40.5e절 LFV1 — UE FLocalFogVolumeSceneProxy의
// 렌더 몫). 게임 lane이 LocalFogVolumeComponent(CM11)에서 읽어 보낸다. 렌더러는 view마다 보이는
// 볼륨을 골라 정렬하고 height fog pass 안에서 해석 적분으로 합성한다.
namespace rocks::render {

// 기본 부피 반경(cm — UE ULocalFogVolumeComponent::GetBaseVolumeSize 500, 바꿀 수 없음)이다. 볼륨
// 반경은 이 값 × 컴포넌트 최대 축 scale이다.
inline constexpr double LocalFogVolumeBaseRadius = 500.0;
// 정렬 우선순위 범위(UE FogSortPriority [−127, 127])다.
inline constexpr int32 LocalFogVolumeMaxSortPriority = 127;

struct RenderLocalFogVolumeDesc {
    // 볼륨 중심(world cm)과 회전이다(UE FogTransform — 단위 구 공간의 축).
    Vec3d location;
    Quatd rotation = Quatd::Identity();
    // 구 반경(cm — LocalFogVolumeBaseRadius × 최대 축 scale, 읽는 쪽이 계산)이다. 0보다 커야 한다.
    double radius = LocalFogVolumeBaseRadius;
    // UE 속성 그대로다(LocalFogVolumeComponent.h:20–77). heightFogFalloff는 UI 값이다(렌더러가
    // max(·, 1) × 0.01로 쓴다).
    float radialFogExtinction = 1.0f;
    float heightFogExtinction = 1.0f;
    float heightFogFalloff = 1000.0f;
    float heightFogOffset = 0.0f;
    float fogPhaseG = 0.2f;
    Vec3 fogAlbedo{1.0f, 1.0f, 1.0f};
    // 발광 휘도(선형)다.
    Vec3 fogEmissive{0.0f, 0.0f, 0.0f};
    // 이 거리(cm, 카메라에서)부터 보인다(전역 시작 거리보다 가까우면 전역 값).
    float fogStartDistance = 0.0f;
    // 낮을수록 뒤에 합성된다([−127, 127]).
    int32 fogSortPriority = 0;
    // 그리는가다(거짓이면 장면에 남고 그리지 않는다).
    bool visible = true;
};

struct RenderLocalFogVolumeAdd {
    RenderLocalFogVolumeId id;
    RenderLocalFogVolumeDesc desc;
};

// 값 교체다(변환 포함 전체 desc).
struct RenderLocalFogVolumeUpdate {
    RenderLocalFogVolumeId id;
    RenderLocalFogVolumeDesc desc;
};

} // namespace rocks::render
