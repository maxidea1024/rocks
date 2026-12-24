#include "CommandletCookScripts.h"

#include <AssetDatabase/ProjectLayout.h>
#include <Core/Move.h>
#include <Platform/File.h>
#include <ScriptGame/CookedScriptProgram.h>

namespace rocks {

Result<void> BeginCommandletCookScripts(void* state, commandlet_host::EditSession& session,
                                        Span<const StringView> programFiles,
                                        config::ConfigContext* settings,
                                        commandlet_host::AssetCookScriptOutput& cooked,
                                        StringBuilderBase& reason) noexcept {
    if (state == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto& cookScripts = *static_cast<CommandletCookScripts*>(state);
    if (cookScripts.scripts) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    if (auto loaded =
            cookScripts.programs.Load(platform::PhysicalFileSystem(), programFiles, reason);
        !loaded) {
        return loaded;
    }

    auto made = UniquePtr<ScriptCookScripts>::TryMake(cookScripts.allocator, cookScripts.allocator);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    if (auto started =
            made.Value()->Start(cookScripts.programs.CookFile(), session.layout.EngineDirectory(),
                                session.layout.ConfigDirectory(), session.service->Index(),
                                session.types.Types(), settings);
        !started) {
        return started;
    }

    // 구분마다 하나뿐이라 셋을 넘지 않는다(ScriptCookPrograms::Load가 본다).
    const usize count = cookScripts.programs.Count();
    const ScriptProgram* shipped[MaxCommandletCookPrograms] = {};
    for (usize at = 0; at < count; ++at) {
        shipped[at] = &cookScripts.programs.Program(at);
    }

    if (auto added =
            made.Value()->AddPrograms(Span<const ScriptProgram* const>(shipped, count), reason);
        !added) {
        return added;
    }

    cookScripts.scripts = Move(made.Value());
    cookScripts.cook.processors.level.SetScriptClassCookSource(cookScripts.scripts->KeySource());
    cookScripts.cook.processors.prefab.SetScriptClassCookSource(cookScripts.scripts->KeySource());
    for (usize at = 0; at < count; ++at) {
        cookScripts.files[at].formatId = CookedScriptProgramFormat(cookScripts.programs.Strip(at));
        cookScripts.files[at].bytes = cookScripts.programs.Bytes(at);
    }

    cooked.programs = Span<const CookScriptProgramFile>(cookScripts.files, count);
    cooked.assets = cookScripts.scripts->ProgramAssets();
    return Result<void>::Success();
}

void EndCommandletCookScripts(void* state) noexcept {
    auto& cookScripts = *static_cast<CommandletCookScripts*>(state);
    cookScripts.cook.processors.level.SetScriptClassCookSource(nullptr);
    cookScripts.cook.processors.prefab.SetScriptClassCookSource(nullptr);
    cookScripts.scripts.Reset();
}

} // namespace rocks
