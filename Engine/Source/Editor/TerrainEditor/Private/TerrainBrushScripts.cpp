// 스크립트 brush의 코드가 바뀌었는지를 읽는 일(Docs/Design/Terrain 18.7절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <ScriptRuntime/ScriptRuntime.h>
#include <ScriptWorld/ScriptSession.h>
#include <ScriptWorld/ScriptWorldSubsystem.h>
#include <TerrainEditor/TerrainBrushScripts.h>
#include <World/World.h>

namespace rocks {

TerrainBrushScripts::Program TerrainBrushScripts::ReadProgram() const noexcept {
    const auto* const scripts = world_.GetSubsystem<ScriptWorldSubsystem>();
    ScriptSession* const session = scripts != nullptr ? scripts->Session() : nullptr;
    const ScriptRuntime* const runtime = session != nullptr ? session->Runtime() : nullptr;
    return {.runtime = runtime, .reloads = runtime != nullptr ? runtime->ReloadCount() : 0};
}

Result<ContentHash> TerrainBrushScripts::CodeHash(const TypeId& type) const noexcept {
    using HashResult = Result<ContentHash>;
    const Program now = ReadProgram();
    if (now.runtime == nullptr) {
        return HashResult::Success(ContentHash{});
    }

    if (now != hashed_) {
        hashes_.Clear();
        hashed_ = now;
    }

    if (const ContentHash* const known = hashes_.Find(type)) {
        return HashResult::Success(*known);
    }

    auto made = now.runtime->ClassCodeHash(type);
    if (!made) {
        return made;
    }

    if (auto kept = hashes_.InsertOrAssign(type, made.Value()); !kept) {
        return HashResult::Failure(kept.Error());
    }

    return made;
}

bool TerrainBrushScripts::TakeReload() noexcept {
    const Program now = ReadProgram();
    const bool isChanged = now != taken_;
    taken_ = now;
    return isChanged;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
