#include <WorldIntegration/Components/LodSyncMapping.h>

// LOD 대응 값의 깊은 복사다(Docs/Design/EngineRuntime 38.12절).
namespace rocks {

Result<void> LodSyncMapping::TryCopyFrom(const LodSyncMapping& other) noexcept {
    if (this == &other) {
        return Result<void>::Success();
    }

    LodSyncMapping copy(mapping.GetAllocator());
    if (auto assigned = copy.component.TryAssign(other.component.View()); !assigned) {
        return assigned;
    }

    if (auto appended = copy.mapping.TryAppend(other.mapping); !appended) {
        return appended;
    }

    component = Move(copy.component);
    mapping = Move(copy.mapping);
    return Result<void>::Success();
}

} // namespace rocks
