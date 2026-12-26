#pragma once

#include "SandboxSky.h"

#include <Core/Containers/Array.h>
#include <Object/AssetId.h>
#include <World/World.h>

namespace sandbox {

// 머티리얼 쇼케이스 맵을 채운다(`Sandbox --engine --window --showcase materials` — Docs/Design/
// MaterialSystem 20장). 롤러코스터(20.24절): 닫힌 궤도 스플라인(MaterialShowcaseTrack.h)과
// 레일·침목· 받침 기둥, 역(양쪽 끝이 트인 터널·승강장·노출 볼륨), 궤도를 따라 같은 간격으로 좌우
// 번갈아 선 전시물(받침대 위 구체와 이름표 판 — 테이블은 MaterialShowcaseExhibits.h), 주제마다 반사
// capture, 바닥, 하늘·안개·sky light, 해(directional), 카메라 시작점, 탑승 카메라(tour면 역
// 정차부터 탄다, T 키로 바꾼다)를 둔다. focus가 있으면 카메라 시작점을 그 전시물(머티리얼 이름 — 예
// MI_WaterClear)의 탑승 자리에 두고 구체를 본다(20.23절). recolorFocus면 그 구체를 런타임
// 머티리얼로 바꿔 BaseColor를 초록으로 그린다(지형 14.4.2절 TNR1c2 화면 시험 — 같은 머티리얼의 다른
// 물체는 그대로다). 맵을 채운 뒤 탑승 경로 검사 줄을 남긴다(한계를 넘으면 Error).
//
// 에셋은 쿠킹 매니페스트의 로직 경로(`/Game/Showcase/...` — TestContent 쿠킹)로 찾는다. 찾지 못한
// 에셋은 Error 로그를 남기고 그 자리(전시물·이름표)를 비운다. AssetManager가 없으면(엔진 에셋
// Subsystem 없음) Error 로그와 함께 NotFound다. 게임 스레드에서 populate 중에 부른다.
//
// materials가 있으면 실제로 스폰한 머티리얼 에셋 id(null 아님, 중복 없음 — 찾지 못한 에셋은
// 빠진다)를 더한다. 소스 모드 공급 판정의 입력이다(MaterialSystem 11.6절 MDS-4 —
// MaterialShowcaseSupply).
//
// 오류: AssetManager 없음 NotFound, focus가 맵 테이블에 없음 NotFound(Error 로그), 스폰의 오류,
// 목록 할당 실패 OutOfMemory.
rocks::Result<void>
PopulateMaterialShowcase(rocks::World& world, bool tour, double tourStart, SandboxSky sky,
                         const char* focus = nullptr, bool recolorFocus = false,
                         rocks::Array<rocks::AssetId>* materials = nullptr) noexcept;

} // namespace sandbox
