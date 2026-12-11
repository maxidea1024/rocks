#pragma once

#include <AssetRuntime/AssetDiagnostic.h>
#include <Meta/PropertyPathSchema.h>
#include <PrefabEditor/PrefabOverrideCollect.h>

// Prefab 인스턴스 값을 원형 값으로 되돌린다(Docs/Design/Prefab/10-Pf4Override.ko.md 13.8.2절 PF4f).
// 편집기 "원형으로 되돌리기"가 쓴다 — 되돌린 단위는 다음 수집에서 기록되지 않는다(명시 표지도
// 지운다).
namespace rocks {

class PrefabExplicitOverrides;

// input(수집과 같은 입력 — instanceGuid·entityFrame·nodes만 쓴다 — 틀이 살아 있는 Actor의
// entityGuid와 어긋나면 InvalidArgument)의 원형 노드 node(input.nodes 안의 handle)에서 path를 원형
// 값(본문 노드 Record → 노드 기준 Record)으로 되돌린다. path는 노드 스키마 경로다: 필드
// 단계(비Atomic struct면 그 아래 단위 전부 — AddOverrideUnits 정규화), 또는 key 단위 필드 (Prefab
// IsPrefabKeyField) 한 단계 + key 단계(그 key 하나 — 원형에 있으면 원형 값으로 넣기·쓰기, 없으면
// 지우기 — Name key는 컨테이너 동등 규칙(대소문자 무시)으로 찾고 원형 key 텍스트로 넣는다). 참조는
// 원형 노드 번호를 input.nodes handle로 푼다(지운 노드는 null — 지운 판정은 수집과 같다),
// SoftEntityId는 원형 NodeGuid를 이 인스턴스의 파생 ID로 바꾼다(지운 Actor는 빈 값). setter
// 필드는 setter로 쓴다(같은 최상위 필드의 단위는 계획 하나 — setter 한 번). 단위를 모두 계획한 뒤
// 쓴다 — 검사 실패면 아무것도 쓰지 않는다. setter 필드의 쓰기는 원자다(상자에 모아 setter 한
// 번). setter 없는 필드는 컨테이너 묶음(통째 재생·Name key 대소문자 변형)마다 그 자리 상자로, 그
// 밖은 연산마다 원자다 — 중간 실패면 앞 쓰기는 남는다. explicitOverrides가 있으면 성공한 뒤 되돌린
// 단위·key의 명시 표지를 지운다(key 단위 필드 통째면 그 필드의 명시 key도). 추가 노드 되돌리기·지운
// 노드 되살리기는 PF5다. 소유 스레드에서 부른다.
//
// 사용 예(편집기 — 인스턴스의 point를 원형으로):
//   PropertyPathBuffer path;   // ParsePropertyPath(lease, "point", path)
//   AssetDiagnostic failure;
//   if (auto reverted = RevertPrefabOverride(prefabs, *archetype, input, node, path.View(),
//                                            &explicitOverrides, &failure);
//       !reverted) {
//       return reverted;
//   }
//
// 오류(failure 진단):
//   InvalidArgument — 원형이 Editor 구성이 아님·nodes 길이 다름·node가 nodes에 없음·노드 타입이
//                     원형과 다름, 원소 단계·key 단위 필드가 아닌 key 단계·keys 수 불일치, 최상위
//                     필드가 소유 목록·Actor entityGuid·복제 제외(PrefabSpawnSkippedFlags)·
//                     Transient·Event
//   WrongContext    — node가 다른 Registry
//   StaleHandle     — 죽었거나 파괴 요청한 node
//   Unsupported     — 구조 필드(setter 없는 ReadOnly)·최상위 root의 attachParent·앵커 없는
//                     최상위 root의 relativeTransform(Docs/Design/Prefab 14.6절)·재생하지 못하는
//                     값(정적 배열·struct 원소·참조 원소 컨테이너·비지 않은 InstancedStruct),
//                     failure.code PrefabOverridePathInvalid
//   CorruptData     — 원형 본문에 단위가 없음·참조 번호 범위 밖
//   그 밖           — 정규화(NotFound·TypeMismatch)·PlanRevertTo·경로 API 오류(원형 값이 지금
//                     스키마의 쓰기 검증에 걸림 CapacityExceeded·InvalidArgument 포함 — 그 최상위
//                     필드는 그대로다), 할당 실패
ROCKS_PREFABEDITOR_API Result<void>
RevertPrefabOverride(PrefabWorld& prefabs, const PrefabArchetype& archetype,
                     const PrefabCollectInput& input, ObjectHandle node, PropertyPath path,
                     PrefabExplicitOverrides* explicitOverrides = nullptr,
                     AssetDiagnostic* failure = nullptr) noexcept;

// 추적 인스턴스 instance가 옮기던 고아·검토 항목 entry(추적 항목 unapplied의 항목 — spawn한 집합
// overrides의 번호)를 버린다(Docs/Design/Prefab/15-Pf7Propagation.ko.md 16.6절·16.15절 — 사용자가
// 고아를 지우는 길). 대상 노드가 원형에 없어 RevertPrefabOverride가 찾지 못하는 항목이다. 표에서만
// 빼므로 다음 수집이 옮기지 않아 사라진다. 추가 항목이면 overrides의 부모 사슬로 이어진 자손 추가
// 항목과 그 노드들을 주소로 둔 값·key 항목도 표에서 뺀다(표에 있는 것만). overrides·인스턴스 객체는
// 바꾸지 않는다(record.added와 overrides.added의 평행, FindAddedSubobject가 기댄다). 할당하지 않아
// 중간에 실패하지 않는다. 소유 스레드에서 부른다.
//
// 사용 예(편집기 — 고아 진단 목록에서 "지우기"):
//   const PrefabOverrideEntryRef entry{PrefabOverrideEntryKind::Value, issue.entry};
//   if (auto reverted = RevertPrefabCarriedEntry(prefabs, instance, entry); !reverted) {
//       return reverted;
//   }
//
// 오류: 무효·낡은 instance StaleHandle, 표에 없는 entry NotFound, 값·key·추가가 아닌 종류
// InvalidArgument.
ROCKS_PREFABEDITOR_API Result<void> RevertPrefabCarriedEntry(PrefabWorld& prefabs,
                                                             PrefabInstanceId instance,
                                                             PrefabOverrideEntryRef entry) noexcept;

} // namespace rocks
