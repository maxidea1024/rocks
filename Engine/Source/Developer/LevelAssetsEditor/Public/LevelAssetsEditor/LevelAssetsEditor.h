#pragma once

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/LogicalPath.h>
#include <AssetRuntime/AssetTypeHooks.h>
#include <LevelAssets/LevelBody.h>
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

// LevelAsset의 hook을 table에 등록한다: 값 본문 대표 에셋 표지(경로 있는 Soft 참조 거부 — 4.3절)와
// 태그(Level.Objects = objectCount, Level.Actors = actorCount, bodyTypes 행마다 Level.BodyType).
// 반환 handle을 모듈 수명 동안 쥔다. 오류: table.Register의 오류(이미 등록 AlreadyExists 등).
//
// 사용 예:
//   auto hooks = RegisterLevelAssetHooks(table);
//   if (!hooks) { return Result<void>::Failure(hooks.Error()); }
ROCKS_LEVELASSETSEDITOR_API Result<AssetTypeHookRegistration>
RegisterLevelAssetHooks(AssetTypeHookTable& table) noexcept;

// 레벨 본문의 의존 분류 규칙이다(2.4절 표 — Docs/Design/Prefab 11.2절 WorldBodyEditor): 다른
// 레벨(대표 타입 LevelAsset)은 Hard 대신 Soft로 둔다(EditorOnly 쓰임만이면 None). 자기 에셋 규칙은
// 쓰지 않는다. 반환 값의 목록은 프로그램 수명 동안 산다.
ROCKS_LEVELASSETSEDITOR_API WorldBodyReferenceRules LevelReferenceRules() noexcept;

// set에 path의 새 레벨(LevelAsset)을 만든다(asset-new·편집기 "새 레벨" — 3.2절): 빈 Level 하나의
// 본문을 정책 없는 임시 Registry에서 인코딩해 StageBulk·WriteSaveFields로 대표 에셋에 둔다(노드
// 1개, Actor 0개). types는 set이 쓰는 TypeRegistry(World·LevelAssets 타입 등록)다. 파일은 첫 Save가
// 만든다. 반환은 Package handle이다.
//
// 오류(failure 진단): EditorPackageSet::Create의 오류, 본문 인코딩 오류,
// StageBulk·WriteSaveFields의 오류, 할당 실패.
ROCKS_LEVELASSETSEDITOR_API Result<ObjectHandle>
NewLevelAsset(Allocator& allocator, EditorPackageSet& set, TypeRegistry& types,
              const LogicalPath& path, AssetId id = {},
              AssetDiagnostic* failure = nullptr) noexcept;

} // namespace rocks
