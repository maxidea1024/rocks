#include <ScriptWorld/ScriptWorldSystem.h>

namespace rocks {

ScriptWorldSystem::ScriptWorldSystem(Allocator& allocator) noexcept {
    (void)allocator;
}

void ScriptWorldSystem::OnBound() noexcept {
}

void ScriptWorldSystem::OnReleased() noexcept {
}

void ScriptWorldSystem::OnFrame() const noexcept {
}

} // namespace rocks
