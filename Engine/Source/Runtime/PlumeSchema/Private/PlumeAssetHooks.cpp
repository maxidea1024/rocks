#include <Base/Compiler.h>
#include <Core/Algorithms.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Meta/GeneratedType.h>
#include <NodeGraph/NodePropertyReader.h>
#include <Plume/PlumeEmitter.generated.h>
#include <Plume/PlumeEmitter.h>
#include <Plume/PlumeEmitterVersion.generated.h>
#include <Plume/PlumeEmitterVersion.h>
#include <Plume/PlumeScript.generated.h>
#include <Plume/PlumeScript.h>
#include <Plume/PlumeScriptVersion.generated.h>
#include <Plume/PlumeScriptVersion.h>
#include <Plume/PlumeSystem.generated.h>
#include <Plume/PlumeSystem.h>
#include <PlumeSchema/PlumeAssetHooks.h>
#include <PlumeSchema/PlumeCallNodeProperties.generated.h>
#include <PlumeSchema/PlumeCallNodeProperties.h>

// Plume 에셋 타입 hook이다(Docs/Design/Plume/08-Simulation/08.22-Pu5hWorldAndComponent.ko.md
// 8.22.12절 PU5h3b2, PUD181).
namespace rocks {

namespace {

#if ROCKS_WITH_EDITOR_DATA
// handle의 T 값을 빌려 function(const T&)을 부른다.
template <class T, class Function>
Result<void> WithValue(const AssetTypeHookContext& context, ObjectHandle handle,
                       Function&& function) noexcept {
    auto borrow = context.registry.Resolve<T>(context.access, handle);
    if (!borrow) {
        return Result<void>::Failure(borrow.Error());
    }

    auto pointer = borrow.Value().Get();
    if (!pointer) {
        return Result<void>::Failure(pointer.Error());
    }

    return function(*pointer.Value());
}

// 스크립트 버전 그래프 전부의 호출 대상을 더한다.
Result<void> CollectScript(const AssetTypeHookContext& context, ObjectHandle script,
                           Allocator& allocator, Array<Guid>& out) noexcept {
    return WithValue<PlumeScript>(context, script, [&](const PlumeScript& value) noexcept {
        for (usize index = 0; index < value.versions.Size(); ++index) {
            auto collected = WithValue<PlumeScriptVersion>(
                context, value.versions[index], [&](const PlumeScriptVersion& version) noexcept {
                    return CollectPlumeCallScripts(version.graph, allocator, out);
                });
            if (!collected) {
                return collected;
            }
        }

        return Result<void>::Success();
    });
}

// 인라인 스크립트 목록의 호출 대상을 더한다.
Result<void> CollectInline(const AssetTypeHookContext& context,
                           const ObjectRefArray<PlumeScript>& scripts, Allocator& allocator,
                           Array<Guid>& out) noexcept {
    for (usize index = 0; index < scripts.Size(); ++index) {
        if (auto collected = CollectScript(context, scripts[index], allocator, out); !collected) {
            return collected;
        }
    }

    return Result<void>::Success();
}

Result<void> CollectSystem(const AssetTypeHookContext& context, Allocator& allocator,
                           Array<Guid>& out) noexcept {
    return WithValue<PlumeSystem>(context, context.object, [&](const PlumeSystem& value) noexcept {
        if (auto collected = CollectPlumeCallScripts(value.graph, allocator, out); !collected) {
            return collected;
        }

        return CollectInline(context, value.inlineScripts, allocator, out);
    });
}

Result<void> CollectEmitter(const AssetTypeHookContext& context, Allocator& allocator,
                            Array<Guid>& out) noexcept {
    return WithValue<PlumeEmitter>(
        context, context.object, [&](const PlumeEmitter& value) noexcept {
            for (usize index = 0; index < value.versions.Size(); ++index) {
                auto collected = WithValue<PlumeEmitterVersion>(
                    context, value.versions[index],
                    [&](const PlumeEmitterVersion& version) noexcept {
                        if (auto graph = CollectPlumeCallScripts(version.graph, allocator, out);
                            !graph) {
                            return graph;
                        }

                        return CollectInline(context, version.inlineScripts, allocator, out);
                    });
                if (!collected) {
                    return collected;
                }
            }

            return Result<void>::Success();
        });
}

Result<void> CollectOwnScript(const AssetTypeHookContext& context, Allocator& allocator,
                              Array<Guid>& out) noexcept {
    return CollectScript(context, context.object, allocator, out);
}

using Collector = Result<void> (*)(const AssetTypeHookContext&, Allocator&, Array<Guid>&) noexcept;

// 모은 호출 대상(자기 제외)을 Build 의존으로 더한다.
template <Collector Collect>
Result<void> CallBuildDependencies(const AssetTypeHookContext& context,
                                   AssetDependencySink& sink) noexcept {
    if (auto base = context.CallBaseBuildDependencies(sink); !base) {
        return base;
    }

    SystemAllocator scratch;
    Array<Guid> scripts(scratch);
    if (auto collected = Collect(context, scratch, scripts); !collected) {
        return collected;
    }

    SortUniquePlumeCallScripts(scripts);
    for (const Guid& script : scripts) {
        if (script == context.asset.value) {
            continue;
        }

        if (auto added = sink.Add(AssetId{script}); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}
#endif

} // namespace

Result<void> CollectPlumeCallScripts(const nodegraph::GraphDocument& document, Allocator& allocator,
                                     Array<Guid>& out) noexcept {
    const TypeSchema& schema = GeneratedType<PlumeCallNodeProperties>::Schema();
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

            auto script = reader.Value().ReadGuid("script", Guid{});
            if (!script) {
                return Result<void>::Failure(script.Error());
            }

            if (script.Value() != Guid{}) {
                if (auto added = out.TryPushBack(script.Value()); !added) {
                    return added;
                }
            }
        }
    }

    return Result<void>::Success();
}

void SortUniquePlumeCallScripts(Array<Guid>& ids) noexcept {
    algo::Sort(ids.View(),
               [](const Guid& left, const Guid& right) noexcept { return GuidLess(left, right); });
    usize kept = 0;
    for (usize index = 0; index < ids.Size(); ++index) {
        if (kept == 0 || !(ids[kept - 1] == ids[index])) {
            ids[kept++] = ids[index];
        }
    }

    while (ids.Size() > kept) {
        (void)ids.TryPopBack();
    }
}

Result<void> RegisterPlumeAssetHooks(AssetTypeHookTable& table,
                                     Array<AssetTypeHookRegistration>& out) noexcept {
#if ROCKS_WITH_EDITOR_DATA
    struct Entry {
        TypeId type;
        AssetBuildDependencyHook hook;
    };

    const Entry entries[] = {
        {GeneratedType<PlumeSystem>::Id(), &CallBuildDependencies<&CollectSystem>},
        {GeneratedType<PlumeEmitter>::Id(), &CallBuildDependencies<&CollectEmitter>},
        {GeneratedType<PlumeScript>::Id(), &CallBuildDependencies<&CollectOwnScript>},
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
