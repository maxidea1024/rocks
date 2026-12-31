#include <Base/Compiler.h>

#include <AssetRuntime/OutermostPackage.h>
#include <Core/Algorithms.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <MaterialSchema/VertexInputUsage.h>
#include <Meta/GeneratedType.h>
#include <NodeGraph/NodePropertyReader.h>
#include <Plume/PlumeEmitter.generated.h>
#include <Plume/PlumeEmitter.h>
#include <Plume/PlumeEmitterVersion.generated.h>
#include <Plume/PlumeEmitterVersion.h>
#include <Plume/PlumeRendererProperties.generated.h>
#include <Plume/PlumeRendererProperties.h>
#include <Plume/PlumeScript.generated.h>
#include <Plume/PlumeScript.h>
#include <Plume/PlumeScriptVersion.generated.h>
#include <Plume/PlumeScriptVersion.h>
#include <Plume/PlumeSpriteRendererProperties.generated.h>
#include <Plume/PlumeSpriteRendererProperties.h>
#include <Plume/PlumeSystem.generated.h>
#include <Plume/PlumeSystem.h>
#include <Plume/PlumeSystemRenderers.h>
#include <PlumeSchema/PlumeAssetHooks.h>
#include <PlumeSchema/PlumeCallNodeProperties.generated.h>
#include <PlumeSchema/PlumeCallNodeProperties.h>

// Plume 에셋 타입 hook이다(Docs/Design/Plume/08-Simulation/08.22-Pu5hWorldAndComponent.ko.md
// 8.22.12절 PU5h3b2, PUD181 — cutout 텍스처는 10-Renderers/10.13-Pu6bCutoutBake.ko.md 10.13.5절
// PUD214).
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

// emitter 모든 버전의 Sprite 렌더러 cutoutTexture(빈 참조와 빈 렌더러 항목 제외)를 더한다.
Result<void> CollectEmitterCutouts(const AssetTypeHookContext& context, ObjectHandle emitter,
                                   Array<ObjectHandle>& out) noexcept {
    return WithValue<PlumeEmitter>(context, emitter, [&](const PlumeEmitter& value) noexcept {
        for (usize index = 0; index < value.versions.Size(); ++index) {
            auto collected = WithValue<PlumeEmitterVersion>(
                context, value.versions[index], [&](const PlumeEmitterVersion& version) noexcept {
                    for (usize at = 0; at < version.renderers.Size(); ++at) {
                        const ObjectHandle renderer = version.renderers[at];
                        if (renderer.IsNull()) {
                            continue;
                        }

                        auto pushed = WithValue<PlumeRendererProperties>(
                            context, renderer,
                            [&](const PlumeRendererProperties& properties) noexcept {
                                const PlumeSpriteRendererProperties* sprite = properties.AsSprite();
                                if (sprite == nullptr || sprite->cutoutTexture.Handle().IsNull()) {
                                    return Result<void>::Success();
                                }

                                return out.TryPushBack(sprite->cutoutTexture.Handle());
                            });
                        if (!pushed) {
                            return pushed;
                        }
                    }

                    return Result<void>::Success();
                });
            if (!collected) {
                return collected;
            }
        }

        return Result<void>::Success();
    });
}

Result<void> CollectOwnEmitterCutouts(const AssetTypeHookContext& context,
                                      Array<ObjectHandle>& out) noexcept {
    return CollectEmitterCutouts(context, context.object, out);
}

// 시스템 패키지 안 slot 이미터 사본마다 cutout 텍스처를 더한다(Borrow는 slot 핸들을 모으는
// 동안만).
Result<void> CollectSystemCutouts(const AssetTypeHookContext& context,
                                  Array<ObjectHandle>& out) noexcept {
    SystemAllocator scratch;
    Array<ObjectHandle> emitters(scratch);
    auto gathered =
        WithValue<PlumeSystem>(context, context.object, [&](const PlumeSystem& value) noexcept {
            for (usize index = 0; index < value.emitters.Size(); ++index) {
                const ObjectHandle emitter = value.emitters[index].emitter.Handle();
                if (emitter.IsNull()) {
                    continue;
                }

                if (auto pushed = emitters.TryPushBack(emitter); !pushed) {
                    return pushed;
                }
            }

            return Result<void>::Success();
        });
    if (!gathered) {
        return gathered;
    }

    // 시스템 패키지 안 사본만 본다 — 시스템 처리기가 굽는 범위와 같다(10.13.4절).
    auto self = context.registry.GetOutermost(context.access, context.object);
    if (!self) {
        return Result<void>::Failure(self.Error());
    }

    for (const ObjectHandle emitter : emitters) {
        auto outermost = context.registry.GetOutermost(context.access, emitter);
        if (!outermost) {
            return Result<void>::Failure(outermost.Error());
        }

        if (outermost.Value() != self.Value()) {
            continue;
        }

        if (auto collected = CollectEmitterCutouts(context, emitter, out); !collected) {
            return collected;
        }
    }

    return Result<void>::Success();
}

Result<void> CollectNoCutouts(const AssetTypeHookContext& context,
                              Array<ObjectHandle>& out) noexcept {
    (void)context;
    (void)out;
    return Result<void>::Success();
}

using Collector = Result<void> (*)(const AssetTypeHookContext&, Allocator&, Array<Guid>&) noexcept;
using CutoutCollector = Result<void> (*)(const AssetTypeHookContext&,
                                         Array<ObjectHandle>&) noexcept;

// 텍스처 handle들의 패키지 id(자기 패키지 — 바깥 끝 객체로 판정, 패키지 밖 Null id 제외)를 ids에
// 더한다. 복제는 context.asset이 사본 id이고 object는 원본이라 id 비교로는 원본 패키지가 붙는다
// (TP4 TextureBuildDependencies와 같다).
Result<void> AppendCutoutPackages(const AssetTypeHookContext& context,
                                  Span<const ObjectHandle> textures, Array<Guid>& ids) noexcept {
    if (textures.IsEmpty()) {
        return Result<void>::Success();
    }

    auto self = context.registry.GetOutermost(context.access, context.object);
    if (!self) {
        return Result<void>::Failure(self.Error());
    }

    for (const ObjectHandle texture : textures) {
        auto target = context.registry.GetOutermost(context.access, texture);
        if (!target) {
            return Result<void>::Failure(target.Error());
        }

        if (target.Value() == self.Value()) {
            continue;
        }

        auto id = OutermostPackageId(context.registry, context.access, texture);
        if (!id) {
            return Result<void>::Failure(id.Error());
        }

        if (id.Value().IsNull()) {
            continue;
        }

        if (auto pushed = ids.TryPushBack(id.Value().value); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

// 모은 호출 대상과 cutout 텍스처 패키지(자기 제외)를 Build 의존으로 더한다.
template <Collector Collect, CutoutCollector CollectCutouts>
Result<void> CallBuildDependencies(const AssetTypeHookContext& context,
                                   AssetDependencySink& sink) noexcept {
    if (auto base = context.CallBaseBuildDependencies(sink); !base) {
        return base;
    }

    SystemAllocator scratch;
    Array<Guid> ids(scratch);
    if (auto collected = Collect(context, scratch, ids); !collected) {
        return collected;
    }

    Array<ObjectHandle> textures(scratch);
    if (auto collected = CollectCutouts(context, textures); !collected) {
        return collected;
    }

    if (auto appended = AppendCutoutPackages(context, textures.View(), ids); !appended) {
        return appended;
    }

    SortUniquePlumeCallScripts(ids);
    for (const Guid& id : ids) {
        if (id == context.asset.value) {
            continue;
        }

        if (auto added = sink.Add(AssetId{id}); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// 시스템 태그다(Docs/Design/Plume/10-Renderers/10.19-Pu6dMaterialContract.ko.md 10.19.3절 PU6d1):
// 쿠킹 범위(CollectPlumeSystemRenderers)에 켜진 Sprite 렌더러가 있으면 머티리얼 사용 대상 유도
// 태그 VertexInputType=PlumeSprite를 한 번 낸다(PUD443).
Result<void> SystemTags(const AssetTypeHookContext& context, AssetTagSink& sink) noexcept {
    if (auto base = context.CallBaseTags(sink); !base) {
        return base;
    }

    SystemAllocator scratch;
    Array<PlumeSystemRendererEntry> renderers(scratch);
    if (auto collected = CollectPlumeSystemRenderers(context.registry, context.access,
                                                     context.object, renderers);
        !collected) {
        return collected;
    }

    bool sprite = false;
    for (const PlumeSystemRendererEntry& entry : renderers) {
        auto read = WithValue<PlumeRendererProperties>(
            context, entry.handle, [&](const PlumeRendererProperties& properties) noexcept {
                sprite = sprite || (properties.enabled && properties.AsSprite() != nullptr);
                return Result<void>::Success();
            });
        if (!read) {
            return read;
        }

        if (sprite) {
            break;
        }
    }

    if (!sprite) {
        return Result<void>::Success();
    }

    return sink.Add(material::VertexInputTypeTagKey, material::PlumeSpriteVertexInputName);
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
        AssetTagHook tags;
        AssetBuildDependencyHook hook;
    };

    const Entry entries[] = {
        {GeneratedType<PlumeSystem>::Id(), &SystemTags,
         &CallBuildDependencies<&CollectSystem, &CollectSystemCutouts>},
        {GeneratedType<PlumeEmitter>::Id(), nullptr,
         &CallBuildDependencies<&CollectEmitter, &CollectOwnEmitterCutouts>},
        {GeneratedType<PlumeScript>::Id(), nullptr,
         &CallBuildDependencies<&CollectOwnScript, &CollectNoCutouts>},
    };

    const usize first = out.Size();
    for (const Entry& entry : entries) {
        AssetTypeHooks hooks;
        hooks.tags = entry.tags;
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
