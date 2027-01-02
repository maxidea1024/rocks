#pragma once

#include <AssetDatabase/AssetDatabaseLock.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <LevelAssets/LevelBody.h>
#include <World/EntityRef.h>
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
// 위반마다 Error 로그와 같은 이름의 AssetDiagnosticCode)을 본다. 안전 지점 뒤·검증 앞에 World를
// 두 번 바꾼다. 먼저 World::NotifyLevelSaving으로 Component가 저장할 필드를 채우게 하고, 그다음
// World::SyncLevelPlacements로 배치 기록을 펼친 인스턴스에서 다시 만든다(Docs/Design/Prefab/
// 11-Pf5Placement.ko.md 14.7절 — 변경 통지·dirty 없음). 그 밖에는 World를 바꾸지 않는다.
//
// 열기: 패키지를 열어 본문을 Editor 구성으로 해석하고 모르는 타입은 건너뛰어(2.5절 LP9) 편집
// World에 편입한다(레벨 패키지 AssetId를 Level 레코드에 둔다 — World::GetLevelAsset). 읽기 전용
// 스키마, 건너뛴 객체, 편입이 정리한 원소·실패한 Actor·펼치지 못한 배치가 있으면 패키지를 읽기
// 전용으로 둔다(저장이 그것을 조용히 지우지 않게 — 6.6절 LP-W9).
//
// Actor·Component의 리플렉션 밖 편집 데이터(native 편집 데이터 — 용도 LevelSave)는
// LevelAsset::componentData 행으로 함께 저장하고 연다(LevelPackage 7.3절 —
// Docs/Design/LevelPackage/07-ComponentData.ko.md). 저장은 바뀌지 않은 행의 bulk를 이어 쓰고,
// 열기는 편입 전에 행을 노드에 읽는다(대조 실패는 Warning과 읽기 전용).
//
// 저장은 저장 Actor·배치마다의 스트리밍 기술자(LevelAsset::streamingDescriptors — bounds·격자·층·
// 참조)와 스트리밍 여부(LevelAsset::streaming)도 적는다(Docs/Design/WorldStreaming 2.5절). bounds는
// 편집 World의 Component에서 읽는다.
//
// 사용 예(편집기):
//   auto opened = OpenLevel(allocator, set, world, levelId);
//   ...                                                       // 편집
//   auto saved = SaveLevel(allocator, set, lock, world, opened.Value().level, levelId);
//
// 스레드: 편집기 게임 스레드(World·EditorPackageSet 소유 스레드) 전용이다.
namespace rocks {

// 레벨 저장이 navigation 데이터를 어떻게 했는지다(Docs/Design/Navigation 15.6절).
enum class SavedLevelNavigation : uint8 {
    // 옛 데이터와 옛 낡음 표시를 그대로 두었다(navigation system이 없거나 내보내지 못했다).
    Kept,
    // 레벨보다 낡은 것으로 적었다.
    Outdated,
    // 레벨과 맞는 지금 데이터를 담았다.
    Current
};

// 저장 결과다.
struct LevelSaveResult {
    uint32 objects = 0;
    uint32 actors = 0;
    // 색인에 없는 대상이라 의존 표에 넣지 않은 Soft 값 수다(2.4절 — 경고, 값은 그대로).
    uint32 missingReferences = 0;
    // 대상 레벨을 정하지 못한 다른 Level SoftEntityId 값 수다(4.4절 — 상주하지 않고 이전 행도 없음,
    // 경고).
    uint32 unresolvedEntityLevels = 0;
    // 저장한 navigation 데이터다(Docs/Design/Navigation 15.6절).
    SavedLevelNavigation navigation = SavedLevelNavigation::Kept;
};

// level(world의 편입한 Level)을 asset 레벨 패키지로 저장한다(asset이 열려 있지 않으면 연다). lock은
// 쥔 에셋 DB 잠금이다. 오류(진단은 failure): set에 색인·hook 표 없음 InvalidArgument, 안전 지점
// 밖(미룬 편집 효과·파괴 대기·Tick 안) Busy, World::NotifyLevelSaving의 오류, 배치 동기화
// 오류(World::SyncLevelPlacements — 그 오류), 저장 검증 위반 InvalidArgument(진단 = 첫 위반의
// CrossLevelReference·EditorOnlyRoot 등, detail = 위반 수), 인코딩 오류(외부 참조
// InvalidArgument·한도 CapacityExceeded 등), Required Soft 대상 없음 MissingDependency, 대상 패키지
// 열기 오류, 패키지가 LevelAsset이 아님 TypeMismatch, componentData 행
// 오류(07-ComponentData.ko.md 7.3절 — native 편집 데이터 hook이 있는 객체가 Actor 아래가 아님·같은
// 키 둘 InvalidArgument, 행 byte 상한 CapacityExceeded, hook 쓰기 오류 — 모두 Error 로그, 저장하지
// 않고 dirty도 켜지 않는다), 월드 층 칸이 가리키는 에셋이 WorldLayerAsset이 아님 TypeMismatch(Error
// 로그), 저장 오류(읽기 전용 NewerVersion 등), 할당 실패. 배치가 펼친 객체의 native 편집 데이터는
// 저장되지 않는다(객체마다 Warning — 저장은 막지 않는다).
ROCKS_LEVELASSETSEDITOR_API Result<LevelSaveResult>
SaveLevel(Allocator& allocator, EditorPackageSet& set, const AssetDatabaseLock& lock, World& world,
          ObjectHandle level, AssetId asset, AssetDiagnostic* failure = nullptr) noexcept;

// level을 asset 레벨 패키지의 사본으로 absolutePath(절대 경로)에 쓴다(Docs/Design/RocksStrata/
// 19-EditDocuments.ko.md 19.5절 ST4e5b — 자동 저장의 레벨 사본 모드). SaveLevel과 같은 안전 지점·
// 검증·본문·의존 표를 만들고 EditorPackageSet::WriteCopy로 쓴다(저장 필드는 사본 쓰기 동안만 쓰고
// 되돌린다, 본문과 새로 둔 componentData 행 bulk는 뒤에 뗀다). 그 패키지의 집합
// 정보(세대·dirty·저장 수·지문)는 바뀌지 않는다 — 의존 분류가 열리지 않은 Hard·EditorOnly 대상
// 패키지를 여는 것은 SaveLevel과 같다. 오류(진단은 failure): asset이 열려 있지 않음 NotFound, 그
// 밖은 SaveLevel의 1–5단계 오류와 WriteCopy의 오류.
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
    // 저장한 클래스가 등록되지 않아 값을 읽지 못한 선언 subobject 수다. 객체는 소유 클래스의
    // 기본값으로 있다. 0이 아니면 읽기 전용이다.
    uint32 skippedRecords = 0;
    uint32 droppedEntries = 0;
    uint32 failedActors = 0;
    // 소유 클래스가 더는 선언하지 않아 버린 Component(선언 subobject) 수다(Docs/Design/Prefab/
    // 39-VanishedSubobjects.ko.md 16.46절, 클래스마다 Warning). 읽기 전용 판정에 들지 않는다.
    // 클래스를 되돌리고 저장하지 않은 채 다시 열면 값이 돌아오고, 저장하면 파일에서 사라진다.
    uint32 vanishedSubobjects = 0;
    // 펼치지 못한 배치 기록 원소 수다(LevelAdoption::failedPlacements — Prefab 14.7절). 혼자서는
    // 읽기 전용 판정에 들지 않는다(저장이 원소를 그대로 둔다 — Prefab 16.6a절, Warning 로그).
    uint32 failedPlacements = 0;
    // 되살리지 못해 null로 둔 펼친 노드 참조 행 수다(LevelAdoption::orphanedReferences — Prefab
    // 14.8절). 혼자서는 읽기 전용 판정에 들지 않는다.
    uint32 orphanedReferences = 0;
    // orphanedReferences 가운데 World가 보관해 저장할 때 다시 내는 수다(Prefab 16.45.16절).
    uint32 keptReferences = 0;
    // sync가 묶인 배치 hook이 통째로 실패해 보관을 장담할 수 없는 원소 수다(World::
    // GetUnkeptLevelPlacements — Prefab 16.6a절). 0이 아니면 저장 sync가 거부되므로 읽기 전용이다.
    uint32 unkeptPlacements = 0;
    // 노드에 읽지 못한 componentData 행 수다(07-ComponentData.ko.md 7.3절 열기 3 — 노드 없음·타입
    // 다름·read hook 없음·bulk 읽기 실패·hook 실패, 행마다 Warning). 0이 아니면 읽기 전용이다
    // (DropLevelComponentData로 그 행을 버리면 풀린다).
    uint32 failedComponentData = 0;
    // 편집 열기의 WorldSettings 수리 결과다(Docs/Design/WorldSettings 2.5절 — Changed()면 패키지가
    // dirty, droppedFields가 0이 아니면 읽기 전용).
    LevelWorldSettingsRepair worldSettingsRepair;
    // 저장 형이 지금 필드 형과 달라 건너뛴 필드 수다(클래스 기본값으로 남는다 — Docs/Design/
    // ScriptRuntime/39-EI6f3c.ko.md 32.131절 c2-D4, Sparks 필드 형 바꿈)와, 형식이 등록되지
    // 않아 비운 InstancedStruct·PropertyBag 값 수의 합이다. 0이 아니면 읽기 전용이다.
    uint32 retypedFields = 0;
    // 패키지를 읽기 전용으로 두었는지다: 새 스키마이거나 skippedObjects·skippedRecords·
    // droppedEntries·failedActors·unkeptPlacements·failedComponentData·retypedFields 가운데 하나가
    // 0이 아니거나, 펼치지 못한 배치가 있는데 보관하지 못한 고아 참조도 있다(고아가 그 배치의
    // 노드를 가리켰을 수 있다 — Prefab 16.6a절).
    bool readOnly = false;
    // 읽기 전용의 까닭이 등록되지 않은 타입(skippedObjects·skippedRecords)뿐이라, 뺀 것을 버리기로
    // 하면 저장할 수 있는지다(EditorPackageSet::ClearReadOnly, Docs/Design/BuildTargets 3.15절
    // BD65). 레벨 인스턴스로 열거나 쓰기 보호된 패키지면 거짓이다.
    bool canRemoveSkipped = false;
};

// asset 레벨 패키지를 열어(열려 있지 않으면) world에 편입한다. main이면 주 Level로 편입한다
// (Docs/Design/WorldSettings 2.4·4.3절 — 편집기 맵 열기. 하위 레벨은 거짓). 편집 World면 편입 전에
// WorldSettings를 수리한다(World::RepairLevelWorldSettings — 없음·여럿·0번 아님·클래스 다름):
// 고쳤으면 패키지를 dirty로 두고(다시 저장하라는 것 — 수리 Warning은 World가 낸다), 클래스 교체가
// 옛 값을 버렸으면(droppedFields) 읽기 전용으로 둔다. 다른 World 종류는 수리하지 않는다.
// 오류(진단은 failure): 패키지 열기 오류, LevelAsset이 아님 TypeMismatch, 본문 읽기·해석
// 오류(CorruptPackage·UnsupportedVersion 등), 수리 오류(그때 열지 않는다 — 객체는 GC가 회수한다),
// 편입 오류(같은 Entity ID AlreadyExists, 둘째 주 편입 AlreadyExists 등), 할당 실패.
// skippedTypes가 있으면 등록되지 않아 건너뛴 타입의 번호로 바꾼다(TypeId 정렬, 없으면 빈다 — 실패한
// 열기에서도 바꿀 수 있다). 어느 플러그인의 타입인지는 PluginTypeOwners로 찾는다
// (Docs/Design/BuildTargets 3.15절).
ROCKS_LEVELASSETSEDITOR_API Result<LevelOpenResult>
OpenLevel(Allocator& allocator, EditorPackageSet& set, World& world, AssetId asset,
          AssetDiagnostic* failure = nullptr, bool main = true,
          Array<TypeId>* skippedTypes = nullptr) noexcept;

// OpenLevelInstance 입력이다.
struct LevelInstanceOpen {
    // 레벨 Transform이다(LevelAdoptOptions::levelTransform — 그 Actor들이 이만큼 옮겨진다).
    Transform transform{};
    // 레벨 인스턴스 Guid다. 같은 레벨을 여러 번 열어도 Entity ID가 겹치지 않게 한다. 레벨
    // 인스턴스 Actor의 안쪽이면 LevelInstanceSubsystem::DeriveLevelInstanceGuid(그 Actor의 Entity
    // ID)를 준다.
    Guid instance;
};

// asset 레벨을 편집하지 않고 읽기만 하려고 world에 편입한다(Docs/Design/Prefab/35-Pf9cMeshBatch
// .ko.md 16.43.2절 MB5 — 레벨 안의 레벨 인스턴스를 도구가 펼칠 때). OpenLevel과 다른 점: 주
// Level이 되지 않고, WorldSettings를 수리하지 않으며, 패키지를 읽기 전용이나 dirty로 바꾸지 않는다.
// 내용이 온전하지 않으면 Warning을 남기고 결과의 readOnly·failedPlacements·orphanedReferences로
// 알린다(부르는 쪽이 계속할지 정한다).
//
// 사용 예(같은 집 레벨을 두 자리에):
//   auto first = OpenLevelInstance(allocator, set, world, house, {left, leftGuid}, &failure);
//   auto second = OpenLevelInstance(allocator, set, world, house, {right, rightGuid}, &failure);
//
// 오류(진단은 failure): 빈 instance InvalidArgument(Error 로그), 받을 수 없는 transform
// InvalidArgument(IsAcceptableLevelTransform), WorldSettings가 둘 이상인 레벨
// InvalidArgument(OpenLevel은 고쳐서 열지만 여기서는 고치지 않는다), 그 밖은 OpenLevel과 같다(수리
// 오류 빼고).
ROCKS_LEVELASSETSEDITOR_API Result<LevelOpenResult>
OpenLevelInstance(Allocator& allocator, EditorPackageSet& set, World& world, AssetId asset,
                  const LevelInstanceOpen& instance, AssetDiagnostic* failure) noexcept;

// asset 레벨의 내용을 어느 패키지의 것도 아닌 Level로 연다. 일부만 고쳐 다른 에셋에 저장하려는
// 도구가 쓴다(Docs/Design/LevelPackage 3.2절). OpenLevelInstance처럼 원본 패키지를 바꾸지 않고 주
// Level이 되지 않는다. 다른 점: Entity ID가 저장된 그대로이고, World::GetLevelAsset이 빈 값이라
// SaveLevel이 다른 에셋을 받는다.
//
// 결과의 readOnly가 참이면 빠진 내용이 있다. 저장하면 잃으므로 부르는 쪽이 그만둔다.
//
// 사용 예:
//   auto opened = OpenLevelDetached(allocator, set, world, oldLevel, &failure);
//   if (!opened || opened.Value().readOnly) { ... }
//   ...   // Actor를 갈아 끼우고 World::Settle
//   auto saved = SaveLevel(allocator, set, lock, world, opened.Value().level, newLevel, &failure);
//
// 오류: 같은 Entity ID가 이미 World에 있음 AlreadyExists, 그 밖은 OpenLevelInstance와 같다.
ROCKS_LEVELASSETSEDITOR_API Result<LevelOpenResult>
OpenLevelDetached(Allocator& allocator, EditorPackageSet& set, World& world, AssetId asset,
                  AssetDiagnostic* failure) noexcept;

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

// asset 레벨 패키지의 componentData 행 가운데 열기 대조에 실패하는 행의 키를 out에 키 순으로
// 둔다(07-ComponentData.ko.md 7.3절 열기 5 — 노드 없음·타입 다름·read hook 없음·bulk 읽기 실패·hook
// 실패, 실패마다 Warning). 본문은 정책 없는 임시 Registry에 set의 타입 Registry로 해석한다.
// 건너뛴 노드가 있을 때 등록되지 않은 형의 행·소유 Actor가 없는 행은 대조하지 않고(LP9 — Info)
// 그 수를 unchecked에 둔다: 이 프로세스에 그 형의 모듈이 없으면 편집기에서는 대조에 실패하는 행도
// 여기서는 보이지 않는다. World를 바꾸지 않는다.
//
// 오류(진단은 failure — out은 비고 unchecked는 0): 패키지 열기 오류, LevelAsset이 아님
// TypeMismatch, 행 표 형식·본문 읽기·해석 오류(CorruptPackage), 할당 실패.
//
// 사용 예(level-data-drop --mismatched):
//   Array<EntityRef> keys(allocator);
//   uint32 unchecked = 0;
//   auto found = FindMismatchedLevelComponentData(allocator, set, levelId, keys, unchecked,
//                                                 &failure);
//   if (found && !keys.IsEmpty()) {
//       auto dropped = DropLevelComponentData(allocator, set, lock, levelId, keys.View(),
//                                             &failure);
//   }
ROCKS_LEVELASSETSEDITOR_API Result<void>
FindMismatchedLevelComponentData(Allocator& allocator, EditorPackageSet& set, AssetId asset,
                                 Array<EntityRef>& out, uint32& unchecked,
                                 AssetDiagnostic* failure) noexcept;

// asset 레벨 패키지에서 keys의 componentData 행을 버리고 패키지를 저장한다(07-ComponentData.ko.md
// 7.3절 열기 5 — 형이 바뀐 행의 복구). 버린 행마다 Warning이고 버린 수를 돌려준다. 행은 저장
// 산출물이라 편집 기록을 만들지 않는다. OpenLevel이 대조 실패로 읽기 전용을 건 패키지는 그 집합에서
// 거부되므로, 편집기는 레벨을 World에서 닫고 패키지도 집합에서 닫은 뒤(EditorPackageSet::Close —
// 디스크에서 다시 연다) 부르고 레벨을 다시 연다.
//
// 오류(진단은 failure — 아무것도 바꾸지 않는다): 빈 keys·같은 키 둘 InvalidArgument, 패키지 열기
// 오류, 읽기 전용 NewerVersion / Unsupported, LevelAsset이 아님 TypeMismatch, 없는 키
// NotFound(Error 로그), 할당 실패. 저장 오류는 그 오류이고 메모리 행을 버리기 전으로 되돌리며
// dirty도 되돌린다(Warning — 되돌리지 못하면 Error 로그, 그 레벨을 다시 열어야 한다).
ROCKS_LEVELASSETSEDITOR_API Result<uint32>
DropLevelComponentData(Allocator& allocator, EditorPackageSet& set, const AssetDatabaseLock& lock,
                       AssetId asset, Span<const EntityRef> keys,
                       AssetDiagnostic* failure) noexcept;

} // namespace rocks
