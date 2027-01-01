#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <ScriptWorld/ScriptSession.h>
#include <ScriptWorld/ScriptWorldSubsystem.h>
#include <World/World.h>

namespace rocks {

// World가 쓰는 스크립트의 판이다. 다르면 그사이 스크립트를 다시 읽었다.
//
// 사용 예:
//   const FoliageScriptProgram now = FoliageScriptProgram::Of(world);
//   const bool isReloaded = !(now == seen_);
struct FoliageScriptProgram {
    // 스크립트가 없는 World면 null이다. 같은지만 본다.
    const ScriptRuntime* runtime = nullptr;
    uint32 reloads = 0;

    static FoliageScriptProgram Of(World& world) noexcept {
        const auto* const scripts = world.GetSubsystem<ScriptWorldSubsystem>();
        ScriptSession* const session = scripts != nullptr ? scripts->Session() : nullptr;
        const ScriptRuntime* const runtime = session != nullptr ? session->Runtime() : nullptr;
        return {.runtime = runtime, .reloads = runtime != nullptr ? runtime->ReloadCount() : 0};
    }

    bool operator==(const FoliageScriptProgram&) const noexcept = default;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
