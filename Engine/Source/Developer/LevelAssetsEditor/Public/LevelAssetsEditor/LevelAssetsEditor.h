#pragma once

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/LogicalPath.h>
#include <AssetRuntime/AssetTypeHooks.h>
#include <LevelAssets/LevelBody.h>
#include <Object/InstancedStruct.h>
#include <Object/SoftObjectRef.h>
#include <World/EntityRemap.h>
#include <WorldBodyEditor/WorldBodyReferences.h>

// 레벨 패키지 편집기 도구다(Docs/Design/LevelPackage/02-PackageFormat.ko.md 2.4절,
// 03-SaveLoad.ko.md 3.2절): LevelAsset의 타입 hook, 본문 Soft 쓰임의 의존 분류 규칙(분류 자체는
// WorldBodyEditor), 새 레벨 팩토리.
// 편집기 저장·열기는 World 저장 검증(6.4절)이 생기면 여기에 더한다.
//
// 스레드: 편집기 패키지 집합의 소유 스레드 전용이다.
namespace rocks {

// AssetIndex 태그 키다(2.1절 — 레벨 브라우저·검색용, 정체성 아님).
inline constexpr StringView LevelObjectsTagKey = "Level.Objects";
inline constexpr StringView LevelActorsTagKey = "Level.Actors";
// 본문 타입 태그 키다(bodyTypes 행마다 하나, 값 = 타입 Guid 표준 문자열 — 4.1절 cookKey 입력,
// 쿠커 키가 패키지를 열지 않고 본문 타입을 안다).
inline constexpr StringView LevelBodyTypeTagKey = "Level.BodyType";
// 레벨 조명 자료 태그 키다(값 = LevelAsset.lightingData 대상 AssetId 표준 문자열, 비면 태그 없음 —
// Docs/Design/Ignis 14.6.9절 IG1c2). 레벨 쿠킹 처리기가 그 Soft 간선을 Follow로 판정한다(조명
// 자료를 레벨과 늘 함께 쿠킹 — UE ULevel::MapBuildData).
inline constexpr StringView LevelLightingDataTagKey = "LightBake.LevelData";
// 레벨 HLOD 자료 태그 키다(값 = LevelAsset.hlodData 대상 AssetId 표준 문자열, 비면 태그 없음 —
// Docs/Design/Hlod 2.4절). 닫힌 레벨의 자료를 패키지를 열지 않고 안다.
inline constexpr StringView LevelHlodDataTagKey = "Hlod.LevelData";

// HLOD 자료가 가리키는 HLOD 레벨의 태그 키다(값 = LevelHlodData.hlodLevel 대상 AssetId 표준 문자열,
// 비면 태그 없음 — Docs/Design/Hlod 5.5절). 쿠킹이 자료를 열지 않고 그 레벨로 이어 간다.
inline constexpr StringView HlodLevelTagKey = "Hlod.HlodLevel";
// 스트리밍 레벨 태그 키다(값 "1", 스트리밍을 켜지 않은 레벨에는 없다 — Docs/Design/WorldStreaming
// 3.8절 7). 레벨 쿠킹 키가 패키지를 열지 않고 레벨 인스턴스를 굽는지 안다.
inline constexpr StringView LevelStreamingTagKey = "Level.Streaming";
// 굽는 레벨 인스턴스의 레벨 태그 키다(LevelAsset::embeddedLevels의 레벨마다 하나 — 같은 레벨을 여러
// 번 놓아도 하나, 값 = AssetId 표준 문자열). 레벨 쿠킹 처리기가 그 Soft 간선을 Follow로 판정하고 그
// 레벨을 쿠킹 키에 넣는다.
inline constexpr StringView LevelEmbeddedLevelTagKey = "Level.EmbeddedLevel";
// 실행 때 따로 읽는 레벨 인스턴스의 레벨 태그 키다(LevelAsset::standaloneLevels의 레벨마다 하나 —
// Docs/Design/WorldStreaming 3.10절, 값 = AssetId 표준 문자열). 그 Soft 간선도 Follow이고,
// 스트리밍 레벨의 쿠킹 키는 그 레벨의 저장을 본다(행 상자가 거기서 온다).
inline constexpr StringView LevelStandaloneLevelTagKey = "Level.StandaloneLevel";

// LevelAsset의 hook을 table에 등록한다: 값 본문 대표 에셋 표지(경로 있는 Soft 참조 거부 — 4.3절)와
// 태그(Level.Objects = objectCount, Level.Actors = actorCount, bodyTypes 행마다 Level.BodyType,
// lightingData가 비지 않으면 LightBake.LevelData, hlodData가 비지 않으면 Hlod.LevelData, 스트리밍
// 레벨이면 Level.Streaming, embeddedLevels의 레벨마다 Level.EmbeddedLevel, standaloneLevels의
// 레벨마다 Level.StandaloneLevel). 반환 handle을 모듈 수명 동안 쥔다. 오류: table.Register의
// 오류(이미 등록 AlreadyExists 등).
//
// 사용 예:
//   auto hooks = RegisterLevelAssetHooks(table);
//   if (!hooks) { return Result<void>::Failure(hooks.Error()); }
ROCKS_LEVELASSETSEDITOR_API Result<AssetTypeHookRegistration>
RegisterLevelAssetHooks(AssetTypeHookTable& table) noexcept;

// 레벨 복제가 배치 원소 타입의 다시 매기기 hook을 찾는 타입별 확장 종류다(AssetTypeHooks::
// extensionKind — Docs/Design/Prefab/11-Pf5Placement.ko.md 14.9절). 확장 값은
// const EntityRemapPlacementHook*다.
inline constexpr Guid LevelPlacementRemapExtension{0x4c504c52454d4150ull, 0x5046356701ull};

// 배치 원소 타입 elementType의 다시 매기기 hook을 table에 등록한다(14.9절 — 레벨 복제 hook
// DuplicateLevel이 Level 본문의 그 타입 원소마다 쓴다. 등록이 없는 타입의 원소가 든 레벨은 복제가
// NotFound다). hook은 등록보다 오래 산다(상수로 둔다). 원소 타입 모듈의 편집기 쪽이 부른다
// (PrefabEditor RegisterPrefabPlacementRemap).
//
// 사용 예:
//   auto remap = RegisterLevelPlacementRemap(table, GeneratedType<PrefabPlacement>::Id(), hook);
//
// 오류: 0 elementType·hook 칸 null InvalidArgument, AssetTypeHookTable::Register의 오류(같은 타입
// 두 번 AlreadyExists 등).
ROCKS_LEVELASSETSEDITOR_API Result<AssetTypeHookRegistration>
RegisterLevelPlacementRemap(AssetTypeHookTable& table, TypeId elementType,
                            const EntityRemapPlacementHook& hook) noexcept;

// 배치 원소의 스키마 밖 Soft 값 수집 hook이다(LevelPlacementSoftValuesExtension의 확장 값 — Docs/
// Design/Prefab/28-Pf7gOverrideMigration.ko.md 16.36.3절 N3). 원소의 스키마 안 Soft 필드는 본문
// 인코딩이 이미 세므로 payload byte 안처럼 인코딩이 보지 못하는 값만 낸다.
struct LevelPlacementSoftValuesHook {
    // element(등록한 타입의 원소)의 Soft 쓰임을 uses에 합친다. uses는 앞 원소의 쓰임을 담고 있고,
    // 들어올 때와 나갈 때 모두 (asset, 경로) byte 순 정렬·같은 값 하나다(WorldBody
    // MergeWorldBodySoftUses를 쓰면 지켜진다). 게임에서 읽는 값은 plain, EditorOnly 필드에만 있는
    // 값은 editorOnly다. types는 payload의 타입을 찾는 표다. 오류: payload 손상 CorruptData, 할당
    // 실패 등(그대로 저장·쿠킹의 오류가 된다).
    Result<void> (*collect)(Allocator& allocator, TypeRegistry& types,
                            const InstancedStruct<>& element,
                            Array<WorldBodySoftUse>& uses) noexcept = nullptr;
};

// 레벨 저장·쿠킹이 배치 원소 타입의 Soft 값 수집 hook을 찾는 타입별 확장 종류다(AssetTypeHooks::
// extensionKind). 확장 값은 const LevelPlacementSoftValuesHook*다.
inline constexpr Guid LevelPlacementSoftValuesExtension{0x4c504c534f465456ull, 0x5046376702ull};

// 배치 원소 타입 elementType의 Soft 값 수집 hook을 table에 등록한다(N3 — 원소 타입 모듈의 편집기
// 쪽이 부른다, PrefabEditor RegisterPrefabPlacementSoftValues). hook은 등록보다 오래 산다(상수로
// 둔다).
//
// 사용 예:
//   auto soft = RegisterLevelPlacementSoftValues(table, GeneratedType<PrefabPlacement>::Id(),
//   hook);
//
// 오류: 0 elementType·collect null InvalidArgument, AssetTypeHookTable::Register의 오류(같은 타입
// 두 번 AlreadyExists 등).
ROCKS_LEVELASSETSEDITOR_API Result<AssetTypeHookRegistration>
RegisterLevelPlacementSoftValues(AssetTypeHookTable& table, TypeId elementType,
                                 const LevelPlacementSoftValuesHook& hook) noexcept;

// placements(Level 배치 기록)의 원소마다 그 타입의 Soft 값 수집 hook(table의
// LevelPlacementSoftValuesExtension)을 불러 쓰임을 uses에 합친다(uses는 빈 배열이거나
// WorldBodyEncodeResult::softUses처럼 정렬·같은 값 하나여야 하고 결과도 그렇다). 원소가 있는데
// hook이 없는 타입(table null 포함)은 타입마다 Warning(원소 수)을 남기고 건너뛴다. 빈 원소는
// 건너뛴다(배치 sync가 버린다). 레벨 저장(N4)과 쿠킹(N6)이 부른다.
//
// 사용 예:
//   auto done = CollectLevelPlacementSoftValues(allocator, types, set.Hooks(), level.Placements(),
//                                               encoded.softUses);
//
// 오류: hook의 오류(Error 로그), 할당 실패. 실패하면 uses에 일부가 더해졌을 수 있다.
ROCKS_LEVELASSETSEDITOR_API Result<void> CollectLevelPlacementSoftValues(
    Allocator& allocator, TypeRegistry& types, const AssetTypeHookTable* table,
    Span<const InstancedStruct<>> placements, Array<WorldBodySoftUse>& uses) noexcept;

// 배치 원소가 더하는 노드 타입 수집 hook이다(LevelPlacementTypesExtension의 확장 값 — Docs/Design/
// Prefab/29-Pf8Cook.ko.md 16.37.3절 B5). 레벨 저장이 LevelAsset::placementTypes에 모으고 색인 태그
// Level.BodyType이 내므로, 레벨 쿠킹 키가 그 타입 기본값이 바뀔 때 바뀐다(배치 쿠커 검사가 그
// 타입 스키마에 기댄다).
struct LevelPlacementTypesHook {
    // element(등록한 타입의 원소)가 펼칠 때 더하는 노드 타입을 out 끝에 더한다. 순서·중복은
    // 자유다. 오류: 원소 타입 불일치 TypeMismatch, 할당 실패 등(그대로 저장의 오류가 된다).
    Result<void> (*collect)(const InstancedStruct<>& element,
                            Array<TypeId>& out) noexcept = nullptr;
    // element의 값이 고른 클래스일 수 있는 Guid를 out 끝에 더한다(CollectLevelPlacementClassUses가
    // 등록한 클래스만 남긴다 — 클래스가 아닌 Guid가 섞여도 된다). null이면 고른 클래스가 없다.
    Result<void> (*collectClassUses)(Allocator& allocator, const InstancedStruct<>& element,
                                     Array<Guid>& out) noexcept = nullptr;
    // element가 펼치는 에셋(prefab과 더한 중첩 prefab)을 out 끝에 더한다. 그 에셋이 만드는 클래스는
    // 위의 둘에 없다. 쿠킹하지 않는 Tryout이 그 클래스를 따로 모은다. null이면 펼치는 에셋이 없다.
    Result<void> (*collectSources)(const InstancedStruct<>& element,
                                   Array<AssetId>& out) noexcept = nullptr;
};

// 레벨 저장이 배치 원소 타입의 노드 타입 수집 hook을 찾는 타입별 확장 종류다(AssetTypeHooks::
// extensionKind). 확장 값은 const LevelPlacementTypesHook*다.
inline constexpr Guid LevelPlacementTypesExtension{0x4c504c5459504553ull, 0x5046386202ull};

// 배치 원소 타입 elementType의 노드 타입 수집 hook을 table에 등록한다(B5 — 원소 타입 모듈의 편집기
// 쪽이 부른다, PrefabEditor RegisterPrefabPlacementTypes). hook은 등록보다 오래 산다(상수로 둔다).
//
// 사용 예:
//   auto types = RegisterLevelPlacementTypes(table, GeneratedType<PrefabPlacement>::Id(), hook);
//
// 오류: 0 elementType·collect null InvalidArgument, AssetTypeHookTable::Register의 오류(같은 타입
// 두 번 AlreadyExists 등).
ROCKS_LEVELASSETSEDITOR_API Result<AssetTypeHookRegistration>
RegisterLevelPlacementTypes(AssetTypeHookTable& table, TypeId elementType,
                            const LevelPlacementTypesHook& hook) noexcept;

// placements(Level 배치 기록)의 원소마다 그 타입의 노드 타입 수집 hook(table의
// LevelPlacementTypesExtension)을 불러 out을 TypeId 순·중복 없이 채운다(out은 들어올 때 비운다).
// 원소가 있는데 hook이 없는 타입(table null 포함)은 타입마다 Warning(원소 수)을 남기고 건너뛴다.
// 빈 원소는 건너뛴다. 레벨 저장이 부른다.
//
// 사용 예:
//   Array<TypeId> types(allocator);
//   auto done = CollectLevelPlacementTypes(allocator, set.Hooks(), level.Placements(), types);
//
// 오류: hook의 오류(Error 로그), 할당 실패.
ROCKS_LEVELASSETSEDITOR_API Result<void>
CollectLevelPlacementTypes(Allocator& allocator, const AssetTypeHookTable* table,
                           Span<const InstancedStruct<>> placements, Array<TypeId>& out) noexcept;

// placements의 원소마다 hook의 collectClassUses를 불러, 원소 값이 고른 클래스 가운데 types에
// 클래스로 등록한 것을 out 끝에 더하고 out 전체를 TypeId 순·중복 없이 맞춘다(out은 들어올 때 비우지
// 않는다 — CollectLevelPlacementTypes의 결과에 잇는다). 값이 고른 클래스는 실행 중에 만들 수
// 있으므로 레벨이 그 스크립트 에셋을 함께 상주시킨다(Docs/Design/SparksRelease.ko.md 4.1.1절).
// hook이 없는 타입은 건너뛴다(경고는 CollectLevelPlacementTypes가 남긴다).
//
// 사용 예:
//   auto done = CollectLevelPlacementClassUses(allocator, set.Hooks(), objects.Types(),
//                                              level.Placements(), out.placementTypes);
//
// 오류: hook의 오류(Error 로그), 할당 실패.
ROCKS_LEVELASSETSEDITOR_API Result<void>
CollectLevelPlacementClassUses(Allocator& allocator, const AssetTypeHookTable* table,
                               TypeRegistry& types, Span<const InstancedStruct<>> placements,
                               Array<TypeId>& out) noexcept;

// placements의 원소마다 hook의 collectSources를 불러 펼치는 에셋을 out에 합친다(out은 들어올 때
// 비우지 않고, 나갈 때 id 순·중복 없음이다). hook이 없는 타입은 건너뛴다(경고는
// CollectLevelPlacementTypes가 남긴다). 오류: hook의 오류(Error 로그), 할당 실패.
ROCKS_LEVELASSETSEDITOR_API Result<void>
CollectLevelPlacementSources(const AssetTypeHookTable* table,
                             Span<const InstancedStruct<>> placements,
                             Array<AssetId>& out) noexcept;

// types를 TypeId 순·중복 없이 맞춘다.
ROCKS_LEVELASSETSEDITOR_API void SortLevelTypes(Array<TypeId>& types) noexcept;

// 배치 원소 payload 안 SoftEntityId 값 하나다(Docs/Design/Prefab/31-GroupDuplicate.ko.md 16.39.2절
// PA1f3c4 — LevelPackage 4.4절 entityLevels). payload 값은 원소가 펼친 노드를 가리키면 펼치기가
// placed 꼴로 바꾸고, 아니면 그대로 World Entity다(prefab 펼치기의 RemapEntities).
struct LevelPlacementEntityValue {
    // payload에 담긴 값이다(빈 Guid가 아니다).
    Guid value;
    // value가 원소가 펼친 노드일 때의 World 값이다(prefab 배치는 PrefabInstanceEntity(instanceGuid,
    // entityFrame, value)). 펼침이 없는 원소 타입은 value와 같다.
    Guid placed;
};

// 배치 원소의 payload Entity 값 수집 hook이다(LevelPlacementEntityValuesExtension의 확장 값).
// 원소의 스키마 안 SoftEntityId 필드는 본문 인코딩이 이미 세므로 payload byte 안처럼 인코딩이 보지
// 못하는 값만 낸다.
struct LevelPlacementEntityValuesHook {
    // element(등록한 타입의 원소)의 Entity 값을 out(빈 배열로 들어온다)에 담는다. 빈 Guid 값은 내지
    // 않는다. 순서·중복은 자유다. 오류: 원소 타입 불일치 TypeMismatch, payload 손상 CorruptData,
    // 할당 실패 등(그대로 저장·쿠킹의 오류가 된다).
    Result<void> (*collect)(Allocator& allocator, const InstancedStruct<>& element,
                            Array<LevelPlacementEntityValue>& out) noexcept = nullptr;
};

// 레벨 저장·쿠킹이 배치 원소 타입의 Entity 값 수집 hook을 찾는 타입별 확장 종류다(AssetTypeHooks::
// extensionKind). 확장 값은 const LevelPlacementEntityValuesHook*다.
inline constexpr Guid LevelPlacementEntityValuesExtension{0x4c504c454e544954ull, 0x5041316334ull};

// 배치 원소 타입 elementType의 Entity 값 수집 hook을 table에 등록한다(원소 타입 모듈의 편집기 쪽이
// 부른다, PrefabEditor RegisterPrefabPlacementEntityValues). hook은 등록보다 오래 산다(상수로
// 둔다).
//
// 사용 예:
//   auto entities = RegisterLevelPlacementEntityValues(table, GeneratedType<PrefabPlacement>::Id(),
//                                                      hook);
//
// 오류: 0 elementType·collect null InvalidArgument, AssetTypeHookTable::Register의 오류(같은 타입
// 두 번 AlreadyExists 등).
ROCKS_LEVELASSETSEDITOR_API Result<AssetTypeHookRegistration>
RegisterLevelPlacementEntityValues(AssetTypeHookTable& table, TypeId elementType,
                                   const LevelPlacementEntityValuesHook& hook) noexcept;

// placements(Level 배치 기록)의 원소마다 그 타입의 Entity 값 수집 hook(table의
// LevelPlacementEntityValuesExtension)을 불러 값을 out 끝에 더한다(순서·중복 자유). 원소가 있는데
// hook이 없는 타입(table null 포함)은 타입마다 Warning(원소 수)을 남기고 건너뛴다(그 payload 값은
// entityLevels 행을 얻지 못한다). 빈 원소는 건너뛴다. 레벨 저장과 쿠킹이 부른다.
//
// 사용 예:
//   Array<LevelPlacementEntityValue> values(allocator);
//   auto done = CollectLevelPlacementEntityValues(allocator, set.Hooks(), level.Placements(),
//                                                 values);
//
// 오류: hook의 오류(Error 로그), 할당 실패. 실패하면 out에 일부가 더해졌을 수 있다.
ROCKS_LEVELASSETSEDITOR_API Result<void>
CollectLevelPlacementEntityValues(Allocator& allocator, const AssetTypeHookTable* table,
                                  Span<const InstancedStruct<>> placements,
                                  Array<LevelPlacementEntityValue>& out) noexcept;

// 레벨 본문의 의존 분류 규칙이다(2.4절 표 — Docs/Design/Prefab 11.2절 WorldBodyEditor): 다른
// 레벨(대표 타입 LevelAsset)은 Hard 대신 Soft로 둔다(EditorOnly 쓰임만이면 None). self는 저장·
// 쿠킹하는 레벨 자신의 에셋이고, 그 대상을 가리키는 값은 의존을 남기지 않는다(2.4절 자기 에셋 —
// 예: 자기를 다시 여는 Level 인스턴스 Actor). 비면 자기 에셋 규칙을 쓰지 않는다. 반환 값의 대표
// 타입 목록은 프로그램 수명 동안 산다.
//
// 사용 예(쿠킹 재분류):
//   ClassifyWorldBodyReferences(allocator, index, softUses, LevelReferenceRules(levelAsset), rows,
//                               &diagnostic);
ROCKS_LEVELASSETSEDITOR_API WorldBodyReferenceRules LevelReferenceRules(AssetId self) noexcept;

// set에 path의 새 레벨(LevelAsset)을 만든다(asset-new·편집기 "새 레벨" — 3.2절): Level 하나와 그
// actors 0번의 WorldSettings(Docs/Design/WorldSettings 4.1절 — 클래스는 worldSettingsType, 비면
// WorldSettings. 기본값 그대로)의 본문을 정책 없는 임시 Registry에서 인코딩해 StageBulk·
// WriteSaveFields로 대표 에셋에 둔다(Actor 1개). types는 set이 쓰는 TypeRegistry(World·
// LevelAssets 타입 등록 — worldSettingsType도 여기 등록돼 있어야 한다)다. 파일은 첫 Save가 만든다.
// 반환은 Package handle이다.
//
// 오류(failure 진단): worldSettingsType이 Level에 둘 수 있는 WorldSettings 클래스가 아님
// InvalidArgument(World::IsWorldSettingsClass), EditorPackageSet::Create의 오류, 본문 인코딩 오류,
// StageBulk·WriteSaveFields의 오류, 할당 실패.
//
// 사용 예:
//   auto made = NewLevelAsset(allocator, set, types, path.Value(), AssetId{}, &diagnostic,
//                             projectWorldSettings);   // 프로젝트 설정 클래스
ROCKS_LEVELASSETSEDITOR_API Result<ObjectHandle>
NewLevelAsset(Allocator& allocator, EditorPackageSet& set, TypeRegistry& types,
              const LogicalPath& path, AssetId id = {}, AssetDiagnostic* failure = nullptr,
              TypeId worldSettingsType = {}) noexcept;

// set에 이미 만든(저장하지 않은) 레벨 패키지 id의 대표 에셋(LevelAsset)에 새 레벨 본문을 둔다 —
// NewLevelAsset에서 Create 뒤의 채우기 부분이다(Docs/Design/MaterialEditor 5.8절 끝 — 일반 에셋
// 만들기 EditorAssetSession::CreateAsset의 init이 쓴다). 본문·worldSettingsType 규칙은
// NewLevelAsset과 같다.
//
// 오류(failure 진단): worldSettingsType이 WorldSettings 클래스가 아님 InvalidArgument, 본문 인코딩
// 오류, StageBulk·WriteSaveFields의 오류(열리지 않은 id NotFound, 대표 에셋이 LevelAsset이 아님 그
// 해석 오류), 할당 실패. 실패해도 패키지는 열린 채다(닫기는 부르는 쪽 몫).
//
// 사용 예:
//   auto made = set.Create(path, GeneratedType<LevelAsset>::Id());
//   ... id = 대표 에셋 id ...
//   auto filled = FillNewLevelAsset(allocator, set, types, id);
//   if (!filled) {
//       (void)set.Close(id);   // 저장 전 새 패키지 — 파일이 없다
//   }
ROCKS_LEVELASSETSEDITOR_API Result<void>
FillNewLevelAsset(Allocator& allocator, EditorPackageSet& set, TypeRegistry& types, AssetId id,
                  AssetDiagnostic* failure = nullptr, TypeId worldSettingsType = {}) noexcept;

} // namespace rocks
