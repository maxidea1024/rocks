#pragma once

#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Prefab/PrefabArchetype.h>

#include "PrefabInstanceRespawn.h"

// 원형 전파의 제자리 갱신이다(Docs/Design/Prefab/16-Pf7bInPlace.ko.md 16.24절 PF7b): 옛 원형 A와 새
// 원형 B가 같은 노드 모양이고 S(지금 Capture)가 인스턴스 상태를 다 담았으면, (A와 B가 다른 단위) −
// (S가 덮는 단위)만 B 값으로 쓰고 추적 항목 원형을 B로 바꾼다. 객체 정체성·handle·선택·hook 상태가
// 남는다. UE 5.8 FPropertyNode::PropagatePropertyChange(인스턴스 값이 옛 원형 값과 같을 때만 새
// 값을 넣는다)와 같은 규칙이다.
//
// 스레드: 편집기 게임 스레드(World 소유 스레드) 전용이다.
namespace rocks {

// 제자리 갱신 결과다.
enum class PrefabInPlaceOutcome : uint8 {
    // 값을 쓰고 추적 항목 원형을 B로 바꿨다(id·handle 그대로).
    Updated,
    // 다시 spawn해야 한다: 판정이 다시 spawn을 골랐거나(Debug 로그로 까닭 — 아무것도 쓰지 않았다),
    // 쓰기가 중간에 실패했다(Warning 로그 — 이미 쓴 단위는 남고 통지도 나갔다, S로 다시 spawn하면
    // 결과가 맞다).
    Respawn
};

// prepared(준비한 대상 — 추적 항목 id·S·옛 원형 A·Capture 진단·frame 불일치 수)를 next(B)로 제자리
// 갱신해 본다(16.24.2–16.24.4절): C1·C2 노드 모양(SamePrefabArchetypeShape) → C4 S가 상태를 다 담음
// (body 진단·frame 불일치 없음) → 노드마다 A·B 차이에서 S가 덮는 단위를 빼고 계획(C3 — 거부 단위가
// 하나라도 있으면 다시 spawn) → 쓰기 → PrefabWorld::RebindInstanceArchetype. asset은 로그 주체다.
//
// 오류(아무것도 쓰지 않았다 — 인스턴스는 그대로): 추적 항목 없음 StaleHandle, 원형 본문 읽기
// (CorruptData 등)·노드 판정·기준 Record·계획 오류, 할당 실패.
Result<PrefabInPlaceOutcome>
UpdatePrefabInstanceInPlace(PrefabRespawnPrepared& prepared,
                            const SharedPtr<const PrefabArchetype>& next, AssetId asset) noexcept;

} // namespace rocks
