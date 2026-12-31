#include "MaterialInstanceParameterKey.h"
#include "MaterialTranslationGather.h"

#include <Base/Compiler.h>
#include <Core/Algorithms.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Material/FontPage.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <Material/MaterialFunctionInstance.h>
#include <Material/MaterialInstance.generated.h>
#include <Material/MaterialInstance.h>
#include <Material/MaterialInstanceParameters.h>
#include <MaterialCompiler/MaterialParameterDefaults.h>
#include <MaterialCompiler/MaterialParameterQuery.h>
#include <MaterialCompiler/MaterialStaticParameterValue.h>
#include <MaterialCook/MaterialCookCatalog.h>
#include <MaterialCook/MaterialInstanceGraphFacts.h>
#include <MaterialCook/MaterialInstanceParameterList.h>
#include <MaterialCook/MaterialParameterDefaultGroup.h>
#include <MaterialCook/MaterialParameterGroupOrder.h>
#include <MaterialCook/MaterialTranslationPrepared.h>
#include <MaterialSchema/MaterialParameterReference.h>
#include <MaterialSchema/Nodes/Texture/UserSceneTextureProperties.generated.h>
#include <MaterialSchema/Nodes/Texture/UserSceneTextureProperties.h>
#include <NodeGraph/GraphNameOrder.h>
#include <NodeGraph/NodePropertyReader.h>
#include <Object/ObjectRegistry.h>

// 인스턴스 편집기가 보일 파라미터 목록과 그 값이다(Docs/Design/MaterialEditor 15.4절).
namespace rocks {

namespace {

// 이름 없는 묶음을 보이는 이름이다(MaterialEditor 13.5절 MED72). 같은 이름을 적은 묶음은 그 묶음에
// 합친다.
constexpr StringView UnnamedParameterGroup = "Global";

bool IsAssetParameter(material::MaterialParameterType type) noexcept {
    switch (type) {
    case material::MaterialParameterType::Texture:
    case material::MaterialParameterType::TextureCollection:
    case material::MaterialParameterType::Font:
    case material::MaterialParameterType::RuntimeVirtualTexture:
    case material::MaterialParameterType::SparseVolumeTexture:
    case material::MaterialParameterType::ParameterCollection:
        return true;
    case material::MaterialParameterType::Scalar:
    case material::MaterialParameterType::Vector:
    case material::MaterialParameterType::DoubleVector:
    case material::MaterialParameterType::StaticSwitch:
    case material::MaterialParameterType::StaticComponentMask:
    case material::MaterialParameterType::StaticEnum:
    case material::MaterialParameterType::DynamicBool:
        return false;
    }

    return false;
}

template <typename List>
auto FindOverride(const List& overrides, const MaterialInstanceParameter& parameter,
                  detail::OverrideMatch match) noexcept {
    decltype(&overrides[0]) found = nullptr;
    for (usize index = 0; index < overrides.Size() && found == nullptr; ++index) {
        found = match(overrides[index].key, parameter) ? &overrides[index] : nullptr;
    }

    return found;
}

// 에셋을 가리키는 override의 객체다.
template <typename Item>
ObjectHandle OverrideTarget(const Item& item) noexcept {
    return item.value.Handle();
}

ObjectHandle OverrideTarget(const FontParameterOverride& item) noexcept {
    return item.font.Handle();
}

// 에셋을 가리키는 override다. None으로 덮은 것은 실행이 건너뛰므로 그 뒤에 값이 있는 것이 먼저다.
template <typename List>
auto FindTextureOverride(const List& overrides, const MaterialInstanceParameter& parameter,
                         detail::OverrideMatch match) noexcept {
    for (usize index = 0; index < overrides.Size(); ++index) {
        if (!OverrideTarget(overrides[index]).IsNull() && match(overrides[index].key, parameter)) {
            return &overrides[index];
        }
    }

    return FindOverride(overrides, parameter, match);
}

// FindMaterialParameterOverride다. 두 인스턴스 타입이 같은 이름의 배열을 갖는다.
template <typename Instance>
Result<bool> FindInstanceOverride(ObjectRegistry& registry, const ObjectAccessContext& access,
                                  const Instance& instance,
                                  const MaterialInstanceParameter& parameter,
                                  MaterialParameterValue& out) noexcept {
    constexpr detail::OverrideMatch Match = detail::OverrideMatchOf<Instance>();
    out = MaterialParameterValue{};
    const auto number = [&](const auto* item) noexcept {
        out.numbers[0] = item != nullptr ? static_cast<double>(item->value) : 0.0;
        return Result<bool>::Success(item != nullptr);
    };
    const auto reference = [&](const auto* item) noexcept {
        out.asset = item != nullptr ? item->value.assetId.value : Guid{};
        return Result<bool>::Success(item != nullptr);
    };
    const auto object = [&](const auto* item) noexcept {
        if (item == nullptr || OverrideTarget(*item).IsNull()) {
            return Result<bool>::Success(item != nullptr);
        }

        auto id = detail::MaterialPackageAssetId(registry, access, OverrideTarget(*item));
        if (!id) {
            return Result<bool>::Failure(id.Error());
        }

        out.asset = id.Value().value;
        return Result<bool>::Success(true);
    };
    switch (parameter.type) {
    case material::MaterialParameterType::Scalar:
        return number(FindOverride(instance.scalarOverrides, parameter, Match));
    case material::MaterialParameterType::DynamicBool:
        if constexpr (requires { instance.dynamicBoolOverrides; }) {
            return number(FindOverride(instance.dynamicBoolOverrides, parameter, Match));
        }

        break;
    case material::MaterialParameterType::StaticSwitch:
        return number(FindOverride(instance.staticSwitchOverrides, parameter, Match));
    case material::MaterialParameterType::StaticEnum:
        return number(FindOverride(instance.staticEnumOverrides, parameter, Match));
    case material::MaterialParameterType::Vector:
        if (const auto* item = FindOverride(instance.vectorOverrides, parameter, Match)) {
            const float values[] = {item->value.r, item->value.g, item->value.b, item->value.a};
            for (usize index = 0; index < material::MaterialParameterComponents; ++index) {
                out.numbers[index] = static_cast<double>(values[index]);
            }

            return Result<bool>::Success(true);
        }

        break;
    case material::MaterialParameterType::DoubleVector:
        if (const auto* item = FindOverride(instance.doubleVectorOverrides, parameter, Match)) {
            const double values[] = {item->x, item->y, item->z, item->w};
            for (usize index = 0; index < material::MaterialParameterComponents; ++index) {
                out.numbers[index] = values[index];
            }

            return Result<bool>::Success(true);
        }

        break;
    case material::MaterialParameterType::StaticComponentMask:
        if (const auto* item =
                FindOverride(instance.staticComponentMaskOverrides, parameter, Match)) {
            const bool values[] = {item->r, item->g, item->b, item->a};
            for (usize index = 0; index < material::MaterialParameterComponents; ++index) {
                out.numbers[index] = values[index] ? 1.0 : 0.0;
            }

            return Result<bool>::Success(true);
        }

        break;
    case material::MaterialParameterType::Texture:
        return object(FindTextureOverride(instance.textureOverrides, parameter, Match));
    case material::MaterialParameterType::SparseVolumeTexture:
        return object(FindTextureOverride(instance.sparseVolumeTextureOverrides, parameter, Match));
    case material::MaterialParameterType::TextureCollection:
        return reference(FindOverride(instance.textureCollectionOverrides, parameter, Match));
    case material::MaterialParameterType::RuntimeVirtualTexture:
        return object(FindTextureOverride(instance.virtualTextureOverrides, parameter, Match));
    case material::MaterialParameterType::ParameterCollection:
        return reference(FindOverride(instance.collectionOverrides, parameter, Match));
    case material::MaterialParameterType::Font:
        if (const auto* item = FindTextureOverride(instance.fontOverrides, parameter, Match)) {
            out.fontPage = item->page;
            return object(item);
        }

        break;
    }

    return Result<bool>::Success(false);
}

// 실행이 instance의 값을 쓰는가다. 쓰지 않으면 부모의 값이다: 에셋을 None으로 덮었거나 쓸 수 없는
// 글꼴 페이지다(ApplyMaterialInstanceOverrides).
Result<bool> IsUsedAtRuntime(ObjectRegistry& registry, const ObjectAccessContext& access,
                             const MaterialInstance& instance,
                             const MaterialInstanceParameter& parameter,
                             const MaterialParameterValue& value) noexcept {
    if (!material::HasReferenceValue(parameter.type)) {
        return Result<bool>::Success(true);
    }

    if (value.asset == Guid{} || parameter.type != material::MaterialParameterType::Font) {
        return Result<bool>::Success(!(value.asset == Guid{}));
    }

    const auto* item = FindTextureOverride(instance.fontOverrides, parameter,
                                           detail::OverrideMatchOf<MaterialInstance>());
    auto page = ResolveFontPage(
        registry, access, item != nullptr ? item->font.Handle() : ObjectHandle{}, value.fontPage);
    return page ? Result<bool>::Success(page.Value().issue == FontPageIssue::None)
                : Result<bool>::Failure(page.Error());
}

} // namespace

bool SameMaterialParameterValues(material::MaterialParameterType type,
                                 const MaterialParameterValue& left,
                                 const MaterialParameterValue& right) noexcept {
    if (IsAssetParameter(type)) {
        return left.asset == right.asset &&
               (type != material::MaterialParameterType::Font || left.fontPage == right.fontPage);
    }

    const bool hasComponents = type == material::MaterialParameterType::Vector ||
                               type == material::MaterialParameterType::DoubleVector ||
                               type == material::MaterialParameterType::StaticComponentMask;
    const usize count = hasComponents ? material::MaterialParameterComponents : 1;
    for (usize index = 0; index < count; ++index) {
        if (left.numbers[index] != right.numbers[index]) {
            return false;
        }
    }

    return true;
}

Result<bool> FindMaterialParameterOverride(ObjectRegistry& registry,
                                           const ObjectAccessContext& access,
                                           const MaterialInstance& instance,
                                           const MaterialInstanceParameter& parameter,
                                           MaterialParameterValue& out) noexcept {
    return FindInstanceOverride(registry, access, instance, parameter, out);
}

#if ROCKS_WITH_EDITOR_DATA
Result<bool> FindMaterialParameterOverride(ObjectRegistry& registry,
                                           const ObjectAccessContext& access,
                                           const MaterialFunctionInstance& instance,
                                           const MaterialInstanceParameter& parameter,
                                           MaterialParameterValue& out) noexcept {
    return FindInstanceOverride(registry, access, instance, parameter, out);
}
#endif

Result<void> ReadMaterialParameterValue(ObjectRegistry& registry, const ObjectAccessContext& access,
                                        ObjectHandle asset,
                                        const MaterialInstanceParameter& parameter,
                                        MaterialParameterValue& out,
                                        CookDependencyOpener* opener) noexcept {
    out = MaterialParameterValue{};
    ObjectHandle current = asset;
    // 루트까지 인스턴스가 MaxMaterialInstanceChain개를 넘으면 사슬이 돈다.
    for (usize step = 0; step <= MaxMaterialInstanceChain; ++step) {
        if (current.IsNull()) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        auto lease = registry.Resolve<MaterialInstance>(access, current);
        if (!lease) {
            if (lease.Error() != ErrorCode::TypeMismatch) {
                return Result<void>::Failure(lease.Error());
            }

            // 루트 Material이다.
            out = parameter.defaultValue;
            return Result<void>::Success();
        }

        auto instance = lease.Value().Get();
        if (!instance) {
            return Result<void>::Failure(instance.Error());
        }

        MaterialParameterValue value;
        auto found =
            FindMaterialParameterOverride(registry, access, *instance.Value(), parameter, value);
        if (!found) {
            return Result<void>::Failure(found.Error());
        }

        if (found.Value()) {
            auto used = IsUsedAtRuntime(registry, access, *instance.Value(), parameter, value);
            if (!used) {
                return Result<void>::Failure(used.Error());
            }

            if (used.Value()) {
                out = value;
                return Result<void>::Success();
            }
        }

        auto parent = FollowMaterialAsset(opener, instance.Value()->parent.Handle());
        if (!parent) {
            return Result<void>::Failure(parent.Error());
        }

        current = parent.Value();
    }

    return Result<void>::Failure(ErrorCode::CorruptData);
}

#if ROCKS_WITH_EDITOR_DATA

namespace {

// 앞에 설 파라미터인지다. groupOrder는 머티리얼이 정한 묶음의 차례다.
bool InstanceParameterBefore(Span<const String> groupOrder, const MaterialInstanceParameter& left,
                             const MaterialInstanceParameter& right) noexcept {
    if (left.group.IsEmpty() != right.group.IsEmpty()) {
        return right.group.IsEmpty();
    }

    if (left.group.IsEmpty() && DefaultGroupOf(left.type) != DefaultGroupOf(right.type)) {
        return DefaultGroupOf(left.type) < DefaultGroupOf(right.type);
    }

    const usize leftRank = MaterialParameterGroupRank(groupOrder, left.group.View());
    const usize rightRank = MaterialParameterGroupRank(groupOrder, right.group.View());
    if (leftRank != rightRank) {
        return leftRank < rightRank;
    }

    if (const int group = nodegraph::CompareNameText(left.group.View(), right.group.View());
        group != 0) {
        return group < 0;
    }

    if (left.sortPriority != right.sortPriority) {
        return left.sortPriority < right.sortPriority;
    }

    if (const int name = nodegraph::CompareNameText(left.name.View(), right.name.View());
        name != 0) {
        return name < 0;
    }

    // 이름이 같으면 차례가 흔들리지 않게 키로 정한다.
    if (const int32 key = material::CompareParameterKeys(left.key, right.key); key != 0) {
        return key < 0;
    }

    return left.type < right.type;
}

Result<void> FillParameterKey(const material::IrParameterOrigin& origin, AssetId root,
                              material::ParameterKey& out) noexcept {
    out.ownerAssetId = origin.owner == Guid{} ? root : AssetId{origin.owner};
    out.parameterId = origin.parameterId;
    out.scope.kind = origin.scope;
    out.scope.layer = origin.layer;
    return out.scope.callPath.TryAppend(origin.callPath.View());
}

// 노드의 표시 정보와 기본값을 out에 채운다. 오류: 할당 실패, 속성을 읽지 못함(목록에 든 노드이므로
// 이미 한 번 읽혔다).
Result<void> FillParameterMetadata(const material::MaterialListedParameter& listed,
                                   const material::MaterialNodeCatalog& catalog,
                                   const MaterialCookSources& sources,
                                   MaterialInstanceParameter& out) noexcept {
    const material::MaterialNodeDefinition* definition = catalog.Find(listed.node->type);
    if (definition == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    SystemAllocator scratch;
    auto reader = nodegraph::NodePropertyReader::Open(scratch, listed.node->properties.bytes.View(),
                                                      definition->propertiesSchema());
    if (!reader) {
        return Result<void>::Failure(reader.Error());
    }

    material::MaterialParameterMetadata metadata;
    if (auto read = definition->parameterValue(reader.Value(), metadata); !read) {
        return Result<void>::Failure(read.Error());
    }

    Result<void> copied = out.name.TryAssign(metadata.name);
    if (copied && nodegraph::CompareNameText(metadata.group, UnnamedParameterGroup) != 0) {
        copied = out.group.TryAssign(metadata.group);
    }

    if (copied) {
        copied = out.properties.TryAppend(listed.node->properties.bytes.View());
    }

    if (!copied) {
        return copied;
    }

    out.usesPrimitiveData = metadata.primitiveDataIndex != material::NoPrimitiveDataIndex;
    out.sortPriority = metadata.sortPriority;
    // 커브가 atlas에 없으면 번역이 진단한다. 여기서는 노드에 적힌 값을 보인다.
    double defaults[material::MaxIrComponents] = {};
    (void)material::ResolveParameterDefaults(metadata, sources.FindCurveAtlas(metadata.atlas),
                                             defaults);
    for (usize index = 0; index < material::MaterialParameterComponents; ++index) {
        out.defaultValue.numbers[index] = listed.functionOverride != nullptr
                                              ? listed.functionOverride->values[index]
                                              : defaults[index];
    }

    out.defaultValue.asset =
        listed.functionOverride != nullptr ? listed.functionOverride->texture : metadata.texture;
    out.defaultValue.fontPage =
        listed.functionOverride != nullptr ? listed.functionOverride->fontPage : metadata.fontPage;
    return Result<void>::Success();
}

Result<void> AppendInstanceParameter(const material::MaterialListedParameter& listed,
                                     const material::MaterialNodeCatalog& catalog,
                                     const MaterialTranslationPrepared& prepared,
                                     Array<MaterialInstanceParameter>& out) noexcept {
    MaterialInstanceParameter parameter(out.GetAllocator());
    parameter.type = listed.type;
    parameter.node = listed.node->id;
    parameter.nodeType = listed.node->type;
    parameter.isVisible = listed.reachesResult;
    if (auto filled = FillParameterMetadata(listed, catalog, prepared.Sources(), parameter);
        !filled) {
        return filled;
    }

    if (auto keyed = FillParameterKey(listed.origin, prepared.RootId(), parameter.key); !keyed) {
        return keyed;
    }

    for (const String& call : listed.calls) {
        String name(out.GetAllocator());
        if (auto assigned = name.TryAssign(call.View()); !assigned) {
            return assigned;
        }

        if (auto added = parameter.calls.TryPushBack(Move(name)); !added) {
            return added;
        }
    }

    return out.TryPushBack(Move(parameter));
}

// asset의 부모 사슬(자기는 빼고)을 out에 더한다. 끊기거나 도는 사슬이면 거기서 멈춘다.
Result<void> CollectParentAssets(const MaterialCookGatherContext& context, ObjectHandle asset,
                                 Array<AssetId>& out) noexcept {
    ObjectHandle current = asset;
    for (usize step = 0; step < MaxMaterialInstanceChain; ++step) {
        auto lease = context.registry->Resolve<MaterialInstance>(context.access, current);
        if (!lease) {
            break;
        }

        auto instance = lease.Value().Get();
        if (!instance || instance.Value()->parent.Handle().IsNull()) {
            break;
        }

        auto parent = FollowMaterialAsset(context.opener, instance.Value()->parent.Handle());
        if (!parent) {
            break;
        }

        current = parent.Value();
        auto id = detail::MaterialPackageAssetId(*context.registry, context.access, current);
        if (!id) {
            break;
        }

        if (auto added = out.TryPushBack(id.Value()); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

bool SceneTextureBefore(StringView left, StringView right) noexcept {
    return nodegraph::CompareNameText(left, right) < 0;
}

// graph가 읽는 사용자 scene texture의 이름을 out에 더한다(이름 순, 중복 없음).
Result<void> CollectSceneTextures(NamePool& names, const nodegraph::GraphDocument& document,
                                  Array<Name>& out) noexcept {
    auto type = names.TryIntern("Material.UserSceneTexture");
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    SystemAllocator scratch;
    for (const nodegraph::Graph& graph : document.graphs) {
        for (const nodegraph::GraphNode& node : graph.nodes) {
            if (node.type != type.Value()) {
                continue;
            }

            auto reader = nodegraph::NodePropertyReader::Open(
                scratch, node.properties.bytes.View(),
                GeneratedType<material::UserSceneTextureProperties>::Schema());
            // 읽지 못하는 노드는 번역이 진단한다.
            auto text = reader ? reader.Value().ReadText("userSceneTexture")
                               : Result<StringView>::Failure(reader.Error());
            if (!text || text.Value().IsEmpty()) {
                continue;
            }

            auto name = names.TryIntern(text.Value());
            if (!name) {
                return Result<void>::Failure(name.Error());
            }

            if (out.Contains(name.Value())) {
                continue;
            }

            usize at = 0;
            while (at < out.Size()) {
                const auto other = names.Acquire(out[at]);
                if (other && SceneTextureBefore(text.Value(), other.Value().View())) {
                    break;
                }

                ++at;
            }

            if (auto added = out.TryInsert(name.Value(), at); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> CollectGraphFacts(const MaterialCookGatherContext& context,
                               const MaterialTranslationPrepared& prepared,
                               MaterialInstanceGraphFacts& facts) noexcept {
    const MaterialReferenceTables& tables = prepared.References();
    facts.usesSubsurfaceProfile = !tables.subsurfaceProfiles.IsEmpty();
    facts.usesSpecularProfile = !tables.specularProfiles.IsEmpty();
    facts.usesToonProfile = !tables.toonProfiles.IsEmpty();
    const MaterialCookSources& sources = prepared.Sources();
    for (const MaterialCookReference& reference : sources.References()) {
        if (auto added = facts.assets.TryPushBack(reference.asset); !added) {
            return added;
        }
    }

    if (auto added = facts.assets.TryAppend(sources.BaseAssets()); !added) {
        return added;
    }

    NamePool& names = *context.registry->Names();
    if (auto collected = CollectSceneTextures(names, prepared.Root()->graph, facts.sceneTextures);
        !collected) {
        return collected;
    }

    for (usize index = 0; index < sources.GraphCount(); ++index) {
        if (const nodegraph::GraphDocument* graph = sources.Graph(index).document) {
            if (auto collected = CollectSceneTextures(names, *graph, facts.sceneTextures);
                !collected) {
                return collected;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> CollectInstanceParameters(const MaterialCookGatherContext& context,
                                       const MaterialCookCatalog& catalog,
                                       const material::MaterialAttributeTable* attributes,
                                       ObjectHandle asset, Array<MaterialInstanceParameter>& out,
                                       MaterialInstanceGraphFacts* facts) noexcept {
    if (facts != nullptr) {
        if (auto parents = CollectParentAssets(context, asset, facts->assets); !parents) {
            return parents;
        }
    }

    SystemAllocator scratch;
    MaterialTranslationPrepared prepared(scratch);
    if (auto done = prepared.Prepare(context, catalog, asset); !done) {
        return done;
    }

    if (facts != nullptr) {
        if (auto collected = CollectGraphFacts(context, prepared, *facts); !collected) {
            return collected;
        }
    }

    // 품질과 기능 스위치는 모든 쪽을 따라간다. static 값을 고르는 스위치만 기본 대상의 쪽이다(UE도
    // 한 쪽만 본다).
    const material::MaterialTranslationTarget target{};
    Array<material::MaterialListedParameter> listed(scratch);
    if (auto collected = material::ListMaterialParameters(
            scratch, prepared.Input(catalog, *context.registry->Names(), attributes, target),
            listed);
        !collected) {
        return collected;
    }

    for (const material::MaterialListedParameter& item : listed) {
        if (auto added = AppendInstanceParameter(item, catalog.Catalog(), prepared, out); !added) {
            return added;
        }
    }

    const Span<const String> groupOrder = prepared.Root()->parameterGroups.View();
    algo::Sort(out.View(), [groupOrder](const MaterialInstanceParameter& left,
                                        const MaterialInstanceParameter& right) noexcept {
        return InstanceParameterBefore(groupOrder, left, right);
    });
    return Result<void>::Success();
}

} // namespace

#endif // ROCKS_WITH_EDITOR_DATA

Result<void> ListMaterialInstanceParameters(const MaterialCookGatherContext& context,
                                            const MaterialCookCatalog& catalog,
                                            const material::MaterialAttributeTable* attributes,
                                            ObjectHandle asset,
                                            Array<MaterialInstanceParameter>& out,
                                            MaterialInstanceGraphFacts* facts) noexcept {
    out.Clear();
    if (facts != nullptr) {
        facts->assets.Clear();
        facts->sceneTextures.Clear();
        facts->usesSubsurfaceProfile = false;
        facts->usesSpecularProfile = false;
        facts->usesToonProfile = false;
    }

#if !ROCKS_WITH_EDITOR_DATA
    (void)context;
    (void)catalog;
    (void)attributes;
    (void)asset;
    return Result<void>::Failure(ErrorCode::Unsupported);
#else
    auto collected = CollectInstanceParameters(context, catalog, attributes, asset, out, facts);
    if (!collected) {
        out.Clear();
    }

    return collected;
#endif
}

} // namespace rocks
