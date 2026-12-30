#pragma once

#include <Base/Guid.h>

// 도달 판정이 찾은 자리 노드 위치다(Docs/Design/MaterialSystem 5.4절 V12 개정 65 — Unreal 교환
// UXR14).
namespace rocks::material {

// 결과에 닿는 자리 노드 하나다. asset은 그 노드가 든 그래프 문서의 에셋(주 머티리얼, 펼친 함수·
// MaterialSample 원본), graph는 그 문서 안의 그래프(주 그래프·하위 그래프 — 찾지 못하면 그 문서의
// 주 그래프), node는 그 문서의 원본 노드 id다.
struct MaterialReachedNode {
    Guid asset{};
    Guid graph{};
    Guid node{};
};

} // namespace rocks::material
