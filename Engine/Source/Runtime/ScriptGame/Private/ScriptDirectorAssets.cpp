#include "ScriptDirectorAssets.h"

#include <Core/Containers/Span.h>

namespace rocks {

Result<void> ScriptDirectorAssets::Choose(AssetManager& assets, const ScriptProgram& program,
                                          TypeId director) noexcept {
    director_ = director;
    program_ = &program;
    complete_ = false;
    auto held = held_.HoldClasses(assets, program, Span<const TypeId>(&director, 1));
    complete_ = held.IsOk();
    return held;
}

Result<void> ScriptDirectorAssets::Refresh(AssetManager& assets,
                                           const ScriptProgram& program) noexcept {
    return NeedsRefresh(program) ? Choose(assets, program, director_) : Result<void>::Success();
}

void ScriptDirectorAssets::Release() noexcept {
    held_.Release();
    director_ = TypeId{};
    program_ = nullptr;
    complete_ = false;
}

} // namespace rocks
