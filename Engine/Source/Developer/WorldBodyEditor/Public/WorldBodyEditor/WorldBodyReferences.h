#pragma once

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Object/ObjectRefArray.h>
#include <WorldBody/WorldBody.h>

// 본문(레벨·프리팹) 편집기 공통부다(Docs/Design/Prefab/08-Pf2ArchetypeData.ko.md 11.2절): 본문 Soft
// 쓰임의 의존 분류, 편집기 패키지 집합에서 Hard·EditorOnly 대상 열기, 저장 칸 쓰기 콜백의 참조 배열
// 바꾸기(옛 값 보관·실패 시 되돌리기).
//
// 스레드: 편집기 패키지 집합(또는 쿠커 색인)의 소유 스레드 전용이다.
namespace rocks {

// 본문 Soft 값 하나가 들어갈 의존 목록이다(LevelPackage 2.4절 표).
enum class WorldBodyReferenceKind : uint8 {
    // assetReferences — 본문과 함께 읽는다(import → Hard).
    Hard,
    // editorAssetReferences — EditorOnly 쓰임만(EditorOnly 의존).
    EditorOnly,
    // softReferences — Soft로 둘 대표 타입(다른 레벨)·LazyLoad, 색인에 없는 대상(Soft 의존).
    Soft,
    // 어느 목록에도 넣지 않는다(자기 에셋, EditorOnly 쓰임만 있는 Soft 대표 타입 값과 없는 대상).
    None
};

// 분류 중 찾은 문제다(저장은 경고로 알리고 값은 그대로 둔다).
enum class WorldBodyReferenceIssue : uint8 {
    None,
    // 대상 에셋이 색인에 없다.
    Missing
};

// 분류 한 행이다(입력 쓰임과 같은 순서).
struct WorldBodyReferenceRow {
    explicit WorldBodyReferenceRow(Allocator& allocator) noexcept : value(allocator) {
    }

    SoftObjectRef<> value;
    WorldBodyReferenceKind kind = WorldBodyReferenceKind::None;
    WorldBodyReferenceIssue issue = WorldBodyReferenceIssue::None;
    bool required = false;
};

// 본문 종류마다 다른 분류 규칙이다.
struct WorldBodyReferenceRules {
    // 대상 대표 타입이 이 목록에 있으면 Hard 대신 Soft로 둔다(레벨 = LevelAsset — 레벨끼리 함께
    // 읽지 않는다. 프리팹은 비운다 — 프리팹이 쓰는 다른 프리팹은 spawn 대상이라 함께 읽힌다).
    Span<const TypeId> softRepresentatives;
    // 대상 대표 타입이 이 목록에 있고 EditorOnly 쓰임만 있으면 EditorOnly 대신 None이다(프리팹 =
    // LevelAsset — 편집기가 EditorOnly 의존을 함께 열므로, 레벨 메시 묶음의 원본 레벨이 딸려
    // 열리지 않게 한다. 다른 쓰임이 있으면 위 규칙 그대로다).
    Span<const TypeId> editorOnlyIgnored;
    // null이 아니면 이 에셋을 가리키는 값은 None이다(자기 대상은 import하지 않는다 — 프리팹).
    AssetId self{};
};

// uses(EncodeWorldBody의 softUses)를 분류한다: 대상이 rules.self면 None, 대상 대표 타입이
// softRepresentatives에 있으면 EditorOnly가 아닌 쓰임이 있을 때만 Soft(아니면 None), 그 밖에는
// plain 쓰임이 있으면 Hard, lazy 쓰임만 있으면 Soft, EditorOnly 쓰임만 있으면 EditorOnly다(대표
// 타입이 editorOnlyIgnored에 있으면 None). 색인에 없는 대상은 Missing이고 EditorOnly가
// 아닌 쓰임이 있으면 Soft, 아니면 None이다(경고 — 다만 Required 쓰임이면 오류). 쿠커는 Missing을
// 먼저 거른다.
//
// 사용 예(쿠커 — 색인만 본다):
//   Array<WorldBodyReferenceRow> rows(allocator);
//   auto done = ClassifyWorldBodyReferences(allocator, index, softUses, rules, rows, &failure);
//
// 오류(failure 진단 — 덮어쓴다): Required 쓰임의 대상 없음 MissingDependency / NotFound(related =
// 대상), 색인 조회 오류, 할당 실패.
ROCKS_WORLDBODYEDITOR_API Result<void>
ClassifyWorldBodyReferences(Allocator& allocator, const AssetIndex& index,
                            Span<const WorldBodySoftUse> uses, const WorldBodyReferenceRules& rules,
                            Array<WorldBodyReferenceRow>& out,
                            AssetDiagnostic* failure = nullptr) noexcept;

// ClassifyWorldBodyDependencies의 결과다(저장 칸 쓰기의 입력).
struct WorldBodyDependencies {
    explicit WorldBodyDependencies(Allocator& allocator) noexcept
        : hard(allocator), editorOnly(allocator), soft(allocator) {
    }

    // Hard·EditorOnly 대상 객체다(편집기 패키지 집합에서 연 패키지의 대표 에셋 또는 경로의 객체 —
    // 쓰임 순서).
    Array<ObjectHandle> hard;
    Array<ObjectHandle> editorOnly;
    // Soft 값이다(쓰임 순서).
    Array<SoftObjectRef<>> soft;
    // 함께 읽지 못하는 대상 수다: 색인에 없거나 에셋 안의 객체가 없다(대상마다 Warning 로그).
    uint32 missing = 0;
};

// 편집기 저장의 의존 단계다(LevelPackage 3.2절 저장 5단계): set의 색인으로
// ClassifyWorldBodyReferences를 하고, Hard·EditorOnly 대상 패키지를 연다(열려 있지 않으면 읽는다 —
// import). asset은 로그·진단의 저장 대상이다.
//
// 사용 예(편집기 저장 5단계):
//   WorldBodyDependencies dependencies(allocator);
//   auto done = ClassifyWorldBodyDependencies(allocator, set, asset, encoded.softUses.View(),
//                                             LevelReferenceRules(asset), dependencies, failure);
//   if (!done) { return done; }   // 뒤 칸 쓰기가 dependencies.hard·editorOnly·soft를 쓴다
//
// 오류(failure 진단 — 분류 오류는 ClassifyWorldBodyReferences처럼 덮어쓰고, 이 함수 자신의 오류는
// 진단 코드가 비어 있을 때만 쓴다): set에 색인 없음 InvalidArgument, 분류 오류, 대상 패키지 열기
// 오류(set.Open 진단), Required 쓰임의 대상 경로에 객체 없음 MissingDependency(related = 대상),
// 할당 실패.
ROCKS_WORLDBODYEDITOR_API Result<void>
ClassifyWorldBodyDependencies(Allocator& allocator, EditorPackageSet& set, AssetId asset,
                              Span<const WorldBodySoftUse> uses,
                              const WorldBodyReferenceRules& rules, WorldBodyDependencies& out,
                              AssetDiagnostic* failure = nullptr) noexcept;

// owner의 참조 배열 array를 targets로 바꾼다(저장 칸 쓰기 콜백 안 — ReadOnly 칸은 경로 쓰기로 쓸 수
// 없다). 옛 원소를 previous에 먼저 받아 두고(할당 실패면 아무것도 바꾸지 않는다) 비운 뒤 더한다.
// 도중에 실패하면 옛 원소로 되돌리고(되돌리기도 실패하면 Error 로그 — 패키지를 다시 열어야 한다) 그
// 오류를 돌려준다. 성공한 뒤 다른 칸 쓰기가 실패하면 호출자가 RestoreReferenceArray(previous)로
// 되돌린다.
//
// 사용 예:
//   Array<ObjectHandle> previous(allocator);
//   if (auto done = ReplaceReferenceArray(registry, access, asset, value.assetReferences,
//                                         hard, previous); !done) { return done; }
//
// 오류: registry.ClearReferences·AddReference의 오류, 할당 실패.
ROCKS_WORLDBODYEDITOR_API Result<void>
ReplaceReferenceArray(ObjectRegistry& registry, const ObjectAccessContext& access,
                      ObjectHandle owner, ObjectRefArray<Object>& array,
                      Span<const ObjectHandle> targets, Array<ObjectHandle>& previous) noexcept;

// array를 previous 원소로 되돌린다(ReplaceReferenceArray 성공 뒤 다른 칸 쓰기가 실패했을 때).
// 실패하면 Error 로그를 남기고 그 오류를 돌려준다(패키지를 다시 열어야 한다).
//
// 사용 예(둘째 배열 바꾸기가 실패해 첫째를 되돌린다):
//   if (auto done = ReplaceReferenceArray(registry, access, asset, value.editorAssetReferences,
//                                         editorOnly, oldEditorOnly); !done) {
//       (void)RestoreReferenceArray(registry, access, asset, value.assetReferences,
//       oldHard.View()); return done;
//   }
//
// 오류: registry.ClearReferences·AddReference의 오류.
ROCKS_WORLDBODYEDITOR_API Result<void>
RestoreReferenceArray(ObjectRegistry& registry, const ObjectAccessContext& access,
                      ObjectHandle owner, ObjectRefArray<Object>& array,
                      Span<const ObjectHandle> previous) noexcept;

} // namespace rocks
