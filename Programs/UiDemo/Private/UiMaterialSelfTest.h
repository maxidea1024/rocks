#pragma once

#include "Gallery/GalleryMaterials.h"

#include <Core/Diagnostics/LogSystem.h>
#include <UiRender/LaneUiRenderer.h>

namespace rocks::ui {

// 갤러리 UI 머티리얼 픽셀 self-test다(Docs/Design/UiToolkit 41.15절 b7b1 5항). 갤러리 콘텐츠 쿠킹의
// 머티리얼로 요소를 오프스크린 타깃에 그려 읽는다: 시간 그라디언트는 머티리얼 시간에 따라 색이
// 바뀌고, 진행 막대는 Progress 파라미터에 따라 가운데가 바탕에서 FillColor로 바뀌고, retainer
// effect는 Strength 0이면 effect 없는 합성과 같고 0보다 크면 띠 경계가 움직인다. materials는 읽힌
// 상태여야 한다. 성공이면 0, 실패면 UiMaterialPixelsFailed(249)와 원인 Error 로그다(lane 머티리얼
// 선택 수도 남긴다 — 그림·tint·기다림).
//
// 픽셀 뒤에는 렌더러 진단을 본다(41.15절 b7b2 4항): 손상·텍스처 실패 머티리얼의 기본 머티리얼
// 대체 픽셀, 기본 머티리얼이 없을 때 tint와 Error 한 번, 모르는 id의 Warning 한 번, GPU 상태 정리,
// 모양별 파이프라인. 로그 수는 logs에 붙인 sink로 센다(null이면 실패다).
int VerifyUiMaterialPixels(Allocator& allocator, LaneUiRenderer& renderer,
                           gallery::GalleryMaterials& materials, LogSystem* logs) noexcept;

// 갤러리 머티리얼이 없을 때의 대체 경로 self-test다(41.15절 b7b2 5항 — Release·CI 포함). 코드로
// 만든 UI 머티리얼 desc가 Project 셰이더 집합 없이 brush tint 단색으로 그려지고, Project 집합 없음
// Warning은 렌더러 전체에서 많아야 한 번이며 Error는 없다. 성공이면 0, 실패면 249와 원인 Error
// 로그다.
int VerifyUiMaterialFallback(Allocator& allocator, LaneUiRenderer& renderer,
                             LogSystem* logs) noexcept;

} // namespace rocks::ui
