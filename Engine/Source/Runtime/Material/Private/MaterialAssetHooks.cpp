#include <Base/Compiler.h>
#include <Base/TypeTraits.h>
#include <Core/Move.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/PackageFormat.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <Material/MaterialAggregate.generated.h>
#include <Material/MaterialAggregate.h>
#include <Material/MaterialAggregateAttribute.generated.h>
#include <Material/MaterialAssetHooks.h>
#include <Material/MaterialGraphReferences.h>
#include <Material/MaterialFunction.generated.h>
#include <Material/MaterialFunction.h>
#include <Material/MaterialFunctionInstance.h>
#include <Material/MaterialFunctionInstance.generated.h>
#include <Material/MaterialFunctionLibraryTags.h>
#include <Material/MaterialInstance.h>
#include <Material/MaterialInstanceTags.h>
#include <Material/MaterialScalarParameterNames.h>
#include <Material/MaterialStaticVariantRule.h>
#include <Material/MaterialUnknownNodes.h>
#include <MaterialSchema/MaterialAssetReference.generated.h>
#include <MaterialSchema/MaterialGraphTypes.h>
#include <MaterialSchema/MaterialNodeLibrary.h>
#include <MaterialSchema/MaterialPinType.h>
#include <NodeGraph/NodePropertyReader.h>
#include <MaterialSchema/Nodes/Color/ColorRampProperties.generated.h>
#include <MaterialSchema/Nodes/Functions/FunctionCallProperties.generated.h>
#include <MaterialSchema/Nodes/Functions/FunctionInputPinType.h>
#include <MaterialSchema/Nodes/Functions/FunctionInputProperties.generated.h>
#include <MaterialSchema/Nodes/Functions/MaterialSampleProperties.generated.h>
#include <MaterialSchema/Nodes/MaterialAttributes/AttributeLayersProperties.generated.h>
#include <MaterialSchema/Nodes/MaterialAttributes/LayerStackDefaults.generated.h>
#include <MaterialSchema/Nodes/MaterialAttributes/LayerStackLayer.generated.h>
#include <MaterialSchema/Nodes/MaterialAttributes/LayerStackProperties.generated.h>
#include <MaterialSchema/Nodes/Parameters/CurveAtlasRowParameterProperties.generated.h>
#include <Material/MaterialInstance.generated.h>

// 머티리얼 에셋 타입 hook이다(Docs/Design/MaterialSystem 4.4·4.6.1절).
namespace rocks {

namespace {

constexpr LogCategory LogMaterialDependencies{"Material.Dependencies"};

// outermost 객체 package의 에셋 id다. 대표 에셋의 Asset::Id는 로드 때만 채워지므로(Package.h)
// 메모리에서 만든 에셋도 맞게 내려고 Package를 본다. 오류: Package가 아니거나(패키지 없는 객체 —
// PackageWriter도 저장 실패로 다룬다) id가 null이면 InvalidArgument, Registry 조회 오류.
Result<AssetId> PackageAssetId(const AssetTypeHookContext& context, ObjectHandle package) noexcept {
    auto type = context.registry.AcquireType(context.access, package);
    if (!type) {
        return Result<AssetId>::Failure(type.Error());
    }

    if (!type.Value().IsNativeA(NativeTypeKey<Package>())) {
        return Result<AssetId>::Failure(ErrorCode::InvalidArgument);
    }

    auto borrow = context.registry.Resolve<Package>(context.access, package);
    if (!borrow) {
        return Result<AssetId>::Failure(borrow.Error());
    }

    auto pointer = borrow.Value().Get();
    if (!pointer) {
        return Result<AssetId>::Failure(pointer.Error());
    }

    const AssetId id = pointer.Value()->Id();
    return id.IsNull() ? Result<AssetId>::Failure(ErrorCode::InvalidArgument)
                       : Result<AssetId>::Success(id);
}

// target이 속한 패키지의 id를 Build 의존으로 더한다(null이면 건너뛴다). 대상이 이 에셋과 같은
// 패키지(context.object의 outermost)면 건너뛴다 — 복제에서도 원본 패키지 안 객체를 자기로 본다.
// 오류: PackageAssetId의 오류.
Result<void> AddAssetOf(const AssetTypeHookContext& context, ObjectHandle target,
                        AssetDependencySink& sink) noexcept {
    if (target.IsNull()) {
        return Result<void>::Success();
    }

    auto outermost = context.registry.GetOutermost(context.access, target);
    if (!outermost) {
        return Result<void>::Failure(outermost.Error());
    }

    auto self = context.registry.GetOutermost(context.access, context.object);
    if (!self) {
        return Result<void>::Failure(self.Error());
    }

    if (outermost.Value() == self.Value()) {
        return Result<void>::Success();
    }

    const Result<AssetId> id = PackageAssetId(context, outermost.Value());
    return id ? sink.Add(id.Value()) : Result<void>::Failure(id.Error());
}

#if ROCKS_WITH_EDITOR_DATA
// 등록되지 않은 종류의 노드가 있으면 그 노드의 참조가 빠진 채 저장된다는 것을
// 알린다(지형 14.6.1절). 오류: 할당 실패.
Result<void> WarnUnknownNodes(const material::MaterialNodeSnapshot& nodes, NamePool& names,
                              AssetId asset, const nodegraph::GraphDocument& document) noexcept {
    auto unknown = FindUnknownMaterialNodes(nodes, names, document);
    if (!unknown) {
        return Result<void>::Failure(unknown.Error());
    }

    if (unknown.Value().count == 0) {
        return Result<void>::Success();
    }

    Result<NameLease> type = names.Acquire(unknown.Value().type);
    Log::Warning(LogMaterialDependencies,
                 "The material graph of asset {Asset} has {Count} nodes of types that are not "
                 "registered (first: node {Node} of type '{Type}'); the assets those nodes "
                 "reference are not recorded. Load the module that registers the type and save "
                 "the asset again",
                 asset, unknown.Value().count, unknown.Value().node,
                 type ? type.Value().View() : StringView());
    return Result<void>::Success();
}

// 그래프 안 Build 의존 참조(함수 호출·MaterialSample·레이어·ColorRamp 색
// 커브·CurveAtlasRowParameter atlas — 노드 정의의 참조 선언, 19.4.3절)를
// 더한다(Docs/Design/MaterialSystem 6.12절 MS2e2·MS2e3 — 번역이 펼치는 그래프다, 6.13절
// MS2f4·6.10절 MS2c5 — 번역이 읽는 커브·행 목록이다, 4.6.1절). hasReferenceTables면
// 텍스처·컬렉션·profile·SVT·물리 재질은 에셋이 Hard 필드(referencedTextures 등)로 가지므로 더하지
// 않는다. 함수에는 그 필드가 없어 모두 더한다(12.8절 개정 184). 자기 참조는 건너뛴다(번역이
// 그래프면 V3, 커브면 커브 없음으로 진단한다).
Result<void> AddGraphReferences(const AssetTypeHookContext& context,
                                const nodegraph::GraphDocument& document, bool hasReferenceTables,
                                AssetDependencySink& sink) noexcept {
    NamePool* names = context.registry.Names();
    if (names == nullptr) {
        return Result<void>::Success();
    }

    auto nodes = material::MaterialNodeLibrary::Get().Current();
    if (!nodes) {
        return Result<void>::Failure(nodes.Error());
    }

    if (auto warned = WarnUnknownNodes(*nodes.Value(), *names, context.asset, document); !warned) {
        return warned;
    }

    SystemAllocator scratch;
    Array<MaterialGraphReference> references(scratch);
    if (auto collected =
            CollectMaterialGraphReferences(*nodes.Value(), *names, document, references);
        !collected) {
        return collected;
    }

    for (const MaterialGraphReference& reference : references) {
        const bool isInTable =
            reference.role == material::MaterialAssetReferenceRole::Texture ||
            reference.role == material::MaterialAssetReferenceRole::Collection ||
            reference.role == material::MaterialAssetReferenceRole::SubsurfaceProfile ||
            reference.role == material::MaterialAssetReferenceRole::ToonProfile ||
            reference.role == material::MaterialAssetReferenceRole::SpecularProfile ||
            reference.role == material::MaterialAssetReferenceRole::SparseVolumeTexture ||
            reference.role == material::MaterialAssetReferenceRole::VirtualTexture ||
            reference.role == material::MaterialAssetReferenceRole::PhysicalMaterial;
        if ((hasReferenceTables && isInTable) || reference.asset == context.asset) {
            continue;
        }

        if (auto added = sink.Add(reference.asset); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

template <typename Asset>
Result<void> GraphBuildDependencies(const AssetTypeHookContext& context,
                                    AssetDependencySink& sink) noexcept {
    if (auto base = context.CallBaseBuildDependencies(sink); !base) {
        return base;
    }

    auto borrow = context.registry.Resolve<Asset>(context.access, context.object);
    if (!borrow) {
        return Result<void>::Failure(borrow.Error());
    }

    auto pointer = borrow.Value().Get();
    if (!pointer) {
        return Result<void>::Failure(pointer.Error());
    }

    return AddGraphReferences(context, pointer.Value()->graph, IsSameV<Asset, Material>, sink);
}

// 그래프의 스칼라 파라미터 이름을 색인에 남긴다(Docs/Design/MeshEditor 17.12절 MX9h1 3).
Result<void> MaterialTags(const AssetTypeHookContext& context, AssetTagSink& sink) noexcept {
    if (auto base = context.CallBaseTags(sink); !base) {
        return base;
    }

    NamePool* names = context.registry.Names();
    if (names == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto borrow = context.registry.Resolve<Material>(context.access, context.object);
    if (!borrow) {
        return Result<void>::Failure(borrow.Error());
    }

    auto pointer = borrow.Value().Get();
    if (!pointer) {
        return Result<void>::Failure(pointer.Error());
    }

    SystemAllocator scratch;
    Array<Name> found(scratch);
    if (auto collected = CollectMaterialScalarParameterNames(*names, pointer.Value()->graph, found);
        !collected) {
        return collected;
    }

    for (const Name name : found) {
        const auto text = names->Acquire(name);
        if (!text) {
            return Result<void>::Failure(text.Error());
        }

        if (auto added = sink.Add(MaterialScalarParameterTagKey, text.Value().View()); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}
#endif

Result<void> InstanceBuildDependencies(const AssetTypeHookContext& context,
                                       AssetDependencySink& sink) noexcept {
    if (auto base = context.CallBaseBuildDependencies(sink); !base) {
        return base;
    }

    auto borrow = context.registry.Resolve<MaterialInstance>(context.access, context.object);
    if (!borrow) {
        return Result<void>::Failure(borrow.Error());
    }

    auto pointer = borrow.Value().Get();
    if (!pointer) {
        return Result<void>::Failure(pointer.Error());
    }

    const MaterialInstance& instance = *pointer.Value();
    if (auto parent = AddAssetOf(context, instance.parent.Handle(), sink); !parent) {
        return parent;
    }

#if ROCKS_WITH_EDITOR_DATA
    if (instance.overridesLayerStack) {
        for (usize index = 0; index < instance.layers.Size(); ++index) {
            const MaterialLayerEntry& entry = instance.layers[index];
            if (auto layer = AddAssetOf(context, entry.layer.Handle(), sink); !layer) {
                return layer;
            }

            if (auto blend = AddAssetOf(context, entry.blend.Handle(), sink); !blend) {
                return blend;
            }
        }
    }
#endif

    return Result<void>::Success();
}

Result<void> FunctionInstanceBuildDependencies(const AssetTypeHookContext& context,
                                               AssetDependencySink& sink) noexcept {
    if (auto base = context.CallBaseBuildDependencies(sink); !base) {
        return base;
    }

#if ROCKS_WITH_EDITOR_DATA
    auto borrow =
        context.registry.Resolve<MaterialFunctionInstance>(context.access, context.object);
    if (!borrow) {
        return Result<void>::Failure(borrow.Error());
    }

    auto pointer = borrow.Value().Get();
    if (!pointer) {
        return Result<void>::Failure(pointer.Error());
    }

    const MaterialFunctionInstance& instance = *pointer.Value();
    if (auto parent = AddAssetOf(context, instance.parent.Handle(), sink); !parent) {
        return parent;
    }

    // 번역에 적용하는 에셋 override다(부르는 머티리얼의 참조 표에 든다 — 12.8절 개정 184).
    for (usize index = 0; index < instance.textureOverrides.Size(); ++index) {
        if (auto added = AddAssetOf(context, instance.textureOverrides[index].value.Handle(), sink);
            !added) {
            return added;
        }
    }

    for (usize index = 0; index < instance.sparseVolumeTextureOverrides.Size(); ++index) {
        if (auto added = AddAssetOf(
                context, instance.sparseVolumeTextureOverrides[index].value.Handle(), sink);
            !added) {
            return added;
        }
    }

    // 부르는 머티리얼의 번역이 내용의 종류를 읽는다(VirtualTexture 7.5절).
    for (usize index = 0; index < instance.virtualTextureOverrides.Size(); ++index) {
        if (auto added =
                AddAssetOf(context, instance.virtualTextureOverrides[index].value.Handle(), sink);
            !added) {
            return added;
        }
    }

    // 번역이 글꼴의 페이지를 고른다. 페이지 텍스처는 글꼴이 자기 Build 의존으로 낸다(6.15절 9항).
    for (usize index = 0; index < instance.fontOverrides.Size(); ++index) {
        if (auto added = AddAssetOf(context, instance.fontOverrides[index].font.Handle(), sink);
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
#else
    return Result<void>::Success();
#endif
}

// 칸의 중첩 aggregate를 Build 의존으로 더한다(Docs/Design/MaterialSystem 6.12절 개정 88 — 번역이
// 중첩 배치를 읽는다). 자기 참조는 AddAssetOf가 건너뛴다(번역이 순환으로 진단한다).
Result<void> AggregateBuildDependencies(const AssetTypeHookContext& context,
                                        AssetDependencySink& sink) noexcept {
    if (auto base = context.CallBaseBuildDependencies(sink); !base) {
        return base;
    }

#if ROCKS_WITH_EDITOR_DATA
    auto borrow = context.registry.Resolve<MaterialAggregate>(context.access, context.object);
    if (!borrow) {
        return Result<void>::Failure(borrow.Error());
    }

    auto pointer = borrow.Value().Get();
    if (!pointer) {
        return Result<void>::Failure(pointer.Error());
    }

    const MaterialAggregate& aggregate = *pointer.Value();
    for (usize index = 0; index < aggregate.attributes.Size(); ++index) {
        const MaterialAggregateAttribute& attribute = aggregate.attributes[index];
        if (attribute.type != material::MaterialAggregateAttributeType::Aggregate) {
            continue;
        }

        if (auto added = AddAssetOf(context, attribute.aggregate.Handle(), sink); !added) {
            return added;
        }
    }
#endif

    return Result<void>::Success();
}

// 부모의 색인 태그다(MaterialInstanceTags.h). 부모가 없으면 빈 id를 적는다.
Result<void> AddParentTag(const AssetTypeHookContext& context, ObjectHandle parent,
                          AssetTagSink& sink) noexcept {
    AssetId id{};
    if (!parent.IsNull()) {
        auto outermost = context.registry.GetOutermost(context.access, parent);
        if (!outermost) {
            return Result<void>::Failure(outermost.Error());
        }

        const Result<AssetId> found = PackageAssetId(context, outermost.Value());
        if (!found) {
            return Result<void>::Failure(found.Error());
        }

        id = found.Value();
    }

    SystemAllocator scratch;
    StringBuilder<64> text(scratch);
    if (auto written = text.TryAppendFormat("{}", id.value); !written) {
        return written;
    }

    return sink.Add(MaterialParentTagKey, text.View());
}

// 인스턴스의 색인 태그다: 부모와, static 변형인가(12.11절 MS7c — 사용 대상 유도가 변형 아래로
// 내려가지 않게).
Result<void> InstanceTags(const AssetTypeHookContext& context, AssetTagSink& sink) noexcept {
    if (auto base = context.CallBaseTags(sink); !base) {
        return base;
    }

    auto borrow = context.registry.Resolve<MaterialInstance>(context.access, context.object);
    if (!borrow) {
        return Result<void>::Failure(borrow.Error());
    }

    auto pointer = borrow.Value().Get();
    if (!pointer) {
        return Result<void>::Failure(pointer.Error());
    }

    if (auto parent = AddParentTag(context, pointer.Value()->parent.Handle(), sink); !parent) {
        return parent;
    }

    return HasMaterialStaticVariantOverrides(*pointer.Value())
               ? sink.Add(MaterialStaticVariantTagKey, MaterialStaticVariantTagValue)
               : Result<void>::Success();
}

// 함수 인스턴스의 색인 태그다: 부모(Docs/Design/MaterialEditor 15.7절 — 함수의 인스턴스를 파일을
// 열지 않고 찾는다).
Result<void> FunctionInstanceTags(const AssetTypeHookContext& context,
                                  AssetTagSink& sink) noexcept {
    if (auto base = context.CallBaseTags(sink); !base) {
        return base;
    }

#if ROCKS_WITH_EDITOR_DATA
    auto borrow =
        context.registry.Resolve<MaterialFunctionInstance>(context.access, context.object);
    if (!borrow) {
        return Result<void>::Failure(borrow.Error());
    }

    auto pointer = borrow.Value().Get();
    if (!pointer) {
        return Result<void>::Failure(pointer.Error());
    }

    return AddParentTag(context, pointer.Value()->parent.Handle(), sink);
#else
    return Result<void>::Success();
#endif
}

#if ROCKS_WITH_EDITOR_DATA
// value 태그 하나를 더한다. 비었으면 더하지 않고, 상한을 넘으면 UTF-8 글자 경계에서 자른다.
Result<void> AddFunctionTag(AssetTagSink& sink, StringView key, StringView value) noexcept {
    const StringView kept = value.LeftBytesAtCodePoint(PackageMaxStringBytes);
    return kept.IsEmpty() ? Result<void>::Success() : sink.Add(key, kept);
}

// 입력 노드 하나의 핀 타입 태그다. 읽지 못하는 노드는 건너뛴다(호출 노드의 핀에도 없다). 오류:
// 할당 실패.
Result<void> AddFunctionInputTag(const nodegraph::GraphNode& node, AssetTagSink& sink) noexcept {
    SystemAllocator scratch;
    auto reader = nodegraph::NodePropertyReader::Open(
        scratch, node.properties.bytes.View(),
        GeneratedType<material::FunctionInputProperties>::Schema());
    auto type = reader ? reader.Value().ReadInteger(
                             "inputType", static_cast<int64>(material::FunctionInputType::Vector3))
                       : Result<int64>::Failure(reader.Error());
    if (!type) {
        return type.Error() == ErrorCode::OutOfMemory ? Result<void>::Failure(type.Error())
                                                      : Result<void>::Success();
    }

    if (!material::IsKnownFunctionInputType(type.Value())) {
        return Result<void>::Success();
    }

    const auto pin =
        material::FunctionInputPinType(static_cast<material::FunctionInputType>(type.Value()));
    return AddFunctionTag(sink, MaterialFunctionInputTagKey, material::MaterialPinTypeName(pin));
}

// 함수의 입출력 태그다. 접은 그래프 안의 입출력도 든다.
Result<void> AddFunctionPinTags(const AssetTypeHookContext& context,
                                const nodegraph::GraphDocument& document,
                                AssetTagSink& sink) noexcept {
    NamePool* names = context.registry.Names();
    if (names == nullptr) {
        return Result<void>::Success();
    }

    const auto input = names->TryFind(material::MaterialFunctionInputNodeTypeName);
    const auto output = names->TryFind(material::MaterialFunctionOutputNodeTypeName);
    for (const nodegraph::Graph& graph : document.graphs) {
        for (const nodegraph::GraphNode& node : graph.nodes) {
            Result<void> added = Result<void>::Success();
            if (input && node.type == input.Value()) {
                added = AddFunctionInputTag(node, sink);
            } else if (output && node.type == output.Value()) {
                added =
                    AddFunctionTag(sink, MaterialFunctionOutputTagKey,
                                   material::MaterialPinTypeName(material::MaterialPinType::Any));
            }

            if (!added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

// 함수의 색인 태그다(Docs/Design/MaterialEditor 9.2절 MEN2b). 노출 이름은 호출 노드의 제목이므로
// 라이브러리에 드러내지 않은 함수에도 있다(13.6절 MED76).
Result<void> FunctionTags(const AssetTypeHookContext& context, AssetTagSink& sink) noexcept {
    if (auto base = context.CallBaseTags(sink); !base) {
        return base;
    }

    auto borrow = context.registry.Resolve<MaterialFunction>(context.access, context.object);
    if (!borrow) {
        return Result<void>::Failure(borrow.Error());
    }

    auto pointer = borrow.Value().Get();
    if (!pointer) {
        return Result<void>::Failure(pointer.Error());
    }

    const MaterialFunction& function = *pointer.Value();
    if (auto added =
            AddFunctionTag(sink, MaterialFunctionCaptionTagKey, function.userExposedCaption.View());
        !added) {
        return added;
    }

    if (function.usage != material::MaterialFunctionUsage::General) {
        // 레이어와 혼합은 라이브러리에 드러내지 않는다.
        return sink.Add(MaterialFunctionUsageTagKey,
                        function.usage == material::MaterialFunctionUsage::Layer
                            ? MaterialFunctionLayerUsageTagValue
                            : MaterialFunctionBlendUsageTagValue);
    }

    if (!function.exposeToLibrary) {
        return Result<void>::Success();
    }

    if (auto added = sink.Add(MaterialFunctionLibraryTagKey, MaterialFunctionLibraryTagValue);
        !added) {
        return added;
    }

    for (const String& category : function.libraryCategories) {
        if (auto added = AddFunctionTag(sink, MaterialFunctionCategoryTagKey, category.View());
            !added) {
            return added;
        }
    }

    if (auto added =
            AddFunctionTag(sink, MaterialFunctionDescriptionTagKey, function.description.View());
        !added) {
        return added;
    }

    return AddFunctionPinTags(context, function.graph, sink);
}
#endif

} // namespace

Result<void> RegisterMaterialAssetHooks(AssetTypeHookTable& table,
                                        Array<AssetTypeHookRegistration>& out) noexcept {
    struct Entry {
        TypeId type;
        AssetBuildDependencyHook hook;
        AssetTagHook tags;
    };

    const Entry entries[] = {
        {GeneratedType<MaterialInstance>::Id(), &InstanceBuildDependencies, &InstanceTags},
        {GeneratedType<MaterialFunctionInstance>::Id(), &FunctionInstanceBuildDependencies,
         &FunctionInstanceTags},
        {GeneratedType<MaterialAggregate>::Id(), &AggregateBuildDependencies, nullptr},
#if ROCKS_WITH_EDITOR_DATA
        {GeneratedType<Material>::Id(), &GraphBuildDependencies<Material>, &MaterialTags},
        {GeneratedType<MaterialFunction>::Id(), &GraphBuildDependencies<MaterialFunction>,
         &FunctionTags},
#endif
    };

    const usize first = out.Size();
    for (const Entry& entry : entries) {
        AssetTypeHooks hooks;
        hooks.buildDependencies = entry.hook;
        hooks.tags = entry.tags;
        auto registered = table.Register(entry.type, hooks);
        if (!registered) {
            while (out.Size() > first) {
                (void)out.TryPopBack();
            }

            return Result<void>::Failure(registered.Error());
        }

        if (auto pushed = out.TryPushBack(Move(registered.Value())); !pushed) {
            while (out.Size() > first) {
                (void)out.TryPopBack();
            }

            return pushed;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
