#pragma once

#include <Core/Text/StringView.h>

namespace sandbox {

// 렌더러 self-test의 장면을 골라 그린다(Sandbox --self-test-scenes=<이름,이름...>,
// Renderer 22.11절). 전체는 몇 시간이 걸리므로 고친 장면만 다시 볼 때 쓴다. 이름은 소스의 "장면 XX"
// 표기(대문자)다. 다른 장면 안에서 함께 그리는 장면은 바깥 장면의 이름으로 고른다(예: TH는 G).
//
// 사용 예:
//   if (!SelectMaterialScenes("RS,PA")) { return Usage(); }
//   if (MaterialSceneSelected("RS")) { ... }
//
// 이름 CHECKS는 장면이 아니라 렌더러의 나머지 검사 전부다. "CHECKS"는 그 검사만, "CHECKS,PY"는 그
// 검사와 장면 PY를 고른다. 이름이 따로 있는 검사는 CHECKS 없이 하나씩 고른다(GraphicsSelfTest.cpp의
// NamedRendererChecks — 예: "OPTICALFLOW,LENSFLARE"). FRAMEGENERATIONSCREEN은 --self-test의 엔진
// 호스트 검사 가운데 프레임 생성의 창 시험만 고른다.

// 쉼표로 나눈 이름 목록을 고른다. 비었거나 대문자와 쉼표가 아닌 글자가 있으면 거짓이고 고른 것은
// 그대로다. 목록은 프로세스가 끝날 때까지 살아야 한다(명령줄 인자).
bool SelectMaterialScenes(rocks::StringView names) noexcept;

// 장면을 고른 실행인가다.
bool SelectsMaterialScenes() noexcept;

// 머티리얼 장면이 아닌 렌더러 검사도 하는가다. 고르지 않은 실행이거나 CHECKS를 골랐으면 참이다.
bool RendererChecksSelected() noexcept;

// 고르지 않은 실행이거나 name을 골랐는가다.
bool MaterialSceneSelected(rocks::StringView name) noexcept;

// MaterialSceneSelected와 같고, 참이면 그 장면을 시작한다고 로그에 남긴다. 장면을 그리기 직전에
// 부른다. 셰이더 준비가 길면 첫 결과까지 몇 분씩 출력이 없으므로, 멈춘 실행이 어느 장면에 있는지와
// 장면마다 걸린 시간을 이 줄의 시각으로 안다. 돌지 고르기만 할 때는 MaterialSceneSelected를 쓴다.
//
// 사용 예:
//   if (meshes && BeginMaterialScene("RS")) { RunRayShadowScene(...); }
bool BeginMaterialScene(rocks::StringView name) noexcept;

// BeginMaterialScene이 마지막으로 시작한 장면의 이름이다. 아직 없으면 비었다.
rocks::StringView CurrentMaterialScene() noexcept;

// 장면 안의 항목(예: 장면 PA의 "a thin lens")을 시작한다고 로그에 남긴다. 항목 하나가 몇 분씩
// 걸리는 장면에서 항목을 그리기 직전에 부른다.
void BeginMaterialSceneItem(rocks::StringView scene, rocks::StringView item) noexcept;

} // namespace sandbox
