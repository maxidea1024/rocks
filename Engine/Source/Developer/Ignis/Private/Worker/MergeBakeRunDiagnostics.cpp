#include <Ignis/MergeBakeRunDiagnostics.h>

#include <Core/Algorithms.h>

namespace rocks {

namespace MergeBakeRunDiagnostics_cpp {

// 추출 진단과 같은 순서다(BakeExtractResult::diagnostics).
bool IsBefore(const BakeDiagnostic& left, const BakeDiagnostic& right) noexcept {
    if (left.code != right.code) {
        return static_cast<uint16>(left.code) < static_cast<uint16>(right.code);
    }

    const bool leftHasObject = left.object.entity != Guid{};
    if (leftHasObject != (right.object.entity != Guid{})) {
        return !leftHasObject;
    }

    if (!(left.objectKey == right.objectKey)) {
        return LightBakeKeyLess(left.objectKey, right.objectKey);
    }

    if (left.detail != right.detail) {
        return left.detail < right.detail;
    }

    if (!(left.asset == right.asset)) {
        return GuidLess(left.asset.value, right.asset.value);
    }

    return GuidLess(left.node, right.node);
}

Result<void> SetObject(uint32 allocation, const BakeExtractResult& result,
                       BakeDiagnostic& out) noexcept {
    if (allocation >= result.scene.allocations.Size() ||
        result.allocationObjects.Size() != result.scene.allocations.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const EntityRef& object = result.bakedObjects[result.allocationObjects[allocation]];
    auto subPath = object.subPath.TryClone(result.diagnostics.GetAllocator());
    if (!subPath) {
        return Result<void>::Failure(subPath.Error());
    }

    out.object.entity = object.entity;
    out.object.subPath = static_cast<String&&>(subPath.Value());
    out.objectKey = result.scene.instances[result.scene.allocations[allocation].instance].key;
    return Result<void>::Success();
}

} // namespace MergeBakeRunDiagnostics_cpp

Result<void> MergeBakeRunDiagnostics(Span<const ignis::BakeRunDiagnostic> diagnostics,
                                     BakeExtractResult& result) noexcept {
    using namespace MergeBakeRunDiagnostics_cpp;
    Allocator& allocator = result.diagnostics.GetAllocator();
    Array<BakeDiagnostic> made(allocator);
    if (!made.TryReserve(diagnostics.Size()) ||
        !result.diagnostics.TryReserve(result.diagnostics.Size() + diagnostics.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (const ignis::BakeRunDiagnostic& diagnostic : diagnostics) {
        BakeDiagnostic item(allocator);
        item.code = diagnostic.code;
        item.severity = diagnostic.severity;
        item.detail = diagnostic.detail;
        item.values[0] = diagnostic.values[0];
        item.values[1] = diagnostic.values[1];
        if (diagnostic.allocation != ignis::NoBakeAllocation) {
            if (auto set = SetObject(diagnostic.allocation, result, item); !set) {
                return set;
            }
        }

        (void)made.TryPushBack(static_cast<BakeDiagnostic&&>(item));
    }

    // 자리는 앞에서 잡았으므로 여기부터는 실패하지 않는다.
    for (BakeDiagnostic& item : made) {
        (void)result.diagnostics.TryPushBack(static_cast<BakeDiagnostic&&>(item));
    }

    algo::Sort(result.diagnostics.View(), IsBefore);
    return Result<void>::Success();
}

} // namespace rocks
