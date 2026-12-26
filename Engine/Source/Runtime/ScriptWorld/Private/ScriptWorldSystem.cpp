#include <ScriptWorld/ScriptWorldSystem.h>

namespace rocks {

ScriptWorldSystem::ScriptWorldSystem(Allocator& allocator) noexcept {
    (void)allocator;
}

Result<void> ScriptWorldSystem::OnBound() noexcept {
    return Result<void>::Success();
}

void ScriptWorldSystem::OnReleased() noexcept {
}

void ScriptWorldSystem::OnFrame() const noexcept {
}

} // namespace rocks
