#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphCallers.h"

#include "../../AssetObject.h"
#include "../../EditorAnimationLog.h"

#include <AnimationGraph/AnimationGraph.generated.h>
#include <AnimationGraph/AnimationGraph.h>
#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Result.h>
#include <Object/NativeClass.h>

namespace rocks::editor {

namespace animation_graph_callers {

Result<void> CollectSaved(const AssetIndex& index, AssetId graph, Allocator& allocator,
                          HashSet<Guid>& out) noexcept {
    Array<const AssetIndexEntry*> entries(allocator);
    if (auto listed = index.Referencers(graph, AllDependencyKinds, entries); !listed) {
        return listed;
    }

    for (const AssetIndexEntry* const entry : entries) {
        if (entry->type != ObjectTypeIdOf<AnimationGraph>() || entry->id == graph) {
            continue;
        }

        if (auto added = out.Add(entry->id.value); !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    return Result<void>::Success();
}

Result<void> CollectOpen(EditorPackageSet& packages, AssetId graph, Allocator& allocator,
                         HashSet<Guid>& out) noexcept {
    Array<AssetId> open(allocator);
    if (auto listed = packages.Referencers(graph, open); !listed) {
        return listed;
    }

    for (const AssetId id : open) {
        const Result<ObjectHandle> object = OpenAssetObject(packages, id);
        if (!object) {
            return Result<void>::Failure(object.Error());
        }

        const auto caller =
            packages.Registry().Resolve<AnimationGraph>(packages.Access(), object.Value());
        if (!caller || id == graph) {
            continue;
        }

        if (auto added = out.Add(id.value); !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    return Result<void>::Success();
}

} // namespace animation_graph_callers

Optional<usize> CountAnimationGraphCallers(EditorPackageSet& packages, AssetId graph,
                                           Allocator& allocator) noexcept {
    const EditorPackageInfo* const package = packages.Find(graph);
    if (package != nullptr && package->unsaved) {
        return usize{0};
    }

    const AssetIndex* const index = packages.Index();
    HashSet<Guid> callers(allocator);
    Result<void> collected =
        index != nullptr ? animation_graph_callers::CollectSaved(*index, graph, allocator, callers)
                         : Result<void>::Failure(ErrorCode::NotReady);
    if (collected) {
        collected = animation_graph_callers::CollectOpen(packages, graph, allocator, callers);
    }

    if (!collected) {
        Log::Warning(LogEditorAnimation,
                     "The animation graphs that use {Asset} could not be counted ({Error})", graph,
                     ErrorCodeName(collected.Error()));
        return {};
    }

    return callers.Count();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
