#include <WorldIntegration/Components/LodSyncTarget.h>

// LOD 맞추기 대상 값의 깊은 복사다(Docs/Design/EngineRuntime 38.12절).
namespace rocks {

Result<void> LodSyncTarget::TryCopyFrom(const LodSyncTarget& other) noexcept {
    if (this == &other) {
        return Result<void>::Success();
    }

    if (auto assigned = component.TryAssign(other.component.View()); !assigned) {
        return assigned;
    }

    option = other.option;
    return Result<void>::Success();
}

} // namespace rocks
