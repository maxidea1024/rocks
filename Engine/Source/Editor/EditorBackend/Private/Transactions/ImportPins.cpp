#include "ImportPins.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <EditorBackend/EditorBackendLog.h>
#include <EditorBackend/Transactions/ObjectRemapTable.h>
#include <EditorBackend/Transactions/StructuralStep.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Object/ObjectRegistry.h>
#include <ObjectSerialization/ObjectGraph.h>

namespace rocks::editor::detail {

namespace {

void WarnUnpinnedImports(usize count, ObjectHandle root, ErrorCode error) noexcept {
    Log::Warning(LogEditorBackend,
                 "{Count} object(s) referenced by removed object #{Slot} could not be kept alive "
                 "({Error}); restoring it may fail",
                 count, root.slot, ErrorCodeName(error));
}

} // namespace

ImportPins::ImportPins(Allocator& allocator) noexcept : targets_(allocator), pins_(allocator) {
}

Result<void> ImportPins::Pin(ObjectRegistry& registry, const ObjectAccessContext& access,
                             Span<const GraphExternal> externals, ObjectHandle root) noexcept {
    Clear();
    usize strong = 0;
    for (const GraphExternal& external : externals) {
        strong += external.weakOnly ? 0 : 1;
    }

    if (auto reserved = targets_.TryReserve(strong); !reserved) {
        return reserved;
    }

    for (const GraphExternal& external : externals) {
        if (!external.weakOnly) {
            (void)targets_.TryPushBack(external.target); // 예약했다
        }
    }

    PinTargets(registry, access, nullptr, root);
    return Result<void>::Success();
}

void ImportPins::ReleaseCovered(const StructuralStep& covering) noexcept {
    for (usize index = pins_.Size(); index > 0; --index) {
        if (covering.Covers(pins_[index - 1].Handle())) {
            (void)pins_.TryRemoveAtSwap(index - 1, 1);
        }
    }
}

void ImportPins::Refresh(const TransactionHistory& history, ObjectHandle root) noexcept {
    PinTargets(history.Registry(), history.Access(), &history, root);
}

bool ImportPins::Remap(const ObjectRemapTable& table) noexcept {
    bool changed = false;
    for (ObjectHandle& target : targets_) {
        const ObjectHandle mapped = table.Map(target);
        changed = changed || mapped != target;
        target = mapped;
    }

    if (changed) {
        pins_.Clear();
    }

    return changed;
}

bool ImportPins::Has(ObjectHandle handle) const noexcept {
    for (const ObjectHandle target : targets_) {
        if (target == handle) {
            return true;
        }
    }

    return false;
}

void ImportPins::Clear() noexcept {
    targets_.Empty();
    pins_.Empty();
}

void ImportPins::PinTargets(ObjectRegistry& registry, const ObjectAccessContext& access,
                            const TransactionHistory* history, ObjectHandle root) noexcept {
    pins_.Clear();
    if (auto reserved = pins_.TryReserve(targets_.Size()); !reserved) {
        WarnUnpinnedImports(targets_.Size(), root, reserved.Error());
        return;
    }

    usize failed = 0;
    ErrorCode firstError = ErrorCode::None;
    for (const ObjectHandle target : targets_) {
        if (target.IsNull() || (history != nullptr && history->IsCovered(target))) {
            continue;
        }

        auto pin = registry.TryPin<Object>(access, target);
        if (!pin) {
            ++failed;
            firstError = firstError == ErrorCode::None ? pin.Error() : firstError;
            continue;
        }

        (void)pins_.TryPushBack(Move(pin.Value())); // 예약했다
    }

    if (failed != 0) {
        WarnUnpinnedImports(failed, root, firstError);
    }
}

} // namespace rocks::editor::detail
