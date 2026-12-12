#pragma once

#include "SandboxSky.h"

#include <World/World.h>

namespace sandbox {

// 머티리얼 쇼케이스 맵을 채운다(`Sandbox --engine --window --showcase materials` — Docs/Design/
// MaterialSystem 20장). 계단식 단 6줄 × 8 전시대(받침대 위 구체와 이름표 판 — 표는
// MaterialShowcaseExhibits.h), 바닥, 하늘·안개·sky light, 해(directional), 줄마다 반사 capture,
// 카메라 시작점, 자동 투어 카메라(20.12절 — tour면 시작부터 켠다, T 키로 바꾼다)를 둔다. focus가
// 있으면 카메라 시작점을 그 전시물(머티리얼 이름 — 예 MI_WaterClear) 구체 앞에 둔다(20.23절).
//
// 에셋은 쿠킹 매니페스트의 로직 경로(`/Game/Showcase/...` — TestContent 쿠킹)로 찾는다. 찾지 못한
// 에셋은 Error 로그를 남기고 그 자리(전시물·이름표)를 비운다. AssetManager가 없으면(엔진 에셋
// Subsystem 없음) Error 로그와 함께 NotFound다. 게임 스레드에서 populate 중에 부른다.
//
// 오류: AssetManager 없음 NotFound, focus가 맵 표에 없음 NotFound(Error 로그), 스폰의 오류.
rocks::Result<void> PopulateMaterialShowcase(rocks::World& world, bool tour, SandboxSky sky,
                                             const char* focus = nullptr) noexcept;

} // namespace sandbox
