#pragma once

#include <AssetDatabase/EditorPackageSet.h>
#include <AssetRuntime/AssetDiagnostic.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Prefab/PrefabLevelPlacements.h>
#include <Prefab/PrefabOverrideIssue.h>
#include <PrefabEditor/PrefabApplyLayers.h>
#include <PrefabEditor/PrefabApplyPlan.h>

// Apply 사이 층 미리 빼기다(Docs/Design/Prefab/20-Pf7c3Inner.ko.md 16.29.13절 사이 층 빼기·저장·
// 전파·표지): 안쪽 목표 T에 올린 단위를 T에서 뿌리 P까지 길의 사이 층 X가 계속 덮지 않도록, 첫
// 저장 전에 X의 그 자리 집합 O에서 뺀 O'를 만든다.
namespace rocks::prefab_editor_detail {

// 사이 층 하나의 저장 입력이다.
struct PrefabApplyIntermediate {
    explicit PrefabApplyIntermediate(Allocator& allocator) noexcept : layers(allocator) {
    }

    // 사이 층 prefab X다.
    AssetId asset{};
    // X를 열 apply 입력이다(미리 뺀 층 하나 — variant X면 본문 층 replaced, 비variant X면 빈 본문
    // 층과 replaced 저장 중첩 층).
    PrefabApplyLayers layers;
};

// 목표 기준 plan(plan.target이 0 아님)의 닫힌 고르기 closed로 사이 층마다 O' = Subtract(O, D)를
// 만들어 out에 안쪽부터(T의 부모 → P) 담는다(out은 들어올 때 비운다). D는 closed의 값·key·삭제
// 항목 가운데 원형 칸 주소인 것을 X 자리 주소 체계로 옮긴 것이다. O'가 O와 같은(뺀 항목이 없는)
// 층과 InstanceAdded 걸음은 담지 않는다. plan.target이 0이면 아무것도 하지 않는다.
//
// O는 set에서 읽은 X 저장물(열기와 같은 CopyPrefabArchetypeInput)의 V(Base·VariantAdded) 또는
// nested[h].overrides(Nested)이고, 빼기 층 원형은 placements 공급으로 푼 저장 전 원형이다(기준
// 원형에 V 추가 중첩을 붙인 층 원형, 또는 ResolvePrefabPlacement(nested[h])의 spawn 원형).
// baseHash는 O의 HashPrefabOverrideSet이다(열기가 저장물과 대조한다).
//
// 패키지 내용은 바꾸지 않는다. 다만 열려 있지 않은 X 패키지는 set에 연다(열기·저장이 어차피 여는
// 패키지다 — FinishPreviousRevision과 같다).
//
// 오류(패키지 내용은 그대로다): X 패키지 열기·읽기·복사 오류, 목표 표가 저장물과 맞지 않음(variant
// 여부·기준·중첩 배치가 다름 — 낡은 plan) InvalidArgument(Error 로그), 공급·층 원형 오류,
// SubtractPrefabOverrideSet의 오류(issues 진단), 해시 오류, 할당 실패.
Result<void> PreparePrefabApplyIntermediates(Allocator& allocator,
                                             PrefabLevelPlacements& placements,
                                             EditorPackageSet& set, const PrefabApplyPlan& plan,
                                             Span<const PrefabOverrideEntryRef> closed,
                                             Array<PrefabApplyIntermediate>& out,
                                             Array<PrefabOverrideIssue>* issues,
                                             AssetDiagnostic* failure) noexcept;

} // namespace rocks::prefab_editor_detail
