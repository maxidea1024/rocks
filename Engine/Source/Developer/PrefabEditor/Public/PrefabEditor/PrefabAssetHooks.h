#pragma once

#include <AssetRuntime/AssetTypeHooks.h>
#include <Base/Guid.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

// PrefabAsset의 에셋 hook이다(Docs/Design/Prefab/08-Pf2ArchetypeData.ko.md 11.4절): 값 graph 대표
// 표지, 본문 타입 태그, 복제(자기 참조 바꾸기·본문 NodeGuid 다시 매기기 — 26-Pf7fDuplicate.ko.md
// 16.34절).
namespace rocks {

// 본문 노드 타입과 override 집합이 더한 Object 노드 타입마다 하나씩 다는 태그 키다(값 = 타입
// Guid 표준 문자열 — LevelPackage 4.1절 Level.BodyType과 같은 꼴, PF8 cookKey 입력 —
// Docs/Design/Prefab/29-Pf8Cook.ko.md 16.37.2절 C8).
inline constexpr char PrefabBodyTypeTagKey[] = "Prefab.BodyType";

// 레벨 메시 묶음 prefab에 다는 태그 키다(값 = 원본 레벨 AssetId의 Guid 표준 문자열 —
// PrefabAsset::meshBatchSource, Docs/Design/Prefab/35-Pf9cMeshBatch.ko.md 16.43.4절). 원본 레벨은
// 의존 표에 없으므로 레벨에서 묶음을 찾는 길은 이 태그뿐이다.
inline constexpr char PrefabMeshBatchSourceTagKey[] = "Prefab.MeshBatchSource";

// 복제 사본의 본문 NodeGuid 파생 도메인이다(16.34.2절 D1 — 형식을 바꾸면 새 판).
inline constexpr StringView PrefabDuplicatedNodeDomain = "Rocks.Prefab.DuplicatedNode.v1";

// 복제 사본 copy에서 본문 Object 노드(Actor·더한 Component)의 NodeGuid다:
// DeriveGuid(PrefabDuplicatedNodeDomain, copy, old). Actor는 entityGuid도 이 값이다. 선언 subobject
// 노드는 새 소유 NodeGuid에서 PrefabSubobjectNodeGuid로 따라 바뀐다. 사본 중첩 배치 Entity 틀의
// 머리도 이 값이다(옛 틀 F — 비면 [instanceGuid] — 의 F[0]을 바꾼다, 16.34.2절 D2). 어느
// 스레드에서나 부른다.
//
// 사용 예(시험이 사본 nodeInfo를 기대할 때):
//   const Guid expected = PrefabDuplicatedNodeGuid(copyId, original.nodeInfo[0].node);
ROCKS_PREFABEDITOR_API Guid PrefabDuplicatedNodeGuid(AssetId copy, const Guid& old) noexcept;

// PrefabAsset hook을 table에 등록한다(편집기·쿠커가 부른다):
// - valueGraphRepresentative: 프리팹 패키지 안 객체 경로를 가리키는 Soft 값을 거부한다(레벨과
//   같다).
// - 태그: bodyTypes 행과 추가 노드 타입(AppendPrefabAddedTypes — 본문 표에 없는 것)마다
//   PrefabBodyTypeTagKey. 그 타입에 등록한 태그(PrefabNodeTag.h)도 함께 낸다. 레벨 메시 묶음이면
//   PrefabMeshBatchSourceTagKey 하나를 더한다.
// - 복제(16.34절): 정규화 본문이 원본 contentRevision과 같은지 확인한다(다르면 Unsupported·다시
//   저장 로그 — 자기 참조가 없어도). 본문 Object 노드 NodeGuid·Actor entityGuid를
//   PrefabDuplicatedNodeGuid로 다시 매기고, 중첩 배치마다 Entity 틀 머리를 같은 식으로 바꾼다
//   (instanceGuid·주소는 그대로). 본문·중첩 배치 집합의 SoftEntityId, 본문 대상 노드 별칭,
//   crossReferences referrer(노드 순서가 바뀐다)가 따라 바뀐다. 원본 자신을 가리키는 Soft 값은
//   사본 id로 바꿔 다시 인코딩한다. 사본 nodeInfo·contentRevision·nested·aliases·crossReferences·
//   meshBatchSource(원본 레벨도 함께 복제하면 그 사본)는 AssetDuplicateSink::ReplaceFields로
//   사본에만 쓴다. variant는 그대로다. 중첩 prefab 찾기는 원본
//   assetReferences에서 닿는 열린 PrefabAsset이다(구성 대상은 모두 열린 Hard 의존이라 못 찾으면
//   Error와 실패다).
// 쿠킹은 PrefabCookProcessor가 한다(PrefabEditor/PrefabCook.h). 편집기 기능이라 Developer 모듈에
// 있다(레벨의 LevelAssetsEditor와 같다).
//
// 사용 예:
//   auto hooks = RegisterPrefabAssetHooks(table);
//   if (!hooks) { return Result<void>::Failure(hooks.Error()); }
//   registration = Move(hooks.Value());   // 표를 쓰는 동안 쥔다
//
// 오류: AssetTypeHookTable::Register의 오류(같은 타입 두 번 AlreadyExists 등).
ROCKS_PREFABEDITOR_API Result<AssetTypeHookRegistration>
RegisterPrefabAssetHooks(AssetTypeHookTable& table) noexcept;

} // namespace rocks
