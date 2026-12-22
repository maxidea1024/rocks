#pragma once

#include <Base/Types.h>

// view 하나의 DOF 품질·방식 설정이다(Docs/Design/Renderer 51.5.2절 PP2 — CVar
// render.depth_of_field.* 값, UE r.DepthOfFieldQuality·r.DepthOfField.DepthBlur.*·r.DOF.*).
// 렌더러는 view를 만들 때 CVar를 읽지 않으므로 호스트가 render::FillViewDepthOfFieldSettings로
// 채운다. 기본값은 UE 기본이고 범위는 같은 이름 CVar 범위다(ValidateViewDesc가 거부한다).
//
// 사용 예:
//   render::ViewDesc desc;
//   render::FillViewDepthOfFieldSettings(desc.depthOfFieldSettings);
namespace rocks::render {

struct ViewDepthOfFieldSettings {
    // 0이면 DOF를 끈다([0, 4]).
    int32 quality = 2;
    // 거리 흐림 보정이다: 양수면 설정 값에 곱하고, 음수면 −값으로 바꾼다(amount는 km, scale은
    // 반경). amount 0은 거리 흐림을 끈다. resolutionScale은 폭 1920을 넘는 만큼 반경을 키운다.
    float depthBlurAmount = 1.0f;
    float depthBlurScale = 1.0f;
    float depthBlurResolutionScale = 1.0f;
    // gather: 해상도 나눔(1·2), 누적 품질(0 낮음, 1 높음, 2 cinematic), 큰 흐림의 밝은 점을 빼는
    // 문턱(0이면 끔), 날 모양, 후처리 필터(0 없음, 1 중앙값, 2 최댓값), 고리 수(3–5), 입력 밉
    // 상한(1–4)이다.
    int32 gatherResolutionDivisor = 2;
    int32 gatherAccumulatorQuality = 1;
    float gatherDistinctionLimit = 0.0f;
    bool gatherBokeh = true;
    int32 gatherPostfilterMethod = 1;
    int32 gatherRingCount = 5;
    int32 gatherMaxMipCount = 4;
    // 밝은 점 흩뿌리기(hybrid scatter): 전경 합성(0 끔, 1 더하기), 배경 합성(0 끔, 1 더하기, 2
    // 가림), 날 모양, 최소 CoC 반경(gather 픽셀, 3 이상), sprite 비율 상한, 이웃 비교 색 상한이다.
    int32 scatterForegroundCompositing = 1;
    int32 scatterBackgroundCompositing = 2;
    bool scatterBokeh = true;
    float scatterMinCocRadius = 3.0f;
    float scatterMaxSpriteRatio = 0.1f;
    float scatterNeighborCompareMaxColor = 10.0f;
    // 합치기: 약한 흐림의 날 모양, 품질(0 없음, 1·2 전체 해상도 약한 흐림), DOF를 켜는 최소 흐림
    // 반경(전체 해상도 픽셀)이다.
    bool recombineBokeh = true;
    int32 recombineQuality = 2;
    float recombineMinFullresBlurRadius = 0.1f;
    // 입력 TAA: 품질(0 Medium, 1 High), CoC bilateral 세기, 약한 흐림의 이력 버리기 강화다.
    int32 temporalAAQuality = 1;
    float temporalAACocBilateralFilterStrength = 0.0f;
    float slightOutOfFocusHistoryRejectionBoost = 0.0f;
    // 흐림 반경 상한(화면 폭 비율, [0, 1])이다.
    float maxForegroundRadius = 0.025f;
    float maxBackgroundRadius = 0.025f;

    bool operator==(const ViewDepthOfFieldSettings&) const noexcept = default;
};

} // namespace rocks::render
