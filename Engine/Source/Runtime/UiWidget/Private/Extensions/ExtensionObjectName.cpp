#include "ExtensionObjectName.h"

namespace rocks::ui {

namespace {

// 같은 base로 시도할 이름 수의 상한이다(넘으면 CapacityExceeded).
constexpr usize MaxExtensionNameCandidates = 4096;

} // namespace

Result<void> FindFreeChildName(ObjectRegistry& objects, ObjectHandle outer, StringView base,
                               StringBuilderBase& out) noexcept {
    if (base.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const auto access = objects.OwnerAccess();
    for (usize candidate = 1; candidate <= MaxExtensionNameCandidates; ++candidate) {
        out.Clear();
        auto written =
            candidate == 1 ? out.TryAppend(base) : out.TryAppendFormat("{}_{}", base, candidate);
        if (!written) {
            return written;
        }

        auto taken = objects.IsNameTaken(access, outer, out.View());
        if (!taken) {
            return Result<void>::Failure(taken.Error());
        }

        if (!taken.Value()) {
            return Result<void>::Success();
        }
    }

    return Result<void>::Failure(ErrorCode::CapacityExceeded);
}

} // namespace rocks::ui
