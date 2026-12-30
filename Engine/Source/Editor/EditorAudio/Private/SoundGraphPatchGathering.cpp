#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "SoundGraphPatchGathering.h"

#include "EditorAudioLog.h"

#include <AssetCooker/EditorDependencyOpener.h>
#include <AssetDatabase/AssetIndex.h>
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

Result<bool> CallsSoundGraphPatch(const AssetIndex* index, Span<const Guid> roots, AssetId patch,
                                  Allocator& allocator) noexcept {
    Array<AssetId> pending(allocator);
    for (const Guid& root : roots) {
        if (auto pushed = pending.TryPushBack(AssetId{root}); !pushed) {
            return Result<bool>::Failure(pushed.Error());
        }
    }

    // 앞에서부터 보며 부르는 Patch를 뒤에 더한다.
    Array<const PackageDependencyEntry*> called(allocator);
    for (usize at = 0; at < pending.Size(); ++at) {
        if (pending[at] == patch) {
            return Result<bool>::Success(true);
        }

        called.Clear();
        auto listed =
            index != nullptr
                ? index->Dependencies(pending[at], DependencyKindBit(PackageDependencyKind::Build),
                                      called)
                : Result<void>::Success();
        if (!listed && listed.Error() == ErrorCode::OutOfMemory) {
            return Result<bool>::Failure(listed.Error());
        }

        for (const PackageDependencyEntry* entry : called) {
            if (!pending.Contains(entry->asset)) {
                if (auto pushed = pending.TryPushBack(entry->asset); !pushed) {
                    return Result<bool>::Failure(pushed.Error());
                }
            }
        }
    }

    return Result<bool>::Success(false);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
