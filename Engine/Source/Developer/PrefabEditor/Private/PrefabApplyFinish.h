#pragma once

#include <AssetDatabase/AssetDatabaseLock.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetRuntime/AssetDiagnostic.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Result.h>
#include <Prefab/PrefabArchetype.h>
#include <Prefab/PrefabAsset.h>
#include <Prefab/PrefabLevelPlacements.h>
#include <Prefab/PrefabOverrideIssue.h>
#include <PrefabEditor/PrefabApply.h>
#include <PrefabEditor/PrefabApplyLayers.h>
#include <PrefabEditor/PrefabEditSession.h>
#include <PrefabEditor/PrefabExplicitOverrides.h>

// Apply 저장 공용 부품이다(Docs/Design/Prefab/19-Pf7c2Apply.ko.md 16.29.12절 5–8·10,
// 21-Pf7dMakeVariant.ko.md 16.30.4절): 저장 한 번(저장 전 revision·적용 World 열기·저장·닫기)과
// 명시 표지 지우기를 Apply와 Make variant가 같이 쓴다.
//
// 스레드: 편집기 게임 스레드 전용이다.
namespace rocks::prefab_editor_detail {

// 저장 한 번이 쓰는 적용 World와 패키지 집합이다. 포인터는 저장 동안 살아 있어야 한다.
struct PrefabApplySaveContext {
    PrefabLevelPlacements* scratch = nullptr;
    ObjectHandle scratchLevel;
    EditorPackageSet* set = nullptr;
    const AssetDatabaseLock* lock = nullptr;
};

// world가 편집 World이고 prefabs가 편집기 구성인지다.
bool IsPrefabApplyEditorWorld(const World& world, const PrefabWorld& prefabs) noexcept;

// asset의 prefab 편집기가 열려 있는지다(openAssets 또는 세션 Asset() — 16.29.1절 F6).
bool IsPrefabEditorOpen(Span<const AssetId> openAssets, Span<PrefabEditSession* const> sessions,
                        AssetId asset) noexcept;

// 원 World가 형이 바뀐 값을 클래스 기본값으로 읽은 수다(16.41.5절 J2): sourceRetypedFields에
// sessions(원 World에 열린 세션 전부) 각각의 RetypedFields()를 더한다. null 세션은 건너뛴다.
uint64 PrefabSourceRetypedFields(uint32 sourceRetypedFields,
                                 Span<PrefabEditSession* const> sessions) noexcept;

// 원 World 거부의 실패다(16.41.5절 J3): failure가 아직 비었으면 NewerVersion·Unsupported·asset을
// 채우고 Unsupported를 돌려준다(Error 로그는 호출자 몫).
Result<void> PrefabRefuseRetypedSource(AssetDiagnostic* failure, AssetId asset) noexcept;

// set에서 asset 패키지를 찾는다(열려 있지 않으면 연다). 오류: 패키지 열기 오류.
Result<ObjectHandle> FindPrefabApplyPackage(EditorPackageSet& set, AssetId asset,
                                            AssetDiagnostic* failure) noexcept;

// asset 패키지 대표 PrefabAsset의 contentRevision이다(열려 있지 않으면 연다). 오류: 패키지 열기
// 오류, 대표 객체 없음·읽기 오류(Error 로그).
Result<ContentHash> ReadPrefabContentRevision(EditorPackageSet& set, AssetId asset,
                                              AssetDiagnostic* failure) noexcept;

// asset 패키지 대표 PrefabAsset의 해석 입력을 out에 복사한다(열려 있지 않으면 연다 — 키는 비운다).
// 오류: 패키지 열기 오류, 대표 객체 없음·패키지·에셋 읽기 오류(Error 로그 — 대표가 PrefabAsset이
// 아니면 TypeMismatch), CopyPrefabArchetypeInput의 오류.
Result<void> CopyPrefabPackageInput(EditorPackageSet& set, AssetId asset, PrefabArchetypeInput& out,
                                    AssetDiagnostic* failure) noexcept;

// asset이 Create만 한 빈 prefab인지다(16.30.1절 D3 — 구성 검사가 보는 칸 전부: base 참조(경로만
// 있는 것 포함)·overrides·objectCount·본문 참조·nodeInfo·bodyTypes·bodySubobjects·nested·
// crossReferences가 모두 빔).
bool IsEmptyPrefabAsset(const PrefabAsset& asset) noexcept;

// asset 패키지 대표 PrefabAsset이 빈 prefab(IsEmptyPrefabAsset)인지다(열려 있지 않으면 연다).
// 오류: 패키지 열기 오류, 대표 객체 없음·에셋 읽기 오류(Error 로그 — 대표가 PrefabAsset이 아니면
// TypeMismatch).
Result<bool> IsEmptyPrefabPackage(EditorPackageSet& set, AssetId asset,
                                  AssetDiagnostic* failure) noexcept;

// 저장 하나를 한다(16.29.12절 5–8): 저장 전 revision, 적용 World에 layers로 열기(variantBase가
// 0이 아니면 빈 prefab을 그 기준의 새 variant로 — 16.30.1절 D4), Settle 뒤 SavePrefab, 세션 닫기.
// 결과는 save에 담는다(error는 revision 읽기·열기·저장 오류, written은 메모리 prefab이 바뀌었는지).
// 열기가 성공했으면 닫기(파괴·Settle) 오류를 돌려준다. 그 밖에는 늘 성공이다.
Result<void> SavePrefabApplyLayers(Allocator& allocator, const PrefabApplySaveContext& context,
                                   AssetId asset, AssetId variantBase,
                                   const PrefabApplyLayers& layers,
                                   Array<PrefabOverrideIssue>& issues, PrefabApplySave& save,
                                   AssetDiagnostic* failure) noexcept;

// 올린 항목 closed의 명시 표지를 지운다(16.29.12절 10 — 주소는 set 주소): 값은 그 단위와 아래
// 단위, key는 최상위 key 필드의 그 key, 추가·삭제 노드는 노드 통째다.
void ClearPrefabApplyMarks(const PrefabOverrideSet& set, Span<const PrefabOverrideEntryRef> closed,
                           PrefabExplicitOverrides& marks) noexcept;

} // namespace rocks::prefab_editor_detail
