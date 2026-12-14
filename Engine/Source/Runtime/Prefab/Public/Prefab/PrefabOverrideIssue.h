#pragma once

#include <AssetRuntime/AssetDiagnostic.h>
#include <Base/NumericLimits.h>
#include <Core/Containers/Span.h>
#include <Core/Guid.h>
#include <Object/AssetId.h>

// override 적용 진단이다(Docs/Design/Prefab/10-Pf4Override.ko.md 13.6절). spawn·수집·펼치기
// (15.16절)가 함께 쓴다.
namespace rocks {

// override 진단이 가리키는 항목 종류다(Docs/Design/Prefab/10-Pf4Override.ko.md 13.6절).
enum class PrefabOverrideEntryKind : uint8 {
    // PrefabOverrideSet::values 항목이다.
    Value,
    // PrefabOverrideSet::keys 항목이다.
    Key,
    // PrefabOverrideSet::added 항목이다.
    Added,
    // PrefabOverrideSet::removed 항목이다.
    Removed,
    // PrefabAsset::crossReferences 행이다(펼치기 — Docs/Design/Prefab/12-Pf6NestingVariant.ko.md
    // 15.24절, entry는 행 번호).
    CrossReference
};

// override 집합 항목 하나의 주소다(종류와 그 목록 안 번호 — PrefabOverrideIssue의 kind·entry와 같은
// 뜻). 추적 인스턴스의 적용하지 못한 항목 표(PrefabInstanceRecord::unapplied — Docs/Design/Prefab/
// 15-Pf7Propagation.ko.md 16.6절)가 (kind, entry) 순으로 정렬해 쓴다. 값 형식이다.
struct PrefabOverrideEntryRef {
    PrefabOverrideEntryKind kind = PrefabOverrideEntryKind::Value;
    uint32 entry = 0;

    friend bool operator==(const PrefabOverrideEntryRef&, const PrefabOverrideEntryRef&) = default;

    // (kind, entry) 순서다.
    friend bool operator<(const PrefabOverrideEntryRef& left,
                          const PrefabOverrideEntryRef& right) noexcept {
        return left.kind != right.kind ? left.kind < right.kind : left.entry < right.entry;
    }
};

// PrefabOverrideIssue::entry의 "결과 집합의 항목 위치가 아님" 표지다. 쓰는 곳은 둘이다: spawn이
// 삭제 노드를 가리키던 원형 본문 참조·SoftEntityId 값을 null로 쓴 진단(13.6.2절 — kind는 Removed),
// 수집이 옮긴 항목을 버리거나 그 참조를 null로 쓴 진단(Docs/Design/Prefab/15-Pf7Propagation.ko.md
// 16.15절 — kind는 그 항목의 Value·Key, 버린 추가 항목은 Added). kind를 Removed로 가정하지 않는다.
inline constexpr uint32 PrefabOverrideBodyEntry = NumericLimits<uint32>::Max();

// PrefabOverrideIssue::path의 "원형에 없는 주소" 값이다(고아 — 집합 주소가 원형에 없어 경로 번호가
// 없다. 그 주소의 instancePath는 entry로 집합에서 찾는다, Docs/Design/Prefab 15.27절 PF6d3 리뷰
// 반영). 0(빈 경로)과 갈린다.
inline constexpr uint32 PrefabIssueNoPath = NumericLimits<uint32>::Max();

// Cooked 적용이 spawn 실패로 바꾸는 override 진단 코드인지다(고아·타입 불일치·검토·부모 없는 추가
// 노드·별칭 겹침 — Docs/Design/Prefab/10-Pf4Override.ko.md 13.6.4절). 그 밖의 진단(이름 겹침
// 고치기·사라진 노드 참조 경고)은 게임도 받는다. prefab·레벨 쿠킹은 이 코드만 쿠킹 오류로 한다
// (Docs/Design/Prefab/29-Pf8Cook.ko.md 16.37.3절 B8). 어느 스레드에서나 부른다.
//
// 사용 예:
//   for (const PrefabOverrideIssue& issue : archetype->ResolveIssues()) {
//       if (IsPrefabCookedRejectedIssue(issue.code)) { ... 쿠킹 오류 ... }
//   }
constexpr bool IsPrefabCookedRejectedIssue(AssetDiagnosticCode code) noexcept {
    return code == AssetDiagnosticCode::PrefabOverrideOrphaned ||
           code == AssetDiagnosticCode::PrefabOverrideTypeMismatch ||
           code == AssetDiagnosticCode::PrefabOverrideNeedsReview ||
           code == AssetDiagnosticCode::PrefabAddedNodeParentMissing ||
           code == AssetDiagnosticCode::PrefabAliasCollision;
}

// override 적용 진단 하나다(spawn은 계속한다 — 실패 원인은 failure). code는 PrefabOverrideOrphaned·
// PrefabOverrideNeedsReview·PrefabOverrideTypeMismatch·PrefabReferenceToRemovedNode 등,
// kind·entry는 그 진단을 낸 항목(참조 진단은 참조를 담은 항목 — 원형 본문 값이면 Removed와
// PrefabOverrideBodyEntry), node는 항목 대상 노드(참조 진단은 참조를 담은 노드)의 NodeGuid다.
struct PrefabOverrideIssue {
    AssetDiagnosticCode code = AssetDiagnosticCode::None;
    PrefabOverrideEntryKind kind = PrefabOverrideEntryKind::Value;
    uint32 entry = 0;
    Guid node;
    // node 주소를 품은 원형 경로 번호다(PrefabArchetype::Paths() 번호 — 0 = 빈 경로·추가 노드,
    // 원형에 없는 주소(고아)는 PrefabIssueNoPath, Docs/Design/Prefab 15.27절 PF6d3). 같은 prefab 두
    // 사본의 같은 NodeGuid를 가른다. 수집과 spawn 적용 진단이 채우고, 펼친 원형의 해석 진단은 0이다
    // (PrefabArchetypeLayer.path가 맡는다).
    uint32 path = 0;
};

// issues를 (종류, 코드)마다 Warning 로그 한 줄(개수와 첫 노드)로 남긴다(issues 받을 곳이 null인
// spawn·수집의 진단 — 13.6절). asset은 로그의 원형이다. 어느 스레드에서나 부른다.
ROCKS_PREFAB_API void LogPrefabOverrideIssues(AssetId asset,
                                              Span<const PrefabOverrideIssue> issues) noexcept;

// 펼친 원형 진단이 난 자리다(Docs/Design/Prefab 15.20절): asset은 진단을 낸 저장 값(override
// 집합·본문)의 prefab — 펼친 원형 자신의 Asset()이다(안쪽 prefab의 진단은 안쪽 원형에 있다). path는
// 진단 노드를 품은 층의 경로 번호(PrefabArchetype::Paths() 번호 — 0 = 빈 경로)이고, 대상 노드가
// 없으면 그 묶음 주 층 접두의 경로 번호다. 항목 진단의 집합은 path 머리로 가린다(빈 경로면 기준
// 묶음·본문, [N]으로 시작하면 nested 중 instanceGuid N의 집합).
struct PrefabArchetypeLayer {
    AssetId asset{};
    uint32 path = 0;
};

// 펼친 원형의 해석 진단 하나다(PrefabArchetype::ResolveIssues — 고아·검토·부모 없음·이름 겹침·
// 지운 노드 참조). issue.node는 그 층의 NodeGuid다.
struct PrefabArchetypeIssue {
    PrefabArchetypeLayer layer;
    PrefabOverrideIssue issue;
};

} // namespace rocks
