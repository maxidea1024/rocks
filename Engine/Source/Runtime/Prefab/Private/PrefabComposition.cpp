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
    NestedLimit,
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
    if (kind == CompositionFailure::NestedLimit) {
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

// 참조 행 경로 단계 비교다(field, indexed, index 순 — -1·0·1).
int CompareStep(const LevelExpandedReferenceStep& left,
                const LevelExpandedReferenceStep& right) noexcept {
    if (GuidLess(left.field, right.field)) {
        return -1;
    }

    if (GuidLess(right.field, left.field)) {
        return 1;
    }

    if (left.indexed != right.indexed) {
        return left.indexed ? 1 : -1;
    }

    return left.index < right.index ? -1 : (left.index > right.index ? 1 : 0);
}

// 참조 행 (referrer, path) 비교다(-1·0·1).
int CompareCrossReference(const PrefabCrossReference& left,
                          const PrefabCrossReference& right) noexcept {
    if (left.referrer != right.referrer) {
        return left.referrer < right.referrer ? -1 : 1;
    }

    const usize shared =
        left.path.Size() < right.path.Size() ? left.path.Size() : right.path.Size();
    for (usize index = 0; index < shared; ++index) {
        if (const int step = CompareStep(left.path[index], right.path[index]); step != 0) {
            return step;
        }
    }

    return left.path.Size() < right.path.Size() ? -1
                                                : (left.path.Size() > right.path.Size() ? 1 : 0);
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

} // namespace

Result<void> ValidatePrefabComposition(Allocator& allocator, const PrefabAsset& asset,
                                       PrefabOverrideSource source,
                                       AssetDiagnostic* failure) noexcept {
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
    if (shape.nested.Size() > MaxPrefabNestedInstances) {
        return fail(CompositionFailure::NestedLimit);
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

        if (nested.prefab.asset.IsNull() || !nested.transform.IsValid()) {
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

} // namespace rocks
