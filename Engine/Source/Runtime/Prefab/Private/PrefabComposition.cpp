#include "PrefabRowShape.h"
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/Guid.h>
#include <Core/Algorithms.h>
#include <Meta/PropertyPathSchema.h>
#include <Prefab/PrefabArchetype.h>
#include <Prefab/PrefabAsset.h>
#include <Prefab/PrefabLimits.h>

// 프리팹 variant·중첩 모양 규칙이다(Docs/Design/Prefab/12-Pf6NestingVariant.ko.md 15.3절).
namespace rocks {

namespace {

// 검증 실패의 종류다.
enum class CompositionFailure : uint8 {
    // 본문 노드 수·중첩 수 한도다(CapacityExceeded·PrefabNodeLimit).
    NodeLimit,
    CrossReferenceLimit,
    Malformed,
    DuplicateNode
};

// 실패 종류를 출처에 맞는 오류·진단으로 바꾼다.
Result<void> FailComposition(AssetDiagnostic* failure, PrefabOverrideSource source,
                             CompositionFailure kind) noexcept {
    const bool loaded = source == PrefabOverrideSource::Loaded;
    ErrorCode error = loaded ? ErrorCode::CorruptData : ErrorCode::InvalidArgument;
    AssetDiagnosticCode code =
        loaded ? AssetDiagnosticCode::CorruptPackage : AssetDiagnosticCode::PrefabUnsaveableNode;
    if (kind == CompositionFailure::NodeLimit) {
        error = ErrorCode::CapacityExceeded;
        code = AssetDiagnosticCode::PrefabNodeLimit;
    } else if (kind == CompositionFailure::CrossReferenceLimit) {
        error = ErrorCode::CapacityExceeded;
        code = AssetDiagnosticCode::PrefabCrossReferenceLimit;
    } else if (kind == CompositionFailure::DuplicateNode) {
        code = AssetDiagnosticCode::PrefabDuplicateNodeGuid;
    }

    if (failure != nullptr) {
        failure->code = code;
        failure->error = error;
    }

    return Result<void>::Failure(error);
}

// 본문 칸이 모두 비었는지다(variant).
bool HasEmptyBody(const PrefabCompositionShape& shape) noexcept {
    return shape.objectCount == 0 && shape.bodyEmpty && shape.nodeInfo.Size() == 0 &&
           shape.bodyTypes == 0 && shape.bodySubobjects == 0;
}

// 집합 포인터의 빈 판정이다(null = 빈 집합).
bool EmptySet(const PrefabOverrideSet* set) noexcept {
    return set == nullptr || IsEmptyPrefabOverrideSet(*set);
}

// 정렬된 guids에 value가 있는지다.
bool ContainsSortedGuid(Span<const Guid> guids, const Guid& value) noexcept {
    usize low = 0;
    usize high = guids.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        if (GuidLess(guids[middle], value)) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    return low < guids.Size() && guids[low] == value;
}

// 참조 행 하나의 모양이다(nestedGuids는 nested NodeGuid 정렬 목록).
bool ValidCrossReference(const PrefabCrossReference& row, uint32 objectCount,
                         Span<const Guid> nestedGuids) noexcept {
    if (row.referrer >= objectCount || row.path.Size() == 0 ||
        row.path.Size() > MaxPropertyPathSteps) {
        return false;
    }

    for (const LevelExpandedReferenceStep& step : row.path) {
        if (step.field == Guid{} || (!step.indexed && step.index != 0)) {
            return false;
        }
    }

    const Array<Guid>& path = row.target.instancePath;
    if (path.Size() == 0 || path.Size() > MaxPrefabNestingDepth || row.target.node == Guid{} ||
        !ContainsSortedGuid(nestedGuids, path[0])) {
        return false;
    }

    for (const Guid& step : path) {
        if (step == Guid{}) {
            return false;
        }
    }

    return true;
}

// 쿠킹 칸이 모두 비었는지다.
bool HasNoCookedFields(const PrefabAsset& asset) noexcept {
    return asset.cookedRevision == ContentHash{} && asset.cookedPaths.IsEmpty() &&
           asset.cookedNodePaths.IsEmpty() && asset.cookedAliases.IsEmpty() &&
           asset.cookedPathAliases.IsEmpty() && asset.cookedGraphs.IsEmpty();
}

// 쿠킹 원형의 모양이다(Docs/Design/Prefab/29-Pf8Cook.ko.md 16.37.2절 C1 — 경로 번호 범위·별칭
// 정렬은 해석이 본다).
bool ValidCookedShape(const PrefabAsset& asset) noexcept {
    if (!asset.base.IsNull() || !IsEmptyPrefabOverrideSet(asset.overrides) ||
        !asset.nested.IsEmpty() || !asset.crossReferences.IsEmpty() || !asset.aliases.IsEmpty() ||
        !asset.pathAliases.IsEmpty()) {
        return false;
    }

    if (!asset.cookedNodePaths.IsEmpty() && asset.cookedNodePaths.Size() != asset.nodeInfo.Size()) {
        return false;
    }

    if (!asset.cookedPaths.IsEmpty()) {
        const PrefabCookedPath& head = asset.cookedPaths[0];
        if (!head.path.IsEmpty() || !head.entityPath.IsEmpty() || !head.transforms.IsEmpty()) {
            return false;
        }
    }

    // 노드 0 원형은 그래프 목록도 빈다(Docs/Design/Prefab/30-Pf8cPartialGraphs.ko.md 16.38.1절 E6 —
    // 목록 대조는 해석이 본다).
    return asset.objectCount != 0 ||
           (asset.body.IsEmpty() && asset.nodeInfo.IsEmpty() && asset.bodyTypes.IsEmpty() &&
            asset.bodySubobjects.IsEmpty() && asset.cookedGraphs.IsEmpty());
}

} // namespace

Result<void> ValidatePrefabComposition(Allocator& allocator, const PrefabAsset& asset,
                                       PrefabOverrideSource source,
                                       AssetDiagnostic* failure) noexcept {
    if (!(asset.cookedRevision == ContentHash{})) {
        if (failure != nullptr) {
            *failure = AssetDiagnostic{};
        }

        if (!ValidCookedShape(asset)) {
            return FailComposition(failure, source, CompositionFailure::Malformed);
        }

        return Result<void>::Success();
    }

    if (!HasNoCookedFields(asset)) {
        if (failure != nullptr) {
            *failure = AssetDiagnostic{};
        }

        return FailComposition(failure, source, CompositionFailure::Malformed);
    }

    PrefabCompositionShape shape;
    shape.base = asset.base.asset;
    shape.baseSet = !asset.base.IsNull();
    shape.overrides = &asset.overrides;
    shape.nested = asset.nested.View();
    shape.crossReferences = asset.crossReferences.View();
    shape.objectCount = asset.objectCount;
    shape.bodyEmpty = asset.body.IsEmpty();
    shape.nodeInfo = asset.nodeInfo.View();
    shape.bodyTypes = asset.bodyTypes.Size();
    shape.bodySubobjects = asset.bodySubobjects.Size();
    return ValidatePrefabComposition(allocator, shape, source, failure);
}

Result<void> ValidatePrefabComposition(Allocator& allocator, const PrefabCompositionShape& shape,
                                       PrefabOverrideSource source,
                                       AssetDiagnostic* failure) noexcept {
    if (failure != nullptr) {
        *failure = AssetDiagnostic{};
    }

    auto fail = [&](CompositionFailure kind) noexcept {
        return FailComposition(failure, source, kind);
    };
    // 편집기 저장 본문은 graph 하나라 MaxPrefabNodes 이하다(nodeInfo 반사 한도는 쿠킹 원형의 부분
    // 그래프 합이라 더 크다 — Docs/Design/Prefab/30-Pf8cPartialGraphs.ko.md 16.38.1절 E6).
    if (shape.nested.Size() > MaxPrefabNestedInstances || shape.objectCount > MaxPrefabNodes ||
        shape.nodeInfo.Size() > MaxPrefabNodes) {
        return fail(CompositionFailure::NodeLimit);
    }

    if (shape.crossReferences.Size() > MaxPrefabCrossReferences) {
        return fail(CompositionFailure::CrossReferenceLimit);
    }

    if (!shape.base.IsNull()) {
        if (!HasEmptyBody(shape) || shape.nested.Size() != 0 || shape.crossReferences.Size() != 0) {
            return fail(CompositionFailure::Malformed);
        }

        if (shape.overrides == nullptr) {
            return Result<void>::Success();
        }

        return ValidatePrefabOverrideSet(allocator, *shape.overrides, source, failure);
    }

    if (shape.baseSet || !EmptySet(shape.overrides) ||
        (shape.objectCount == 0 && (shape.nested.Size() == 0 || !HasEmptyBody(shape)))) {
        return fail(CompositionFailure::Malformed);
    }

    // 할당 실패는 진단 없이 error만 남긴다.
    auto outOfMemory = [&]() noexcept {
        if (failure != nullptr) {
            failure->error = ErrorCode::OutOfMemory;
        }

        return Result<void>::Failure(ErrorCode::OutOfMemory);
    };
    Array<Guid> bodyNodes(allocator);
    Array<Guid> nestedGuids(allocator);
    if (!bodyNodes.TryReserve(shape.nodeInfo.Size()) ||
        !nestedGuids.TryReserve(shape.nested.Size())) {
        return outOfMemory();
    }

    for (const PrefabNodeInfo& info : shape.nodeInfo) {
        (void)bodyNodes.TryPushBack(info.node);
    }

    algo::Sort(bodyNodes.View(), &GuidLess);
    for (usize index = 0; index < shape.nested.Size(); ++index) {
        const PrefabPlacement& nested = shape.nested[index];
        if (nested.instanceGuid == Guid{} ||
            (index != 0 && !GuidLess(shape.nested[index - 1].instanceGuid, nested.instanceGuid)) ||
            ContainsSortedGuid(bodyNodes.View(), nested.instanceGuid)) {
            return fail(CompositionFailure::DuplicateNode);
        }

        // 파생 틀은 정규형이어야 한다(Docs/Design/Prefab/24-Pf7e3OneLevel.ko.md 16.33.2절 O2). 구운
        // 레벨 인스턴스 Guid는 레벨 쿠커가 레벨 배치에만 적는다(Docs/Design/WorldStreaming 3.8절
        // 9).
        if (nested.prefab.asset.IsNull() || !nested.transform.IsValid() ||
            nested.levelInstanceGuid != Guid{} ||
            !IsCanonicalPrefabEntityFrame(nested.instanceGuid, nested.entityFrame.View())) {
            return fail(CompositionFailure::Malformed);
        }

        if (auto valid = ValidatePrefabOverrideSet(allocator, nested.overrides, source, failure);
            !valid) {
            return valid;
        }

        (void)nestedGuids.TryPushBack(nested.instanceGuid);
    }

    for (usize index = 0; index < shape.crossReferences.Size(); ++index) {
        const PrefabCrossReference& row = shape.crossReferences[index];
        if (!ValidCrossReference(row, shape.objectCount, nestedGuids.View()) ||
            (index != 0 && CompareCrossReference(shape.crossReferences[index - 1], row) >= 0)) {
            return fail(CompositionFailure::Malformed);
        }
    }

    return Result<void>::Success();
}

bool HasPrefabComposition(const PrefabAsset& asset) noexcept {
    return !asset.base.IsNull() || !asset.nested.IsEmpty() || !asset.crossReferences.IsEmpty() ||
           !IsEmptyPrefabOverrideSet(asset.overrides);
}

bool HasPrefabComposition(const PrefabArchetypeInput& input) noexcept {
    return !input.base.IsNull() || !input.nested.IsEmpty() || !input.crossReferences.IsEmpty() ||
           !IsEmptyPrefabOverrideSet(input.overrides);
}

bool PrefabCrossReferenceLess(const PrefabCrossReference& left,
                              const PrefabCrossReference& right) noexcept {
    return CompareCrossReference(left, right) < 0;
}

} // namespace rocks
