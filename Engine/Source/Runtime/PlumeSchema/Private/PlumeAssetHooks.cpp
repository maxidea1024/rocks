#include <Base/Compiler.h>

#include <AssetRuntime/OutermostPackage.h>
#include <AssetRuntime/PackageHardDependencies.h>
#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/String.h>
#include <MaterialSchema/VertexInputUsage.h>
#include <Meta/GeneratedType.h>
#include <NodeGraph/NodePropertyReader.h>
#include <Plume/PlumeEmitter.generated.h>
#include <Plume/PlumeEmitter.h>
#include <Plume/PlumeEmitterVersion.generated.h>
#include <Plume/PlumeEmitterVersion.h>
#include <Plume/PlumeMeshRendererProperties.generated.h>
#include <Plume/PlumeMeshRendererProperties.h>
#include <Plume/PlumeMeshStaticSwitchMaterials.h>
#include <Plume/PlumeParameterCollection.generated.h>
#include <Plume/PlumeParameterCollection.h>
#include <Plume/PlumeRendererProperties.generated.h>
#include <Plume/PlumeRendererMaterialAccess.h>
#include <Plume/PlumeRendererMaterialParameters.h>
#include <Plume/PlumeRendererProperties.h>
#include <Plume/PlumeScript.generated.h>
#include <Plume/PlumeScript.h>
#include <Plume/PlumeScriptVersion.generated.h>
#include <Plume/PlumeScriptVariable.h>
#include <Plume/PlumeScriptVersion.h>
#include <Plume/PlumeSpriteRendererProperties.generated.h>
#include <Plume/PlumeSpriteRendererProperties.h>
#include <Plume/PlumeSystem.generated.h>
#include <Plume/PlumeSystem.h>
#include <Plume/PlumeSystemRenderers.h>
#include <PlumeSchema/PlumeCollectionReads.h>
#include <PlumeSchema/PlumeCollectionTags.h>
#include <PlumeSchema/PlumeCookOutTags.h>
#include <PlumeSchema/PlumeSavedStaticSwitches.h>
#include <PlumeSchema/PlumeStaticSwitchRecipe.h>
#include <PlumeSchema/PlumeAssetHooks.h>
#include <PlumeSchema/PlumeCallNodeProperties.generated.h>
#include <PlumeSchema/PlumeCallNodeProperties.h>

// Plume 에셋 타입 hook이다(Docs/Design/Plume/08-Simulation/08.22-Pu5hWorldAndComponent.ko.md
// 8.22.12절 PU5h3b2, PUD181 — cutout 텍스처는 10-Renderers/10.13-Pu6bCutoutBake.ko.md 10.13.5절
// PUD214).
namespace rocks {

namespace {

#if ROCKS_WITH_EDITOR_DATA
constexpr LogCategory LogPlumeAssetHooks{"Plume"};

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

// emitter 모든 버전 그래프와 인라인 스크립트의 호출 대상을 더한다.
Result<void> CollectEmitterScripts(const AssetTypeHookContext& context, ObjectHandle emitter,
                                   Allocator& allocator, Array<Guid>& out) noexcept {
    return WithValue<PlumeEmitter>(context, emitter, [&](const PlumeEmitter& value) noexcept {
        for (usize index = 0; index < value.versions.Size(); ++index) {
            auto collected = WithValue<PlumeEmitterVersion>(
                context, value.versions[index], [&](const PlumeEmitterVersion& version) noexcept {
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

// 시스템 패키지 안 slot 이미터 사본을 모은다 — 시스템 처리기가 굽고 컴파일하는 범위다(10.13.4절).
// 다른 패키지의 이미터와 빈 slot은 뺀다. Borrow는 slot 핸들을 모으는 동안만 쥔다.
Result<void> GatherOwnSlotEmitters(const AssetTypeHookContext& context,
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

        if (auto pushed = out.TryPushBack(emitter); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

// 시스템 그래프·인라인 스크립트와 패키지 안 slot 사본(모든 버전 그래프·인라인 스크립트)의 호출
// 대상이다. 사본은 시스템 컴파일이 함께 컴파일하므로 그 호출 대상도 시스템의 Build 의존이다
// (Docs/Design/Plume/12-GameplayIntegration/12.11-Pu11a1CollectionCompile.ko.md PUD533).
Result<void> CollectSystem(const AssetTypeHookContext& context, Allocator& allocator,
                           Array<Guid>& out) noexcept {
    auto own =
        WithValue<PlumeSystem>(context, context.object, [&](const PlumeSystem& value) noexcept {
            if (auto collected = CollectPlumeCallScripts(value.graph, allocator, out); !collected) {
                return collected;
            }

            return CollectInline(context, value.inlineScripts, allocator, out);
        });
    if (!own) {
        return own;
    }

    SystemAllocator scratch;
    Array<ObjectHandle> emitters(scratch);
    if (auto gathered = GatherOwnSlotEmitters(context, emitters); !gathered) {
        return gathered;
    }

    for (const ObjectHandle emitter : emitters) {
        if (auto collected = CollectEmitterScripts(context, emitter, allocator, out); !collected) {
            return collected;
        }
    }

    return Result<void>::Success();
}

Result<void> CollectEmitter(const AssetTypeHookContext& context, Allocator& allocator,
                            Array<Guid>& out) noexcept {
    return CollectEmitterScripts(context, context.object, allocator, out);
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

// 시스템 패키지 안 slot 이미터 사본마다 cutout 텍스처를 더한다.
Result<void> CollectSystemCutouts(const AssetTypeHookContext& context,
                                  Array<ObjectHandle>& out) noexcept {
    SystemAllocator scratch;
    Array<ObjectHandle> emitters(scratch);
    if (auto gathered = GatherOwnSlotEmitters(context, emitters); !gathered) {
        return gathered;
    }

    for (const ObjectHandle emitter : emitters) {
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

// all에 있고 kept·recipeSources에 없는 id를 key 값으로 낸다(all·kept는 GuidLess 순, recipeSources는
// 차례 없음). recipeSources는 남는 Mesh 렌더러의 static bool 레시피 원본이다 — 쿠킹이
// staticSwitchMaterials.original로 Hard 참조하므로 빠지는 id가
// 아니다(10.21-Pu7eRenderConnection.ko.md 10.21.6절 PU7e5b).
Result<void> AddDroppedAssets(AssetTagSink& sink, StringView key, Span<const AssetId> all,
                              Span<const AssetId> kept,
                              Span<const AssetId> recipeSources) noexcept {
    usize at = 0;
    for (const AssetId asset : all) {
        while (at < kept.Size() && GuidLess(kept[at].value, asset.value)) {
            ++at;
        }

        if (at < kept.Size() && kept[at] == asset) {
            continue;
        }

        bool source = false;
        for (const AssetId known : recipeSources) {
            source = source || known == asset;
        }

        if (source) {
            continue;
        }

        if (auto added = sink.AddAsset(key, asset); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// 저장 값 목록을 레시피 정규 목록으로 values에 모은다(비면 레시피 없음). 레시피에 쓸 수 없는
// 이름이면 Error 로그 뒤 InvalidArgument로 저장을 거부한다.
Result<void> CollectRecipeValues(const AssetTypeHookContext& context,
                                 const PlumeSystemRendererEntry& entry,
                                 const PlumeRendererMaterialParameters& parameters,
                                 Array<PlumeStaticSwitchValue>& values) noexcept {
    NamePool* names = context.registry.Names();
    if (names == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    usize bad = 0;
    if (auto made = PlumeCollectSavedStaticSwitches(*names, parameters.staticBoolParameters.View(),
                                                    values, &bad);
        !made) {
        if (made.Error() == ErrorCode::InvalidArgument) {
            Log::Error(LogPlumeAssetHooks,
                       "Plume system {Asset}: renderer {Renderer} of slot {Slot} has a static bool "
                       "binding {Binding} whose material parameter name cannot be used (';', '=', "
                       "'|', control characters and invalid UTF-8 are not allowed)",
                       context.asset, entry.renderer, entry.slot, bad);
        }

        return made;
    }

    return Result<void>::Success();
}

// material 에셋을 원본으로 하는 레시피 하나를 낸다(원본 패키지가 없거나 이 시스템 자신이면 내지
// 않는다). 같은 레시피는 sink가 하나로 합친다. sources가 있으면 낸 원본 id를 더한다.
Result<void> DeclareRecipe(const AssetTypeHookContext& context, AssetTagSink& sink,
                           ObjectHandle material, StringView recipe,
                           Array<AssetId>* sources = nullptr) noexcept {
    auto source = OutermostPackageId(context.registry, context.access, material);
    if (!source) {
        return Result<void>::Failure(source.Error());
    }

    if (source.Value().IsNull() || source.Value() == context.asset) {
        return Result<void>::Success();
    }

    if (sources != nullptr) {
        if (auto pushed = sources->TryPushBack(source.Value()); !pushed) {
            return pushed;
        }
    }

    return sink.AddDerivedAsset({PlumeStaticSwitchGeneratorName, source.Value(), recipe});
}

// 쿠킹에 남는 Sprite·Ribbon 렌더러의 static bool 머티리얼 레시피를 낸다(Docs/Design/Plume/
// 10-Renderers/10.19-Pu6dMaterialContract.ko.md 10.19.5절 "선언", Ribbon은 10.21.6절 — 정점 입력만
// 다르다): material이 비지 않았고 User binding이 없고 저장 값 목록이 비지 않을 때만이다.
Result<void> DeclareStaticSwitchMaterial(const AssetTypeHookContext& context, AssetTagSink& sink,
                                         const PlumeSystemRendererEntry& entry,
                                         const PlumeSingleMaterialFields& fields) noexcept {
    const ObjectHandle material = fields.material->Handle();
    const PlumeRendererMaterialParameters& parameters = *fields.parameters;
    if (material.IsNull() || !fields.userBinding->name.IsNone() ||
        parameters.staticBoolParameters.IsEmpty()) {
        return Result<void>::Success();
    }

    SystemAllocator scratch;
    Array<PlumeStaticSwitchValue> values(scratch);
    if (auto made = CollectRecipeValues(context, entry, parameters, values); !made) {
        return made;
    }

    if (values.IsEmpty()) {
        return Result<void>::Success();
    }

    String value(scratch);
    const StringView vertexInput =
        fields.ribbon ? material::PlumeRibbonVertexInputName : material::PlumeSpriteVertexInputName;
    if (auto encoded = EncodePlumeStaticSwitchRecipe(vertexInput, values.View(), value); !encoded) {
        return encoded;
    }

    return DeclareRecipe(context, sink, material, value.View());
}

// 쿠킹에 남는 Mesh 렌더러의 static bool 머티리얼 레시피를 낸다(10.21-Pu7eRenderConnection.ko.md
// 10.21.6절 PU7e5b, PUD470): 쓰는 슬롯 머티리얼(explicit 덮어쓰기 반영 —
// PlumeCollectMeshStaticSwitchMaterials — 에디터 메시의 materialSlots 전부)마다 정점 입력 PlumeMesh
// 레시피 하나다. User 메시는 레시피를
// 내지 않는다(쿠킹이 Warning — PUO61). 메시를 읽을 수 없으면 그 오류로 저장을 거부한다. 낸 원본
// id를 sources에 더한다(쿠킹 제외 태그에서 뺀다).
Result<void> DeclareMeshStaticSwitchMaterials(const AssetTypeHookContext& context,
                                              AssetTagSink& sink,
                                              const PlumeSystemRendererEntry& entry,
                                              const PlumeMeshRendererProperties& mesh,
                                              Array<AssetId>& sources) noexcept {
    if (mesh.materialParameters.staticBoolParameters.IsEmpty()) {
        return Result<void>::Success();
    }

    SystemAllocator scratch;
    Array<PlumeStaticSwitchValue> values(scratch);
    if (auto made = CollectRecipeValues(context, entry, mesh.materialParameters, values); !made) {
        return made;
    }

    if (values.IsEmpty()) {
        return Result<void>::Success();
    }

    String value(scratch);
    if (auto encoded =
            EncodePlumeStaticSwitchRecipe(material::PlumeMeshVertexInputName, values.View(), value);
        !encoded) {
        return encoded;
    }

    Array<ObjectHandle> materials(scratch);
    if (auto collected = PlumeCollectMeshStaticSwitchMaterials(context.registry, context.access,
                                                               mesh, materials);
        !collected) {
        Log::Error(
            LogPlumeAssetHooks,
            "Plume system {Asset}: mesh renderer {Renderer} of slot {Slot} has static bool "
            "bindings but its meshes cannot be read ({Error}); open the meshes and save again",
            context.asset, entry.renderer, entry.slot, collected.Error());
        return collected;
    }

    for (const ObjectHandle& material : materials) {
        if (auto declared = DeclareRecipe(context, sink, material, value.View(), &sources);
            !declared) {
            return declared;
        }
    }

    return Result<void>::Success();
}

// 스크립트 모든 버전의 그래프와 Binding 모드 변수의 defaultBinding 이름에서 컬렉션 읽기를 모은다
// (12.11.8절 — 컴파일 키와 같은 규칙).
Result<void> ReadScriptCollections(const AssetTypeHookContext& context, ObjectHandle script,
                                   NamePool& names, Allocator& allocator,
                                   Array<String>& out) noexcept {
    return WithValue<PlumeScript>(context, script, [&](const PlumeScript& value) noexcept {
        for (usize index = 0; index < value.versions.Size(); ++index) {
            auto read = WithValue<PlumeScriptVersion>(
                context, value.versions[index], [&](const PlumeScriptVersion& version) noexcept {
                    if (auto graph = CollectPlumeCollectionReads(version.graph, allocator, out);
                        !graph) {
                        return graph;
                    }

                    for (const PlumeScriptVariable& variable : version.variables) {
                        if (variable.defaultMode != PlumeDefaultMode::Binding ||
                            variable.defaultBinding.IsNone()) {
                            continue;
                        }

                        auto lease = names.Acquire(variable.defaultBinding);
                        if (!lease) {
                            return Result<void>::Failure(lease.Error());
                        }

                        if (auto added =
                                AddPlumeCollectionRead(lease.Value().View(), allocator, out);
                            !added) {
                            return added;
                        }
                    }

                    return Result<void>::Success();
                });
            if (!read) {
                return read;
            }
        }

        return Result<void>::Success();
    });
}

// 인라인 스크립트 목록의 컬렉션 읽기를 모은다.
Result<void> ReadInlineCollections(const AssetTypeHookContext& context,
                                   const ObjectRefArray<PlumeScript>& scripts, NamePool& names,
                                   Allocator& allocator, Array<String>& out) noexcept {
    for (usize index = 0; index < scripts.Size(); ++index) {
        if (auto read = ReadScriptCollections(context, scripts[index], names, allocator, out);
            !read) {
            return read;
        }
    }

    return Result<void>::Success();
}

// 모은 namespace를 byte 순으로 PlumeCollectionRead 태그로 내고 표지 PlumeCollectionReadVersion을
// 낸다(읽기가 없어도 — 12.11.3절).
Result<void> AddCollectionReadTags(AssetTagSink& sink, Array<String>& spaces) noexcept {
    SortPlumeCollectionReads(spaces);
    for (const String& space : spaces) {
        if (auto added = sink.Add(PlumeCollectionReadTagKey, space.View()); !added) {
            return added;
        }
    }

    return sink.Add(PlumeCollectionReadVersionTagKey, PlumeCollectionReadVersionValue);
}

// 시스템이 읽을 수 있는 컬렉션 태그다. 범위: 시스템 그래프, 인라인 스크립트(모든 버전), 패키지 안
// slot 사본(모든 버전 그래프와 그 인라인 스크립트) — 시스템 컴파일이 보는 문서 전부. 호출하는
// 외부 스크립트는 그 스크립트 자신의 태그가 맡는다(쿠킹 걷기가 Build 의존을 따라간다).
Result<void> AddSystemCollectionReads(const AssetTypeHookContext& context,
                                      AssetTagSink& sink) noexcept {
    NamePool* names = context.registry.Names();
    if (names == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    SystemAllocator scratch;
    Array<String> spaces(scratch);
    auto own =
        WithValue<PlumeSystem>(context, context.object, [&](const PlumeSystem& value) noexcept {
            if (auto graph = CollectPlumeCollectionReads(value.graph, scratch, spaces); !graph) {
                return graph;
            }

            return ReadInlineCollections(context, value.inlineScripts, *names, scratch, spaces);
        });
    if (!own) {
        return own;
    }

    Array<ObjectHandle> emitters(scratch);
    if (auto gathered = GatherOwnSlotEmitters(context, emitters); !gathered) {
        return gathered;
    }

    for (const ObjectHandle emitter : emitters) {
        auto read =
            WithValue<PlumeEmitter>(context, emitter, [&](const PlumeEmitter& value) noexcept {
                for (usize index = 0; index < value.versions.Size(); ++index) {
                    auto version = WithValue<PlumeEmitterVersion>(
                        context, value.versions[index],
                        [&](const PlumeEmitterVersion& emitterVersion) noexcept {
                            if (auto graph = CollectPlumeCollectionReads(emitterVersion.graph,
                                                                         scratch, spaces);
                                !graph) {
                                return graph;
                            }

                            return ReadInlineCollections(context, emitterVersion.inlineScripts,
                                                         *names, scratch, spaces);
                        });
                    if (!version) {
                        return version;
                    }
                }

                return Result<void>::Success();
            });
        if (!read) {
            return read;
        }
    }

    return AddCollectionReadTags(sink, spaces);
}

// 스크립트 에셋 태그다: 모든 버전의 컬렉션 읽기와 표지(12.11.3절).
Result<void> ScriptTags(const AssetTypeHookContext& context, AssetTagSink& sink) noexcept {
    if (auto base = context.CallBaseTags(sink); !base) {
        return base;
    }

    NamePool* names = context.registry.Names();
    if (names == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    SystemAllocator scratch;
    Array<String> spaces(scratch);
    if (auto read = ReadScriptCollections(context, context.object, *names, scratch, spaces);
        !read) {
        return read;
    }

    return AddCollectionReadTags(sink, spaces);
}

// 컬렉션 에셋 태그다: PlumeCollectionNamespace = ASCII 소문자 namespace(비면 내지 않는다 —
// 12.11.3절). 잘못된 namespace('.' 포함 등)도 그대로 낸다 — 쿠킹 찾기가 검사해 거부한다.
Result<void> CollectionTags(const AssetTypeHookContext& context, AssetTagSink& sink) noexcept {
    if (auto base = context.CallBaseTags(sink); !base) {
        return base;
    }

    NamePool* names = context.registry.Names();
    if (names == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    SystemAllocator scratch;
    Array<String> spaces(scratch);
    auto read = WithValue<PlumeParameterCollection>(
        context, context.object, [&](const PlumeParameterCollection& value) noexcept {
            if (value.collectionNamespace.IsNone()) {
                return Result<void>::Success();
            }

            auto lease = names->Acquire(value.collectionNamespace);
            if (!lease) {
                return Result<void>::Failure(lease.Error());
            }

            return AddPlumeCollectionSpace(lease.Value().View(), scratch, spaces);
        });
    if (!read) {
        return read;
    }

    for (const String& space : spaces) {
        if (auto added = sink.Add(PlumeCollectionNamespaceTagKey, space.View()); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// 렌더러 쿠킹 제외 판정에 쓰는 렌더러 값이다.
struct SystemTagRenderer {
    ObjectHandle handle{};
    bool enabled = true;
    bool sprite = false;
    bool ribbon = false;
    bool mesh = false;
    // enabledBinding이 묶였고 저장 칸 resolvedStaticEnabled가 거짓이다(10.19.4.4절).
    bool staticFalse = false;
};

// 시스템 태그다(Docs/Design/Plume/10-Renderers/10.19-Pu6dMaterialContract.ko.md 10.19.3절·
// 10.19.4.2절). 범위는 CollectPlumeSystemRenderers(쿠킹 처리기와 같다).
// - VertexInputType=PlumeSprite·PlumeRibbon: 켜진 Sprite·Ribbon 렌더러가 하나라도 있으면 종류마다
//   한 번(프로파일 설정을 모르는 저장 때라, 설정이 거짓이어도 남는 렌더러 기준 — 덜 빼는 쪽).
// - MeshVertexInputType=PlumeMesh: 켜진 Mesh 렌더러가 하나라도 있으면 한 번(10.21.6절 — 시스템이
//   Hard로 참조하는 메시의 슬롯 머티리얼과 머티리얼 모두가 사용 대상, MaterialCook 유도).
// - PlumeCookOutDisabled·PlumeCookOutStatic: 빠지는 렌더러만 참조하는 Hard 의존 id(쿠킹 구성 —
//   CollectPackageHardDependencies를 제외 없이·제외해 부른 차이). 남는 Mesh 렌더러의 static bool
//   레시피 원본은 빼지 않는다(쿠킹이 Hard 참조 — 10.21.6절 PU7e5b).
// - PlumeCookOutVersion: 늘 낸다.
// - PlumeCollectionRead·PlumeCollectionReadVersion: AddSystemCollectionReads(12.11.3절).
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

    Array<ObjectHandle> disabled(scratch);
    Array<ObjectHandle> staticDisabled(scratch);
    Array<AssetId> meshSources(scratch);
    bool sprite = false;
    bool ribbon = false;
    bool mesh = false;
    for (const PlumeSystemRendererEntry& entry : renderers) {
        SystemTagRenderer renderer;
        renderer.handle = entry.handle;
        auto read = WithValue<PlumeRendererProperties>(
            context, entry.handle, [&](const PlumeRendererProperties& properties) noexcept {
                renderer.enabled = properties.enabled;
                renderer.sprite = properties.AsSprite() != nullptr;
                renderer.ribbon = properties.AsRibbon() != nullptr;
                renderer.mesh = properties.AsMesh() != nullptr;
                renderer.staticFalse = !properties.enabledBinding.rootName.IsEmpty() &&
                                       properties.resolvedStaticEnabled.HasValue() &&
                                       !properties.resolvedStaticEnabled.Value();
                // 레시피는 프로파일 설정이 참인 쪽(조건 2 렌더러가 빠지는 쪽)으로만 낸다(PUD449).
                if (!renderer.enabled || renderer.staticFalse) {
                    return Result<void>::Success();
                }

                if (const PlumeMeshRendererProperties* mesh = properties.AsMesh()) {
                    return DeclareMeshStaticSwitchMaterials(context, sink, entry, *mesh,
                                                            meshSources);
                }

                PlumeSingleMaterialFields fields;
                if (!PlumeSingleMaterialOf(properties, fields)) {
                    return Result<void>::Success();
                }

                return DeclareStaticSwitchMaterial(context, sink, entry, fields);
            });
        if (!read) {
            return read;
        }

        sprite = sprite || (renderer.enabled && renderer.sprite);
        ribbon = ribbon || (renderer.enabled && renderer.ribbon);
        mesh = mesh || (renderer.enabled && renderer.mesh);
        if (!renderer.enabled) {
            if (auto pushed = disabled.TryPushBack(renderer.handle); !pushed) {
                return pushed;
            }
        }

        if (!renderer.enabled || renderer.staticFalse) {
            if (auto pushed = staticDisabled.TryPushBack(renderer.handle); !pushed) {
                return pushed;
            }
        }
    }

    if (sprite) {
        if (auto added =
                sink.Add(material::VertexInputTypeTagKey, material::PlumeSpriteVertexInputName);
            !added) {
            return added;
        }
    }

    if (ribbon) {
        if (auto added =
                sink.Add(material::VertexInputTypeTagKey, material::PlumeRibbonVertexInputName);
            !added) {
            return added;
        }
    }

    if (mesh) {
        if (auto added =
                sink.Add(material::MeshVertexInputTypeTagKey, material::PlumeMeshVertexInputName);
            !added) {
            return added;
        }
    }

    if (!staticDisabled.IsEmpty()) {
        auto package = context.registry.GetOutermost(context.access, context.object);
        if (!package) {
            return Result<void>::Failure(package.Error());
        }

        Array<AssetId> all(scratch);
        if (auto collected =
                CollectPackageHardDependencies(scratch, context.registry, context.access,
                                               package.Value(), PackageKind::Cooked, {}, all);
            !collected) {
            return collected;
        }

        Array<AssetId> kept(scratch);
        if (!disabled.IsEmpty()) {
            if (auto collected = CollectPackageHardDependencies(
                    scratch, context.registry, context.access, package.Value(), PackageKind::Cooked,
                    disabled.View(), kept);
                !collected) {
                return collected;
            }

            if (auto added = AddDroppedAssets(sink, PlumeCookOutDisabledTagKey, all.View(),
                                              kept.View(), meshSources.View());
                !added) {
                return added;
            }
        }

        if (auto collected = CollectPackageHardDependencies(
                scratch, context.registry, context.access, package.Value(), PackageKind::Cooked,
                staticDisabled.View(), kept);
            !collected) {
            return collected;
        }

        if (auto added = AddDroppedAssets(sink, PlumeCookOutStaticTagKey, all.View(), kept.View(),
                                          meshSources.View());
            !added) {
            return added;
        }
    }

    if (auto reads = AddSystemCollectionReads(context, sink); !reads) {
        return reads;
    }

    return sink.Add(PlumeCookOutVersionTagKey, PlumeCookOutVersionValue);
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
        {GeneratedType<PlumeScript>::Id(), &ScriptTags,
         &CallBuildDependencies<&CollectOwnScript, &CollectNoCutouts>},
        {GeneratedType<PlumeParameterCollection>::Id(), &CollectionTags, nullptr},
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
