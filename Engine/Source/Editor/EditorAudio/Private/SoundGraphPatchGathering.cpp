#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "SoundGraphPatchGathering.h"

#include "EditorAudioLog.h"

#include <AssetCooker/EditorDependencyOpener.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetRuntime/AssetDiagnostic.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Object/ObjectRegistry.h>

namespace rocks::editor {

Result<void> GatherSoundGraphPatches(EditorPackageSet& packages, Span<const Guid> roots,
                                     Allocator& allocator,
                                     soundgraph::SoundGraphPatchSources& patches,
                                     AssetDiagnostic& failure) noexcept {
    Array<AssetId> before(allocator);
    for (usize at = 0; at < packages.Count(); ++at) {
        if (auto kept = before.TryPushBack(packages.At(at).id); !kept) {
            return kept;
        }
    }

    uint64 opens = 0;
    EditorDependencyOpener opener(packages, opens);
    auto gathered = patches.Gather(roots, packages.Registry(), packages.Access(), &opener,
                                   packages.Index(), &failure);
    if (auto closed = packages.CloseTemporary(before.View()); !closed) {
        Log::Error(LogEditorAudio,
                   "The packages opened to read sound graph patches could not be closed ({Error})",
                   ErrorCodeName(closed.Error()));
    }

    return gathered;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
