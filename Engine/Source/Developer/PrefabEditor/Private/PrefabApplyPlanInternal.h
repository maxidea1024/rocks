#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Result.h>
#include <Prefab/PrefabArchetype.h>
#include <Prefab/PrefabInstance.h>
#include <Prefab/PrefabLevelPlacements.h>
#include <PrefabEditor/PrefabApplyPlan.h>
#include <World/World.h>

// Apply 준비 내부 부품이다(Docs/Design/Prefab/18-Pf7c1Plan.ko.md 16.29.10절 분류,
// 20-Pf7c3Inner.ko.md 16.29.13절 목표 표·목표 기준 plan): 분류기, 목표 표·닿는 목표, 목표 기준
// plan, 전파 키 판정을 파일 사이에서 나눈다.
namespace rocks::prefab_editor_detail {

// 항목 하나가 걸은 참조 대상 주소다(객체 참조 번호와, S 주소 Entity로 찾은 SoftEntityId — 닿는 목표
// 계산이 쓴다).
struct PrefabApplyReference {
    PrefabOverrideEntryRef from;
    // 대상 set 주소 번호다(1부터).
    uint32 address = 0;
};

// plan.set·plan.carried·plan.variant를 채운 plan을 분류한다(values·keys·added·removed·layers·
// paths·links). archetype은 set 주소 체계의 원형, numbers는 살아 있는 handle → set 주소 번호,
// topRoots는 빈 경로 최상위 root 주소 번호다. references가 있으면 항목마다 걸은 참조 대상 주소를
// (항목 순서대로) 붙인다. world 접근 범위 안에서 부른다. 오류는 PlanPrefabApply 분류 오류와 같다.
Result<void> ClassifyPrefabApplyPlan(Allocator& allocator, World& world,
                                     const PrefabArchetype& archetype, PrefabApplyPlan& plan,
                                     const HashMap<ObjectHandle, uint32>& numbers,
                                     Span<const uint32> topRoots,
                                     Array<PrefabApplyReference>* references) noexcept;

// 분류한 P 기준 plan에 목표 표와 항목마다 닿는 목표를 채운다(16.29.13절 목표 표·닿는 목표).
// instance는 I 추적 원형 A(경로 행 prefab·층 표), references는 분류가 낸 참조다. 오류: 공급
// 오류(Error 로그), plan.variant가 P 원형 VariantBase와 다름 InvalidArgument(Error 로그), 원형 찾기
// 오류, 할당 실패.
Result<void> BuildPrefabApplyTargets(Allocator& allocator,
                                     const PrefabPlacementArchetypes& archetypes,
                                     const PrefabArchetype& instance, PrefabApplyPlan& plan,
                                     Span<const PrefabApplyReference> references) noexcept;

// 목표 기준 plan 재료다.
struct PrefabApplyRetargetInput {
    // 목표 표·닿는 목표까지 채운 P 기준 plan과 그 분류 참조다.
    const PrefabApplyPlan* base = nullptr;
    Span<const PrefabApplyReference> references{};
    // I 추적 원형 A와 목표 원형 T(평범한 원형 — targets[target]의 asset·revision)다.
    const PrefabArchetype* instance = nullptr;
    const PrefabArchetype* target = nullptr;
    uint32 targetIndex = 0;
    // P 수집 번호(handle → P 주소 번호)와 P 최상위 root 주소 번호(오름차순)다.
    const HashMap<ObjectHandle, uint32>* numbers = nullptr;
    Span<const uint32> topRoots{};
};

// 목표 기준 plan을 out에 만든다(16.29.13절 목표 기준 plan 2–7 — 0단계 낡은 I 검사는 호출자 몫).
// world 접근 범위 안에서 부른다. 오류: PlanPrefabApply의 목표 오류.
Result<void> RetargetPrefabApplyPlan(Allocator& allocator, World& world,
                                     const PrefabApplyRetargetInput& input, PrefabApplyPlan& out,
                                     Array<PrefabOverrideIssue>* issues) noexcept;

// record가 지금 공급 원형과 다른지다(전파 키 판정 — 기준 키와 층마다 prefab 키, Docs/Design/Prefab
// 16.7절 P7-D1). 층 원형은 만들지 않는다. 오류: 공급 오류(Error 로그), 상주 lease 공급
// Unsupported(Error 로그).
Result<bool> PrefabInstanceArchetypeChanged(const PrefabPlacementArchetypes& archetypes,
                                            const PrefabInstanceRecord& record,
                                            AssetDiagnostic* failure) noexcept;

} // namespace rocks::prefab_editor_detail
