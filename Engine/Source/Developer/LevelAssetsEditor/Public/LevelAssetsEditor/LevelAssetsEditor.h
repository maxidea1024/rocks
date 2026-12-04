#pragma once

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/LogicalPath.h>
#include <AssetRuntime/AssetTypeHooks.h>
#include <LevelAssets/LevelBody.h>

// 레벨 패키지 편집기 도구다(Docs/Design/LevelPackage/02-PackageFormat.ko.md 2.4절,
// 03-SaveLoad.ko.md 3.2절): LevelAsset의 타입 hook, 본문 Soft 쓰임의 의존 분류, 새 레벨 팩토리.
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

// 본문 Soft 값 하나가 들어갈 의존 목록이다(2.4절 표).
enum class LevelReferenceKind : uint8 {
    // assetReferences — 레벨과 함께 읽는다(import → Hard).
    Hard,
    // editorAssetReferences — EditorOnly 쓰임만(EditorOnly 의존).
    EditorOnly,
    // softReferences — 다른 레벨·LazyLoad(Soft 의존).
    Soft,
    // 어느 목록에도 넣지 않는다(대상 없음, 또는 EditorOnly 쓰임만 있는 다른 레벨 값).
    None
};

// 분류 중 찾은 문제다(저장은 경고로 알리고 값은 그대로 둔다 — 2.4절).
enum class LevelReferenceIssue : uint8 {
    None,
    // 대상 에셋이 색인에 없다.
    Missing
};

// 분류 한 행이다(입력 softUses와 같은 순서).
struct LevelReferenceRow {
    explicit LevelReferenceRow(Allocator& allocator) noexcept : value(allocator) {
    }

    SoftObjectRef<> value;
    LevelReferenceKind kind = LevelReferenceKind::None;
    LevelReferenceIssue issue = LevelReferenceIssue::None;
    bool required = false;
};

// uses(EncodeLevelBody의 softUses)를 2.4절 표 순서로 분류한다: 대상의 대표 타입이 값 본문 대표
// 에셋(레벨 — hooks 표지)이면 EditorOnly가 아닌 쓰임이 있을 때만 Soft(레벨끼리 Hard로 묶지 않는다),
// 아니면 plain 쓰임이 있으면 Hard, lazy 쓰임만 있으면 Soft, EditorOnly 쓰임만 있으면 EditorOnly다.
// 색인에 없는 대상은 None·Missing이다(경고 — 다만 Required 쓰임이면 MissingDependency 오류).
// 오류(failure 진단): Required 쓰임의 대상 없음 MissingDependency / NotFound(related = 대상), 색인·
// hook 조회 오류, 할당 실패.
ROCKS_LEVELASSETSEDITOR_API Result<void>
ClassifyLevelReferences(Allocator& allocator, const AssetIndex& index,
                        const AssetTypeHookTable& hooks, Span<const LevelBodySoftUse> uses,
                        Array<LevelReferenceRow>& out, AssetDiagnostic* failure = nullptr) noexcept;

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
