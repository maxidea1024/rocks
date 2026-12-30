#pragma once

#include <Prefab/PrefabOverride.h>

// override 집합 항목 차례 비교다(모듈 안 공용 — 검증과 Soft 다시 쓰기의 key 재정렬이 같은 규칙을
// 쓴다, Docs/Design/Prefab/10-Pf4Override.ko.md 13.3절).
namespace rocks {

// key 항목 (주소, 사슬, keyKind, key byte) 비교다(음수·0·양수).
int ComparePrefabKeyOverride(const PrefabKeyOverride& left,
                             const PrefabKeyOverride& right) noexcept;

} // namespace rocks
