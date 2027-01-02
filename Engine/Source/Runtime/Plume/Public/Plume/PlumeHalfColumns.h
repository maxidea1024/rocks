#pragma once

#include <Base/Types.h>

namespace rocks {

// 데이터셋 변수의 half 성분을 어느 열에 두는가다(PlumeDataSetLayout::AddVariable).
// - Half: half 열(입자 데이터셋 — UE half 속성).
// - Float: float 열로 넓힌다(시스템 단계 인스턴스 매개변수 열 — Docs/Design/Plume/
//   12-GameplayIntegration/12.12-Pu11a2CollectionRuntime.ko.md 12.12.10절 PUD548). VM이 half
//   uniform도 float32로 넓혀 읽으므로 같은 값이다. 성분 차례는 그대로 float → int32 → half이고,
//   넓힌 half 성분은 그 변수의 float 열 끝에 온다.
enum class PlumeHalfColumns : uint8 {
    Half,
    Float,
};

} // namespace rocks
