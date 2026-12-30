#include <SoundGraphTools/SoundGraphCheck.h>

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "SoundGraphIndexedAssets.h"

#include <AudioAssets/Modulation/ControlModulator.generated.h>
#include <AudioAssets/Modulation/ControlParameter.generated.h>
#include <AudioAssets/SignalBus/SignalBus.generated.h>
#include <AudioAssets/SoundClip.generated.h>
#include <AudioAssets/WaveTableBank.generated.h>
#include <Object/ObjectRegistry.h>
#include <SoundGraph/SoundGraph.generated.h>
#include <SoundGraph/SoundGraph.h>
#include <SoundGraph/SoundGraphAssetHooks.h>
#include <SoundGraph/SoundGraphPatch.generated.h>
#include <SoundGraph/SoundGraphPatch.h>
#include <SoundGraphTools/SoundGraphCompiler.h>
#include <SoundGraphTools/SoundGraphNodeRegistry.h>
#include <SoundGraphTools/SoundGraphPatchTools.h>

// SoundGraph 문서 검사다(Docs/Design/AudioSystem 3.60a.5절).
namespace rocks::soundgraph {

namespace {

// asset의 문서로 run(document, 에셋 id, Patch인지)을 부른다. 그동안 asset을 빌린다(run은 패키지를
// 열지 않는다).
template <class Run>
Result<void> WithDocument(ObjectRegistry& registry, const ObjectAccessContext& access,
                          ObjectHandle asset, Run&& run) noexcept {
    if (auto graph = registry.Resolve<SoundGraph>(access, asset)) {
        auto value = graph.Value().Get();
        return value ? run(value.Value()->document, value.Value()->Id().value, false)
                     : Result<void>::Failure(value.Error());
    } else if (graph.Error() != ErrorCode::TypeMismatch) {
        return Result<void>::Failure(graph.Error());
    }

    auto patch = registry.Resolve<SoundGraphPatch>(access, asset);
    auto value = patch ? patch.Value().Get() : Result<SoundGraphPatch*>::Failure(patch.Error());
    return value ? run(value.Value()->document, value.Value()->Id().value, true)
                 : Result<void>::Failure(value.Error());
}

// 색인에 없거나 T가 아닌 id를 뺀다(순서는 그대로다).
template <class T>
Result<void> KeepIndexed(ObjectRegistry& registry, const AssetIndex& index,
                         Array<Guid>& ids) noexcept {
    usize kept = 0;
    for (usize at = 0; at < ids.Size(); ++at) {
        auto indexed = IsIndexedAs<T>(registry, index, ids[at]);
        if (!indexed) {
            return Result<void>::Failure(indexed.Error());
        }

        if (indexed.Value()) {
            ids[kept++] = ids[at];
        }
    }

    while (ids.Size() > kept) {
        (void)ids.TryPopBack();
    }

    return Result<void>::Success();
}

Result<void> KeepIndexed(ObjectRegistry& registry, const AssetIndex& index,
                         SoundGraphReferenceIds& ids) noexcept {
    Result<void> kept = KeepIndexed<SoundClip>(registry, index, ids.clips);
    if (kept) {
        kept = KeepIndexed<WaveTableBank>(registry, index, ids.waveTableBanks);
    }

    if (kept) {
        kept = KeepIndexed<ControlModulator>(registry, index, ids.modulators);
    }

    if (kept) {
        kept = KeepIndexed<ControlParameter>(registry, index, ids.modulationParameters);
    }

    if (kept) {
        kept = KeepIndexed<SignalBus>(registry, index, ids.signalBuses);
    }

    return kept;
}

// first번째부터 오류 진단이 있는지다.
bool HasError(const nodegraph::GraphDiagnosticList& diagnostics, usize first) noexcept {
    for (usize at = first; at < diagnostics.items.Size(); ++at) {
        if (diagnostics.items[at].severity == nodegraph::GraphDiagnosticSeverity::Error) {
            return true;
        }
    }

    return false;
}

} // namespace

Result<void> GatherSoundGraphPatches(const SoundGraphReferenceContext& context, ObjectHandle asset,
                                     SoundGraphPatchSources& patches) noexcept {
    if (context.registry == nullptr || context.opener == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 패키지를 여는 동안 asset을 빌리지 않는다.
    Allocator& allocator = context.registry->ObjectAllocator();
    Array<Guid> roots(allocator);
    if (auto listed =
            WithDocument(*context.registry, context.access, asset,
                         [&](const nodegraph::GraphDocument& document, const Guid&, bool) noexcept {
                             return CollectSoundGraphPatchIds(document, allocator, roots);
                         });
        !listed) {
        return listed;
    }

    return patches.Gather(roots.View(), *context.registry, context.access, context.opener,
                          context.index, context.failure);
}

Result<void> CheckSoundGraphDocument(const SoundGraphReferenceContext& context,
                                     const SoundGraphNodeRegistry& nodes, ObjectHandle asset,
                                     const SoundGraphPatchSources& patches,
                                     nodegraph::GraphDiagnosticList& diagnostics) noexcept {
    if (context.registry == nullptr || context.index == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ObjectRegistry& registry = *context.registry;
    Allocator& allocator = registry.ObjectAllocator();
    return WithDocument(
        registry, context.access, asset,
        [&](const nodegraph::GraphDocument& document, const Guid& id,
            bool patch) noexcept -> Result<void> {
            SoundGraphReferenceIds ids(allocator);
            if (auto listed = CollectSoundGraphReferenceIds(document, allocator, ids, &patches);
                !listed) {
                return listed;
            }

            if (auto kept = KeepIndexed(registry, *context.index, ids); !kept) {
                return kept;
            }

            const SoundGraphCompileInput input{.document = document,
                                               .registry = nodes.Registry(),
                                               .catalog = nodes.Catalog(),
                                               .names = nodes.Names(),
                                               .clips = ids.clips.View(),
                                               .asset = id,
                                               .modulators = ids.modulators.View(),
                                               .modulationParameters =
                                                   ids.modulationParameters.View(),
                                               .signalBuses = ids.signalBuses.View(),
                                               .patches = &patches,
                                               .waveTableBanks = ids.waveTableBanks.View()};
            const usize first = diagnostics.items.Size();
            ErrorCode error = ErrorCode::None;
            if (patch) {
                auto checked = CheckSoundGraphPatch(input, allocator, diagnostics);
                error = checked ? ErrorCode::None : checked.Error();
            } else {
                auto compiled = CompileSoundGraph(input, allocator, diagnostics);
                error = compiled ? ErrorCode::None : compiled.Error();
            }

            // 문서 오류는 InvalidArgument이고 내용이 diagnostics에 있다. 진단 없는 실패는 검사
            // 자체의 실패다.
            const bool reported =
                error == ErrorCode::InvalidArgument && HasError(diagnostics, first);
            return error == ErrorCode::None || reported ? Result<void>::Success()
                                                        : Result<void>::Failure(error);
        });
}

} // namespace rocks::soundgraph

#endif // ROCKS_WITH_EDITOR_DATA
