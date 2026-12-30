#include <Base/Compiler.h>
#include <Core/Algorithms.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Meta/GeneratedType.h>
#include <NodeGraph/NodePropertyReader.h>
#include <SoundGraph/SoundGraph.generated.h>
#include <SoundGraph/SoundGraph.h>
#include <SoundGraph/SoundGraphAssetHooks.h>
#include <SoundGraph/SoundGraphPatch.generated.h>
#include <SoundGraph/SoundGraphPatch.h>
#include <SoundGraph/SoundGraphRecords.generated.h>
#include <SoundGraph/SoundGraphRecords.h>

// SoundGraph 에셋 타입 hook이다(Docs/Design/AudioSystem 3.57.46절).
namespace rocks {

namespace {

#if ROCKS_WITH_EDITOR_DATA

// 문서가 부르는 Patch를 Build 의존으로 더한다(자기 참조는 건너뛴다 — 컴파일이 RecursivePatch로
// 진단한다).
template <typename T>
Result<void> PatchBuildDependencies(const AssetTypeHookContext& context,
                                    AssetDependencySink& sink) noexcept {
    if (auto base = context.CallBaseBuildDependencies(sink); !base) {
        return base;
    }

    auto borrow = context.registry.Resolve<T>(context.access, context.object);
    if (!borrow) {
        return Result<void>::Failure(borrow.Error());
    }

    auto pointer = borrow.Value().Get();
    if (!pointer) {
        return Result<void>::Failure(pointer.Error());
    }

    SystemAllocator scratch;
    Array<Guid> patches(scratch);
    if (auto collected = CollectSoundGraphPatchIds(pointer.Value()->document, scratch, patches);
        !collected) {
        return collected;
    }

    for (const Guid& patch : patches) {
        if (patch == context.asset.value) {
            continue;
        }

        if (auto added = sink.Add(AssetId{patch}); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

#endif

} // namespace

Result<void> CollectSoundGraphPatchIds(const nodegraph::GraphDocument& document,
                                       Allocator& allocator, Array<Guid>& out) noexcept {
    out.Clear();
    const TypeSchema& schema = GeneratedType<soundgraph::SoundPatchProperties>::Schema();
    for (const nodegraph::Graph& graph : document.graphs) {
        for (const nodegraph::GraphNode& node : graph.nodes) {
            const Span<const uint8> bytes = node.properties.bytes.View();
            if (bytes.IsEmpty()) {
                continue;
            }

            auto reader = nodegraph::NodePropertyReader::Open(allocator, bytes, schema);
            if (!reader) {
                if (reader.Error() == ErrorCode::TypeMismatch) {
                    continue;
                }

                return Result<void>::Failure(reader.Error());
            }

            auto patch = reader.Value().ReadGuid("patch", Guid{});
            if (!patch) {
                return Result<void>::Failure(patch.Error());
            }

            if (patch.Value() != Guid{}) {
                if (auto added = out.TryPushBack(patch.Value()); !added) {
                    return added;
                }
            }
        }
    }

    algo::Sort(out.View(),
               [](const Guid& left, const Guid& right) noexcept { return GuidLess(left, right); });
    usize kept = 0;
    for (usize index = 0; index < out.Size(); ++index) {
        if (kept == 0 || !(out[kept - 1] == out[index])) {
            out[kept++] = out[index];
        }
    }

    while (out.Size() > kept) {
        (void)out.TryPopBack();
    }

    return Result<void>::Success();
}

Result<void> RegisterSoundGraphAssetHooks(AssetTypeHookTable& table,
                                          Array<AssetTypeHookRegistration>& out) noexcept {
#if ROCKS_WITH_EDITOR_DATA
    struct Entry {
        TypeId type;
        AssetBuildDependencyHook hook;
    };

    const Entry entries[] = {
        {GeneratedType<SoundGraph>::Id(), &PatchBuildDependencies<SoundGraph>},
        {GeneratedType<SoundGraphPatch>::Id(), &PatchBuildDependencies<SoundGraphPatch>},
    };

    const usize first = out.Size();
    for (const Entry& entry : entries) {
        AssetTypeHooks hooks;
        hooks.buildDependencies = entry.hook;
        auto registered = table.Register(entry.type, hooks);
        Result<void> pushed = registered ? out.TryPushBack(Move(registered.Value()))
                                         : Result<void>::Failure(registered.Error());
        if (!pushed) {
            while (out.Size() > first) {
                (void)out.TryPopBack();
            }

            return pushed;
        }
    }
#else
    (void)table;
    (void)out;
#endif

    return Result<void>::Success();
}

} // namespace rocks
