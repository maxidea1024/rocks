#include <SoundGraphTools/SoundGraphReferences.h>

#include <AssetCooker/CookProcessor.h>
#include <AssetDatabase/AssetIndex.h>
#include <AssetRuntime/AssetDiagnostic.h>
#include <AudioAssets/Modulation/ControlModulator.generated.h>
#include <AudioAssets/Modulation/ControlParameter.generated.h>
#include <AudioAssets/SignalBus/SignalBus.generated.h>
#include <AudioAssets/SoundClip.generated.h>
#include <AudioAssets/WaveTableBank.generated.h>
#include <Meta/GeneratedType.h>
#include <Object/ObjectRegistry.h>
#include <SoundGraph/SoundGraph.generated.h>
#include <SoundGraph/SoundGraph.h>
#include <SoundGraph/SoundGraphAssetHooks.h>
#include <SoundGraphTools/SoundGraphAssetTools.h>
#include <SoundGraphTools/SoundGraphPatchTools.h>

// SoundGraph 참조 테이블 맞춤이다(Docs/Design/AudioSystem 3.60a.3절).
namespace rocks::soundgraph {

Result<void> CollectSoundGraphReferenceIds(const nodegraph::GraphDocument& document,
                                           Allocator& allocator, SoundGraphReferenceIds& out,
                                           const SoundGraphPatchProvider* patches) noexcept {
    if (auto listed = CollectSoundGraphClipIds(document, allocator, out.clips, patches); !listed) {
        return listed;
    }

    if (auto listed =
            CollectSoundGraphWaveTableBankIds(document, allocator, out.waveTableBanks, patches);
        !listed) {
        return listed;
    }

    if (auto listed = CollectSoundGraphModulationIds(document, allocator, out.modulators,
                                                     out.modulationParameters, patches);
        !listed) {
        return listed;
    }

    return CollectSoundGraphSignalBusIds(document, allocator, out.signalBuses, patches);
}

#if ROCKS_WITH_EDITOR_DATA

namespace {

template <class T>
Result<void> ReadTable(const ObjectRefArray<T>& field, Array<ObjectHandle>& out) noexcept {
    out.Clear();
    if (auto reserved = out.TryReserve(field.Size()); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < field.Size(); ++index) {
        (void)out.TryPushBack(field[index]);
    }

    return Result<void>::Success();
}

template <class T>
bool SameTable(const ObjectRefArray<T>& field, const Array<ObjectHandle>& wanted) noexcept {
    if (field.Size() != wanted.Size()) {
        return false;
    }

    for (usize index = 0; index < wanted.Size(); ++index) {
        if (!(field[index] == wanted[index])) {
            return false;
        }
    }

    return true;
}

// 부르는 쪽이 owner의 Borrow를 쥔다.
template <class T>
Result<void> WriteTable(ObjectRegistry& registry, const ObjectAccessContext& access,
                        ObjectHandle owner, ObjectRefArray<T>& field,
                        const Array<ObjectHandle>& wanted, bool& changed) noexcept {
    if (SameTable(field, wanted)) {
        return Result<void>::Success();
    }

    auto assigned = registry.AssignReferences(access, owner, field, wanted.View());
    changed = changed || assigned.IsOk();
    return assigned;
}

Result<void> WriteTables(ObjectRegistry& registry, const ObjectAccessContext& access,
                         ObjectHandle owner, SoundGraph& graph,
                         const SoundGraphReferenceTables& tables, bool& changed) noexcept {
    if (auto wrote = WriteTable(registry, access, owner, graph.clips, tables.clips, changed);
        !wrote) {
        return wrote;
    }

    if (auto wrote = WriteTable(registry, access, owner, graph.waveTableBanks,
                                tables.waveTableBanks, changed);
        !wrote) {
        return wrote;
    }

    if (auto wrote =
            WriteTable(registry, access, owner, graph.modulators, tables.modulators, changed);
        !wrote) {
        return wrote;
    }

    if (auto wrote = WriteTable(registry, access, owner, graph.modulationParameters,
                                tables.modulationParameters, changed);
        !wrote) {
        return wrote;
    }

    return WriteTable(registry, access, owner, graph.signalBuses, tables.signalBuses, changed);
}

// ids의 패키지를 열어 대표 에셋을 out에 채운다. 없는 에셋과 T가 아닌 에셋은 뺀다.
template <class T>
Result<void> OpenTable(const SoundGraphReferenceContext& context, const Array<Guid>& ids,
                       Array<ObjectHandle>& out) noexcept {
    out.Clear();
    for (const Guid& id : ids) {
        AssetDiagnostic opened;
        auto package = context.opener->Open(AssetId{id}, &opened);
        if (!package) {
            if (package.Error() == ErrorCode::NotFound) {
                continue;
            }

            if (context.failure != nullptr) {
                *context.failure = opened;
                if (context.failure->error == ErrorCode::None) {
                    context.failure->error = package.Error();
                }

                if (context.failure->asset.IsNull()) {
                    context.failure->asset = AssetId{id};
                }
            }

            return Result<void>::Failure(package.Error());
        }

        auto asset = context.registry->FindChild(context.access, package.Value(), "");
        if (!asset) {
            if (asset.Error() == ErrorCode::NotFound) {
                continue;
            }

            return Result<void>::Failure(asset.Error());
        }

        if (auto typed = context.registry->Resolve<T>(context.access, asset.Value()); !typed) {
            if (typed.Error() == ErrorCode::TypeMismatch) {
                continue;
            }

            return Result<void>::Failure(typed.Error());
        }

        if (auto pushed = out.TryPushBack(asset.Value()); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> OpenTables(const SoundGraphReferenceContext& context,
                        const SoundGraphReferenceIds& ids,
                        SoundGraphReferenceTables& out) noexcept {
    if (auto opened = OpenTable<SoundClip>(context, ids.clips, out.clips); !opened) {
        return opened;
    }

    if (auto opened = OpenTable<WaveTableBank>(context, ids.waveTableBanks, out.waveTableBanks);
        !opened) {
        return opened;
    }

    if (auto opened = OpenTable<ControlModulator>(context, ids.modulators, out.modulators);
        !opened) {
        return opened;
    }

    if (auto opened = OpenTable<ControlParameter>(context, ids.modulationParameters,
                                                  out.modulationParameters);
        !opened) {
        return opened;
    }

    return OpenTable<SignalBus>(context, ids.signalBuses, out.signalBuses);
}

// field가 ids를 모두 담는지다. 담을 수 없는 에셋(색인에 없음·T가 아님)은 세지 않는다.
template <class T>
Result<bool> HoldsAll(ObjectRegistry& registry, const ObjectAccessContext& access,
                      const ObjectRefArray<T>& field, const Array<Guid>& ids,
                      const AssetIndex* index, AssetId& missing) noexcept {
    for (const Guid& id : ids) {
        bool found = false;
        for (usize at = 0; !found && at < field.Size(); ++at) {
            // 빠진 import는 null이다.
            auto held = registry.Resolve<T>(access, field[at]);
            auto value = held ? held.Value().Get() : Result<T*>::Failure(held.Error());
            found = value && value.Value()->Id().value == id;
        }

        if (found) {
            continue;
        }

        if (index != nullptr) {
            auto entry = index->FindById(AssetId{id});
            if (!entry) {
                continue;
            }

            auto derived = registry.Types().IsA(entry.Value()->type, TypeIdOf<T>());
            if (!derived && derived.Error() == ErrorCode::OutOfMemory) {
                return derived;
            }

            if (!derived || !derived.Value()) {
                continue;
            }
        }

        missing = AssetId{id};
        return Result<bool>::Success(false);
    }

    return Result<bool>::Success(true);
}

} // namespace

Result<void> ReadSoundGraphReferences(ObjectRegistry& registry, const ObjectAccessContext& access,
                                      ObjectHandle graph, SoundGraphReferenceTables& out) noexcept {
    auto borrowed = registry.Resolve<SoundGraph>(access, graph);
    auto value = borrowed ? borrowed.Value().Get() : Result<SoundGraph*>::Failure(borrowed.Error());
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    const SoundGraph& source = *value.Value();
    if (auto read = ReadTable(source.clips, out.clips); !read) {
        return read;
    }

    if (auto read = ReadTable(source.waveTableBanks, out.waveTableBanks); !read) {
        return read;
    }

    if (auto read = ReadTable(source.modulators, out.modulators); !read) {
        return read;
    }

    if (auto read = ReadTable(source.modulationParameters, out.modulationParameters); !read) {
        return read;
    }

    return ReadTable(source.signalBuses, out.signalBuses);
}

Result<void> WriteSoundGraphReferences(ObjectRegistry& registry, const ObjectAccessContext& access,
                                       ObjectHandle graph, const SoundGraphReferenceTables& tables,
                                       bool& changed) noexcept {
    changed = false;
    auto borrowed = registry.Resolve<SoundGraph>(access, graph);
    auto value = borrowed ? borrowed.Value().Get() : Result<SoundGraph*>::Failure(borrowed.Error());
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    auto wrote = WriteTables(registry, access, graph, *value.Value(), tables, changed);
    if (changed) {
        // 빈 byte는 할당하지 않는다.
        if (auto cleared = value.Value()->SetProgramBytes({}); !cleared) {
            return cleared;
        }
    }

    return wrote;
}

Result<void> SyncSoundGraphReferences(const SoundGraphReferenceContext& context, ObjectHandle graph,
                                      bool& changed) noexcept {
    changed = false;
    if (context.registry == nullptr || context.opener == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Allocator& allocator = context.registry->ObjectAllocator();
    const auto document = [&](auto&& run) noexcept -> Result<void> {
        auto borrowed = context.registry->Resolve<SoundGraph>(context.access, graph);
        auto value =
            borrowed ? borrowed.Value().Get() : Result<SoundGraph*>::Failure(borrowed.Error());
        return value ? run(value.Value()->document) : Result<void>::Failure(value.Error());
    };

    // 패키지를 여는 동안 그래프를 빌리지 않는다.
    Array<Guid> roots(allocator);
    if (auto listed = document([&](const nodegraph::GraphDocument& source) noexcept {
            return CollectSoundGraphPatchIds(source, allocator, roots);
        });
        !listed) {
        return listed;
    }

    SoundGraphPatchSources patches(allocator);
    if (auto gathered = patches.Gather(roots.View(), *context.registry, context.access,
                                       context.opener, context.index, context.failure);
        !gathered) {
        return gathered;
    }

    SoundGraphReferenceIds ids(allocator);
    if (auto listed = document([&](const nodegraph::GraphDocument& source) noexcept {
            return CollectSoundGraphReferenceIds(source, allocator, ids, &patches);
        });
        !listed) {
        return listed;
    }

    SoundGraphReferenceTables tables(allocator);
    if (auto opened = OpenTables(context, ids, tables); !opened) {
        return opened;
    }

    return WriteSoundGraphReferences(*context.registry, context.access, graph, tables, changed);
}

Result<bool> SoundGraphReferencesInSync(ObjectRegistry& registry, const ObjectAccessContext& access,
                                        ObjectHandle graph, const SoundGraphPatchProvider& patches,
                                        const AssetIndex* index, AssetId& missing) noexcept {
    auto borrowed = registry.Resolve<SoundGraph>(access, graph);
    auto value = borrowed ? borrowed.Value().Get() : Result<SoundGraph*>::Failure(borrowed.Error());
    if (!value) {
        return Result<bool>::Failure(value.Error());
    }

    const SoundGraph& source = *value.Value();
    Allocator& allocator = registry.ObjectAllocator();
    SoundGraphReferenceIds ids(allocator);
    if (auto listed = CollectSoundGraphReferenceIds(source.document, allocator, ids, &patches);
        !listed) {
        return Result<bool>::Failure(listed.Error());
    }

    auto held = HoldsAll(registry, access, source.clips, ids.clips, index, missing);
    if (held && held.Value()) {
        held =
            HoldsAll(registry, access, source.waveTableBanks, ids.waveTableBanks, index, missing);
    }

    if (held && held.Value()) {
        held = HoldsAll(registry, access, source.modulators, ids.modulators, index, missing);
    }

    if (held && held.Value()) {
        held = HoldsAll(registry, access, source.modulationParameters, ids.modulationParameters,
                        index, missing);
    }

    if (held && held.Value()) {
        held = HoldsAll(registry, access, source.signalBuses, ids.signalBuses, index, missing);
    }

    return held;
}

#endif // ROCKS_WITH_EDITOR_DATA

} // namespace rocks::soundgraph
