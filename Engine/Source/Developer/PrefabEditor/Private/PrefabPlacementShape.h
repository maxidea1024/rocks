#pragma once

#include <AssetRuntime/AssetDiagnostic.h>
#include <Core/Containers/Span.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringView.h>
#include <Object/TypeRegistry.h>
#include <Prefab/PrefabArchetype.h>

namespace rocks {

struct PrefabPlacement;

} // namespace rocks

// 레벨 배치를 쿠킹 원형에 맞추는 부품이다(Docs/Design/Prefab/29-Pf8Cook.ko.md 16.37.3절 B3,
// 38-Pf10Stages.ko.md 16.45.16절). 레벨 배치 쿠커와 Tryout의 공급(PrefabCookedSupply)이 함께 쓴다.
namespace rocks::prefab_cook {

// prefab 하나의 편집기 원형과 그것을 쿠킹한 원형이다.
struct PlacementSource {
    SharedPtr<const PrefabArchetype> editor;
    SharedPtr<const PrefabArchetype> cooked;
    ContentHash cookedKey{};
};

// 뺀 항목 수다.
struct PlacementPruneCounts {
    usize values = 0;
    usize keys = 0;
    usize added = 0;
    usize typeVersions = 0;
    // EditorOnly 필드를 뺀 남는 추가 노드 record 수다.
    usize recordFields = 0;
    // 하나라도 뺐는지다.
    bool pruned = false;
};

// ShapePlacement의 입력이다.
struct PlacementShapeInput {
    Allocator& allocator;
    TypeRegistry& types;
    NamePool& names;
    // 플랫폼별 값을 풀 프로파일이다. 비면 풀지 않고 기본값을 쓴다.
    StringView profileId;
    const PlacementSource& base;
    // override가 더한 중첩 prefab이다(PrefabOverrideSet::added의 NestedInstance 순서와 수).
    Span<const PlacementSource> layers;
};

// ShapePlacement가 본 것이다. 로그는 부른 쪽이 남긴다.
struct PlacementShapeReport {
    // 배치를 적용한 편집기 원형이다. ResolveIssues()가 맞지 않는 override의 진단이다. override가
    // 없거나 적용 전에 실패하면 null이다.
    SharedPtr<const PrefabArchetype> expanded;
    PlacementPruneCounts counts;
    // 실패한 단계다(영어, 로그에 쓴다).
    const char* failedStep = "";
};

// placement를 쿠킹 원형에 맞춘다: 기준 키를 쿠킹 키로 바꾸고, 플랫폼별 값을 풀고, 쿠킹 원형에서
// 빠진 노드와 EditorOnly 필드의 항목을 뺀다. 맞지 않는 override는 실패가 아니라 report.expanded의
// 진단이다. 쿠킹 원형에 적용할 수 있는지는 보지 않는다.
//
// 오류(failure는 원인 진단, asset은 기준 prefab): layers 수가 다름 InvalidArgument, 층 원형과
// 펼치기의 오류, EditorOnly 규칙 위반 InvalidArgument, 플랫폼별 값 풀기의 오류, 번호를 안전하게
// 바꿀 수 없는 참조 InvalidArgument(PrefabOverrideNeedsReview), 할당 실패. 실패하면 placement는
// 일부만 바뀐 채다.
Result<void> ShapePlacement(const PlacementShapeInput& input, PrefabPlacement& placement,
                            PlacementShapeReport& report, AssetDiagnostic& failure) noexcept;

} // namespace rocks::prefab_cook
