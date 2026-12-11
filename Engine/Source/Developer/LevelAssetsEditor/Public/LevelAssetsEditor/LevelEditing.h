#pragma once

#include <AssetDatabase/AssetDatabaseLock.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <LevelAssets/LevelBody.h>
#include <World/World.h>

// 편집기 레벨 저장·열기다(Docs/Design/LevelPackage/03-SaveLoad.ko.md 3.2절 LP3, UE
// UEditorEngine::Save/LoadMap 대응). 레벨 패키지는 EditorPackageSet으로 열고 쓰며, World 객체는
// 본문 값으로만 담는다(LP-D1).
//
// 저장: 편집 World의 Level에서 Editor 본문을 인코딩하고 본문 Soft 쓰임을 의존 표로 나눠
// (2.4절 — Hard·EditorOnly 대상은 패키지 집합에서 연 객체, Soft 대상은 값) 다른 Level을 가리키는
// SoftEntityId의 대상 레벨 표(entityLevels — 4.4절)와 함께 LevelAsset에 쓴 뒤 패키지를 저장한다.
// 인코딩 전에 안전 지점(06-World 6.3절 — World::IsSettled가 거짓이면 Busy, 편집기가
// Settle 뒤 다시 부른다)과 레벨 저장 검증(6.4절 — ValidateLevelForSave(EditorSave), 위반이면
// 위반마다 Error 로그와 같은 이름의 AssetDiagnosticCode)을 본다. 안전 지점 뒤·검증 앞에
// World::SyncLevelPlacements로 배치 기록을 펼친 인스턴스에서 다시 만든다(Docs/Design/Prefab/
// 11-Pf5Placement.ko.md 14.7절 — 저장이 World에서 바꾸는 유일한 값, 변경 통지·dirty 없음). 그
// 밖에는 World를 바꾸지 않는다.
//
// 열기: 패키지를 열어 본문을 Editor 구성으로 해석하고 모르는 타입은 건너뛰어(2.5절 LP9) 편집
// World에 편입한다(레벨 패키지 AssetId를 Level 레코드에 둔다 — World::GetLevelAsset). 읽기 전용
// 스키마, 건너뛴 객체, 편입이 정리한 원소·실패한 Actor·펼치지 못한 배치가 있으면 패키지를 읽기
// 전용으로 둔다(저장이 그것을 조용히 지우지 않게 — 6.6절 LP-W9).
//
// 사용 예(편집기):
//   auto opened = OpenLevel(allocator, set, world, levelId);
//   ...                                                       // 편집
//   auto saved = SaveLevel(allocator, set, lock, world, opened.Value().level, levelId);
//
// 스레드: 편집기 게임 스레드(World·EditorPackageSet 소유 스레드) 전용이다.
namespace rocks {

// 저장 결과다.
struct LevelSaveResult {
    uint32 objects = 0;
    uint32 actors = 0;
    // 색인에 없는 대상이라 의존 표에 넣지 않은 Soft 값 수다(2.4절 — 경고, 값은 그대로).
    uint32 missingReferences = 0;
    // 대상 레벨을 정하지 못한 다른 Level SoftEntityId 값 수다(4.4절 — 상주하지 않고 이전 행도 없음,
    // 경고).
    uint32 unresolvedEntityLevels = 0;
};

// level(world의 편입한 Level)을 asset 레벨 패키지로 저장한다(asset이 열려 있지 않으면 연다). lock은
// 쥔 에셋 DB 잠금이다. 오류(진단은 failure): set에 색인·hook 표 없음 InvalidArgument, 안전 지점
// 밖(미룬 편집 효과·파괴 대기·Tick 안) Busy, 배치 동기화 오류(World::SyncLevelPlacements — 그
// 오류), 저장 검증 위반 InvalidArgument(진단 = 첫 위반의 CrossLevelReference·EditorOnlyRoot 등,
// detail = 위반 수), 인코딩 오류(외부 참조 InvalidArgument·한도 CapacityExceeded 등), Required Soft
// 대상 없음 MissingDependency, 대상 패키지 열기 오류, 패키지가 LevelAsset이 아님 TypeMismatch, 저장
// 오류(읽기 전용 NewerVersion 등), 할당 실패.
ROCKS_LEVELASSETSEDITOR_API Result<LevelSaveResult>
SaveLevel(Allocator& allocator, EditorPackageSet& set, const AssetDatabaseLock& lock, World& world,
          ObjectHandle level, AssetId asset, AssetDiagnostic* failure = nullptr) noexcept;

// level을 asset 레벨 패키지의 사본으로 absolutePath(절대 경로)에 쓴다(Docs/Design/RocksStrata/
// 19-EditDocuments.ko.md 19.5절 ST4e5b — 자동 저장의 레벨 사본 모드). SaveLevel과 같은 안전 지점·
// 검증·본문·의존 표를 만들고 EditorPackageSet::WriteCopy로 쓴다(저장 필드는 사본 쓰기 동안만 쓰고
// 되돌린다, 본문 bulk는 뒤에 뗀다). 그 패키지의 집합 정보(세대·dirty·저장 수·지문)는 바뀌지
// 않는다 — 의존 분류가 열리지 않은 Hard·EditorOnly 대상 패키지를 여는 것은 SaveLevel과 같다.
// 오류(진단은 failure): asset이 열려 있지 않음 NotFound, 그 밖은 SaveLevel의 1–5단계 오류와
// WriteCopy의 오류.
//
// 사용 예(자동 저장 참여자):
//   auto copied = SaveLevelCopy(allocator, set, world, level, levelId, path, &failure);
ROCKS_LEVELASSETSEDITOR_API Result<LevelSaveResult>
SaveLevelCopy(Allocator& allocator, EditorPackageSet& set, World& world, ObjectHandle level,
              AssetId asset, StringView absolutePath, AssetDiagnostic* failure = nullptr) noexcept;

// 열기 결과다.
struct LevelOpenResult {
    ObjectHandle level{};
    uint32 actors = 0;
    // 모르는 타입이라 건너뛴 객체 수, 편입이 정리한 원소 수, 실패한 Actor 수다.
    uint32 skippedObjects = 0;
    uint32 droppedEntries = 0;
    uint32 failedActors = 0;
    // 펼치지 못한 배치 기록 원소 수다(LevelAdoption::failedPlacements — Prefab 14.7절). 혼자서는
    // 읽기 전용 판정에 들지 않는다(저장이 원소를 그대로 둔다 — Prefab 16.6a절, Warning 로그).
    uint32 failedPlacements = 0;
    // 되살리지 못해 null로 둔 펼친 노드 참조 행 수다(LevelAdoption::orphanedReferences — Prefab
    // 14.8절). 혼자서는 읽기 전용 판정에 들지 않는다(대상이 없어진 참조는 null이 된다).
    uint32 orphanedReferences = 0;
    // sync가 묶인 배치 hook이 통째로 실패해 보관을 장담할 수 없는 원소 수다(World::
    // GetUnkeptLevelPlacements — Prefab 16.6a절). 0이 아니면 저장 sync가 거부되므로 읽기 전용이다.
    uint32 unkeptPlacements = 0;
    // 패키지를 읽기 전용으로 두었는지다: 새 스키마이거나
    // skippedObjects·droppedEntries·failedActors· unkeptPlacements 가운데 하나가 0이 아니거나,
    // failedPlacements와 orphanedReferences가 함께 0이 아니다(고아가 펼치지 못한 배치의 노드를
    // 가리켰을 수 있다 — Prefab 16.6a절).
    bool readOnly = false;
};

// asset 레벨 패키지를 열어(열려 있지 않으면) world에 편입한다. 오류(진단은 failure): 패키지 열기
// 오류, LevelAsset이 아님 TypeMismatch, 본문 읽기·해석 오류(CorruptPackage·UnsupportedVersion 등),
// 편입 오류(같은 Entity ID AlreadyExists 등), 할당 실패.
ROCKS_LEVELASSETSEDITOR_API Result<LevelOpenResult>
OpenLevel(Allocator& allocator, EditorPackageSet& set, World& world, AssetId asset,
          AssetDiagnostic* failure = nullptr) noexcept;

// Tryout 복제 전에 편집 World의 Level마다 배치 기록을 펼친 인스턴스에서 다시 만든다(Docs/Design/
// Prefab/11-Pf5Placement.ko.md 14.9절 PF5g2 — 저장 길의 World::SyncLevelPlacements와 같다). 미룬
// 일이 남았으면 먼저 Settle하고, 그 뒤 ForEachLevel 순으로 Level마다 sync한다(배치 hook 없는 World·
// 배치 없는 Level도 성공). World 복제(Strata ST10)는 이 뒤에 Level을 복제한다 — 복제한 배치 기록이
// 편집 중 옮긴 transform·override를 담는다.
//
// 사용 예(Tryout 시작 — 성공 뒤 편집 World를 Tick·편집하지 않고 곧바로 복제한다. 사이에 바뀐
// 상태는 복제한 기록에 들지 않는다):
//   if (auto synced = SyncLevelsForTryout(editWorld); !synced) { return synced; }
//   ... Level 복제 → Tryout World 편입 ...
//
// 오류: 편집 World가 아님 InvalidArgument(Error 로그), Settle의 오류(Error 로그 — Tick·hook 안
// Busy 등), Level sync의 첫 오류(Error 로그 — 앞 Level의 sync는 남는다: sync는 추적 상태에서
// 기록을 다시 만들 뿐이라 되돌릴 것이 없다).
ROCKS_LEVELASSETSEDITOR_API Result<void> SyncLevelsForTryout(World& edit) noexcept;

} // namespace rocks
